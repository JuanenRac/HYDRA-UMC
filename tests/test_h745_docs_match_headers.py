# =============================================================================
# HYDRA-UMC - tests/test_h745_docs_match_headers.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The documents that describe the clock-tree owner and the mailbox between the two cores say the numbers of the headers (rcc_owner.h, ipc_mailbox.h).

A number copied into a document is a promise that the header still says it. Here every number the documents state is read back from the header: the four semaphores
of the mailbox and their names, the semaphore of the clock tree, the time a core waits for the other, the address of the mailbox, and the switches that are off by
default and have a row in the table of switches. Evidence: simulator (text checks); nothing here runs on a board.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAILBOX = (ROOT / "src/mcu_stm32h757/Common/ipc_mailbox.h").read_text(encoding="utf-8")
OWNER = (ROOT / "src/mcu_stm32h757/CM4/rcc_owner.h").read_text(encoding="utf-8")
CANBUS = (ROOT / "docs/CANBUS_STM32H745.md").read_text(encoding="utf-8")
SWITCHES = (ROOT / "docs/FIRMWARE_SWITCHES.md").read_text(encoding="utf-8")
MEMORY_MAP = (ROOT / "docs/H757_MEMORY_MAP.md").read_text(encoding="utf-8")


def _define(text: str, name: str) -> str:
    found = re.search(rf"#define {name}\s+(0x[0-9A-Fa-f]+|\d+)", text)
    assert found, name
    return found.group(1)


class H745DocsMatchHeaders(unittest.TestCase):
    def test_every_mailbox_semaphore_is_in_the_document_with_its_number(self):
        flat = re.sub(r"\s+", " ", CANBUS)
        for name in ("IPC_HSEM_CMD_ID", "IPC_HSEM_CMD_DONE_ID", "IPC_HSEM_RESP_ID", "IPC_HSEM_RESP_DONE_ID"):
            number = _define(MAILBOX, name)
            self.assertRegex(flat, rf"{name} \({number},", name)

    def test_the_document_counts_as_many_semaphores_as_the_header(self):
        self.assertEqual(_define(MAILBOX, "IPC_HSEM_CHANNELS"), "4")
        self.assertIn("4 hardware semaphore (HSEM) channels", CANBUS)

    def test_the_clock_tree_semaphore_is_the_number_the_document_says_and_is_not_one_of_the_mailbox(self):
        number = _define(OWNER.replace("u ", " "), "HYDRA_HSEM_RCC")
        self.assertRegex(re.sub(r"\s+", " ", CANBUS), rf"HYDRA_HSEM_RCC in CM4/rcc_owner.h\) is a different one \({number}\)")
        self.assertRegex(SWITCHES, rf"`HYDRA_HSEM_RCC`, number {number}\b")
        self.assertNotIn(number, {_define(MAILBOX, n) for n in ("IPC_HSEM_CMD_ID", "IPC_HSEM_CMD_DONE_ID", "IPC_HSEM_RESP_ID", "IPC_HSEM_RESP_DONE_ID")})

    def test_the_time_a_core_waits_for_the_other_is_the_one_of_the_header(self):
        milliseconds = _define(OWNER.replace("u ", " "), "HYDRA_RCC_WAIT_MS")
        self.assertIn("`HYDRA_RCC_WAIT_MS` (" + milliseconds + " ms)", SWITCHES)

    def test_the_address_of_the_mailbox_is_the_one_of_the_header_in_both_documents(self):
        base = _define(MAILBOX, "IPC_MAILBOX_BASE").lower()
        self.assertIn(base, MEMORY_MAP.lower())
        self.assertIn("@ " + base, CANBUS.lower())

    def test_the_switches_of_the_two_headers_are_in_the_table_and_ship_off(self):
        for name in ("HYDRA_RCC_HSEM_HANDSHAKE", "HYDRA_IPC_REQUIRE_CRC"):
            header = OWNER if name in OWNER else MAILBOX
            self.assertRegex(header, rf"#ifndef {name}\s+#define {name} 0\b", name)
            self.assertRegex(SWITCHES, rf"\| `{name}` \|", name)


if __name__ == "__main__":
    unittest.main()
