# =============================================================================
# HYDRA-UMC - spi_bridge http_service tests
# Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
# GPL-3.0-or-later - see repo root LICENSE
# =============================================================================
"""Real end-to-end HTTP tests against the real local service (a real
socket, a real HTTP request/response) - only the SPI transport underneath
is faked, exactly mirroring HYDRA-UMC-BRIDGE-PRINTER3D's own real fixture-
HTTP-server test pattern used throughout this ecosystem this session."""

import json
import os
import socket
import struct
import http.client
import threading
import unittest
from urllib.request import Request, urlopen

from fake_transport import FakeBootloaderTransport
from test_relay_tunnel import FakeRelayingTier1Transport

from spi_bridge.http_service import serve
from spi_bridge.protocol import OFS_END_UPDATE
from test_system_client import make

# The Hydra bootloaders verify an Ed25519 signature; the service holds no key, so a flash arrives with the 64 bytes already made. The
# fake transport under these tests does not check it (tests/test_signed_flash.py does, against the reference).
SIG_Q = "&signature=" + "ab" * 64 + "&rollback_counter=1&key_id=" + "cd" * 8


class HttpServiceTests(unittest.TestCase):
    def setUp(self):
        self.transport = FakeBootloaderTransport(hardware_id=0x48374334)
        self.server = serve(self.transport, hmac_key=b"\x00" * 32, port=0, writes_without_token=True)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.base_url = f"http://127.0.0.1:{self.server.server_port}"

    def tearDown(self):
        self.server.shutdown()
        self.thread.join()
        self.server.server_close()

    def test_get_version_returns_the_real_queried_hardware_id(self):
        with urlopen(f"{self.base_url}/version?tier=2&slot=0") as response:
            payload = json.loads(response.read())
        self.assertTrue(payload["online"])
        self.assertEqual(payload["hardware_id"], 0x48374334)

    def test_get_version_with_a_non_integer_param_is_rejected(self):
        try:
            urlopen(f"{self.base_url}/version?tier=not-a-number")
            self.fail("expected an HTTPError")
        except Exception as error:  # urllib.error.HTTPError
            self.assertEqual(error.code, 400)
            error.close()

    def test_post_flash_streams_real_progress_lines_ending_in_done(self):
        firmware = b"\x00" * 2048
        request = Request(
            f"{self.base_url}/flash?tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0{SIG_Q}",
            data=firmware,
            method="POST",
        )
        with urlopen(request) as response:
            lines = [json.loads(line) for line in response.read().decode("utf-8").splitlines()]
        self.assertEqual(lines[-1]["phase"], "done")
        self.assertEqual(lines[-1]["percent"], 100)

    def test_post_flash_with_a_malformed_content_length_is_rejected(self):
        # Real regression: do_POST() used to call int(Content-Length) with
        # no try/except at all - a non-numeric header crashed the handler
        # thread with an unhandled ValueError and sent back no HTTP
        # response whatsoever, instead of the clean 400 every other
        # malformed param on this route already gets. A raw socket is
        # needed here since urllib always computes a real Content-Length
        # itself.
        sock = socket.create_connection(("127.0.0.1", self.server.server_port), timeout=5)
        try:
            sock.sendall(
                b"POST /flash?tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0" + SIG_Q.encode("ascii") + b" HTTP/1.1\r\n"
                b"Host: 127.0.0.1\r\n"
                b"Content-Length: not-a-number\r\n"
                b"Connection: close\r\n"
                b"\r\n"
            )
            sock.settimeout(5)
            response = sock.recv(65536)
        finally:
            sock.close()
        self.assertIn(b"400", response.split(b"\r\n", 1)[0])

    def test_post_flash_with_an_oversized_content_length_is_rejected(self):
        # Real regression: do_POST() used to call
        # self.rfile.read(content_length) straight off the unvalidated
        # Content-Length header - a client claiming a multi-gigabyte body
        # would make this handler thread block reading (and buffering)
        # that many bytes, a real DoS/OOM risk. A raw socket declares an
        # oversized header without actually sending gigabytes on the wire;
        # the handler must reject it from the header alone, before ever
        # calling rfile.read().
        from spi_bridge.http_service import MAX_FIRMWARE_BODY_BYTES

        sock = socket.create_connection(("127.0.0.1", self.server.server_port), timeout=5)
        try:
            sock.sendall(
                b"POST /flash?tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0" + SIG_Q.encode("ascii") + b" HTTP/1.1\r\n"
                b"Host: 127.0.0.1\r\n"
                b"Content-Length: " + str(MAX_FIRMWARE_BODY_BYTES + 1).encode("ascii") + b"\r\n"
                b"Connection: close\r\n"
                b"\r\n"
            )
            sock.settimeout(5)
            response = sock.recv(65536)
        finally:
            sock.close()
        self.assertIn(b"413", response.split(b"\r\n", 1)[0])

    def test_unknown_route_is_a_real_404(self):
        try:
            urlopen(f"{self.base_url}/unknown")
            self.fail("expected an HTTPError")
        except Exception as error:
            self.assertEqual(error.code, 404)
            error.close()


