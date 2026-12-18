# Emergency stop on the stack bus: identifier 0x001

Status: **firmware written and tested on the host; nothing in this page has run on a board.** The controller board and the kinematic brain
implement it (see Firmware below). `docs/bus_contract.json` (section `emergency_stop`) holds the numbers, `tools/estop_can.py` is the
reference of the frame and of the state machine, `tests/estop_vectors.json` holds the frames and the scenarios that the firmware reproduces
(`tests/test_estop_can.c` replays all of them against `estop_can.h`), and `tests/test_estop_contract.py` and
`tests/test_node_headers_parity.py` keep all of them consistent. This page is the one place where the contract is written; the other
repositories of the family link here instead of copying it.

This is **not a certified safety function.** It is an additional, fast, software path. It never replaces a hardware emergency stop
and no document of this repository may present it as one.

## Identifier and priority

- **0x001**, standard 11-bit identifier, classic data frame, 8 data bytes, no remote frame (the hardware filters already reject remote frames).
- CAN arbitration lets the lowest identifier win, so 0x001 beats every other frame of the family: the slot windows start at 0x600 and
  the tool head protocol starts at 0x095. 0x000 is left unused on purpose.
- It is one identifier for the whole stack, **not** inside a slot window (`slot_base + slot * 64 + offset`). The only slot message the
  stop adds is `ESTOP_STATE` (offset 0x1D, sent by a controller board), see below.
- It travels on STACK A (FDCAN1) and is forwarded unchanged by every controller board to its tool head on the Tier 2 downlink (FDCAN2).
  The forwarding is done in firmware, one frame in, one frame out, never inside the relay tunnel.
- At 1 Mbit/s a worst-case frame (8 data bytes, maximum stuffing, interframe space) is 135 bits, 0.135 ms. A stop waits at most for the
  frame already on the wire, so it reaches every node in under 0.3 ms whatever the bus load.

## Frame

| Byte | Field | Meaning |
|---|---|---|
| 0 | `kind` | `0x01` TRIP, `0x02` RELEASE, `0x03` ALIVE |
| 1 | `detail` | TRIP: reason. RELEASE: `0x00`. ALIVE: `0x00` not tripped, `0x01` tripped |
| 2 | `source` | `0x00` kinematic brain, `0x01`..`0x08` slot board, `0x10` CM5 bridge |
| 3 | `epoch` | counts stops (modulo 256): +1 each time the stack goes from running to tripped |
| 4-5 | `sequence` | 16 bits, little endian, +1 on every frame the sender transmits on 0x001 (modulo 65536) |
| 6 | `kind` complement | `kind` XOR `0xFF` |
| 7 | `detail` complement | `detail` XOR `0xFF` |

Reasons of a TRIP: `0x01` operator, `0x02` stop-all from the server, `0x03` hardware input, `0x04` safety zone, `0x05` host link lost,
`0x06` controller fault, `0x07` bus fault, `0x08` power loss, `0xFF` unspecified.

**Who may send what.** Any node may send a TRIP. Only the kinematic brain (source `0x00`) sends RELEASE and ALIVE.

**Authentication: none, on purpose.** CAN has no source address and 8 bytes leave no room for a MAC. More important, the direction that
matters is protected the other way round:

- A stop must never be refused. A forged or damaged frame can only cause a stop, which is the safe outcome. For that reason **any frame
  on 0x001 that is not a well-formed RELEASE or ALIVE is treated as a TRIP**, including a wrong length, a wrong complement, an unknown
  kind, an unknown reason, a RELEASE or ALIVE claiming a source other than the brain.
- The dangerous direction (ending a stop) is not decided by one frame: a RELEASE only moves a node to READY, never to running, and needs the
  conditions below. An attacker with access to the bus already controls every motor directly; keeping the bus inside the enclosure is the
  protection, not a signature on this frame.
- The complements catch a sender that is stuck or half-written. The 15-bit CAN CRC already covers line errors.

## Meaning and rules for a node

Two states: **LATCHED** (drivers off) and **READY** (drivers may be enabled by the normal enable command, which is still a separate action).

- **Power-up is LATCHED.** The brain also starts LATCHED and announces it (ALIVE tripped) until a person releases.
- **TRIP, a malformed frame, bus-off, or an ALIVE that says tripped: LATCHED at once**, drivers off, whatever the epoch or sequence. An
  ALIVE that says tripped recovers a TRIP the node never heard.
