# The cable between the interface and SPI3

`evidence=simulator` for everything in this page: nothing here has run on a board or against a Jetson.

The interface of the display talks to the Jetson with `ui_link_transact_t` (`src/ui_h757/core/ui_link.h`): one request frame of up to 270 bytes goes out and one answer frame of up to 270 bytes comes back (the status that is the heartbeat of the view-model, the chunks of a camera picture). The SPI3 of the H757 board is the master of the link towards the Jetson (`docs/H757_HOST_LINK_TRANSPORT.md`) and its driver, `HostLinkSpi3`, clocks 128-byte sealed frames with 8 bytes of payload. This page defines, **in the simulator**, how the first rides on the second line of copper.

## What was decided

The exchange of the interface is clocked as **its own pair of transactions on SPI3**, with the line shared with the host link of the gateway (not carried in fragments of the 128-byte frames). It is the same shape the boot exchange already has (`docs/SPI_BOOT_MASTER.md`): two transactions with the READY line of the host between them.

1. **Request.** The master clocks the request frame out (chip select low for the frame only). What the host shifts out at the same time is discarded.
2. **READY.** The host raises READY when its answer is ready. The master reads the line (one read per `ready_poll_ms`, up to `ready_timeout_polls` reads). A line that never rises ends the exchange at once: no retry would help.
3. **Answer window.** The master clocks a window of 270 idle bytes (`UI_LINK_SPI_ANSWER_WINDOW`, the longest frame of the link) and the host shifts its frame out from the first byte, the rest being idle (`0xFF`). The length field of the frame header (bytes 4 and 5) says how long the frame is; a window that does not start with the sync byte `0x53`, or whose length field no frame can have or would not fit, holds no frame.

The frame is the one of `src/ui_h757/spec/jetson_link.json` (`0x53`, type, sequence u16, length u16, payload up to 260, CRC-32 of every byte before it), unchanged. When READY is not wired the adapter does not read a line: it waits `answer_wait_ms` after the request and clocks the window, and a window with no frame is asked for again like any damaged answer.

### What the adapter checks and retries

An answer is returned to the interface only when its length field fits the window, its CRC is right and its sequence is the one of the request. Otherwise the same request (same bytes, same sequence: the requests of the interface, `STATUS_REQ` and `SNAPSHOT_REQ` with its offset, can be repeated without harm) is sent again, up to `max_attempts` tries in all. One try is spent by each of: a transaction the peripheral refused, a window without a frame, a damaged frame, an answer to another request. The numbers are bounded (`1..10` tries), so an exchange never takes more than `2 * max_attempts` transactions. After the last try the exchange returns -1, which `ui_link_step` turns into an SPI error event for the view-model, so the panel degrades as it does today. The line is always given back, whatever the end.

### Sharing the line

SPI3 also carries the host link of the gateway. The exchange of the interface asks for the line first (`acquire`) and gives it back (`release`); a line that is not free makes the exchange return -1 without clocking anything (counted as `line_busy`). Who owns the line between the host-link transactions is the job of the code that fills `acquire`; see the pending list.

### The join with `HostLinkSpi3`, as the simulator models it

`tools/ui_link_spi3.py` puts the two users of SPI3 and of its chip select (PA15) on one clock, with the numbers of `config/ui_link_spi3.cfg`:

- **One owner at a time.** A host-link transaction is one 128-byte frame. An exchange of the display holds the line from its request to the end of its 270-byte window, because a host-link frame clocked in between would take the answer the host staged: with `defer_host_link = 0` the model shows that cost (the window comes back with no frame and the exchange spends a try). The model refuses two owners at once and a chip select taken while it is low.
- **The host link is deferred, not failed.** While the display holds the line the poll of the host link does nothing: no transaction, no failure counted, and the frame it had staged stays staged and goes out afterwards.
- **The host link keeps a window.** After every exchange of the display the line is the host link's for `host_window_ms`; an exchange asked for earlier waits the rest of the window out with the line free (the chunks of a picture follow each other, so refusing them would lose the picture), so a display that asks all the time cannot starve the host link. The chip select stays high at least `cs_gap_us` between two transactions of anybody.
- **The worst case is bounded.** One exchange never keeps the line longer than `max_tries * (request + window + 2 gaps + the wait for the answer)`; `check_join` refuses numbers whose worst case is above `max_hold_ms`. With the values that ship (READY not wired, a fixed wait of 5 ms) it is about 16 ms; with READY wired and the starting `ready_timeout_polls = 200` it would be about 600 ms, so the join refuses it until the polls are lowered.
- **Entry point the driver needs.** `HostLinkSpi3` has no way to clock a request of up to 270 bytes, then a window of 270, with the line asked for and given back; the model fixes what it must do (above) and nothing in the driver was changed.

