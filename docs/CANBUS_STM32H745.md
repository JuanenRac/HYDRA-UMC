# CANBUS_STM32H745

> **Target hardware.** The board is an STM32H757 (XIH6, TFBGA240) with an NVIDIA Jetson Orin NX 16 GB as host, and the Compute Module 5 is the pilot bench. The firmware builds for the H757 platform by default: the CM7 owns the host link (SPI3, the board is the SPI master), FDCAN1 and I2C4 and is the gateway; the CM4 is the backend that the CM7 reaches through the mailbox. The STM32H745ZIT6 of the earlier bench is the explicit profile `-DHYDRA_PLATFORM_H745`, in which the CM4 is the gateway (SPI1 slave of the CM5); sections 1 and 3 below describe that profile and say what is different on the H757. The file keeps the name H745 because the build target and the paths that cite it do.

```text
=============================================================================
CAN BUS / SPI-OTA COMMAND MAP - KINEMATIC BRAIN (STM32H757XIH6 by default, dual-core; STM32H745ZIT6 as the explicit H745 profile)
PROJECT: HYDRA-UMC
AUTHOR: JuanenRac (Electro Hobby 3D) - electrohobby3d@gmail.com
LICENSE: This document is licensed under CC BY-SA 4.0 (https://creativecommons.org/licenses/by-sa/4.0/).
         Firmware source is GPL-3.0-or-later; hardware design files are CERN-OHL-S v2 - see the repo README.
MCU: STM32H757XIH6 (default platform, -DHYDRA_PLATFORM_H757; 2MB flash: 1MB
     Bank 1/CM7 + 1MB Bank 2/CM4, each 128KB bootloader sector / 128KB
     metadata sector / 384KB main / 384KB backup - see
     src/mcu_stm32h757/README.md and docs/H757_MEMORY_MAP.md). The CM7 owns
     the host link (SPI3: SCK PB3, MISO PB4, MOSI PB5, NSS PA15; the board is
     the SPI MASTER towards the Jetson, docs/H757_HOST_LINK_TRANSPORT.md),
     FDCAN1 ("STACK A", up to 8 Robot Controller Boards; PB8 RX, PB9 TX) and
     I2C4 (PD12/PD13) and is the gateway; the CM4 is the backend that the CM7
     reaches through the CM7<->CM4 IPC mailbox (section 2 below;
     src/mcu_stm32h757/Common/boot_roles.h, ipc_link.h).
     The explicit H745 profile (-DHYDRA_PLATFORM_H745, STM32H745ZIT6) is the
     other way round: the CM4 owns SPI1 (slave, to the CM5) and FDCAN1
     (PD0 RX, PD1 TX); the CM7 owns neither - it is reached only through the
     mailbox. Sections 1 and 3 are written for that profile.
=============================================================================

STATUS: sections 1-3 (SPI1 frame format, IPC mailbox frame format, the 3-way
gateway routing) are REAL, implemented, compiling firmware -
src/mcu_stm32h757/CM4/boot/, CM7/boot/, Common/ipc_mailbox.h. Section 4
(this chip's own APPLICATION-level protocol - motion commands, axis
telemetry for its own local X/Y1/Y2/Z/E0/E1 stage) is PROPOSED at the ID-
allocation level only - no application firmware implements it yet.

Unlike docs/CANBUS_STM32G474.md (a single bus, one command map), this chip
speaks to 3 DIFFERENT physical/logical transports depending on what's being
reached - this document is organized by transport, not by a single ID list.

-----------------------------------------------------------------------------
1. SPI1 - CM4 <-> CM5 (the only externally-reachable point of the whole
   4-tier chain, docs/architecture.md section 1)
-----------------------------------------------------------------------------
(H745 profile. On the H757 the link is SPI3 owned by the CM7, with the board as
master and a READY line from the host: CM7/HostLinkSpi3.c and
docs/H757_HOST_LINK_TRANSPORT.md; the frame below is the same.)
Physical: SPI1, up to 50 MHz, CM4 in SLAVE mode, `HYDRA_DATA_READY` GPIO
handshake (README.md section 10) - the SAME physical link this chip's own
telemetry protocol already uses in normal (non-OTA) operation; CAN-OTA mode
reuses it rather than adding a second physical interface.

Frame: `SpiOtaFrame_t` (src/mcu_stm32h757/CM4/boot/bootloader_
common.h), 128 bytes, full-duplex (CM5 and CM4 exchange one frame per SPI
transaction - CM4's outgoing frame was prepared from whatever the PREVIOUS
transaction's response was, since SPI cannot push data the master hasn't
clocked for):

    Byte 0    : target_tier  (0=SELF, 1=CM7, 2=STACKA - see section 3)
    Byte 1    : target_slot  (0-7, meaningful only when target_tier==STACKA)
    Byte 2    : frame_type   (an OFS_* value - see docs/CANBUS_STM32G474.md
                              section 2's own table; the SAME numeric offsets
                              are reused here as a byte instead of an FDCAN
                              ID addend, so command semantics are identical
                              regardless of which bus ultimately carries a
                              given request)
    Byte 3    : dlc          (0-8, meaningful bytes in the payload below)
    Bytes 4-11: payload      (up to 8 bytes, same layouts as docs/CANBUS_
                              STM32G474.md section 2's own per-command Data
                              fields)
    Bytes 12-127: reserved, padded 0xFF

Example: to START_UPDATE (+0x01) this chip's OWN CM4 core (self-flash), the
CM5 sends a frame with target_tier=0, frame_type=0x01, dlc=8, payload =
[size(4 bytes BE), HardwareID(4 bytes BE)] - byte-for-byte the same payload
docs/CANBUS_STM32G474.md section 2's own +0x01 entry describes, just
carried in an SPI frame instead of an FDCAN frame with ID slot_base+0x01.

-----------------------------------------------------------------------------
2. IPC MAILBOX - CM4 <-> CM7 (reaches the core with no external bus of
   its own)
-----------------------------------------------------------------------------
Physical: SRAM4 (D3 domain, 64KB @ 0x38000000, the only RAM region both
cores can see) + 4 hardware semaphore (HSEM) channels for synchronization -
src/mcu_stm32h757/Common/ipc_mailbox.h (the channels) and ipc_link.h (the
operations).

Frame: `IpcFrame_t`, 16 bytes, single-producer/single-consumer per
direction (the gateway only ever writes `.cmd` / reads `.resp`; the backend
only ever reads `.cmd` / writes `.resp`), sealed with a sequence number and
a CRC-16 in the reserved bytes:

    Byte 0    : frame_type (OFS_* - same numeric space as section 1)
    Byte 1    : dlc (0-8)
    Bytes 2-9 : payload (up to 8 bytes)
    Byte 10   : sequence number
    Bytes 11-12: CRC-16/CCITT-FALSE over bytes 0-10
    Byte 13   : marker 0xA1 (a frame without it is an unsealed one)
    Bytes 14-15: reserved

A hardware semaphore can be released ONLY by the core that took it (the
release is a write with the core identifier of the writer; a write from the
other core changes nothing). Every direction therefore uses a PAIR of
semaphores, one owned by each core, and every core releases only the
semaphore it took itself:

    command  direction : IPC_HSEM_CMD_ID (0, taken by the gateway: "posted")
                         IPC_HSEM_CMD_DONE_ID (2, taken by the backend: "read")
    response direction : IPC_HSEM_RESP_ID (1, taken by the backend: "posted")
                         IPC_HSEM_RESP_DONE_ID (3, taken by the gateway: "read")

The semaphore of the clock-tree handshake (HYDRA_HSEM_RCC in
CM4/rcc_owner.h) is a different one (4).

Handshake of one frame, P being the core that posts and C the core that
consumes: P waits until POSTED and DONE are both free, writes the frame,
executes a data barrier and takes POSTED; C sees POSTED taken and DONE free,
copies the frame, checks the seal and takes DONE (a damaged frame is
reported and dropped, and acknowledged all the same so the link does not
stall); P sees DONE taken and releases POSTED; C sees POSTED free and
releases DONE. The channel is free again when both are free. The last two
steps are done by `Ipc_Pump`, which every operation calls and which the
main loop of each core calls too, so a core that polls keeps its half of the
handshake moving. A post that does not find the channel free within its time
(50 ms for a command, 100 ms for an answer) returns "busy" without touching
the frame: a frame is written only while the other core cannot be reading it.

The gateway is the core that owns SPI1, FDCAN1 and I2C4 in the platform
profile: the CM4 on the H745 platform (as described here), the CM7 on the
H757 board. On the H745 platform the CM4's own `Relay_ToCM7()` (src/
mcu_stm32h757/CM4/boot/bootloader_protocol.c) posts the command, waits up to
200 ms for the answer and relays whatever landed in `.resp` back to the CM5
over SPI1 (section 1) as the next `SpiOtaFrame_t`; the CM7's bootloader main
loop takes the command with `Ipc_TakeCommand`, runs it through the SAME
protocol handler functions every other bootloader in this project uses
(HandleStartUpdate/HandleData/etc. - src/mcu_stm32h757/CM7/boot/
bootloader_protocol.c) and posts the result with `Ipc_PostResponse`.

An earlier version of the firmware had the reader release the semaphore the
writer had taken; on the hardware that release has no effect, so a second
frame could never be sent. The host test tests/test_ipc_link.c runs the
operations against a double that behaves like the hardware semaphores; the
exchange on the real semaphores is still to be tried on a board (bench
list: HSEM).

-----------------------------------------------------------------------------
3. FDCAN1 "STACK A" - CM4 as the bus MASTER (this chip is always the one
   initiating; see docs/CANBUS_STM32G474.md for the full command table
   from a Robot Controller Board's own perspective as the one ANSWERING)
-----------------------------------------------------------------------------
Physical: FDCAN1, PD0(RX)/PD1(TX) on the H745 profile - docs/
PINOUT_STM32H745_KINEMATIC_BRAIN.md section 2; PB8(RX)/PB9(TX) on the H757,
started by the CM7 (CM7/Fdcan1Start.c, the stack-bus stage of
CM7/Cm7Bringup.c) and bound to the gateway by CM7/GatewayCm7.c, with the
master of the bus being the CM7 there instead of the CM4. Classic-CAN-frame-only (no BRS, no FD payloads beyond
8 bytes) - same constraint every bootloader in this project shares, so the
SAME command byte layouts apply regardless of which chip sent them.

When CM4's own SPI1 gateway (section 1) receives a frame with
target_tier=STACKA, `Relay_ToStackA()` (src/mcu_stm32h757/CM4/boot/
bootloader_protocol.c) computes:

    slot_base_id = 0x600 + (target_slot * 0x40)
    wire_id      = slot_base_id + frame_type

...sends that single FDCAN1 frame with the SPI frame's own dlc/payload
unchanged, then waits up to 200ms for ANY FDCAN1 frame whose ID falls
inside that same slot's 64-ID window (`slot_base_id` to `slot_base_id +
0x1F`) and relays it back over SPI1 as the response. This works for BOTH
directions of the bootloader/application protocol without CM4 needing to
know which specific command elicits which specific response - it just
matches on the slot window, same generic-tunnel philosophy docs/
architecture.md section 5 already establishes for the Robot Controller
Board's own RELAY_SEND/RELAY_RECV.

This also transparently reaches Tiers 2-3 (a robot's own URTC Tool Head,
and that head's optional Advanced Expansion Board): a `RELAY_SEND`
(+0x12)/`RELAY_RECV` (+0x13) frame targeting a STACK A slot is just another
frame_type byte as far as this chip's own gateway is concerned - it never
needs to understand what's on the other end of the Robot Controller
Board's own second relay hop. See docs/CANBUS_STM32G474.md section 1 for
what THAT board does with a RELAY_SEND/RELAY_RECV frame once it arrives.

-----------------------------------------------------------------------------
4. APPLICATION COMMANDS - this chip's own local stage (PROPOSED, no
   firmware implements any of this yet)
-----------------------------------------------------------------------------
The Kinematic Brain's own local 6-axis stage (docs/PINOUT_STM32H745_
KINEMATIC_BRAIN.md section 3) has real, confirmed job semantics
(CONFIRMED by the project owner):

    X, Y1, Y2  - dual-Y gantry, the machine's own XY table
    Z          - Z height of that table/head
    E0         - NEMA stepper indexing the ATC (Automatic Tool Changer)
                 revolver/turret - a ROTARY axis, not a linear one, despite
                 sharing the same STEP/DIR/EN/TMC5160A interface as X/Y1/
                 Y2/Z (docs/PINOUT_STM32H745_KINEMATIC_BRAIN.md section 3
                 doesn't distinguish linear vs. rotary at the electrical
                 level - that distinction only matters to the motion-
                 planning application logic that doesn't exist yet)
    E1         - FUTURE, not yet installed: a conveyor belt's own NEMA
                 motor. Wired and pinned out today (same TMC5160A/STEP/
                 DIR/EN interface as every other axis) but with nothing
                 physically connected until that feature is built.

This local stage is reached over SPI1 (section 1 above) with
target_tier=SELF once CM4's own application speaks SPI (not yet - CM4's
application has no SPI1 driver; only its bootloader does). No
CAN ID allocation is needed for it (it's not on FDCAN1 at all - purely
local to this chip, actuated directly by CM7's own hardware timer pulse
generation per README.md section 5), but the SPI1 frame_type byte range
+0x10-+0x1F (application commands, same range docs/CANBUS_STM32G474.md
section 1 uses for the Robot Controller Board's own application layer) is
reserved for whatever this local-stage protocol ends up needing - not
designed further here.

-----------------------------------------------------------------------------
5. CROSS-REFERENCES
-----------------------------------------------------------------------------
- docs/CANBUS_STM32G474.md      - the full bootloader command table (every
  byte layout) that sections 1 and 3 above reuse - not duplicated here.
- docs/architecture.md sections 3-5 - the original design this document
  turns into full wire-level detail.
- docs/PINOUT_STM32H745_KINEMATIC_BRAIN.md - real MCU pins (SPI1, FDCAN1,
  the local stage's own TMC5160A/STEP/DIR/EN interface).
- src/mcu_stm32h757/CM4/boot/, CM7/boot/, Common/ipc_mailbox.h - the
  real, compiling implementation of sections 1-3.
=============================================================================
```
