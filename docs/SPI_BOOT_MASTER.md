# The bootloader as SPI master

The board of production is the SPI master towards the NVIDIA Jetson Orin NX (the CM5 stays as the pilot bench, as a slave). In this mode the bootloader of the application core asks the host for a signed image and receives it page by page. This document describes the protocol, the switch, the chain of trust and the phases in which the firmware follows. Everything below is written against a host model (`tools/spi_boot_master.py`, `tests/test_spi_boot_master.py`); no board and no Jetson has run it.

## Who starts

The SPI master clocks and the slave warns: the bootloader polls the READY line, which the host raises when it has something to ask for (an update to offer). The bootloader never waits inside a transaction and gives up after a number of polls (`ready_timeout_polls`). The telemetry and the update both start from the board.

## Switch

`HYDRA_BOOT_SPI_MASTER` in the firmware build, `BootConfig.spi_master_enabled` in the model. **On by default in the firmware of the H757 profile** (the CM7 owns the host link there), off on the H745 and in the model; `-DHYDRA_BOOT_SPI_MASTER=0` turns it off: with it off the bootloader does not touch the SPI link and the update goes on as without the mode. Nothing here has run on a board, and the service on the host does not exist yet. The mode adds a way to receive an image; it never removes one.

## Two transactions per exchange

Every exchange (an order and its answer) is two SPI transactions with the READY line between them; the order and the answer never share one transaction:

1. **The order.** The master clocks one frame out (chip select low for the frame only). What the host shifts out at the same time is nothing and is discarded. The host lowers READY when the order begins.
2. **READY.** The host raises READY when its answer is ready. The master reads the line (one read per `ready_poll_ms`, up to `ready_timeout_polls` reads); a line that never rises ends the attempt, because no retry would help, and the answer is never clocked.
3. **The answer.** The master clocks a window of `SBM_ANSWER_WINDOW` bytes (270: the longest frame, 6 of header, 260 of payload and 4 of CRC-32) of idle bytes (`0xFF`) and the host shifts its frame out from the start of the window, the rest being idle. The length field of the frame (2 bytes after the sync byte, the type and the sequence) says how much of the window is the answer, and the CRC-32 is checked over exactly that many bytes. A window that does not start with a frame (idle bytes only, a wrong sync byte, a length that no frame can have) is a damaged answer: the order is sent again with a new sequence number, up to 3 times.

When the READY line is not wired (the schematic does not draw it yet) the bootloader does not read a line: it waits `answer_wait_ms` after every order and clocks the window anyway, and a window with no frame is asked for again like any damaged answer.

## Frames

One frame per order or answer, little endian:

| Field | Size | Meaning |
|---|---|---|
| sync | 1 | `0x53` |
| type | 1 | master to host: `0x01` HELLO, `0x02` GET_PAGE, `0x03` GET_TOKEN, `0x04` DONE. host to master: `0x81` OFFER, `0x82` PAGE, `0x83` TOKEN, `0x8F` REFUSE |
| sequence | 2 | the request number; an answer with another number is never believed |
| length | 2 | at most 260 (a page of 256 bytes and its 4-byte offset) |
| payload | length | |
| CRC-32 | 4 | of every byte before it |

The CRC is checked before anything else is believed. A damaged frame is asked again up to 3 times, then the attempt ends and the staging slot is emptied.

## Configuration

The numbers are in `config/boot_spi_master.cfg` (read by `tools/boot_spi_master_cfg.py` and compiled in as the starting values of `src/mcu_stm32h757/Common/boot_spi_master_cfg.h`; a test keeps the two the same): the READY polls and the pause between them, the READY pin (empty while the line is not wired), the wait that replaces the line, the divider of the kernel clock of SPI3 (16 on the 64 MHz oscillator of the reset state gives 4 MHz) and the timeout of one transaction. A set that cannot work (a count out of range, a divider the peripheral does not have, a READY pin outside the chip or on one of the four pins of SPI3) is refused before a pin is touched.

## The exchange

