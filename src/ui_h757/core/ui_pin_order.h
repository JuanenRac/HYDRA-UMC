/* =============================================================================
 * HYDRA-UMC Firmware - src/ui_h757/core/ui_pin_order.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The order that resets the operator PIN, on the side of the H757, in C: the twin of PinOrderMaster in tools/ui_pin_order.py (src/ui_h757/spec/jetson_link.json defines the frames,
 * docs/OPERATOR_PIN_ORDER.md the rule). While it is switched on it asks the Jetson every period whether an order waits, checks the order ITSELF (HMAC-SHA256 with a key of 32 bytes the
 * caller gives, a counter above the greatest one ever obeyed) and only then erases the PIN store (ui_pin.h). The counter is saved BEFORE the erase: a power cut between the two leaves the
 * PIN and spends the order. Switched off, with no key, with a counter that cannot be read or saved, nothing is ever erased. No HAL and no malloc; the time comes in with every call.
 * Nothing here has run on a board or against a Jetson. Evidence: simulator (tests/test_ui_pin_order.py runs this file against the Python reference).
 */
#ifndef UI_PIN_ORDER_H
#define UI_PIN_ORDER_H

#include <stdint.h>

#include "ui_link.h"
#include "ui_pin.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_PIN_ORDER_T_REQ 0x12u
#define UI_PIN_ORDER_T_RESULT 0x13u
#define UI_PIN_ORDER_T_ORDER 0xA0u
#define UI_PIN_ORDER_T_NONE 0xA1u
#define UI_PIN_ORDER_KEY_BYTES 32u
#define UI_PIN_ORDER_MAC_BYTES 32u
#define UI_PIN_ORDER_OP_RESET 1u
#define UI_PIN_ORDER_ATTEMPTS_MAX 5u

typedef enum {
    UI_PIN_ORDER_APPLIED = 0,
    UI_PIN_ORDER_BAD_MAC,
    UI_PIN_ORDER_REPLAY,
    UI_PIN_ORDER_WRITE_FAILED,
    UI_PIN_ORDER_DISABLED,
    UI_PIN_ORDER_BAD_ORDER
} ui_pin_order_result_t;

/* The cell that keeps the greatest counter ever obeyed (the F-RAM of the brain): both return 0 on success. */
typedef struct {
    int (*load)(void *context, uint32_t *counter);
    int (*save)(void *context, uint32_t counter);
    void *context;
} ui_pin_order_counter_t;

typedef struct {
    ui_link_transact_t transact;
    void *context;
    ui_pin_store_t *store;           /* the PIN store the order erases */
    ui_pin_order_counter_t counter;
    const uint8_t *key;              /* UI_PIN_ORDER_KEY_BYTES bytes, or 0 when the board holds none */
    uint32_t period_ms;
    uint32_t attempts;               /* of sending the result, 1 to UI_PIN_ORDER_ATTEMPTS_MAX */
    uint8_t enabled;
    /* state */
    uint16_t sequence;
    int64_t last_poll;
    /* results */
    uint32_t applied;
    uint32_t refused;
    uint32_t transactions;
    int32_t last_result;             /* a ui_pin_order_result_t, or -1 before the first order */
} ui_pin_order_t;

void ui_pin_order_init(ui_pin_order_t *m, ui_link_transact_t transact, void *context, ui_pin_store_t *store, const ui_pin_order_counter_t *counter, const uint8_t *key,
                       uint8_t enabled, uint32_t period_ms, uint32_t attempts);

/* Runs what is due at this time. Returns the result of an order that arrived, or -1 when nothing was decided. Nothing goes on the link while the order is off. */
int32_t ui_pin_order_step(ui_pin_order_t *m, uint64_t now_ms);

/* The rule alone, public for the tests: the result code for an order given the greatest counter obeyed. */
ui_pin_order_result_t ui_pin_order_check(const uint8_t *key, uint8_t enabled, uint32_t last_counter, uint8_t op, uint32_t counter, const uint8_t *mac);

/* The MAC of an order, public for the tests (the same bytes as order_mac in tools/ui_pin_order.py). */
void ui_pin_order_mac(const uint8_t *key, uint8_t op, uint32_t counter, uint8_t out[UI_PIN_ORDER_MAC_BYTES]);

#ifdef __cplusplus
}
#endif

#endif /* UI_PIN_ORDER_H */
