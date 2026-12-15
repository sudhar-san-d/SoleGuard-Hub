/*
 * sgradio.c - SoleGuard Radio Transport & /dev/soleguard Resource Manager
 *
 * On QNX Neutrino (__QNXNTO__):
 *   Attaches /dev/soleguard resource manager supporting:
 *     - read(): returns struct sg_event
 *     - write(): accepts 12-byte command frames and forwards to transport
 *     - devctl(): returns struct sg_radio_stats
 *
 * On POSIX host (!__QNXNTO__):
 *   Listens on a UNIX domain stream socket (default /tmp/soleguard.sock,
 *   overridable via SG_DEV_PATH or -d <path>) and speaks the same
 *   struct sg_event (read) / 12-byte frame (write) protocol.
 *
 * Transport backends:
 *   - tcp:<host>:<port>    (TCP client)
 *   - serial:<dev>:<baud>  (POSIX termios UART)
 */

#define _POSIX_C_SOURCE 200809L

#include "sg_proto.h"
#include "sg_conf.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#ifdef __QNXNTO__
#include <devctl.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#endif

#define SG_DEV_DEFAULT "/dev/soleguard"
#define SG_HOST_SOCK_DEFAULT "/tmp/soleguard.sock"
#define SG_EVENT_QUEUE_CAP 256
#define SG_RX_BUF_CAP 1024

struct sg_radio_stats {
    uint64_t frames_ok;
    uint64_t frames_bad_crc;
    uint64_t seq_gaps;
    uint64_t last_rx_time_ms;
};

#ifdef __QNXNTO__
#define DCMD_SG_GET_STATS __DIOF(_DCMD_MISC, 1, struct sg_radio_stats)
#endif

static volatile sig_atomic_t g_running = 1;

static void handle_sig(int sig)
{
    (void)sig;
    g_running = 0;
}

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

/* --- Ring buffer for decoded sg_event --- */
static struct sg_event g_ev_queue[SG_EVENT_QUEUE_CAP];
static size_t g_ev_head = 0;
static size_t g_ev_tail = 0;
static size_t g_ev_count = 0;
static pthread_mutex_t g_ev_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_ev_cond = PTHREAD_COND_INITIALIZER;

static struct sg_radio_stats g_stats;
static struct sg_seq_tracker g_seq_trackers[65536];

static void queue_push_event(const struct sg_event *ev)
{
    pthread_mutex_lock(&g_ev_lock);
    if (g_ev_count == SG_EVENT_QUEUE_CAP) {
        /* Drop oldest on overflow */
        g_ev_head = (g_ev_head + 1) % SG_EVENT_QUEUE_CAP;
        g_ev_count--;
    }
    g_ev_queue[g_ev_tail] = *ev;
    g_ev_tail = (g_ev_tail + 1) % SG_EVENT_QUEUE_CAP;
    g_ev_count++;
    pthread_cond_signal(&g_ev_cond);
    pthread_mutex_unlock(&g_ev_lock);
}

static int queue_pop_event(struct sg_event *out, int nonblock)
{
    pthread_mutex_lock(&g_ev_lock);
    while (g_ev_count == 0 && g_running) {
        if (nonblock) {
            pthread_mutex_unlock(&g_ev_lock);
            errno = EAGAIN;
            return -1;
        }
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 1;
        pthread_cond_timedwait(&g_ev_cond, &g_ev_lock, &ts);
    }
    if (g_ev_count == 0) {
        pthread_mutex_unlock(&g_ev_lock);
        return 0;
    }
    *out = g_ev_queue[g_ev_head];
    g_ev_head = (g_ev_head + 1) % SG_EVENT_QUEUE_CAP;
    g_ev_count--;
    pthread_mutex_unlock(&g_ev_lock);
    return 1;
}

/* --- Transport abstraction --- */
static int g_tx_fd = -1;
static pthread_mutex_t g_tx_lock = PTHREAD_MUTEX_INITIALIZER;

static speed_t baud_to_speed(int baud)
{
    switch (baud) {
    case 9600:   return B9600;
    case 19200:  return B19200;
    case 38400:  return B38400;
    case 57600:  return B57600;
    case 115200: return B115200;
    default:     return B115200;
    }
}

static int open_serial(const char *dev, int baud)
{
    int fd = open(dev, O_RDWR | O_NOCTTY);
    if (fd < 0) {
        perror("open serial");
        return -1;
    }
    struct termios tio;
    if (tcgetattr(fd, &tio) == 0) {
        cfmakeraw(&tio);
        speed_t sp = baud_to_speed(baud);
        cfsetispeed(&tio, sp);
        cfsetospeed(&tio, sp);
        tio.c_cflag |= (CLOCAL | CREAD);
        tio.c_cc[VMIN] = 1;
        tio.c_cc[VTIME] = 1;
        tcsetattr(fd, TCSANOW, &tio);
    }
    return fd;
}

