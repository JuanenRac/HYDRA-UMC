# The silence of the brain, announced to the tool heads

**Off as shipped** (`HYDRA_ESTOP_MASTER_ANNOUNCE`, `docs/FIRMWARE_SWITCHES.md`). With the switch off the brain sends nothing on this identifier and a controller board passes nothing on, so the images do not change. Written and tested on the host with a model of the head; **it has never run on a board and it is not a certified safety function.**

## What it does

A tool head that follows the emergency stop (the `ESTOP_FOLLOW` feature of the URTC heads, see `docs/ESTOP_CAN.md`) goes back to its safe state when it stops hearing the master for its own silence, 100 ms by default or the 40 to 500 ms stored in the head. With this option the brain announces its own value and the head uses the **lower** of the two: an announcement can only make a head stop sooner, never wait longer than its own configuration.

The brain (`src/mcu_stm32h757/CM4/estop_announce.h`, called from `KinematicBrainCan.c`) sends one frame every `ESTOP_ANNOUNCE_PERIOD_MS` (50 ms) on the stack bus. Every controller board (`src/mcu_stm32g474/estop_announce.h`, called from `RobotControllerRelay.c`) programs a filter for the identifier and passes a frame on **unchanged** to its tool head on the downlink, as it does with the stop frame; it passes on only a frame that a head would take (right length, kind, origin, complement and range), and never inside the relay tunnel. The two copies of the header are identical (`tests/test_node_headers_parity.py`).

## Frame

Standard identifier `0x003` (`ESTOP_ANNOUNCE_CAN_ID`), 8 data bytes, the description the URTC heads implement:

| Byte | Meaning |
|---|---|
| 0 | `0x04` (announcement of the silence) |
| 1 | origin: `0x00`, the kinematic brain; a head ignores any other value |
| 2-3 | silence in milliseconds, little endian, `ESTOP_ANNOUNCE_SILENCE_MS` (100 by default; 0 gives the head its own value back; 40 to 500 otherwise) |
| 4-5 | sequence, little endian, counted by the sender for this identifier (the first frame carries 1) |
| 6 | byte 2 XOR `0xFF` |
| 7 | byte 3 XOR `0xFF` |

A head takes it only while it hears the heartbeat of the master (`0x001`), and only with a sequence newer than the last one taken. The origin byte is a claim, not a proof: the bus has no sender authentication, and a forged announcement can only make a head stop sooner, which any node can already do with a stop frame.

## Settings

`ESTOP_ANNOUNCE_SILENCE_MS` (100: equal to the head's own value, so by default the announcement changes nothing; a smaller value such as 50 makes the heads stop sooner) and `ESTOP_ANNOUNCE_PERIOD_MS` (50; the build refuses a period that is more than half the silence). Both are proposals until bench row 40 measures them.

## Conflict to decide before the switch is turned on

The identifier is `0x003`, the first one free after the stop (`0x001`) and the safety-zones frame (`0x002`, `HYDRA_ZONES_CAN_FILTER`), so the two switches can be on in the same build. The relay tunnel refuses to send it (the brain is the only sender), and a build that moves `ESTOP_ANNOUNCE_CAN_ID` back onto `0x001` or `0x002` is refused at compile time (`KinematicBrainCan.c`). The heads that listen to the frame have to use the same identifier (`spec/can_protocol.json` of URTC-COMMON). While the announcement is off, this is only a note.

## Pending

The bench test on a real controller board and head: bench row 40 of `docs/BENCH_TESTS.md`.
