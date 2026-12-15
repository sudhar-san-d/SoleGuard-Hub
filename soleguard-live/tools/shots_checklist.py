SHOTS = [
    ("01_calm_ward.png", "All calm, 24 beds healthy"),
    ("02_single_alert.png", "One bed High Risk -> alert, ack wearable, buzz L1"),
    ("03_storm_12_alerts.png", "Storm: 12 simultaneous alerts"),
    ("04_cpu_stress_on.png", "CPU stress ON while alerts continue"),
    ("05_uilog_killed.png", "uilog killed: alerts unaffected"),
    ("06_alertd_killed_replay.png", "alertd killed mid-storm: supervisor restarts + journal replays"),
    ("07_sgradio_killed_degraded.png", "sgradio killed: DEGRADED state, liveness frozen, recovery"),
    ("08_silent_lowbatt_fault.png", "Silent device + low battery + fault"),
    ("09_final_verify_pass.png", "Final summary: Verify no lost alerts PASS"),
    ("hw_1_calm.png", "Hardware Lab H1: calm bench"),
    ("hw_2_hotspot_alert.png", "Hardware Lab H2: heel hotspot -> alert, buzzer + LED active"),
    ("hw_3_alertd_recovery.png", "Hardware Lab H3: alertd killed -> Pi process list restart + replay"),
]

if __name__ == "__main__":
    print("SoleGuard Hub Live — 9-Shot Guided Demo Checklist (1920x1080):")
    for idx, (fname, desc) in enumerate(SHOTS, 1):
        print(f"  {idx}. {fname:<32} | {desc}")