static int open_tcp(const char *host, const char *port)
{
    struct addrinfo hints, *res = NULL, *rp;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    int rc = getaddrinfo(host, port, &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "sgradio: getaddrinfo(%s:%s): %s\n", host, port, gai_strerror(rc));
        return -1;
    }
    int fd = -1;
    for (rp = res; rp != NULL; rp = rp->ai_next) {
        fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static int open_transport(const char *spec)
{
    char buf[SG_MAX_PATH_LEN];
    snprintf(buf, sizeof(buf), "%s", spec);

    if (strncmp(buf, "tcp:", 4) == 0) {
        char *host = buf + 4;
        char *colon = strrchr(host, ':');
        if (!colon) return -1;
        *colon = '\0';
        return open_tcp(host, colon + 1);
    } else if (strncmp(buf, "serial:", 7) == 0) {
        char *dev = buf + 7;
        char *colon = strrchr(dev, ':');
        int baud = 115200;
        if (colon) {
            *colon = '\0';
            baud = atoi(colon + 1);
        }
        return open_serial(dev, baud);
    }
    fprintf(stderr, "sgradio: unknown transport '%s'\n", spec);
    return -1;
}

static int transport_write_frame(const uint8_t *buf, size_t len)
{
    pthread_mutex_lock(&g_tx_lock);
    int fd = g_tx_fd;
    int rc = -1;
    if (fd >= 0) {
        ssize_t w = write(fd, buf, len);
        rc = (w == (ssize_t)len) ? 0 : -1;
    }
    pthread_mutex_unlock(&g_tx_lock);
    return rc;
}

static void *rx_thread_fn(void *arg)
{
    const char *spec = (const char *)arg;
    uint8_t rxbuf[SG_RX_BUF_CAP];
    size_t rxlen = 0;

    while (g_running) {
        int fd = open_transport(spec);
        if (fd < 0) {
            sleep(1);
            continue;
        }
        pthread_mutex_lock(&g_tx_lock);
        g_tx_fd = fd;
        pthread_mutex_unlock(&g_tx_lock);

        fprintf(stderr, "sgradio: connected to transport %s\n", spec);
        rxlen = 0;

        while (g_running) {
            ssize_t n = read(fd, rxbuf + rxlen, sizeof(rxbuf) - rxlen);
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                break;
            }
            rxlen += (size_t)n;

            while (rxlen >= SG_FRAME_LEN) {
                struct sg_frame f;
                size_t consumed = 0;
                int dec = sg_frame_decode(rxbuf, rxlen, &f, &consumed);
                if (dec == 1) {
                    uint64_t t = now_ms();
                    uint32_t gaps = sg_seq_update(&g_seq_trackers[f.device_id], f.seq);

                    pthread_mutex_lock(&g_ev_lock);
                    g_stats.frames_ok++;
                    g_stats.seq_gaps += gaps;
                    g_stats.last_rx_time_ms = t;
                    pthread_mutex_unlock(&g_ev_lock);

                    struct sg_event ev;
                    ev.frame = f;
                    ev.rx_time_ms = t;
                    ev.seq_gaps = gaps;
                    queue_push_event(&ev);
                } else if (consumed > 0) {
                    pthread_mutex_lock(&g_ev_lock);
                    g_stats.frames_bad_crc++;
                    pthread_mutex_unlock(&g_ev_lock);
                }

                if (consumed > 0 && consumed <= rxlen) {
                    memmove(rxbuf, rxbuf + consumed, rxlen - consumed);
                    rxlen -= consumed;
                } else {
                    break;
                }
            }
        }

        pthread_mutex_lock(&g_tx_lock);
        close(g_tx_fd);
        g_tx_fd = -1;
        pthread_mutex_unlock(&g_tx_lock);
        fprintf(stderr, "sgradio: transport disconnected, retrying...\n");
        sleep(1);
    }
    return NULL;
}