class HttpServiceGuardTests(unittest.TestCase):
    """One SPI link, one operation at a time; bad targets and garbage frames are answered, not crashed on."""

    def _serve(self, transport):
        server = serve(transport, hmac_key=b"\x00" * 32, port=0, writes_without_token=True)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()

        def stop():
            server.shutdown()
            thread.join()
            server.server_close()

        self.addCleanup(stop)
        return f"http://127.0.0.1:{server.server_port}"

    def _status(self, url, data=None, method="GET"):
        try:
            with urlopen(Request(url, data=data, method=method)) as response:
                return response.status, response.read()
        except Exception as error:  # urllib.error.HTTPError
            body = error.read()
            error.close()
            return error.code, body

    def test_a_cut_upload_never_reaches_the_board(self):
        transport = FakeBootloaderTransport(hardware_id=0x0303CC01)
        base = self._serve(transport)
        port = int(base.rsplit(":", 1)[1])
        head = b"POST /flash?tier=2&slot=0&hardware_id=0x0303CC01&version_major=0&version_minor=1&version_patch=0 HTTP/1.1\r\nHost: x\r\nContent-Length: 1000\r\n\r\n"
        with socket.create_connection(("127.0.0.1", port), timeout=10) as client:
            client.sendall(head + bytes(500))
            client.shutdown(socket.SHUT_WR)
            answer = client.recv(4096)
        self.assertIn(b" 400 ", answer.split(b"\r\n", 1)[0])
        self.assertFalse(transport.sent_frames)

    def test_a_client_that_goes_away_does_not_stop_the_update(self):
        gone, ended = threading.Event(), threading.Event()

        class Held(FakeBootloaderTransport):
            def transceive(self, frame):
                if self.pages_received == 2:
                    gone.wait(10)
                if frame.frame_type == OFS_END_UPDATE:
                    ended.set()
                return super().transceive(frame)

        transport = Held(hardware_id=0x0303CC01)
        port = int(self._serve(transport).rsplit(":", 1)[1])
        image = bytes(8 * 2048)
        head = f"POST /flash?tier=2&slot=0&hardware_id=0x0303CC01&version_major=0&version_minor=1&version_patch=0 HTTP/1.1\r\nHost: x\r\nContent-Length: {len(image)}\r\n\r\n"
        client = socket.create_connection(("127.0.0.1", port), timeout=10)
        client.sendall(head.encode("ascii") + image)
        self.assertIn(b" 200", client.recv(12))
        client.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("hh" if os.name == "nt" else "ii", 1, 0))
        client.close()
        gone.set()
        self.assertTrue(ended.wait(20), "the update reached END_UPDATE")
        self.assertEqual(transport.pages_received, 8)

    def test_flash_without_the_image_version_is_refused_up_front(self):
        base = self._serve(FakeBootloaderTransport())
        status, _ = self._status(f"{base}/flash?tier=2&slot=0&hardware_id=0x48374334", data=b"\x00" * 16, method="POST")
        self.assertEqual(status, 400)

    def test_the_patch_and_the_installed_version_must_be_well_formed(self):
        base = self._serve(FakeBootloaderTransport())
        query = "tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0"
        self.assertEqual(self._status(f"{base}/flash?{query.replace('version_patch=0', 'version_patch=x')}", data=b"\x00" * 16, method="POST")[0], 400)
        for extra in ("&downgrade_from=0.2", "&downgrade_from=a.b.c"):
            self.assertEqual(self._status(f"{base}/flash?{query}{extra}", data=b"\x00" * 16, method="POST")[0], 400, extra)

    def test_a_flash_without_the_patch_number_is_refused_and_nothing_touches_the_bus(self):
        transport = FakeBootloaderTransport()
        base = self._serve(transport)
        status, body = self._status(f"{base}/flash?tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1{SIG_Q}", data=bytes(2048), method="POST")
        self.assertEqual(status, 400)
        self.assertIn("version_patch", json.loads(body)["error"])
        self.assertFalse(transport.sent_frames)

    def test_a_hydra_board_is_not_flashed_without_the_signature_and_nothing_touches_the_bus(self):
        transport = FakeBootloaderTransport()
        base = self._serve(transport)
        query = "tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0"
        status, body = self._status(f"{base}/flash?{query}", data=bytes(2048), method="POST")
        self.assertEqual(status, 400)
        self.assertIn("signature", json.loads(body)["error"])
        self.assertFalse(transport.sent_frames, "the board was not even entered")
        for broken in ("&signature=zz", "&signature=" + "ab" * 63, "&signature=" + "ab" * 65):
            self.assertEqual(self._status(f"{base}/flash?{query}{broken}", data=bytes(2048), method="POST")[0], 400, broken)
        self.assertFalse(transport.sent_frames)

    def test_a_downgrade_of_a_hydra_board_needs_a_signer_this_service_does_not_have(self):
        transport = FakeBootloaderTransport()
        base = self._serve(transport)
        status, body = self._status(
            f"{base}/flash?tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0&downgrade_from=0.2.0{SIG_Q}", data=bytes(2048), method="POST"
        )
        self.assertEqual(status, 400)
        self.assertIn("downgrade", json.loads(body)["error"])
        self.assertFalse(transport.sent_frames)

    def test_a_hydra_board_is_not_flashed_without_the_signed_fields_of_the_header_and_nothing_touches_the_bus(self):
        transport = FakeBootloaderTransport()
        base = self._serve(transport)
        query = "tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0&signature=" + "ab" * 64
        for extra in ("", "&rollback_counter=1", "&key_id=" + "cd" * 8, "&header=" + "ab" * 64 + "&rollback_counter=1"):
            status, body = self._status(f"{base}/flash?{query}{extra}", data=bytes(2048), method="POST")
            self.assertEqual(status, 400, extra)
            self.assertIn("rollback_counter", json.loads(body)["error"])
        for broken in ("&header=zz", "&header=" + "ab" * 63, "&key_id=abcd&rollback_counter=1", "&rollback_counter=x&key_id=" + "cd" * 8):
            status, _ = self._status(f"{base}/flash?{query}{broken}", data=bytes(2048), method="POST")
            self.assertEqual(status, 400, broken)
        self.assertFalse(transport.sent_frames, "the board was not even entered")

    def test_a_board_behind_the_relay_does_not_need_a_signature(self):
        transport = FakeBootloaderTransport(hardware_id=0x0303CC01)
        base = self._serve(transport)
        status, _ = self._status(f"{base}/flash?tier=2&slot=0&hardware_id=0x0303CC01&version_major=0&version_minor=1&version_patch=0", data=bytes(2048), method="POST")
        self.assertEqual(status, 200)

    def test_the_patch_reaches_the_header_the_board_receives(self):
        transport = FakeBootloaderTransport()
        base = self._serve(transport)
        status, body = self._status(
            f"{base}/flash?tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=6{SIG_Q}", data=bytes(2048), method="POST"
        )
        self.assertEqual(status, 200)
        header = b"".join(f.payload for f in transport.sent_frames if f.frame_type == 0x19)
        import struct

        self.assertEqual(struct.unpack_from("<HHH", header, 12), (0, 1, 6))

    def test_a_tier_or_slot_outside_the_bus_is_refused(self):
        base = self._serve(FakeBootloaderTransport())
        self.assertEqual(self._status(f"{base}/version?tier=3&slot=0")[0], 400)
        self.assertEqual(self._status(f"{base}/version?tier=2&slot=8")[0], 400)
        status, _ = self._status(
            f"{base}/flash?tier=9&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0", data=b"\x00" * 16, method="POST"
        )
        self.assertEqual(status, 400)

    def test_a_second_operation_while_a_flash_runs_gets_409_and_leaves_the_flash_alone(self):
        entered = threading.Event()
        release = threading.Event()

        class BlockingTransport(FakeBootloaderTransport):
            def transceive(self, frame):
                entered.set()
                release.wait(10)
                return super().transceive(frame)

        base = self._serve(BlockingTransport())
        flash = threading.Thread(
            target=self._status,
            args=(f"{base}/flash?tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0{SIG_Q}",),
            kwargs={"data": b"\x00" * 2048, "method": "POST"},
            daemon=True,
        )
        flash.start()
        self.assertTrue(entered.wait(5))
        status, _ = self._status(f"{base}/version?tier=2&slot=0")
        self.assertEqual(status, 409)
        release.set()
        flash.join(10)

    def test_a_corrupt_reply_is_answered_as_an_offline_board_not_a_dropped_connection(self):
        transport = FakeBootloaderTransport()
        transport.raise_on_transceive = ValueError("dlc must be 0-8")
        base = self._serve(transport)
        status, body = self._status(f"{base}/version?tier=2&slot=0")
        self.assertEqual(status, 200)
        self.assertFalse(json.loads(body)["online"])

    def test_a_corrupt_reply_in_the_middle_of_a_flash_ends_the_stream_with_an_error_line(self):
        transport = FakeBootloaderTransport()
        transport.raise_on_transceive = ValueError("dlc must be 0-8")
        base = self._serve(transport)
        status, body = self._status(
            f"{base}/flash?tier=2&slot=0&hardware_id=0x48374334&version_major=0&version_minor=1&version_patch=0{SIG_Q}", data=bytes(2048), method="POST"
        )
        self.assertEqual(status, 200)
        last = json.loads(body.decode("utf-8").splitlines()[-1])
        self.assertEqual(last["phase"], "error")


