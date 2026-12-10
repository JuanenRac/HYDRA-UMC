# spi_bridge — real CM5 ↔ STM32H745 SPI-OTA bridge

**Project:** HYDRA-UMC
**Status:** ✅ real protocol/state-machine/HTTP service, unit-tested against fakes — 🚧 not yet exercised against real SPI/GPIO hardware or a real STM32H745 (none exists yet, see repo root `hardware/PCB/kinematic_brain_stm32h745/README.md`).

Replaces `../ipc_driver/`'s own unfinished C skeleton (kept, not deleted —
see that folder's own README for why) with a Python implementation that
reuses the sibling `URTC-FLASHER` tool's own real, already-proven
CRC32/HMAC-SHA256-verified bootloader state machine, adapted from CAN
framing to this project's real SPI framing.

## What's here today

- `spi_bridge/protocol.py` — the real, exact 128-byte `SpiOtaFrame` wire
  format (byte-for-byte match of `mcu_stm32h757/CM4/boot/bootloader_common.h`'s
  own C struct) and every `OFS_*`/`STATUS_*` constant.
- `spi_bridge/bootloader_client.py` — real `query_version()` and the full
  `SpiOtaFlasher.flash()` cycle (ENTER_BOOTLOADER → START_UPDATE →
  HMAC_CHUNK → DATA page-by-page → END_UPDATE → STATUS verify), a real
  CRC32 over the actual firmware bytes, not a placeholder. The URTC bootloaders behind the relay take an HMAC-SHA256 in four
  `HMAC_CHUNK` frames; the HYDRA-UMC bootloaders take a header of format 2 and a 64-byte Ed25519 signature in eight, the
  `<image>.hdr2` and `<image>.sig2` of a release (this package holds no signing key: pass `header=` and `signature=` to `flash()`,
  or the `header` and `signature` parameters of `POST /flash`, as hexadecimal; `rollback_counter` and `key_id` can be given instead
  of the header, which is then built here; or give the flasher a signer).
- `spi_bridge/transport.py` — `RealSpiOtaTransport` (real `spidev` +
  `gpiod` v2, lazily imported so the rest of this package needs neither
  installed) plus the `SpiOtaTransport` protocol every other module here
  is written against, so the state machine is provably correct without
  real hardware.
- `spi_bridge/http_service.py` — a small, stdlib-only local HTTP service
  (`GET /version`, `POST /flash`) that `HYDRA-UMC-SERVER` (Node.js) relays
  to, the same "small local upstream service reached over loopback HTTP"
  pattern SERVER already uses for Voice UI/Datalake. The SPI link carries
  one operation at a time: a request that arrives while another one
  (a flash, above all) is running is answered `409`. `tier` must be 0-2 and
  `slot` 0-7, and `POST /flash` requires `version_major` and `version_minor`
  (the board compares them against the installed image, so a missing value
  would only show up as a refused rollback after the whole transfer). A
  corrupt reply from the board ends a flash with a final `error` line.
- **Who may flash.** `POST /flash` and the F-RAM routes need a token: `--token-file` (or `HYDRA_UMC_SPI_BRIDGE_TOKEN` / `HYDRA_UMC_SPI_BRIDGE_TOKEN_FILE`, at least 16 characters; HYDRA-UMC-SERVER sends the same one). With a token every request needs `Authorization: Bearer <token>`. Without one the reads are answered, the writes get `403` and the service refuses to listen on anything but `127.0.0.1`. `--allow-writes-without-token` is for a bench.
- `spi_bridge/relay_tunnel.py` — reaches Tier 2 (the URTC Tool Head,
  through its own Robot Controller Board's RELAY_SEND/RELAY_RECV tunnel,
  `architecture.md` section 5) with a real, explicit 5-byte fragmentation
  scheme for a CAN frame's up-to-8-byte data. `RelayedTransport`
  implements the exact same `SpiOtaTransport` protocol `transport.py`
  does, so `bootloader_client.py`'s state machine works against Tier 2
  completely unchanged - pass `relay=1` to `http_service.py`'s routes to
  use it. Tier 3 (Advanced Expansion Board) needs one further real tunnel
  hop (URTC's own I2C bridge, CAN IDs 0x210-0x221,
  `docs/EXPANSION.TXT` in the sibling URTC repo) - not implemented yet,
  same real pattern would apply.