- **ALIVE not tripped** refreshes the liveness timer **only if its sequence is newer** (modular order). A sender that repeats the same
  sequence (frozen) does not keep the node alive.
- **RELEASE** is accepted only when all of these hold: the node is LATCHED; the epoch equals the epoch of the stop it knows (learned from a
  TRIP or an ALIVE); the sequence is newer than the last one it saw (a replayed RELEASE is ignored); and an ALIVE was received within the alive
  timeout (the master is really there). Then, and only then, the node becomes READY. It does **not** enable anything.
- **Loss of the master:** a READY node with no accepted ALIVE for the alive timeout becomes LATCHED. The bus coming back never releases anything.
- **Manual and acknowledged re-arm.** The brain sends RELEASE only after a person asked for it in an authenticated administrative action
  (Studio or the control apps, with confirmation), never on its own. Each controller board answers on `ESTOP_STATE`
  (`slot_base + 0x1D`, 4 bytes: state `0` LATCHED / `1` READY, epoch, last accepted sequence low and high). The brain repeats RELEASE
  every `release_repeat` ms; when every expected board reported READY it reports the release as done to the CM5; if one does not within
  `release_ack_timeout` ms it sends a TRIP again (back to LATCHED) and reports which board did not acknowledge. After a RELEASE a person
  still enables the drivers with the normal command.

### Timing (proposals; the firmware will read them from the configuration file)

| Name | Value (ms) | Meaning |
|---|---|---|
| `trip_repeat` | `5` | a TRIP is repeated at this period while the stack is tripped |
| `alive_period` | `20` | the brain sends ALIVE at this period (about 0.5 % of the bus) |
| `alive_timeout` | `100` | silence for this long latches a READY node (five periods: one lost frame never does) |
| `node_reaction_max` | `10` | from the stop frame received to the drivers disabled |
| `release_repeat` | `20` | period of the RELEASE repeats |
| `release_ack_timeout` | `500` | wait for the `ESTOP_STATE` of every board before the release is cancelled |

## Safe state of each node type

| Node | On TRIP, malformed frame, bus loss or silence of the master |
|---|---|
| Kinematic brain (H757) | stops generating setpoints, empties the motion queue, refuses motion until READY and an explicit enable, tells the CM5 over SPI, keeps repeating TRIP |
| Controller board (G474) | de-asserts the enable of every motor driver and stops the pulse generation (stop category 0), switches valves, pumps and other outputs off, forwards the frame to its tool head, reports `ESTOP_STATE` |
| Tool head (URTC) | heaters, laser, solder, spindle and ultrasonic outputs off, on a TRIP on 0x001 and also when the master falls silent. This is part of the contract (`emergency_stop.tool_head` of `bus_contract.json`): the head is part of the stop chain. The head firmware of URTC honours it with the feature `ESTOP_FOLLOW` (bit `0x80` of its command `0x1AE`), which is off by default and, once on, makes the head start latched, as every node does; see Tool heads below |
| CM5 / server | announces `SAFE_STOP` as in `GLOBAL_STOP.md` of HYDRA-UMC-SERVER; a stop-all from the server asks the brain to send a TRIP |

## Relation with the other stops

- **Hardware emergency stop (a physical chain that cuts the driver enable or power):** independent of this path and it outranks it. A
  hardware stop must also be visible to the brain, which then sends a TRIP with reason `0x03` so the rest of the stack follows. If the bus is
  down, the hardware chain still works; if the hardware chain is open, a RELEASE cannot make anything move.
- **Dead-man of a jog (control apps and server):** the operator's heartbeat only slows or stops one axis in the server and never outranks a
  stop; its expiry does not send a TRIP. ALIVE is a different thing: the liveness of the brain towards the nodes on the bus.
- **Tool head multi-node SAFE_STOP of URTC (identifier 0x402):** a stop inside the head bus of URTC. A head that honours 0x001 must treat it as
  at least as strong as that one. The two identifiers are not merged.

## Pending

These need a person to decide or hardware that does not exist yet; none is guessed here.

1. **Stop category per axis.** Decided: category 0 (drivers off at once) is the default for every axis, and an axis can be set to category 1
   (decelerate, then cut after a time limit) in `config/machine.cfg`; see Stop category and Physical input below. Still open: the motion layer
   that performs the deceleration does not exist in this firmware yet, and whether the boards have a holding brake output.
