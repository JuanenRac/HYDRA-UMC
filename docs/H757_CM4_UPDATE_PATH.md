# H757: how the CM4 is updated without a bus of its own

## Why

On the H757 platform profile the CM7 owns the host link (SPI3, the board is the master), FDCAN1 and I2C4. The CM4 bootloader and application were still configuring SPI1 (PA4 to PA7, DATA_READY on PA3) and FDCAN1 (PD0, PD1, CAN1_STBY on PG7), the pins of the H745. The CM4 must not touch them on this board, so it takes its update from the mailbox between the two cores (`Common/ipc_link.h`).

## Status

**The way in is behind `HYDRA_BOOT_SPI_MASTER`, which is on by default on the H757 profile** (`-DHYDRA_BOOT_SPI_MASTER=0` turns it off). The H745 profile is unchanged.

**It has not run on a board.** There is no service on the host yet (`SpiUpdateHost` is a model) and the READY line is not wired. Until both exist and the bench test passes, update an H757 board, both cores, over the debug connector (SWD).

| Step | What | State |
| --- | --- | --- |
| 1 | CM4 bootloader: on the H757 profile it configures no pin of SPI1 or FDCAN1, takes commands from the mailbox and posts its answers there. | written, host tests |
| 2 | CM4 application: on the H757 profile without `HYDRA_CM4_MAILBOX_SERVER` the STACK A task starts neither FDCAN1 nor the SPI service. | written |
| 3 | CM7 bootloader: obtains the CM4 image from the host over SPI3 and passes it to the CM4 bootloader through the mailbox (`Common/cm4_relay.h`). | written, host tests |
| 4 | Host side: one signed image for each core, chosen by the hardware identifier and link address of the HELLO (`SpiUpdateHost` in `tools/spi_boot_master.py`). | model, host tests |
| 5 | Bench test on the board. | pending |

## The path

No new wire is needed: the host link is the one of [SPI_BOOT_MASTER.md](SPI_BOOT_MASTER.md), and the mailbox is internal to the chip. At each start, unless the switch is off:

1. The CM7 bootloader asks the CM4 bootloader for the installed version of its application and for its own version (`OFS_QUERY_VERSION`). With no answer within 1.5 s the host is not asked for the CM4.
2. It sends HELLO with the hardware identifier of the CM4 (`0x48374334`), its link address (`0x08140000`), the installed version and the version of the CM4 bootloader. The host answers with an OFFER for the target `H757-CM4` or with REFUSE.
3. The CM7 neither verifies nor installs. The header, the image and the signature go to the mailbox as the frames of an update (`OFS_START_UPDATE`, header chunks, data frames, signature chunks, `OFS_END_UPDATE`). It waits for the erase, for every page acknowledgement and for the verdict. The CM4 bootloader keeps its whole chain of trust: signature, CRC, hardware identifier, link address, vectors, stack pointer and anti-rollback.
4. An accepted image makes the CM4 reset the chip. Any other end is closed with an `OFS_END_UPDATE` that the CM4 refuses; the CM4 then returns to its application without resetting the chip (a reset would ask the host again at once, for ever).
5. The CM7 goes on with its own attempt and its own start.

What makes the two cores meet:

- The CM4 bootloader listens for 600 ms, and each command opens the window again (at most 60 s in all). The CM7 talks to the CM4 before it checks its own application and keeps asking while it waits for the host.
- Without a bus of its own, the CM4 bootloader starts its application without the de-initialisation of the clocks and of the peripherals, which would reset those the CM7 is using.
- The CM7 bootloader no longer takes commands from the mailbox, nor posts answers to it, on this profile: it is the side that sends.

## Limits

- No downgrade this way: the token is bound to a nonce of the CM4 that the host never sees. An older image is refused; SWD is the way back.
- The host offers a version that differs from the installed one. To repair a damaged application with the same version it has to be told to (`repair`).
- One attempt for each start, as for the CM7.
- The model of the host is not a service: the program that runs on the Jetson has to follow it.

## Tests on the host

`tests/test_cm4_relay_host.c` runs the whole CM4 bootloader and the CM7 side in two threads over one mailbox: an install, a slow host, nothing to offer, a damaged signature, an older version, a link cut half way and a silent CM4. The build of the H757 images (with the switch on and off) runs on every pull request that touches the firmware.

## Bench test (pending)

Load both bootloaders by SWD, built as they ship, offer a newer CM4 image from the host and check that it installs and starts. With a logic analyser or a scope check that PA4 to PA7, PD0 and PD1 are never driven by the CM4 from reset to the application. Repeat with a damaged image and with the link cut half way: the previous application or the bootloader must remain, and the chip must not restart over and over. Start the board with no host connected as well: it must reach its application.