class HttpServiceRelayTests(unittest.TestCase):
    """relay=1 reaches Tier 2 (URTC Tool Head) through the real RELAY_SEND/
    RELAY_RECV tunnel - see relay_tunnel.py's own docstring."""

    def setUp(self):
        self.transport = FakeRelayingTier1Transport(hardware_id=0x0303CC01)
        self.server = serve(self.transport, hmac_key=b"\x00" * 32, port=0, writes_without_token=True)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.base_url = f"http://127.0.0.1:{self.server.server_port}"

    def tearDown(self):
        self.server.shutdown()
        self.thread.join()
        self.server.server_close()

    def test_get_version_with_relay_reaches_the_real_tunneled_urtc_head(self):
        with urlopen(f"{self.base_url}/version?tier=2&slot=3&relay=1") as response:
            payload = json.loads(response.read())
        self.assertTrue(payload["online"])
        self.assertEqual(payload["hardware_id"], 0x0303CC01)

    def test_post_flash_with_relay_streams_real_progress_ending_in_done(self):
        firmware = b"\xAB" * 2048
        request = Request(
            f"{self.base_url}/flash?tier=2&slot=3&relay=1&hardware_id=0x0303CC01&version_major=0&version_minor=1&version_patch=0",
            data=firmware,
            method="POST",
        )
        with urlopen(request) as response:
            lines = [json.loads(line) for line in response.read().decode("utf-8").splitlines()]
        self.assertEqual(lines[-1]["phase"], "done")



