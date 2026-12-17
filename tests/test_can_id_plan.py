# =============================================================================
# HYDRA-UMC - tests/test_can_id_plan.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The plan of the low CAN identifiers is the same in every header, reference and document.

0x001 is the stop, 0x002 the announcement of the silence of the brain (the identifier the URTC tool heads listen on), 0x003 is reserved and closed to
the relay tunnel, and 0x004 is the frame of the safety-zones service. This test reads the C headers, the Python reference and the documents, so a
copy that drifts back to an older plan (the announcement on 0x003, the zones on 0x002) fails here."""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import estop_can  # noqa: E402
import zones_frame  # noqa: E402


def read(path: str) -> str:
    return (ROOT / path).read_bytes().decode("utf-8").replace("\r\n", "\n")


def define(text: str, name: str) -> int:
    match = re.search(r"#define\s+" + name + r"\s+(0x[0-9A-Fa-f]+|\d+)[uU]*", text)
    assert match, name
    return int(match.group(1), 0)


ANNOUNCE_HEADERS = ("src/mcu_stm32g474/estop_announce.h", "src/mcu_stm32h757/CM4/estop_announce.h")
RELAY = "src/mcu_stm32g474/relay_send_reassembly.h"
ZONES_HEADER = "src/mcu_stm32h757/CM4/zones_frame.h"


class CanIdPlanTest(unittest.TestCase):
    def test_references_and_headers_use_the_plan(self):
        self.assertEqual(estop_can.ESTOP_CAN_ID, 0x001)
        self.assertEqual(zones_frame.ZONES_CAN_ID, 0x004)
        self.assertEqual(define(read(ZONES_HEADER), "ZONES_CAN_ID"), 0x004)
        for path in ANNOUNCE_HEADERS:
            self.assertEqual(define(read(path), "ESTOP_ANNOUNCE_CAN_ID"), 0x002, path)
        relay = read(RELAY)
        self.assertEqual(define(relay, "RELAY_SEND_ANNOUNCE_CAN_ID"), 0x002)
        self.assertEqual(define(relay, "RELAY_SEND_RESERVED_CAN_ID"), 0x003)
        self.assertEqual(define(relay, "RELAY_SEND_ZONES_CAN_ID"), 0x004)

    def test_the_four_identifiers_differ(self):
        ids = {estop_can.ESTOP_CAN_ID, 0x002, 0x003, zones_frame.ZONES_CAN_ID}
        self.assertEqual(len(ids), 4)

    def test_the_two_copies_of_the_announcement_header_agree(self):
        self.assertEqual(read(ANNOUNCE_HEADERS[0]), read(ANNOUNCE_HEADERS[1]))

    def test_documents_name_the_same_identifiers(self):
        switches = read("docs/FIRMWARE_SWITCHES.md")
        row = next(line for line in switches.splitlines() if line.startswith("| `HYDRA_ESTOP_MASTER_ANNOUNCE`"))
        self.assertIn("identifier `0x002`", row)
        self.assertNotIn("0x003", row)
        row = next(line for line in switches.splitlines() if line.startswith("| `HYDRA_ZONES_CAN_FILTER`"))
        self.assertIn("identifier `0x004`", row)
        announce = read("docs/ESTOP_ANNOUNCE.md")
        self.assertIn("Standard identifier `0x002`", announce)
        self.assertIn("its own, `0x004`", announce)
        can = read("docs/ESTOP_CAN.md")
        self.assertIn("## The frame of the safety-zones service on `0x004`", can)
        self.assertIn("HYDRA-UMC-SAFETY-ZONES", can)
        self.assertIn("`heartbeat_id`", can)


if __name__ == "__main__":
    unittest.main()
