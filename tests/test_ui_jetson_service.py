# =============================================================================
# HYDRA-UMC - tests/test_ui_jetson_service.py
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see LICENSE
# =============================================================================
"""The service of the Jetson side of the display link (tools/ui_jetson_service.py): the verdict of the zones service becomes a level without ever being made better, the pictures
come from complete fresh files only, the master reference gets its heartbeats and pictures through a double of the SPI slave, and the shipped config is off. Evidence: simulator."""
import sys
import tempfile
import unittest
from datetime import UTC, datetime, timedelta
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import spi_boot_master as boot  # noqa: E402
import ui_jetson_service as service  # noqa: E402
import ui_jetson_side as side  # noqa: E402
import ui_link as link  # noqa: E402

NOW = datetime(2030, 1, 1, 12, 0, 0, tzinfo=UTC)


def verdict(state="READY", age=0.1, source="observer"):
    return {"observationSource": source, "sdkSafetyState": {"state": state, "timestamp_utc": (NOW - timedelta(seconds=age)).isoformat()}}


class LevelTests(unittest.TestCase):
    def test_each_verdict_has_its_level(self):
        for state, level in (("READY", 0), ("WARNING", 1), ("DANGER", 2), ("INHIBITED", 3), ("FAULT", 4), ("SAFE_STOP", 4)):
            self.assertEqual(service.level_of(verdict(state), NOW, 1.0), level, state)

    def test_what_cannot_be_confirmed_is_unknown(self):
        bad = [None, [], {}, "READY", verdict(source="caller"), verdict(age=2.0), verdict(age=-5.0), verdict("ready"), verdict("OTHER"), {"observationSource": "observer", "sdkSafetyState": 3},
               {"observationSource": "observer", "sdkSafetyState": {"state": "READY", "timestamp_utc": "2030-01-01T11:59:59"}},
               {"observationSource": "observer", "sdkSafetyState": {"state": "READY", "timestamp_utc": 5}},
               {"observationSource": "observer", "sdkSafetyState": {"state": 1, "timestamp_utc": NOW.isoformat()}}]
        for document in bad:
            self.assertEqual(service.level_of(document, NOW, 1.0), service.UNKNOWN, document)

    def test_the_provider_asks_the_service_and_never_invents_a_level(self):
        config = service.load_config()
        asked = []
        provider = service.make_status_provider(config, lambda url, timeout: asked.append((url, timeout)) or verdict("DANGER"), lambda: NOW, lambda: (30, 51.5))
        reading = provider(0)
        self.assertEqual((reading.zone_level, reading.cpu_pct, reading.temperature_c), (2, 30, 51.5))
        self.assertEqual(asked, [(config["zones_url"], config["state_timeout_s"])])
        down = service.make_status_provider(config, lambda url, timeout: None, lambda: NOW, lambda: (0, 0.0))
        self.assertEqual(down(0).zone_level, service.UNKNOWN)

    def test_fetch_failure_is_none(self):
        self.assertIsNone(service.fetch_state("http://127.0.0.1:1", 0.2))
        self.assertIsNone(service.fetch_state("not a url", 0.2))

    def test_system_readings_are_sane(self):
        load, temperature = service.read_load_and_temperature()
        self.assertGreaterEqual(load, 0)
        self.assertGreaterEqual(temperature, 0.0)


class ConfigTests(unittest.TestCase):
    def test_the_shipped_config_is_off(self):
        config = service.load_config()
        self.assertEqual(config["enabled"], 0)
        self.assertTrue(config["zones_url"].startswith("http://127.0.0.1"))

    def write(self, text):
        folder = tempfile.mkdtemp()
        path = Path(folder) / "x.cfg"
        path.write_text(text, encoding="utf-8")
        return path

    def test_bad_values_are_refused(self):
        good = (ROOT / "config" / "jetson_link.cfg").read_text(encoding="utf-8")
        for old, new in (("enabled = 0", "enabled = 2"), ("cameras = 1", "cameras = 9"), ("max_state_age_s = 1.0", "max_state_age_s = 0"), ("cameras = 1", "cameras = x"),
                         ("receive_timeout_s = 0.05", "receive_timeout_s = 9999")):
            with self.assertRaises(service.ConfigError, msg=new):
                service.load_config(self.write(good.replace(old, new)))
        with self.assertRaises(service.ConfigError):
            service.load_config(Path(tempfile.gettempdir()) / "nothing_here_jetson_link.cfg")
        with self.assertRaises(service.ConfigError):
            service.load_config(self.write("[service]\nenabled = 0\n"))

    def test_main_off_and_bad(self):
        self.assertEqual(service.main([]), 0)  # shipped off: nothing started
        self.assertEqual(service.main([str(Path(tempfile.gettempdir()) / "nothing_here_jetson_link.cfg")]), 2)

    def test_the_closed_endpoint_refuses(self):
        closed = service.ClosedSlave()
        with self.assertRaises(RuntimeError):
            closed.receive(0.0)
        with self.assertRaises(RuntimeError):
            closed.send(b"x")


