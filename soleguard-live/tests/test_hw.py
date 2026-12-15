import unittest

from common.config import Config
from processes.hw_model import (
    CONNECTIONS,
    PARTS,
    PI_PINS,
    append_uart_frame,
    compute_risk,
    default_hw_state,
    export_diagram,
)


class TestHwModel(unittest.TestCase):
    def test_threshold_stub_boundaries(self) -> None:
        cfg = Config(hw_pressure_warn_kpa=180, hw_pressure_high_kpa=250, hw_temp_warn_c=34.0, hw_temp_high_c=37.5)
        self.assertEqual(compute_risk([100, 100, 100], 31.5, cfg), 0)
        self.assertEqual(compute_risk([100, 100, 100], 34.0, cfg), 1)
        self.assertEqual(compute_risk([180, 100, 100], 31.5, cfg), 2)
        self.assertEqual(compute_risk([250, 100, 100], 31.5, cfg), 3)
        self.assertEqual(compute_risk([100, 100, 100], 37.5, cfg), 3)

    def test_uart_ring_buffer_cap_300(self) -> None:
        cfg = Config()
        st = default_hw_state(cfg)
        for i in range(350):
            append_uart_frame(st, "RX", 0x02, 1, i, 3, 90, 0, "a501")
        self.assertEqual(len(st["uart_ring"]), 300)
        self.assertEqual(st["pi"]["uart_rx_count"], 350)

    def test_diagram_wire_sanity(self) -> None:
        diag = export_diagram()
        part_pins = {p["id"]: set(p["pins"]) for p in diag["parts"]}
        for conn in diag["connections"]:
            fp, fpin = conn["from"].split(":")
            tp, tpin = conn["to"].split(":")
            self.assertIn(fp, part_pins)
            self.assertIn(fpin, part_pins[fp])
            self.assertIn(tp, part_pins)
            self.assertIn(tpin, part_pins[tp])
            if fp == "pi4":
                self.assertIn(fpin, PI_PINS)
            if tp == "pi4":
                self.assertIn(tpin, PI_PINS)


if __name__ == "__main__":
    unittest.main()