#ifdef __QNXNTO__
static resmgr_connect_funcs_t g_connect_funcs;
static resmgr_io_funcs_t      g_io_funcs;
static iofunc_attr_t          g_attr;

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int status;
    if ((status = iofunc_read_verify(ctp, msg, ocb, NULL)) != EOK) {
        return status;
    }
    if (msg->i.nbytes < sizeof(struct sg_event)) {
        return EINVAL;
    }

    struct sg_event ev;
    int nonblock = (ocb->ioflag & O_NONBLOCK) != 0;
    int rc = queue_pop_event(&ev, nonblock);
    if (rc < 0) return errno;
    if (rc == 0) {
        _IO_SET_READ_NBYTES(ctp, 0);
        return EOK;
    }

    MsgReply(ctp->rcvid, sizeof(ev), &ev, sizeof(ev));
    return _RESMGR_NOREPLY;
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    int status;
    if ((status = iofunc_write_verify(ctp, msg, ocb, NULL)) != EOK) {
        return status;
    }
    if (msg->i.nbytes != SG_FRAME_LEN) {
        return EINVAL;
    }
    uint8_t buf[SG_FRAME_LEN];
    if (resmgr_msgread(ctp, buf, SG_FRAME_LEN, sizeof(msg->i)) != SG_FRAME_LEN) {
        return EIO;
    }
    if (transport_write_frame(buf, SG_FRAME_LEN) != 0) {
        return EIO;
    }
    _IO_SET_WRITE_NBYTES(ctp, SG_FRAME_LEN);
    return EOK;
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_devctl_default(ctp, msg, ocb);
    if (status != _RESMGR_DEFAULT) return status;

    if (msg->i.dcmd == DCMD_SG_GET_STATS) {
        struct sg_radio_stats st;
        pthread_mutex_lock(&g_ev_lock);
        st = g_stats;
        pthread_mutex_unlock(&g_ev_lock);
        memset(&msg->o, 0, sizeof(msg->o));
        msg->o.nbytes = sizeof(st);
        SETIOV(ctp->iov, &msg->o, sizeof(msg->o));
        SETIOV(ctp->iov + 1, &st, sizeof(st));
        return _RESMGR_NPARTS(2);
    }
    return ENOSYS;
}

static int run_qnx_resmgr(const char *dev_path)
{
    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        perror("dispatch_create");
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_connect_funcs,
                     _RESMGR_IO_NFUNCS, &g_io_funcs);
    g_io_funcs.read = io_read;
    g_io_funcs.write = io_write;
    g_io_funcs.devctl = io_devctl;

    iofunc_attr_init(&g_attr, S_IFCHR | 0666, 0, 0);
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 2;
    rattr.msg_max_size = 2048;

    int id = resmgr_attach(dpp, &rattr, dev_path, _FTYPE_ANY, 0,
                           &g_connect_funcs, &g_io_funcs, &g_attr);
    if (id == -1) {
        perror("resmgr_attach");
        return 1;
    }

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    while (g_running) {
        if ((ctp = dispatch_block(ctp)) == NULL) {
            if (errno == EINTR) continue;
            break;
        }
        dispatch_handler(ctp);
    }
    return 0;
}
#else
static void *client_writer_fn(void *arg)
{
    int cfd = *(int *)arg;
    free(arg);

    /* Read loop for commands from alertd, plus push events */
    while (g_running) {
        struct sg_event ev;
        int rc = queue_pop_event(&ev, 0);
        if (rc <= 0) break;
        ssize_t w = write(cfd, &ev, sizeof(ev));
        if (w != (ssize_t)sizeof(ev)) break;
    }
    close(cfd);
    return NULL;
}

static int run_host_socket(const char *sock_path)
{
    unlink(sock_path);
    int sfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (sfd < 0) {
        perror("socket");
        return 1;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock_path);

    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(sfd);
        return 1;
    }
    if (listen(sfd, 4) < 0) {
        perror("listen");
        close(sfd);
        return 1;
    }
    fprintf(stderr, "sgradio: host socket listening at %s\n", sock_path);

    while (g_running) {
        int cfd = accept(sfd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        int *pfd = malloc(sizeof(int));
        if (!pfd) {
            close(cfd);
            continue;
        }
        *pfd = cfd;
        pthread_t th;
        pthread_create(&th, NULL, client_writer_fn, pfd);
        pthread_detach(th);

        /* Also read any command frames written by this client */
        uint8_t cmd[SG_FRAME_LEN];
        while (g_running) {
            ssize_t n = read(cfd, cmd, SG_FRAME_LEN);
            if (n <= 0) break;
            if (n == SG_FRAME_LEN) {
                transport_write_frame(cmd, SG_FRAME_LEN);
            }
        }
    }
    close(sfd);
    unlink(sock_path);
    return 0;
}
#endif

int main(int argc, char **argv)
{
    struct sg_config cfg;
    sg_conf_defaults(&cfg);
    sg_conf_apply_env(&cfg);

#ifdef __QNXNTO__
    const char *dev_path = SG_DEV_DEFAULT;
#else
    const char *dev_path = getenv("SG_DEV_PATH");
    if (!dev_path || !dev_path[0]) dev_path = SG_HOST_SOCK_DEFAULT;
#endif

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
            snprintf(cfg.transport, sizeof(cfg.transport), "%s", argv[++i]);
        } else if (strcmp(argv[i], "-d") == 0 && i + 1 < argc) {
            dev_path = argv[++i];
        }
    }

    signal(SIGINT, handle_sig);
    signal(SIGTERM, handle_sig);

    pthread_t rx_th;
    if (pthread_create(&rx_th, NULL, rx_thread_fn, cfg.transport) != 0) {
        perror("pthread_create");
        return 1;
    }

#ifdef __QNXNTO__
    int rc = run_qnx_resmgr(dev_path);
#else
    int rc = run_host_socket(dev_path);
#endif

    g_running = 0;
    pthread_cond_broadcast(&g_ev_cond);
    pthread_join(rx_th, NULL);
    return rc;
}