class PictureTests(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        (self.dir / "camera0").mkdir()
        self.source = side.CameraSource()
        self.cameras = service.DirectoryCameras(self.source, self.dir, 2, 5.0)

    def put(self, data, camera=0):
        path = self.dir / f"camera{camera}"
        path.mkdir(exist_ok=True)
        (path / "latest.jpg").write_bytes(data)
        return (path / "latest.jpg").stat().st_mtime

    def test_a_whole_fresh_picture_is_published_once_per_change(self):
        jpeg = link.make_jpeg(300)
        stamp = self.put(jpeg)
        self.cameras.refresh(stamp)
        self.assertEqual(self.source.pictures[0], (1, jpeg))
        self.cameras.refresh(stamp + 1)
        self.assertEqual(self.source.pictures[0][0], 1)  # unchanged file: same number
        jpeg2 = link.make_jpeg(400)
        stamp = self.put(jpeg2)
        self.cameras.refresh(stamp)
        self.assertEqual(self.source.pictures[0], (2, jpeg2))

    def test_what_is_not_a_whole_fresh_plain_file_is_not_offered(self):
        stamp = self.put(b"\xff\xd8 broken")
        self.cameras.refresh(stamp)
        self.assertNotIn(0, self.source.pictures)
        self.assertFalse(service.is_whole_jpeg(b""))
        self.assertFalse(service.is_whole_jpeg(b"\xff\xd8" + b"\x00" * (service.MAX_PICTURE_BYTES + 5) + b"\xff\xd9"))
        stamp = self.put(link.make_jpeg(200))
        self.cameras.refresh(stamp)
        self.assertIn(0, self.source.pictures)
        self.cameras.refresh(stamp + 60)  # now too old: withdrawn
        self.assertNotIn(0, self.source.pictures)
        self.cameras.refresh(stamp)  # fresh again and same file as seen before: published again
        self.assertIn(0, self.source.pictures)
        self.assertNotIn(1, self.source.pictures)  # camera 1 has no folder

    def test_a_link_in_place_of_the_file_is_not_followed(self):
        target = self.dir / "other.jpg"
        target.write_bytes(link.make_jpeg(200))
        try:
            (self.dir / "camera1").mkdir()
            (self.dir / "camera1" / "latest.jpg").symlink_to(target)
        except (OSError, NotImplementedError):
            self.skipTest("no symbolic links on this system")
        self.cameras.refresh(target.stat().st_mtime)
        self.assertNotIn(1, self.source.pictures)


class WireTests(unittest.TestCase):
    def make(self, requests):
        config = service.load_config()
        config["picture_dir"] = tempfile.mkdtemp()
        slave = service.FakeSlave(requests)
        built = service.build(config, slave, lambda: 100.0)
        built.jetson.status = lambda now: side.StatusReading(0, 10, 40.0)
        return built, slave

    def test_the_master_reference_hears_a_status_and_nothing_for_a_damaged_request(self):
        request = boot.encode(link.T_STATUS_REQ, 7)
        damaged = bytearray(request)
        damaged[-1] ^= 0xFF
        built, slave = self.make([request, bytes(damaged), b""])
        self.assertTrue(built.step(101_000))
        self.assertFalse(built.step(101_100))
        self.assertFalse(built.step(101_200))
        self.assertFalse(built.step(101_300))  # nothing to read
        status = link.decode_status(slave.sent[0], 7)
        self.assertEqual((status.zone_level, status.cpu_pct, status.uptime_s), (0, 10, 1))
        self.assertEqual(len(slave.sent), 1)

    def test_a_default_service_without_a_wire_stops_at_the_first_read(self):
        built = service.build(service.load_config())
        with self.assertRaises(RuntimeError):
            built.step(0)


if __name__ == "__main__":
    unittest.main()
