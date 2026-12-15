import json
import os
import socket
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from common.config import load_config
from common.protocol import FRAME_LEN, SeqTracker, decode_frame, encode_frame, Frame


def main() -> None:
    cfg = load_config()
    os.makedirs(cfg.data_dir, exist_ok=True)
    lock = threading.Lock()
    wearable_conns = []
    alertd_conn = [None]
    trackers = {}
    stats = {"frames_ok": 0, "bad_crc": 0, "seq_gaps": 0, "last_rx_ms": 0}

    def send_to_alertd(payload: bytes) -> None:
        with lock:
            conn = alertd_conn[0]
            if conn is not None:
                try:
                    conn.sendall(payload)
                except OSError:
                    alertd_conn[0] = None

    def broadcast_to_wearables(frame_bytes: bytes) -> None:
        with lock:
            dead = []
            for c in wearable_conns:
                try:
                    c.sendall(frame_bytes)
                except OSError:
                    dead.append(c)
            for c in dead:
                wearable_conns.remove(c)

    def handle_wearable(conn: socket.socket) -> None:
        with lock:
            wearable_conns.append(conn)
        buf = bytearray()
        try:
            while True:
                data = conn.recv(4096)
                if not data:
                    break
                buf.extend(data)
                while len(buf) >= FRAME_LEN:
                    frame, consumed = decode_frame(bytes(buf))
                    if consumed > 0:
                        del buf[:consumed]
                    if frame is None:
                        if consumed > 0:
                            stats["bad_crc"] += 1
                        break
                    rx_ms = int(time.monotonic() * 1000)
                    trk = trackers.setdefault(frame.device_id, SeqTracker())
                    gaps = trk.update(frame.seq)
                    stats["frames_ok"] += 1
                    stats["seq_gaps"] += gaps
                    stats["last_rx_ms"] = rx_ms
                    ev = {
                        "device_id": frame.device_id,
                        "seq": frame.seq,
                        "ftype": frame.ftype,
                        "risk": frame.risk,
                        "battery": frame.battery,
                        "flags": frame.flags,
                        "rx_ms": rx_ms,
                        "gaps": gaps,
                    }
                    send_to_alertd((json.dumps(ev) + "\n").encode("utf-8"))
        except OSError:
            pass
        finally:
            with lock:
                if conn in wearable_conns:
                    wearable_conns.remove(conn)
            conn.close()

    def handle_alertd(conn: socket.socket) -> None:
        with lock:
            alertd_conn[0] = conn
        buf = b""
        try:
            while True:
                data = conn.recv(4096)
                if not data:
                    break
                buf += data
                while len(buf) >= FRAME_LEN:
                    f, consumed = decode_frame(buf)
                    buf = buf[consumed:]
                    if f is not None:
                        broadcast_to_wearables(encode_frame(f))
        except OSError:
            pass
        finally:
            with lock:
                if alertd_conn[0] is conn:
                    alertd_conn[0] = None
            conn.close()

    def accept_loop(srv: socket.socket, handler) -> None:
        while True:
            try:
                c, _ = srv.accept()
                threading.Thread(target=handler, args=(c,), daemon=True).start()
            except OSError:
                break

    w_srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    w_srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    w_srv.bind(("127.0.0.1", cfg.sgradio_port))
    w_srv.listen(32)

    a_srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    a_srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    a_srv.bind(("127.0.0.1", cfg.alertd_port))
    a_srv.listen(4)

    threading.Thread(target=accept_loop, args=(w_srv, handle_wearable), daemon=True).start()
    threading.Thread(target=accept_loop, args=(a_srv, handle_alertd), daemon=True).start()

    while True:
        time.sleep(1.0)


if __name__ == "__main__":
    main()
