# SoleGuard Hub Live — Expected Screenshots (1920x1080)

Run `http://127.0.0.1:8080/?autoplay=1` and capture at each 10-second pause:

1. `01_calm_ward.png` — All calm, 24 beds healthy
2. `02_single_alert.png` — One bed High Risk -> alert, ack wearable, buzz L1
3. `03_storm_12_alerts.png` — Storm: 12 simultaneous alerts
4. `04_cpu_stress_on.png` — CPU stress ON while alerts continue
5. `05_uilog_killed.png` — `uilog` killed: alerts unaffected
6. `06_alertd_killed_replay.png` — `alertd` killed mid-storm: supervisor restarts + journal replays
7. `07_sgradio_killed_degraded.png` — `sgradio` killed: DEGRADED state, liveness frozen, recovery
8. `08_silent_lowbatt_fault.png` — Silent device + low battery + fault
9. `09_final_verify_pass.png` — Final summary: Verify no lost alerts PASS
