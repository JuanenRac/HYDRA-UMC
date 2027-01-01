# H757: how the CM4 is updated without a bus of its own

## Why

On the H757 platform profile the CM7 owns the host link (SPI3, the board is the master), FDCAN1 and I2C4. The CM4 bootloader and application were still configuring SPI1 (PA4 to PA7, DATA_READY on PA3) and FDCAN1 (PD0, PD1, CAN1_STBY on PG7), the pins of the H745. The CM4 must not touch them on this board, so it needs another way in and out: the mailbox between the two cores (`Common/ipc_link.h`).

## Status

This is a work branch. It must not be merged until step 3 below exists: without it, an H757 board has no way to update the CM4 other than the debug connector (SWD).

| Step | What | State |
| --- | --- | --- |
| 1 | CM4 bootloader: on the H757 profile it configures no pin of SPI1 or FDCAN1, takes commands from the mailbox and posts its answers there. The H745 profile is unchanged. | written |
| 2 | CM4 application: on the H757 profile without `HYDRA_CM4_MAILBOX_SERVER` the STACK A task starts neither FDCAN1 nor the SPI service. | written |
| 3 | CM7 bootloader: obtain the CM4 image from the host over SPI3 and relay it to the CM4 bootloader through the mailbox. | not written |
| 4 | Host side: offer the CM4 image (its own hardware identifier, link address and signature) to the board. | not written |
| 5 | Bench test on the board. | pending |

## The path of step 3

No new wire is needed: the host link is the one already described in [H757_HOST_LINK_TRANSPORT.md](H757_HOST_LINK_TRANSPORT.md), and the mailbox is internal to the chip.

1. The CM7 bootloader already fetches its own image as the SPI3 master (`HYDRA_BOOT_SPI_MASTER`, [SPI_BOOT_MASTER.md](SPI_BOOT_MASTER.md)). It asks a second time, for the CM4: HELLO with the hardware identifier, the link address and the installed version of the CM4 application, which it reads with `OFS_QUERY_VERSION` through the mailbox.
2. It does not verify or install that image itself. It feeds the frames of an update (`OFS_START_UPDATE`, the header chunks, the data frames, the signature chunks, the downgrade token, `OFS_END_UPDATE`) to the mailbox as the gateway. The CM4 bootloader keeps its whole chain of trust: signature, CRC, hardware identifier, link address, vectors, stack pointer and anti-rollback.
3. It waits for the answer of each frame (page acknowledgements included) and stops on the first error.

Points to settle when writing it:

- Both cores start together and each bootloader has a listening window of 600 ms. The CM7 bootloader has to send `OFS_START_UPDATE` to the CM4 inside that window, before it spends time fetching, or the CM4 has to wait for a word of the CM7 before it starts its application.
- The staging of the image: the CM4 bootloader stages in its own flash bank, so the CM7 only needs a page buffer.
- A CM4 without a valid application stays in its bootloader, so a failed update can always be retried.
- The switch `HYDRA_BOOT_SPI_MASTER` is off by default. The production build of the H757 has to turn it on, once the link has been run on a board.

## Bench test (pending)

With step 3 written: load both bootloaders by SWD, offer a newer CM4 image from the host, and check that it installs and starts. With a logic analyser or a scope check that PA4 to PA7, PD0 and PD1 are never driven by the CM4 from reset to the application. Repeat with a damaged image and with the link cut half way: the previous application or the bootloader must remain.
