# The order that resets the operator PIN of the display

The display of the STM32H757 keeps the operator PIN only as a salted hash in the F-RAM (`src/ui_h757/core/ui_pin.c`). Forgetting it from afar is an order that the server signs, the Jetson carries and the display checks by itself. The rule and the bytes are the ones of `hydra_umc_sdk.operator_pin_order`; the shared cases are `tests/operator_pin_order_vectors.json`. Everything is off as it ships.

## The chain

1. An administrator calls `POST /api/admin/operator-pin/reset` on the server with a code of the one-time-password app of that account, the proof of a recent sign-in and `confirm: true`. The server signs the order with a key of 32 bytes it keeps in a file of its own and writes `order.json` to its spool folder.
2. The Jetson service (`tools/ui_jetson_service.py`, `[pin_order]` of `config/jetson_link.cfg`) carries it. It holds **no key**: it cannot make an order and it never carries one whose counter the display already obeyed. A file that is not exactly `op`, `counter` and `mac` is not carried.
3. The display (`src/ui_h757/core/ui_pin_order.c`, `config/pin_order.cfg`) asks every `poll_period_ms` with `PIN_ORDER_REQ`, which tells the greatest counter it ever obeyed. It checks the MAC, the operation and the counter itself and answers with `PIN_ORDER_RESULT`; the Jetson writes `result.json`, which the server shows in `GET /api/admin/operator-pin`.

## The frames

They are in `src/ui_h757/spec/jetson_link.json` with the types that do not collide with the boot exchange or with the status exchange: `PIN_ORDER_REQ` (0x12) and `PIN_ORDER_RESULT` (0x13) from the display, `PIN_ORDER` (0xA0, `op`, `counter`, `mac`) and `PIN_ORDER_NONE` (0xA1) from the Jetson. A frame whose CRC is wrong, whose sequence is not the one asked or whose payload has the wrong size decides nothing.

## When the display erases the PIN

Only for an order that passes every check, in this order: the order is switched on and the board holds a key (otherwise `disabled`), the operation is known and the counter is from 1 to 2^32 - 1 (otherwise `bad_order`), the MAC is right (otherwise `bad_mac`) and the counter is above the greatest one obeyed (otherwise `replay`). The counter is saved **before** the erase: a power cut between the two leaves the PIN and spends the order, and the server has to issue another. A counter that cannot be read, a counter that cannot be saved or an erase that fails answer `write_failed` and never leave a PIN that works half erased. Switched off, the display never asks and nothing about the order goes on the link.

## Settings

`config/pin_order.cfg`: `enabled` (0 as it ships), `poll_period_ms`, `result_attempts`. `config/jetson_link.cfg` `[pin_order]`: `enabled` (0 as it ships) and `spool_dir`. The key is not in a file of this repository: the board is given it at provisioning.

## Evidence

Simulator: `tests/test_ui_pin_order.py` runs the Python reference, the relay and the C twin (with the sanitizers) against the shared vectors and a Jetson double, and `src/ui_h757/test/ui_pin_order_test.c` is the C test. Nothing ran on a board or on a Jetson. Pending on the bench: the order on a real board with a real Jetson (the SPI slave endpoint of the Jetson and the provisioning of the key into the board are not written), and a power cut against the F-RAM cell that keeps the counter (`src/ui_h757/core/ui_pin_order_fram.h`: two records written in turn below the slots of the PIN; the task of the interface uses it when it is given a key).