1. HELLO carries the hardware identifier, the link address, the installed version, a fresh nonce (the one a downgrade token is made for) and the version of the bootloader.
2. OFFER answers with the size, the version, the minimum bootloader the image needs and the target name. The bootloader refuses **before a byte is fetched** a size that cannot be an image or does not fit the application slot, a target that is not this board and a minimum bootloader newer than itself.
3. GET_PAGE / PAGE, 256 bytes at a time, into the staging slot. Nothing in it is valid and nothing is run from it.
4. GET_TOKEN only when the image is older than the installed one: the signed downgrade token for this pair of versions and this nonce.
5. The whole image goes through `image_header.verify_image`, **the same function that decides over CAN**: the Ed25519 signature first, then the CRC, the hardware identifier, the link address, the vectors, the initial stack pointer inside RAM and the anti-rollback rule. Only when it returns is the slot marked valid.
6. DONE tells the host. A host that does not hear it does not undo a verified image.

The checks of step 2 only refuse earlier; none of them replaces step 5, and a signature, a downgrade rule, a hardware identifier or a minimum bootloader is never weaker over SPI than over CAN.

## What the tests pin down

A changed byte anywhere (header, image, signature) leaves nothing valid; another key, another hardware, another link address, a stack outside RAM, an equal or older version without a token, and a token for another pair, another nonce or another key are all refused; a damaged page is asked again and one that stays damaged ends the attempt; a READY line that never rises or drops halfway is a timeout; an answer for another request is never believed; an image shorter than offered fails; a second attempt starts from an empty slot; and a fuzz of the link (fixed seed) never leaves an unverified image marked valid.

## The second core

The CM4 has no bus on the H757. With the switch on, the CM7 bootloader makes one attempt for the CM4 before its own, with the same frames and the hardware identifier, link address and installed version of the CM4; the image goes on to the CM4 bootloader, which verifies and installs it. See [H757_CM4_UPDATE_PATH.md](H757_CM4_UPDATE_PATH.md).

## Phases of the firmware

Each phase is one commit with its own temporary branch and CI run in Actions; nothing is compiled on the PC.

1. **Documentation H745 to H757** (README in the eight languages from the documentation sources, architecture, bench tests, switches, F-RAM erase, the technical note).
2. **Rename** `src/mcu_stm32h757` to `src/mcu_stm32h757` with the linkers, build scripts, tools, tests and workflows, in its own commit.
3. **The profile in the firmware**: a header generated from `docs/platform_profiles.json` (platform, `HYDRA_SPI_ROLE` with `master` as the default and `slave` for the CM5 path, the owner of each peripheral, the memory map of `docs/H757_MEMORY_MAP.md`) and a host test of the header in the table of `tools/host_tests.py`.
4. **The bootloader**: the SPI3 master driver and the frames above in the bootloader of the application core, behind `HYDRA_BOOT_SPI_MASTER`, with the same `update_verify` chain of trust, a double of the host link in the host tests and the golden of the frames of this model. Written: the state machine with the two transactions (`Common/spi_boot_master_fsm.h`), the driver of SPI3 and the READY line (`CM7/boot/BootSpiMaster.c`, tested on the host against a double of the HAL in four cases), and the staging and the verification (`CM7/boot/boot_spi_master_glue.h`): the image of the host is fed to the very handlers of the CAN update (the header as eight header chunks, the image as data frames, the signature as eight signature chunks, the downgrade token as eight token chunks, then END_UPDATE), so the same code decides, installs and resets the chip; while an attempt runs the answers meant for the CM4 are not posted. The bootloader makes one attempt at start when the host has something (READY high, or always when the line is not wired) and goes on with the normal start for every end that is not an installed image. The DONE frame is therefore never sent after an installed image (the chip resets inside the installation), and the host learns it from the reset.
5. **New peripherals**, one per commit, each with a table and a host double: SPI5 (the NOR flash), SPI6, FDCAN2, I2C1 to I2C3, ADC, DAC, USB host, FMC with the SDRAM, LTDC and DMA2D.

## Physical test (not done)

A Jetson Orin NX and an H757 board, with a logic analyser on SPI3 (SCK, MOSI, MISO, NSS) and the READY line: offer a signed image and see the board fetch it page by page and verify it; flip one byte in the image on the Jetson side and see the board refuse it with nothing staged; offer an older image with and without a token; cut the READY line halfway and see the attempt end and the board keep running its application; check with the switch off that the SPI link carries no frame of this protocol. With the analyser on, confirm for every exchange the order of the two transactions (the order, READY high, then a window of 270 bytes whose first bytes are the answer and the rest `0xFF`), that the chip select is low only during each of them, that READY falls when the order begins, and measure how long the host takes to raise READY so that `ready_timeout_polls` and `answer_wait_ms` can be fitted.
