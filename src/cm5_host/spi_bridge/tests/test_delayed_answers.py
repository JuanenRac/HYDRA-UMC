# =============================================================================
# HYDRA-UMC - spi_bridge: answers that come in a later transaction
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see repo root LICENSE
# =============================================================================
"""On the SPI link the gateway can only answer in the transaction after the one that carried the request, and a bootloader that is erasing takes nothing.
The board model here does both; the other fakes answer in the same transaction, which no board can."""
import struct
import unittest

from spi_bridge import image_header
from spi_bridge.bootloader_client import SpiOtaFlasher, query_bootloader_version, query_error_counters, query_version
from spi_bridge.protocol import (
    OFS_BOOTLOADER_VERSION,
    OFS_DATA,
    OFS_END_UPDATE,
    OFS_ERROR_COUNTERS_RESPONSE,
    OFS_PAGE_ACK,
    OFS_QUERY_ERROR_COUNTERS,
    OFS_QUERY_VERSION,
    OFS_START_UPDATE,
    OFS_STATUS,
    OFS_VERSION_RESPONSE,
    STATUS_ERASING,
    STATUS_RECEIVING,
    STATUS_VERIFY_OK,
    SpiOtaFrame,
    polled_frame_type,
)
from spi_bridge.transport import RealSpiOtaTransport

G401 = 0x47343031