The simulated Jetson side of the host link (`HostWire`) can fail a transaction, answer with the floating line or damage a frame, and the tests show that none of it touches the display and the other way round. Time is in microseconds from the speed of the profile (12.5 MHz: 82 us for a host-link frame, 173 us for a window).

## Files

| Piece | File |
|---|---|
| The adapter (off by default, `HYDRA_UI_LINK_SPI`) | `src/ui_h757/core/ui_link_spi.c`, `ui_link_spi.h` |
| The numbers | `config/ui_link_spi.cfg` (starting values compiled into `ui_link_spi.h`; a test keeps the two equal) |
| Python twin, simulated host and fault plans | `tools/ui_link_spi.py` |
| The join with the host link on the one SPI3 (shared line, deferral, window, bounds) | `tools/ui_link_spi3.py`, numbers in `config/ui_link_spi3.cfg` |
| Tests | `tests/test_ui_link_spi.py` (twin, files, source guards), `tests/test_ui_link_spi.c` (the C unit), `tests/test_ui_link_spi3.py` (the join) |

Interface of the C unit: `ui_link_spi_init(a, cfg, ops, ctx)` takes a configuration and `ui_link_spi_ops_t` (`acquire`, `release`, `send`, `receive`, `ready`, `pause_ms`); `ui_link_spi_transact` is a `ui_link_transact_t`, so `ui_link_init(&master, ui_link_spi_transact, &adapter, ...)` is the whole join. No HAL, no allocation, the time comes in with every call.

## The simulated host

`tools/ui_link_spi.py` has `SimHost`, the Jetson side and the wire as a double over `ui_link.FakeJetson`, driven by a `FaultPlan`: a late READY (`late_on`, `ready_late_polls`), a READY that never rises (`never_ready_on`), a lost answer (`lose_on`: READY rises and the window is idle), a damaged one (`corrupt_on`), an answer to another request (`wrong_sequence_on`), a length that does not fit (`truncate_on`), a peripheral that fails (`fail_send_on`, `fail_receive_on`) and a busy line (`busy_on`). With `seed` set, every answer is also lost, damaged or late with the given probabilities, always the same way for the same seed. `AdapterHost` plugs the adapter in where `ui_link.LinkMaster` expects a host, so the whole exchange (status polling, the picture chunks) runs over the simulated cable. The C test plays the same cases against a C double, with a fixed-seed random run.

## Switch and configuration

`HYDRA_UI_LINK_SPI` in the build (`docs/FIRMWARE_SWITCHES.md`), **off as it ships**: with it off `ui_link_spi.c` compiles to an empty unit and nothing in the `main` of the CM7 calls it. The numbers are in `config/ui_link_spi.cfg` and, for the join, in `config/ui_link_spi3.cfg`. They are starting values for the bench, not measurements; `ready_known = 0` as it ships, because the schematic does not draw the READY line.

## PENDING (not invented, not known)

- **The READY / IRQ line of the Jetson.** `host_control.ready.pin` of `docs/platform_profiles.json` is empty and the SPI lines of the Jetson are not joined to its connector in the schematic V1.0: the pin, its polarity, its pull and its timing are not known. The simulator only knows "high means the answer is ready".
- **The Jetson side of the endpoint.** The service of the Jetson that answers these frames as an SPI slave does not exist yet; whether it can raise READY before the clock of the window and how long it needs to prepare an answer are not known. The answer-window time and `ready_timeout_polls` are starting values, not measurements.
- **The join to `HostLinkSpi3`, on the board.** The rules of the join are defined in the simulator (above). The driver still clocks only its 128-byte frames: the entry point that clocks a request of up to 270 bytes and the window, and the `acquire`/`release` that fill the adapter (deferring the poll of the host link, keeping its window), are not written, and nothing in the driver was changed. The exact test is the logic analyser on SPI3 and PA15 with both users running (bench row 56): no host-link frame between a request and its window, the chip select high for `cs_gap_us` at least between transactions, and the longest hold under `max_hold_ms`. Not executed.
- **SPI3 speed and the time of a transaction** at the speed the board will use, and whether the status period of `config/ui.cfg` still holds with the host link sharing the line.
- **The panel**, its controller (ILI9881) and its reset line, which belong to the display path and not to this cable but decide whether the panel shows the degraded state or the interface after the grace of the start: not specified here.
- **Bench row 56** of `docs/BENCH_TESTS.md`: a logic analyser on SPI3 and the READY line against a real Jetson. Not executed.
