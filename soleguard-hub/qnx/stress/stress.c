/*
 * stress.c - Low-priority CPU, memory, and I/O load generator for SoleGuard benchmarks.
 *
 * Usage: stress [--cpu N] [--mem MB] [--io] [--duration SEC]
 */

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

static void set_low_priority(void) {
#ifdef _WIN32
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
#else
    if (nice(10) == -1 && errno != 0) {
        perror("nice");
    }
#endif
}

static double monotonic_sec(void) {
#ifdef _WIN32
    return (double)GetTickCount64() / 1000.0;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
#endif
}

int main(int argc, char **argv) {
    int mem_mb = 32;
    int do_io = 1;
    double duration_s = 10.0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--mem") == 0 && i + 1 < argc) {
            mem_mb = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--duration") == 0 && i + 1 < argc) {
            duration_s = atof(argv[++i]);
        } else if (strcmp(argv[i], "--no-io") == 0) {
            do_io = 0;
        }
    }

    set_low_priority();

    size_t buf_bytes = (size_t)(mem_mb > 0 ? mem_mb : 1) * 1024U * 1024U;
    volatile unsigned char *buf = (volatile unsigned char *)malloc(buf_bytes);
    if (!buf) {
        fprintf(stderr, "stress: malloc(%zu) failed\n", buf_bytes);
        return 1;
    }

    const double end_time = monotonic_sec() + duration_s;
    unsigned long long acc = 0;
    size_t idx = 0;

    while (monotonic_sec() < end_time) {
        /* CPU + memory touch */
        for (int k = 0; k < 4096; ++k) {
            buf[idx] = (unsigned char)((acc + k) & 0xFF);
            acc += buf[idx] + 1;
            idx = (idx + 4093) % buf_bytes;
        }
        /* Light I/O */
        if (do_io) {
            FILE *fp = tmpfile();
            if (fp) {
                fwrite((const void *)&acc, sizeof(acc), 1, fp);
                fflush(fp);
                fclose(fp);
            }
        }
    }

    free((void *)buf);
    printf("stress: done (acc=%llu)\n", acc);
    return 0;
}