- `spi_bridge/telemetry_publisher.py` and `spi_bridge/__main__.py` — `python -m spi_bridge serve` starts the HTTP service and, with
  `--collector-url` and one `--counter-target tier:slot[:relay]` per board, reads the transmit and receive error counters of the CAN controller
  of those boards (`GET /counters` gives the same reading on demand) and sends one `can_error_counters` sample per board and round to the
  telemetry collector (`POST /ingest/ws`). The token comes from `--collector-token-file` or `HYDRA_UMC_SPI_BRIDGE_COLLECTOR_TOKEN`, the HMAC key
  of the images for the URTC bootloaders from `--hmac-key-file`; neither is ever a command-line value. A board that does not answer produces no sample.
- `GET /node-health?slot=N` (off unless the service is started with `--enable-node-health`) — the last health frame the brain heard from the board in slot N, with its age: `heard`, `age_ms`, `sequence`, `flags`/`flag_names`, `tx_errors`, `rx_errors`, `stalls`, `uptime_s`; `online: false` when the brain does not answer (its build has `HYDRA_SPI_HEALTH` off). Read only; it sends nothing to the board.
- `spi_bridge/system_client.py` — the commands of the SPI link that the CM4 answers itself (`docs/SPI_SYSTEM.md`): `read_telemetry`, `probe_slots`, `read_health` (the last health frame of the board in a slot, with its age; read only), `request_stop`, `request_release` and `send_zones_heartbeat`. The firmware answers them only when it is built with the switches on, so every call reports "no answer" instead of inventing a value.
- `systemd/hydra-umc-spi-bridge.service` — the unit of the CM5, installed by `provisioning/install_spi_bridge.sh` of HYDRA-UMC-OS. It reads the token and the GPIO wiring from `/etc/hydra-umc/spi-bridge.env`.
- `spi_bridge/zones_heartbeat.py` — with `--zones-state-url` (off by default) the service sends the heartbeat of the safety-zones chain to the brain every `--zones-period` seconds (default 0.1), and only while `GET /state` of that service says READY and is not older than `--zones-max-age` seconds (default 1): a service that is down, frozen, inhibited or in a safe stop is a heartbeat that does not come. A brain built with `HYDRA_SPI_ZONES_HEARTBEAT=1` stops the stack when a heartbeat that had come stops coming. The token of the service comes from `--zones-token-file` or `HYDRA_UMC_SPI_BRIDGE_ZONES_TOKEN`.
- `tests/` — 138 deterministic tests against in-memory fake transports
  (including a faithful fake Tier 1-relaying-to-Tier-2 stand-in) and real
  local HTTP servers (only the SPI transport underneath is faked) — see
  `../../tools/build_test.py`'s own `firmware-c` branch for how this is
  wired into this repo's normal build-test.

## What's still needed

- A real STM32H745 board to test any of this against — none exists yet
  (no schematic, see `../../hardware/PCB/kinematic_brain_stm32h745/README.md`).
- Tier 3 (Advanced Expansion Board) - needs the real I2C-bridge tunnel hop
  documented in `relay_tunnel.py`'s own docstring; the same real pattern
  as the Tier 2 tunnel already implemented would apply.
- Real `spidev`/`gpiod` verification once a CM5 + real board exist -
  `spi_speed_hz` defaults conservatively to 10 MHz, not the documented
  50 MHz ceiling, until then.

## What's already wired up

- `HYDRA-UMC-SERVER`'s `GET/POST /api/hardware/canota/{version,flash}`
  relay to this service's own HTTP routes (`docs/REMOTE_API.md` section 2h
  in that repo).
- `HYDRA-UMC-STUDIO`'s `Flasher.tsx`/`Tester.tsx` reach this service for
  real, through that relay, when `settings.canOta.transport ===
  'hardware'` - Tier 0 (Kinematic Brain), Tier 1 (Robot Controller Board)
  and Tier 2 (URTC Tool Head, via `relay=1`) are all real; Tier 3 stays on
  the simulated transport until the I2C-bridge tunnel above exists.

## Running the tests

```bash
cd src/cm5_host/spi_bridge
PYTHONPATH=".:./tests" python3 -m unittest discover -s tests -v
```

No `spidev`/`gpiod` install required — only `open_spi_transport()` needs
them, and it isn't exercised by these tests (see `test_transport.py`).

## Running the local service (needs real hardware)

```python
from spi_bridge import open_spi_transport
from spi_bridge.http_service import serve

transport = open_spi_transport("/dev/spidev0.0", "/dev/gpiochip0", data_ready_line_offset=3)
server = serve(transport, hmac_key=b"...")  # the key of the URTC bootloaders behind the relay (an HMAC); HYDRA-UMC images arrive already signed
server.serve_forever()
```