2. **Physical emergency stop input.** Decided and written (see Physical input below). Still open: the real wiring of the loop on the carrier, and
   the choice of the pin on the final board (the default is a free pin of the pinout; it is set in `config/machine.cfg`).
3. **Tool heads.** Decided: the URTC heads adopt it, and the head firmware has it behind the switch `ESTOP_FOLLOW`, off by default (see Firmware). Still open: the switch in the tools of URTC that write the head features, and the bench: row 32 of `docs/BENCH_TESTS.md` measures it on a real head. The announcement of the silence of the brain to the heads (`HYDRA_ESTOP_MASTER_ANNOUNCE`, off as shipped) is in `docs/ESTOP_ANNOUNCE.md`.
4. **Timing.** The values above are proposals; the bench rows 17, 18, 20 and 21 of `docs/BENCH_TESTS.md` measure them.
5. **The SPI command.** The brain has the calls that stop the stack and start a release (`KinematicBrainCan_EstopTrip`,
   `KinematicBrainCan_EstopRequestRelease`), but the SPI command that asks for them from the CM5 is not defined: it changes the protocol between
   the CM5 and the CM4 and goes with a coordinated update of both. Until then nothing but the firmware itself (a TRIP heard on the bus) stops the
   stack, and a release is only started by code.
6. **The bench.** None of the firmware below has run on a board: rows 17, 18, 20 and 21 of `docs/BENCH_TESTS.md` measure it.

## Firmware

- `estop_can.h` (the same file in `src/mcu_stm32g474/` and `src/mcu_stm32h757/CM4/`): the frame, the decision and the node state machine.
  `estop_brain.h` (CM4): what the master sends and when. Neither touches the hardware; `tests/test_estop_can.c` runs the vectors and a bus with
  a brain and several nodes (power-up, release, a stop, a release that one board does not confirm, a stop during a release, wrap of the clock).
- Controller board (`RobotControllerRelay.c`): the node starts LATCHED with the driver enable outputs forced off; a frame on 0x001 (accepted by
  the hardware filter) goes to the state machine, the outputs are forced off in the same pass when it is latched and the frame is passed on
  unchanged to the tool head on FDCAN2. A bus-off latches the node and restarts the controller; the silence of the master latches a READY node.
  `ESTOP_STATE` is sent on a change, after every RELEASE and every 100 ms. The normal enable command has to ask
  `RobotControllerRelay_RequestDriversEnable()`, which refuses while LATCHED.
- Kinematic brain (`KinematicBrainCan.c`): starts stopped and repeats TRIP; the STACK A task runs every millisecond (the slot queries wait at most
  20 ms and keep sending the stop frames while they wait).
- Tool heads (URTC): the head firmware follows 0x001 behind the switch `ESTOP_FOLLOW`, off by default. With it off the head behaves as before. With it on the head starts latched (critical error, outputs in the safe state), a TRIP or a malformed frame latches it at once, a RELEASE ends only a stop that the head took from this frame (a live master, the epoch of the stop, a newer sequence, and a new ALIVE after a bus-off), and `alive_timeout` without a new ALIVE latches it again with its own reason. The decisions are those of `estop_can.h`, written again in C in the head repository and replayed there against the frames and scenarios of the head protocol repository; the head repository is the one to read for the code. Nothing has run on a real head.

## Stop category per axis

`config/machine.cfg`, section `stop`: `default_category` (0 unless the file says otherwise) and `axis1_category` .. `axis6_category`.

- **Category 0** (the default of every axis): the driver enable of the axis is cut in the same pass in which the stop is known.
- **Category 1**: the axis is listed for the motion layer to decelerate, and its driver enable is cut after `ramp_max_ms` at the latest (a time
  limit that always ends in a cut, whatever the motion layer does).

`tools/machine_cfg.py generate` turns the file into `src/mcu_stm32g474/machine_config.h` (a test fails when the header is stale), so no tuned
value is written in the source. `estop_input.h` holds the policy (`StopPolicy_*`); `tests/test_estop_input.c` runs it on the host.

## Physical input

The controller board reads a normally closed emergency stop loop on one pin. The pin, the port and the level read while the loop is closed
(`healthy_level`) come from `config/machine.cfg`, section `estop_input`; the internal pull is the opposite of the healthy level, so a cut wire,
an opened contact or a failed pull reads as the stop level.