class DelayedBoard:
    """Answers one transaction late. After START_UPDATE it is busy for `erase_polls` transactions: it reports erasing and drops the image frames."""

    def __init__(self, erase_polls: int = 12, ready: bool = True):
        self.erase_polls = erase_polls
        self.ready = ready
        self.busy = 0
        self.staged: tuple[int, bytes] | None = None
        self.received = bytearray()
        self.dropped = 0
        self.ended = False
        self.data_frames = 0

    def transceive(self, frame: SpiOtaFrame) -> SpiOtaFrame:
        answer, self.staged = self.staged, None
        self._take(frame)
        kind, payload = answer if answer is not None else (0xFF, b"")
        return SpiOtaFrame(frame.target_tier, frame.target_slot, kind, len(payload), payload)

    def _take(self, frame: SpiOtaFrame) -> None:
        wanted = polled_frame_type(frame)
        if self.busy > 0:
            self.busy -= 1
            if frame.frame_type == OFS_DATA:
                self.dropped += 1
            if wanted == OFS_STATUS:
                self.staged = (OFS_STATUS, bytes((STATUS_ERASING,)))
            return
        if wanted is not None:
            if wanted == OFS_STATUS and self.ended:
                self.staged = (OFS_STATUS, bytes((STATUS_VERIFY_OK,)))
            elif wanted == OFS_STATUS and self.ready:
                self.staged = (OFS_STATUS, bytes((STATUS_RECEIVING,)))
            elif wanted == OFS_PAGE_ACK and self.data_frames:
                self.staged = (OFS_PAGE_ACK, struct.pack(">I", (len(self.received) - 1) // 2048))
        elif frame.frame_type == OFS_QUERY_VERSION:
            self.staged = (OFS_VERSION_RESPONSE, bytes((1,)) + struct.pack(">IHB", G401, 0, 3))
        elif frame.frame_type == OFS_QUERY_ERROR_COUNTERS:
            self.staged = (OFS_ERROR_COUNTERS_RESPONSE, bytes((4, 5)))
        elif frame.frame_type == OFS_START_UPDATE:
            self.busy = self.erase_polls
        elif frame.frame_type == OFS_DATA:
            self.data_frames += 1
            self.received += frame.payload[: frame.dlc]
        elif frame.frame_type == OFS_END_UPDATE:
            self.ended = True


class DelayedVersionBoard(DelayedBoard):
    def _take(self, frame):
        if polled_frame_type(frame) == OFS_BOOTLOADER_VERSION:
            self.staged = (OFS_BOOTLOADER_VERSION, bytes((0, 2, 1)))
            return
        super()._take(frame)


class DelayedPatchBoard(DelayedBoard):
    """A bootloader that gives the third number of the installed application in the frame of the bootloader version."""

    def _take(self, frame):
        if polled_frame_type(frame) == OFS_BOOTLOADER_VERSION:
            self.staged = (OFS_BOOTLOADER_VERSION, bytes((0, 3, 1)) + struct.pack(">H", 7))
            return
        super()._take(frame)


def image(size: int = 5000) -> bytes:
    return struct.pack("<II", 0x20010000, 0x08009101) + bytes(i & 0xFF for i in range(size - 8))


def flash(board, **kwargs):
    flasher = SpiOtaFlasher(board, b"k" * 32)
    return list(flasher.flash(2, 0, G401, image(), 0, 4, rollback_counter=1, key_id=bytes(8), signature=bytes(image_header.SIGNATURE_SIZE), **kwargs))


class DelayedAnswerTests(unittest.TestCase):
    def setUp(self):
        from unittest import mock

        patcher = mock.patch("spi_bridge.bootloader_client.time.sleep")
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_the_queries_read_the_answer_of_a_later_transaction(self):
        version = query_version(DelayedBoard(), 2, 0)
        self.assertEqual((version.online, version.hardware_id, version.firmware_minor), (True, G401, 3))
        counters = query_error_counters(DelayedBoard(), 2, 0)
        self.assertEqual((counters.online, counters.tec, counters.rec), (True, 4, 5))
        self.assertEqual(query_bootloader_version(DelayedVersionBoard(), 2, 0), (0, 2, 1))

    def test_the_version_carries_the_patch_when_the_board_gives_it(self):
        version = query_version(DelayedPatchBoard(), 2, 0)
        self.assertEqual((version.firmware_major, version.firmware_minor, version.firmware_patch), (0, 3, 7))
        self.assertIsNone(query_version(DelayedVersionBoard(), 2, 0).firmware_patch, "a three-byte frame says nothing about the patch")
        self.assertIsNone(query_version(DelayedBoard(), 2, 0).firmware_patch, "nor does no frame at all")

    def test_nothing_is_sent_while_the_board_erases(self):
        board = DelayedBoard()
        events = flash(board)
        self.assertEqual(events[-1].phase, "done", events[-1].error)
        self.assertEqual(board.dropped, 0)
        self.assertEqual(bytes(board.received), image())

    def test_a_board_that_never_says_it_is_ready_gets_no_image(self):
        board = DelayedBoard(ready=False)
        events = flash(board, start_timeout_seconds=0.05)
        self.assertEqual((events[-1].phase, events[-1].error), ("error", "the board did not say it was ready for the image"))
        self.assertEqual(board.data_frames, 0)


class _Line:
    def __init__(self):
        self.calls: list[str] = []

    def event_wait(self, timeout: float) -> bool:
        self.calls.append(f"wait {timeout}")
        return False

    def release(self) -> None:
        pass


class _Spi:
    def __init__(self, calls):
        self.calls = calls

    def xfer2(self, data):
        self.calls.append("transfer")
        return list(SpiOtaFrame(0, 0, OFS_STATUS, 1, b"\x01").to_bytes())

    def close(self):
        pass


class ReadyLineTests(unittest.TestCase):
    def test_a_transfer_waits_for_the_board_to_listen_again(self):
        line = _Line()
        RealSpiOtaTransport(_Spi(line.calls), line, ready_timeout_seconds=0.25).transceive(SpiOtaFrame(0, 0, OFS_QUERY_VERSION, 1, b"\x00"))
        self.assertEqual(line.calls, ["wait 0", "transfer", "wait 0.25"])

    def test_the_wait_can_be_turned_off(self):
        line = _Line()
        RealSpiOtaTransport(_Spi(line.calls), line, ready_timeout_seconds=0).transceive(SpiOtaFrame(0, 0, OFS_QUERY_VERSION, 1, b"\x00"))
        self.assertEqual(line.calls, ["transfer"])


if __name__ == "__main__":
    unittest.main()