class NodeHealthRouteTests(unittest.TestCase):
    """GET /node-health against the twin of the firmware service: off unless the service says so, read only, and nothing invented."""

    def start(self, node_health, firmware_health=True):
        app, _brain, transport = make(health=firmware_health)
        app.publish_health(2, bytes((0x48, 7, 0x11, 1, 2, 0, 3, 0xFB)), 25)
        server = serve(transport, hmac_key=b"\x00" * 32, port=0, writes_without_token=True, node_health=node_health)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(lambda: (server.shutdown(), thread.join(), server.server_close()))
        return f"http://127.0.0.1:{server.server_port}", transport

    def get(self, url):
        try:
            with urlopen(url) as response:
                return response.status, json.loads(response.read())
        except Exception as error:  # urllib.error.HTTPError
            code = error.code
            error.close()
            return code, None

    def test_it_is_off_unless_the_service_was_started_with_it(self):
        base, transport = self.start(node_health=False)
        self.assertEqual(self.get(f"{base}/node-health?slot=2"), (404, None))
        self.assertEqual(transport.sent, [], "and nothing went to the link")

    def test_it_reports_the_last_frame_and_its_age(self):
        base, _transport = self.start(node_health=True)
        status, body = self.get(f"{base}/node-health?slot=2")
        self.assertEqual(status, 200)
        self.assertEqual((body["online"], body["heard"], body["age_ms"], body["sequence"], body["uptime_s"], body["source"]), (True, True, 2500, 7, 48, "brain-health"))
        self.assertEqual((body["tx_errors"], body["rx_errors"], body["stalls"], body["flags"]), (1, 2, 0, 0x11))
        self.assertEqual(body["flag_names"], ["estop_latched", "application_confirmed"])

    def test_a_slot_never_heard_says_so(self):
        base, _transport = self.start(node_health=True)
        status, body = self.get(f"{base}/node-health?slot=5")
        self.assertEqual((status, body["online"], body["heard"], body["age_ms"]), (200, True, False, None))

    def test_a_firmware_without_the_switch_is_offline_not_invented(self):
        base, _transport = self.start(node_health=True, firmware_health=False)
        status, body = self.get(f"{base}/node-health?slot=2")
        self.assertEqual((status, body["online"], body["heard"]), (200, False, None))

    def test_a_wrong_slot_is_refused(self):
        base, transport = self.start(node_health=True)
        for query in ("slot=8", "slot=-1", "slot=x", "", "slot="):
            self.assertEqual(self.get(f"{base}/node-health?{query}")[0], 400, query)
        self.assertEqual(transport.sent, [])