- **Fail safe at start:** the input starts tripped and clears only after the healthy level has stayed for `clear_debounce_ms`.
- **Debounce:** a stop is accepted after `trip_debounce_ms` (short), the return to healthy after `clear_debounce_ms` (long). A bounce restarts the time.
- **Joins the bus stop:** a tripped input latches the board through the same decision as a TRIP heard on the bus, whichever comes first, and
  sends a TRIP with reason `0x03` (hardware input) on STACK A and to the tool head, repeated every `trip_repeat_ms`. It shows in `ESTOP_STATE`
  as LATCHED.
- **A RELEASE cannot unlatch the board while the loop is open.** With the loop closed again, the usual acknowledged release applies.
- `enabled = 0` ignores the input (a board with no loop); the default is on, so a board without a loop or a jumper stays latched.

Nothing of this has run on a board; the debounce and the decision are checked on the host (`tests/test_estop_input.c`).

## Who sends the frames on the H757 board (two channels, off as it ships)

On the H757 board the CM7 owns FDCAN1, so the frames of this page (`TRIP`, `ALIVE`, `RELEASE`) are put on the stack bus by the CM7, with the decision about the stop kept by the CM4. The decision of the owner is that the CM7 emits them over **two channels** and that any failure of the mailbox keeps the stop (`src/mcu_stm32h757/Common/estop_link.h`, switch `HYDRA_CM4_MAILBOX_SERVER` for the CM4 half):

- **Mailbox channel.** Every 10 ms the CM7 asks the CM4 for its state (frame type `0x30` of the mailbox) and the CM4 answers (`0x31`) with a flag that says whether running is permitted, the number of the query it answers, a counter that moves on every answer, the reason of its last stop and the slots a release has to be confirmed by. Both frames are sealed by the mailbox and carry a check byte of their own.
- **Line channel.** A GPIO driven by the CM4 and read by the CM7: high means running is permitted, low (or not driven) means stopped. The pin comes from the netlist of the board and has no default (`HYDRA_ESTOP_LINE_CM4_PORT`, `HYDRA_ESTOP_LINE_CM4_PIN`, `HYDRA_ESTOP_LINE_CM4_CLOCK_ENABLE`).

The CM7 lets the stack run only while both channels permit it, the answer of the mailbox is fresh (40 ms, shorter than the 100 ms after which a board latches on the silence of the heartbeat), its counter moved, and the line agrees. Anything else stops the stack at once with a `TRIP`: a CM4 that does not answer (reason `CONTROLLER`), a damaged, frozen or replayed answer, a damaged command, a mailbox that cannot post, a line that is low while the mailbox says running (reason `HARDWARE`), or the CM4 itself saying stopped (its own reason). A stack stopped stays stopped: a release is started only after a person asked for it through the CM4 (frame type `0x33`, with the slot mask and its complement), both channels agree, and every expected board answers `READY` on `ESTOP_STATE`, exactly as in the rules above, and a release that failed is not repeated until a person asks again. A frame that cannot be sent leaves the boards to latch on the silence, which is the same stop. The CM4 starts stopped, stops on a `TRIP` command (`0x32`) or on any query or command of the stop that is not well formed, and takes the stop of the CM7.

A stop that the CM7 itself is asked for (the STOP button of the display, `docs/UI_STACK_H757.md`) enters through `EstopEmit_RequestTrip`: it latches the stop of the emitter at once, so the `TRIP` with the reason leaves in the next step without a poll of the CM4 in the way, a reason that is not known goes out as unspecified, a release in progress is cancelled, and the next query makes the CM4 take the stop too. Nothing in it waits or sends.

**The task of the CM7** (`src/mcu_stm32h757/CM7/EstopCm7.c`, switch `HYDRA_ESTOP_CM7`, off as it ships) runs the emitter above every other task, every millisecond:

- **Receive.** The stack-bus start-up stage adds two filters that send `0x001` and the `ESTOP_STATE` of the eight slots to RX FIFO1 of FDCAN1, which only the emitter reads. The gateway reads RX FIFO0, so an `ESTOP_STATE` is never taken as the answer of a request to a board, and never dropped while the gateway waits.
- **Mailbox.** The gateway and the emitter share it. While the gateway uses it the emitter does not ask (the freshness of the last answer decides, as with a lost answer), and the gateway refuses the two frame types of the question about the stop (`0x30`, `0x31`) when the host asks for them.
- **Transmit.** The gateway queues its frames with the interrupts off, because the emitter is a task of a higher priority that uses the same transmit FIFO.
- **Display.** With `HYDRA_UI_RUNTIME_CM7` on, the request of the STOP button is handed to the emitter on the next step.

