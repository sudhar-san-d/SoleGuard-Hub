import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from common.config import load_config


def main() -> None:
    cfg = load_config()
    os.makedirs(cfg.data_dir, exist_ok=True)
    events_path = os.path.join(cfg.data_dir, "events.log")
    human_log = os.path.join(cfg.data_dir, "ward_human.log")
    pos = 0
    while True:
        if os.path.exists(events_path):
            try:
                with open(events_path, "r", encoding="utf-8") as f:
                    f.seek(pos)
                    lines = f.readlines()
                    pos = f.tell()
                if lines:
                    with open(human_log, "a", encoding="utf-8") as out:
                        for ln in lines:
                            try:
                                ev = json.loads(ln)
                                out.write(f"[{ev.get('ts')}] {ev.get('kind')} bed={ev.get('device_id')} {ev.get('detail')}\n")
                            except json.JSONDecodeError:
                                pass
            except OSError:
                pass
        time.sleep(0.5)


if __name__ == "__main__":
    main()
