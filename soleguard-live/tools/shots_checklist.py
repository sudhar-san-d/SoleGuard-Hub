SHOTS = [
    ("01_ward_calm.png", "Ward: All calm, 24 beds healthy"),
    ("02_ward_single_alert.png", "Ward: One bed High Risk -> alert, ack wearable, buzz L1"),
    ("03_ward_storm.png", "Ward: Storm (12 simultaneous alerts)"),
    ("04_system_under_load.png", "System: CPU stress ON while alerts continue"),
    ("05_system_uilog_killed.png", "System: uilog killed, alerts unaffected"),
    ("06_system_alertd_recovery_trace.png", "System: alertd killed mid-storm -> restart + journal replay"),
    ("07_system_sgradio_degraded.png", "System: sgradio killed -> DEGRADED state + recovery"),
    ("08_hw_calm.png", "Hardware Lab: Calm bench"),
    ("09_hw_hotspot_alert.png", "Hardware Lab: Heel hotspot -> alert, buzzer + LED active"),
    ("10_hw_alertd_recovery.png", "Hardware Lab: alertd killed -> Pi process list restart + replay"),
    ("11_ward_silent_lowbatt_fault.png", "Ward: Silent device + low battery + fault"),
    ("12_proof_final.png", "System: Final proof card (Verify no lost alerts PASS)"),
]

if __name__ == "__main__":
    print("SoleGuard Hub Live — 12-Shot Guided Demo Checklist (1920x1080):")
    for idx, (fname, desc) in enumerate(SHOTS, 1):
        print(f"  {idx:2d}. {fname:<36} | {desc}")
