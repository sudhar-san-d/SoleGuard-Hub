import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common.config import load_config
from processes.supervisor import run_supervisor


def main() -> None:
    parser = argparse.ArgumentParser(description="SoleGuard Hub Live (Host Simulation)")
    parser.add_argument("--headless", action="store_true", help="Run without webserver and print summary")
    parser.add_argument("--scenario", default="calm", help="Initial scenario (calm, storm, etc.)")
    parser.add_argument("--duration", type=float, default=4.0, help="Headless run duration in seconds")
    parser.add_argument("--keep-state", action="store_true", help="Preserve existing data/ state on startup")
    args = parser.parse_args()

    os.environ.setdefault("SG_FAST", "1")
    cfg = load_config()

    if not args.keep_state and os.path.isdir(cfg.data_dir):
        for fname in os.listdir(cfg.data_dir):
            p = os.path.join(cfg.data_dir, fname)
            if os.path.isfile(p):
                try:
                    os.remove(p)
                except OSError:
                    pass

    if args.headless:
        summary = run_supervisor(headless=True, scenario=args.scenario, duration_s=args.duration)
        devs = summary.get("devices", {})
        alerting = sum(1 for d in devs.values() if d.get("alert_state") == "ALERTING")
        print(f"SoleGuard Hub Live (headless, scenario={args.scenario})")
        print(f"Hub state: {summary.get('hub_state', 'UNKNOWN')} | Devices: {len(devs)} | Alerting: {alerting}")
        return

    print(f"SoleGuard Hub Live starting... Open http://127.0.0.1:{cfg.web_port}")
    run_supervisor(headless=False, scenario=args.scenario, duration_s=0.0)


if __name__ == "__main__":
    main()