class ServiceTokenTests(unittest.TestCase):
    """Who may flash and erase."""

    def _status(self, method, path, headers=None, **options):
        server = serve(FakeBootloaderTransport(), hmac_key=b"\x00" * 32, port=0, **options)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            connection = http.client.HTTPConnection("127.0.0.1", server.server_port, timeout=10)
            connection.request(method, path, headers=headers or {})
            status = connection.getresponse().status
            connection.close()
            return status
        finally:
            server.shutdown()
            server.server_close()

    def test_without_a_token_the_reads_work_and_nothing_is_written(self):
        self.assertEqual(self._status("GET", "/version"), 200)
        self.assertEqual(self._status("POST", "/flash?version_major=1&version_minor=0&version_patch=0"), 403)
        self.assertEqual(self._status("POST", "/fram/erase?confirm=ERASE", fram_erase=True), 403)

    def test_with_a_token_every_request_needs_it(self):
        token = "a-token-of-twenty-chars"
        self.assertEqual(self._status("GET", "/version", token=token), 401)
        self.assertEqual(self._status("POST", "/flash", {"Authorization": "Bearer wrong"}, token=token), 401)
        self.assertEqual(self._status("GET", "/version", {"Authorization": f"Bearer {token}"}, token=token), 200)
        # the token opens the writes: this one is refused for what it lacks, not for who sends it
        self.assertEqual(self._status("POST", "/flash", {"Authorization": f"Bearer {token}"}, token=token), 400)

    def test_it_does_not_listen_on_the_network_without_a_token(self):
        with self.assertRaises(ValueError):
            serve(FakeBootloaderTransport(), hmac_key=b"\x00" * 32, host="0.0.0.0", port=0)


if __name__ == "__main__":
    unittest.main()
