# =============================================================================
# HYDRA-UMC - tests/test_spi_boot_master.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The bootloader as SPI master (host model): a signed image comes from the host, and the chain of trust is the one of the CAN update, whole.

Evidence: simulator. The model and these tests are the physical test written down; no board and no Jetson has run them."""
import random
import struct
import sys
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

import ed25519_ref  # noqa: E402
import image_header as ih  # noqa: E402
import spi_boot_master as sbm  # noqa: E402

SEED = ih.DEV_SEEDS["H7C7"]
PUBLIC = ed25519_ref.public_key(SEED)
HW = 0x48374337
LINK = 0x08040000
SP = 0x24080000
IMAGE = struct.pack("<II", SP, LINK + 0x101) + bytes(range(256)) * 5  # 1288 bytes: five full pages and a bit more
NONCE = bytes(range(ih.NONCE_SIZE))


def header(version=(0, 1, 8), **over):
    data = dict(hw_id=HW, major=version[0], minor=version[1], patch=version[2], image_size=len(IMAGE), link_address=LINK,
                vector_sp=SP, vector_reset=LINK + 0x101, image_crc32=zlib.crc32(IMAGE) & 0xFFFFFFFF)
    data.update(over)
    return ih.ImageHeader(**data)


def blob(version=(0, 1, 8), seed=SEED, image=IMAGE, **over):
    return ih.build_signed_image(header(version, **over), image, seed)


def config(**over):
    data = dict(spi_master_enabled=True, public_key=PUBLIC)
    data.update(over)
    return sbm.BootConfig(**data)


def run(host, cfg=None, token_wanted=False):
    boot = sbm.SpiMasterBootloader(cfg or config())
    return boot, boot.receive(host, token_wanted)


def host_for(version=(0, 1, 8), **kwargs):
    return sbm.SpiHost(blob(version), version=version, **kwargs)


class SwitchTests(unittest.TestCase):
    def test_the_mode_is_off_by_default_and_the_link_is_not_touched(self):
        self.assertFalse(sbm.BootConfig().spi_master_enabled)
        host = host_for()
        boot, result = run(host, config(spi_master_enabled=False))
        self.assertEqual(result.status, sbm.DISABLED)
        self.assertEqual(host.requests, [])
        self.assertFalse(boot.slot.valid)
        self.assertEqual(result.frames, 0)


class HappyPathTests(unittest.TestCase):
    def test_a_good_image_is_received_verified_and_staged(self):
        host = host_for()
        boot, result = run(host)
        self.assertEqual(result.status, sbm.ACCEPTED, result.reason)
        self.assertTrue(boot.slot.valid)
        self.assertEqual(boot.slot.version, (0, 1, 8))
        self.assertEqual(bytes(boot.slot.data), blob())
        pages = -(-len(blob()) // sbm.MAX_PAGE)
        self.assertEqual(result.pages, pages)
        self.assertEqual(result.frames, 1 + pages + 1)
        kinds = [k for k, _ in host.requests]
        self.assertEqual(kinds[0], sbm.T_HELLO)
        self.assertEqual(kinds[-1], sbm.T_DONE)

    def test_a_host_that_offers_nothing_is_a_refusal_not_an_error(self):
        host = host_for()
        original = host.transaction
        host.transaction = lambda frame: sbm.encode(sbm.T_REFUSE, struct.unpack_from("<H", frame, 2)[0], b"")
        _, result = run(host)
        self.assertEqual(result.status, sbm.REFUSED)
        host.transaction = original


class TrustChainTests(unittest.TestCase):
    def test_a_changed_byte_anywhere_is_refused_and_nothing_stays_valid(self):
        good = blob()
        for position in (0, 8, 20, 63, 64, 70, 500, len(good) - 65, len(good) - 64, len(good) - 1):
            bad = bytearray(good)
            bad[position] ^= 0x01
            boot, result = run(sbm.SpiHost(bytes(bad), version=(0, 1, 8)))
            self.assertNotEqual(result.status, sbm.ACCEPTED, position)
            self.assertFalse(boot.slot.valid, position)
            self.assertEqual(len(boot.slot.data), 0, position)

    def test_an_image_signed_with_another_key_is_refused(self):
        host = sbm.SpiHost(blob(seed=b"x" * 32), version=(0, 1, 8))
        boot, result = run(host)
        self.assertEqual(result.status, sbm.REFUSED)
        self.assertIn("signature", result.reason)
        self.assertFalse(boot.slot.valid)

    def test_the_wrong_hardware_the_wrong_link_and_a_stack_outside_ram_are_refused(self):
        low_stack = struct.pack("<II", 0x20000000, LINK + 0x101) + IMAGE[8:]
        cases = (
            ({"hw_id": 0x47343031}, "hardware"),
            ({"link_address": LINK + 4, "vector_reset": LINK + 0x105}, "address"),
            ({"image": low_stack, "vector_sp": 0x20000000, "image_crc32": zlib.crc32(low_stack) & 0xFFFFFFFF}, "RAM"),
        )
        for over, word in cases:
            host = sbm.SpiHost(blob(**over), version=(0, 1, 8))
            boot, result = run(host)
            self.assertEqual(result.status, sbm.REFUSED, over)
            self.assertIn(word, result.reason, over)
            self.assertFalse(boot.slot.valid)

    def test_anti_rollback_refuses_equal_and_older_versions(self):
        for version in ((0, 1, 7), (0, 1, 6), (0, 0, 9)):
            boot, result = run(sbm.SpiHost(blob(version), version=version))
            self.assertEqual(result.status, sbm.REFUSED, version)
            self.assertIn("anti-rollback", result.reason)
            self.assertFalse(boot.slot.valid)

    def test_a_signed_downgrade_token_for_this_pair_and_this_session_allows_the_older_image(self):
        older = (0, 1, 6)
        image = blob(older)
        digest = ih.image_digest(image[: ih.HEADER_SIZE], image[ih.HEADER_SIZE : -ih.SIGNATURE_SIZE])
        token = ih.downgrade_token(SEED, NONCE, (0, 1, 7), older, digest)
        boot, result = run(sbm.SpiHost(image, version=older, token=token), token_wanted=True)
        self.assertEqual(result.status, sbm.ACCEPTED, result.reason)
        self.assertEqual(boot.slot.version, older)

    def test_a_downgrade_token_for_another_pair_another_nonce_or_another_key_is_refused(self):
        older = (0, 1, 6)
        image = blob(older)
        digest = ih.image_digest(image[: ih.HEADER_SIZE], image[ih.HEADER_SIZE : -ih.SIGNATURE_SIZE])
        tokens = {
            "another installed version": ih.downgrade_token(SEED, NONCE, (0, 1, 9), older, digest),
            "another nonce": ih.downgrade_token(SEED, b"n" * ih.NONCE_SIZE, (0, 1, 7), older, digest),
            "another key": ih.downgrade_token(b"y" * 32, NONCE, (0, 1, 7), older, digest),
            "a short token": b"\x00" * 10,
            "no token": b"",
        }
        for name, token in tokens.items():
            boot, result = run(sbm.SpiHost(image, version=older, token=token), token_wanted=True)
            self.assertEqual(result.status, sbm.REFUSED, name)
            self.assertFalse(boot.slot.valid, name)

    def test_the_token_is_not_asked_for_unless_wanted_so_an_older_image_is_refused_without_it(self):
        older = (0, 1, 6)
        boot, result = run(sbm.SpiHost(blob(older), version=older, token=b"\x01" * 64), token_wanted=False)
        self.assertEqual(result.status, sbm.REFUSED)


class RefusalsBeforeTheTransferTests(unittest.TestCase):
    def pages_asked(self, host):
        return [k for k, _ in host.requests].count(sbm.T_GET_PAGE)

    def test_a_target_that_is_not_this_board_is_refused_before_a_page_is_fetched(self):
        host = host_for(target="G474-CTRL")
        _, result = run(host)
        self.assertEqual(result.status, sbm.REFUSED)
        self.assertEqual(self.pages_asked(host), 0)

    def test_the_target_of_this_board_is_accepted_and_an_empty_one_is_not_checked(self):
        self.assertEqual(run(host_for(target="H757-CM7"))[1].status, sbm.ACCEPTED)
        self.assertEqual(run(host_for(target=None))[1].status, sbm.ACCEPTED)

    def test_a_minimum_bootloader_newer_than_this_one_is_refused_before_a_page_is_fetched(self):
        host = host_for(min_bootloader=(0, 1, 9))
        _, result = run(host)
        self.assertEqual(result.status, sbm.REFUSED)
        self.assertIn("older", result.reason)
        self.assertEqual(self.pages_asked(host), 0)
        self.assertEqual(run(host_for(min_bootloader=(0, 1, 8)))[1].status, sbm.ACCEPTED)
        self.assertEqual(run(host_for(min_bootloader=(0, 0, 1)))[1].status, sbm.ACCEPTED)

    def test_a_size_that_cannot_be_an_image_or_does_not_fit_the_slot_is_refused(self):
        for size in (0, 10, ih.HEADER_SIZE + ih.SIGNATURE_SIZE - 1, sbm.MAX_IMAGE_BYTES + 1, 2**31):
            host = host_for()
            host.oversize_offer = size
            _, result = run(host)
            self.assertEqual(result.status, sbm.REFUSED, size)
            self.assertEqual(self.pages_asked(host), 0, size)


class LinkFaultTests(unittest.TestCase):
    def test_a_damaged_page_is_asked_again(self):
        host = host_for()
        host.corrupt_page, host.corrupt_times = 2, sbm.MAX_RETRIES - 1
        boot, result = run(host)
        self.assertEqual(result.status, sbm.ACCEPTED, result.reason)
        self.assertTrue(boot.slot.valid)

    def test_a_page_that_stays_damaged_ends_the_attempt_with_nothing_staged(self):
        host = host_for()
        host.corrupt_page, host.corrupt_times = 2, 99
        boot, result = run(host)
        self.assertEqual(result.status, sbm.FAILED)
        self.assertFalse(boot.slot.valid)
        self.assertEqual(len(boot.slot.data), 0)

    def test_a_ready_line_that_never_rises_is_a_timeout(self):
        host = host_for()
        host.ready = False
        boot, result = run(host)
        self.assertEqual(result.status, sbm.FAILED)
        self.assertIn("READY", result.reason)

    def test_a_ready_line_that_drops_in_the_middle_is_a_timeout_and_nothing_is_staged(self):
        host = host_for()
        host.drop_ready_after = 3
        boot, result = run(host)
        self.assertEqual(result.status, sbm.FAILED)
        self.assertFalse(boot.slot.valid)

    def test_an_answer_for_another_request_is_never_believed(self):
        host = host_for()
        host.wrong_sequence = True
        _, result = run(host)
        self.assertEqual(result.status, sbm.FAILED)

    def test_an_image_shorter_than_it_offered_fails_and_stages_nothing(self):
        good = blob()
        host = sbm.SpiHost(good[:-100], version=(0, 1, 8))
        host.oversize_offer = len(good)
        boot, result = run(host)
        self.assertEqual(result.status, sbm.FAILED)
        self.assertFalse(boot.slot.valid)

    def test_a_second_attempt_starts_from_an_empty_slot(self):
        boot = sbm.SpiMasterBootloader(config())
        bad = bytearray(blob())
        bad[100] ^= 1
        self.assertEqual(boot.receive(sbm.SpiHost(bytes(bad), version=(0, 1, 8))).status, sbm.REFUSED)
        self.assertEqual(boot.receive(host_for()).status, sbm.ACCEPTED)
        self.assertTrue(boot.slot.valid)
        self.assertEqual(boot.receive(sbm.SpiHost(bytes(bad), version=(0, 1, 8))).status, sbm.REFUSED)
        self.assertFalse(boot.slot.valid)


class FrameTests(unittest.TestCase):
    def test_a_frame_round_trips(self):
        frame = sbm.encode(sbm.T_PAGE, 7, b"abc")
        self.assertEqual(sbm.decode(frame, sbm.HOST_TYPES), (sbm.T_PAGE, 7, b"abc"))
        self.assertEqual(len(frame), sbm.FRAME_OVERHEAD + 3)

    def test_every_damage_to_a_frame_is_refused(self):
        frame = sbm.encode(sbm.T_PAGE, 7, b"abcdef")
        for i in range(len(frame)):
            bad = bytearray(frame)
            bad[i] ^= 0x10
            with self.assertRaises(sbm.FrameError, msg=str(i)):
                sbm.decode(bytes(bad), sbm.HOST_TYPES)
        for short in (b"", frame[:5], frame[:-1], frame + b"\x00"):
            with self.assertRaises(sbm.FrameError):
                sbm.decode(short, sbm.HOST_TYPES)

    def test_a_type_of_the_other_direction_and_an_oversized_payload_are_refused(self):
        with self.assertRaises(sbm.FrameError):
            sbm.decode(sbm.encode(sbm.T_HELLO, 1), sbm.HOST_TYPES)
        with self.assertRaises(sbm.FrameError):
            sbm.encode(sbm.T_PAGE, 1, b"x" * (sbm.MAX_PAYLOAD + 1))
        body = struct.pack("<BBHH", sbm.SYNC, sbm.T_PAGE, 1, 400) + b"x" * 400
        forged = body + struct.pack("<I", zlib.crc32(body) & 0xFFFFFFFF)
        with self.assertRaises(sbm.FrameError):
            sbm.decode(forged, sbm.HOST_TYPES)


class TwoTransactionTests(unittest.TestCase):
    """The order and the answer are two transactions with the READY line between them (decision of the owner)."""

    def test_every_exchange_is_an_order_then_an_answer(self):
        host = host_for()
        boot, result = run(host)
        self.assertEqual(result.status, sbm.ACCEPTED, result.reason)
        self.assertEqual(host.wire, ["send", "receive"] * result.frames)
        self.assertEqual(boot.transactions, 2 * result.frames)

    def test_the_answer_comes_in_a_window_that_starts_with_the_frame_and_ends_idle(self):
        host = host_for()
        hello = sbm.encode(sbm.T_HELLO, 1, sbm.hello_payload(config(), NONCE))
        host.send(hello)
        window = host.receive()
        self.assertEqual(len(window), sbm.ANSWER_WINDOW)
        length = sbm.answer_length(window)
        self.assertEqual(window[0], sbm.SYNC)
        self.assertGreater(length, 0)
        self.assertEqual(window[length:], bytes([sbm.IDLE_BYTE]) * (sbm.ANSWER_WINDOW - length))
        kind, sequence, _ = sbm.decode(window[:length], sbm.HOST_TYPES)
        self.assertEqual((kind, sequence), (sbm.T_OFFER, 1))

    def test_a_window_clocked_without_an_order_is_all_idle(self):
        window = host_for().receive()
        self.assertEqual(window, bytes([sbm.IDLE_BYTE]) * sbm.ANSWER_WINDOW)
        self.assertEqual(sbm.answer_length(window), 0)

    def test_the_answer_is_never_clocked_before_ready_rises(self):
        host = host_for()
        host.ready = False
        _, result = run(host)
        self.assertEqual(result.status, sbm.FAILED)
        self.assertEqual(host.wire, ["send"])

    def test_a_host_that_stays_silent_is_tried_three_times_and_fails(self):
        host = host_for()
        host.transaction = lambda frame: b""
        boot, result = run(host)
        self.assertEqual(result.status, sbm.FAILED)
        self.assertEqual(host.wire, ["send", "receive"] * sbm.MAX_RETRIES)
        self.assertEqual(boot.transactions, 2 * sbm.MAX_RETRIES)

    def test_a_length_field_that_cannot_be_a_frame_is_not_believed(self):
        frame = sbm.encode(sbm.T_PAGE, 1, b"abcdef")
        window = frame + bytes([sbm.IDLE_BYTE]) * (sbm.ANSWER_WINDOW - len(frame))
        self.assertEqual(sbm.answer_length(window), len(frame))
        too_long = window[:4] + struct.pack("<H", sbm.MAX_PAYLOAD + 1) + window[6:]
        self.assertEqual(sbm.answer_length(too_long), 0)
        no_room = window[:4] + struct.pack("<H", sbm.MAX_PAYLOAD) + window[6:]
        self.assertEqual(sbm.answer_length(no_room[: sbm.ANSWER_WINDOW - 8]), 0)
        self.assertEqual(sbm.answer_length(window[:5]), 0)
        self.assertEqual(sbm.answer_length(b"T" + window[1:]), 0)

    def test_a_damaged_length_field_is_asked_again(self):
        host = host_for()
        original = host.transaction
        state = {"left": 1}

        def damaged(frame):
            answer = bytearray(original(frame))
            if state["left"] and answer[1] == sbm.T_PAGE:
                state["left"] -= 1
                answer[4] ^= 0x02  # the length field now says another size: the CRC no longer fits
            return bytes(answer)

        host.transaction = damaged
        boot, result = run(host)
        self.assertEqual(result.status, sbm.ACCEPTED, result.reason)
        self.assertEqual(result.frames, 1 + -(-len(blob()) // sbm.MAX_PAGE) + 1 + 1)


class UpdateHostTests(unittest.TestCase):
    """The host with the images of both cores: the HELLO says which core asks."""

    CM4_ID, CM4_LINK = 0x48374334, 0x08140000

    def cm4_blob(self, version=(0, 1, 8)):
        image = struct.pack("<II", SP, self.CM4_LINK + 0x101) + IMAGE[8:]
        return blob(version, image=image, hw_id=self.CM4_ID, link_address=self.CM4_LINK, vector_reset=self.CM4_LINK + 0x101, image_crc32=zlib.crc32(image) & 0xFFFFFFFF)

    def cm4_config(self, **over):
        return config(hw_id=self.CM4_ID, link_address=self.CM4_LINK, target="H757-CM4", **over)

    def test_each_core_gets_the_image_of_its_own_hardware_identifier(self):
        host = sbm.SpiUpdateHost([blob((0, 1, 8)), self.cm4_blob((0, 1, 9))])
        boot, result = run(host, self.cm4_config())
        self.assertEqual(result.status, sbm.ACCEPTED, result.reason)
        self.assertEqual(bytes(boot.slot.data), self.cm4_blob((0, 1, 9)))
        boot, result = run(host)
        self.assertEqual(result.status, sbm.ACCEPTED, result.reason)
        self.assertEqual(bytes(boot.slot.data), blob((0, 1, 8)))

    def test_nothing_is_offered_for_another_link_address_a_missing_core_or_the_installed_version(self):
        host = sbm.SpiUpdateHost([self.cm4_blob((0, 1, 8))])
        self.assertEqual(run(host)[1].status, sbm.REFUSED)
        self.assertEqual(run(host, self.cm4_config(installed_version=(0, 1, 8)))[1].status, sbm.REFUSED)
        other = config(hw_id=self.CM4_ID, link_address=0x08100000, target="H757-CM4")
        self.assertEqual(run(host, other)[1].status, sbm.REFUSED)

    def test_a_repair_offers_the_installed_version_again(self):
        host = sbm.SpiUpdateHost([self.cm4_blob((0, 1, 8))], repair=True)
        _, result = run(host, self.cm4_config(installed_version=(0, 1, 8)))
        self.assertNotEqual(result.reason, "the host has nothing to offer")
        self.assertGreater(result.pages, 0)

    def test_an_image_for_something_else_or_twice_for_one_core_is_not_loaded(self):
        with self.assertRaises(ih.ImageError):
            sbm.SpiUpdateHost([blob(hw_id=0x47343031)])
        with self.assertRaises(ih.ImageError):
            sbm.SpiUpdateHost([self.cm4_blob(), self.cm4_blob((0, 2, 0))])


class FuzzTests(unittest.TestCase):
    def test_whatever_the_link_does_an_unverified_image_is_never_staged_as_valid(self):
        rng = random.Random(7757)
        good = blob()
        accepted = 0
        for round_number in range(60):
            host = sbm.SpiHost(good, version=(0, 1, 8))
            original = host.transaction

            def damaged(frame, original=original):
                answer = bytearray(original(frame))
                if rng.random() < 0.25:
                    answer[rng.randrange(len(answer))] ^= 1 << rng.randrange(8)
                return bytes(answer)

            host.transaction = damaged
            boot, result = run(host)
            if boot.slot.valid:
                accepted += 1
                self.assertEqual(result.status, sbm.ACCEPTED)
                self.assertEqual(bytes(boot.slot.data), good, round_number)
            else:
                self.assertNotEqual(result.status, sbm.ACCEPTED)
        self.assertGreater(accepted, 0)


if __name__ == "__main__":
    unittest.main()