The pin the CM7 reads the line on comes from the netlist and has no default (`HYDRA_ESTOP_LINE_CM7_PORT`, `HYDRA_ESTOP_LINE_CM7_PIN`, `HYDRA_ESTOP_LINE_CM7_CLOCK_ENABLE`); it has a pull-down. Without a stack bus the task does not start and nothing is sent, which the boards treat as a stop. A controller that goes bus-off is not restarted by this unit: it sends nothing more until a reset, and the stack stays stopped.

Open, and kept at the conservative value: the two pins of the line (a netlist fact), and the timing, which is checked on the bench (rows 51 and 55 of `docs/BENCH_TESTS.md`). Nothing of this has run on a board.

## Related

- `docs/bus_contract.json`, `tools/estop_can.py`, `tools/can_ids.py` (`ESTOP_STATE`), `tests/estop_vectors.json`, `tests/test_estop_contract.py`
- `docs/CANBUS_STM32G474.md`, `docs/CANBUS_STM32H745.md`, `docs/BENCH_TESTS.md`

## Safety status

HYDRA-UMC is designed with functional safety in mind, but it is not certified to ISO 13849-1 or any other functional safety standard, and none of its stop or protection functions may be relied on as a certified safety function.

## The frame of the safety-zones service on `0x004`

The safety-zones service has its own identifier, `0x004`, never `0x001` (whose layout is the one above). The brain has its **own filter** for it (decision of the owner), behind the build switch `HYDRA_ZONES_CAN_FILTER`, which ships **on** (a brain with no safety-zones service on the bus is never released; build with `-DHYDRA_ZONES_REQUIRED=0` for a cell that has none): it programs the identifier on FDCAN1, checks the frame and asks for a TRIP with the reason `0x04` (safety zone). The frame has 8 bytes: kind (`1` stop, `2` heartbeat), version `1`, sequence (16 bits, little endian), subject (16 bits), the number of zones breached and a CRC-8 (polynomial `0x07`, start `0`) of the first seven bytes.

* A stop request trips. **A damaged frame trips too** (wrong length, wrong version, wrong CRC): a damaged frame can only cause a stop, which is the safe outcome.
* A heartbeat refreshes the clock only when its sequence is **newer** than the last one (modulo 65536), so a replayed heartbeat cannot keep a dead service alive. When the heartbeats had started and stop for more than 1000 ms the brain trips once; the next heartbeat arms the check again, whatever its sequence: a service that started again counts from the start. The heartbeat is **required** (`HYDRA_ZONES_REQUIRED`, `1` by default): with the filter on, the brain stays stopped from the start until a heartbeat has come, and refuses a release while the last one is not fresh. With `HYDRA_ZONES_REQUIRED=0` nothing trips before the first heartbeat.
* A valid frame of a kind this version does not know is ignored; any other identifier is not this filter's business.

`tools/zones_frame.py` is the reference and `src/mcu_stm32h757/CM4/zones_frame.h` its C twin; `tests/test_zones_frame.py` and `tests/test_zones_frame.c` hold both to the same vectors (`tests/zones_frame_vectors.h`, written by `tools/gen_zones_vectors.py`), with the switch on and off. The frame is the one the CM5 bridge already translates on the bench (`tests/sim_hil_bench.py`); the brain no longer has to rely on the bridge for it. Nothing here has run on a board: the bench rows 17 and 20 are the check that remains.

The sender of this frame is the CAN path of HYDRA-UMC-SAFETY-ZONES (`can_estop.json`): its safe heartbeat leaves on `heartbeat_id`, which defaults to `0x004` (the same layout, CRC-8 included), and a configuration that still says `2` has to be changed to `4`, because `0x002` belongs to the announcement of the silence of the brain (`docs/ESTOP_ANNOUNCE.md`). The identifiers of the plan are `0x001` stop, `0x002` announcement, `0x003` reserved and closed to the relay tunnel, `0x004` safety zones; `tests/test_can_id_plan.py` keeps the headers, the references and these documents on that plan. Whether the bridge of the CM5 puts the frame on the physical bus is a bench question (row 17).
