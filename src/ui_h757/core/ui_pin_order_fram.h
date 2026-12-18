/* =============================================================================
 * HYDRA-UMC Firmware - src/ui_h757/core/ui_pin_order_fram.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The cell that keeps the greatest counter the order that resets the PIN was ever obeyed with (ui_pin_order.h), in the F-RAM of the brain, just below the two slots of the PIN
 * (ui_pin_fram.h). Two records of 12 bytes (a mark, the counter and a CRC-32) written in turn: a save goes over the record that does not hold the greatest counter, so a power cut
 * during a save leaves the older one. A record that is not whole is not read. With no whole record the counter is 0 only when at least one record is blank (all 0x00 or all 0xFF: never
 * written, or the F-RAM was erased); two records of rubbish are an error, and the order then obeys nothing. An erase of the whole F-RAM forgets the counter together with the PIN.
 * Header only, HAL-free. Nothing here has run on a board. Evidence: simulator.
 */
#ifndef UI_PIN_ORDER_FRAM_H
#define UI_PIN_ORDER_FRAM_H

#include <stdint.h>

#include "ui_pin_fram.h"
#include "ui_pin_order.h"

#define UI_PIN_ORDER_CELL_BYTES 12u
#define UI_PIN_ORDER_CELL_SLOTS 2u
#define UI_PIN_ORDER_FRAM_BASE (UI_PIN_FRAM_BASE - UI_PIN_ORDER_CELL_SLOTS * UI_PIN_ORDER_CELL_BYTES)
#define UI_PIN_ORDER_CELL_MARK 0x31434F50u /* "POC1" */

typedef struct {
    FramI2c_t *fram;
} ui_pin_order_fram_t;

static inline uint32_t ui_pin_order_cell_get(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void ui_pin_order_cell_put(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* Reads the two records. Returns 0 with `counter` set and, in `target`, the record the next save goes over; 1 when the chip cannot be read or both records are rubbish. */
static inline int ui_pin_order_cell_scan(ui_pin_order_fram_t *cell, uint32_t *counter, uint32_t *target)
{
    uint32_t best = 0u, best_slot = UI_PIN_ORDER_CELL_SLOTS, blank = 0u;
    for (uint32_t slot = 0; slot < UI_PIN_ORDER_CELL_SLOTS; slot++) {
        uint8_t record[UI_PIN_ORDER_CELL_BYTES];
        if (FramI2c_Read(cell->fram, UI_PIN_ORDER_FRAM_BASE + slot * UI_PIN_ORDER_CELL_BYTES, record, UI_PIN_ORDER_CELL_BYTES) != 0) return 1;
        uint32_t zeros = 0u, ones = 0u;
        for (uint32_t i = 0; i < UI_PIN_ORDER_CELL_BYTES; i++) {
            zeros += record[i] == 0x00u ? 1u : 0u;
            ones += record[i] == 0xFFu ? 1u : 0u;
        }
        if (zeros == UI_PIN_ORDER_CELL_BYTES || ones == UI_PIN_ORDER_CELL_BYTES) {
            blank++;
        } else if (ui_pin_order_cell_get(record) == UI_PIN_ORDER_CELL_MARK && ui_pin_order_cell_get(record + 8) == ui_crc32(record, 8u)) {
            const uint32_t value = ui_pin_order_cell_get(record + 4);
            if (best_slot == UI_PIN_ORDER_CELL_SLOTS || value > best) {
                best = value;
                best_slot = slot;
            }
        }
    }
    if (best_slot == UI_PIN_ORDER_CELL_SLOTS && blank == 0u) return 1;
    *counter = best;
    *target = best_slot == 0u ? 1u : 0u;
    return 0;
}

static inline int ui_pin_order_fram_load(void *context, uint32_t *counter)
{
    uint32_t target;
    return ui_pin_order_cell_scan((ui_pin_order_fram_t *)context, counter, &target);
}

/* FramI2c_Write reads back what it wrote, so a save that returns 0 is one the chip holds. A chip with two records of rubbish takes no save: the order stays refused. */
static inline int ui_pin_order_fram_save(void *context, uint32_t counter)
{
    ui_pin_order_fram_t *cell = (ui_pin_order_fram_t *)context;
    uint32_t held, target;
    if (ui_pin_order_cell_scan(cell, &held, &target) != 0) return 1;
    uint8_t record[UI_PIN_ORDER_CELL_BYTES];
    ui_pin_order_cell_put(record, UI_PIN_ORDER_CELL_MARK);
    ui_pin_order_cell_put(record + 4, counter);
    ui_pin_order_cell_put(record + 8, ui_crc32(record, 8u));
    return FramI2c_Write(cell->fram, UI_PIN_ORDER_FRAM_BASE + target * UI_PIN_ORDER_CELL_BYTES, record, UI_PIN_ORDER_CELL_BYTES);
}

static inline void ui_pin_order_fram_counter(ui_pin_order_counter_t *counter, ui_pin_order_fram_t *cell)
{
    counter->load = ui_pin_order_fram_load;
    counter->save = ui_pin_order_fram_save;
    counter->context = cell;
}

#endif /* UI_PIN_ORDER_FRAM_H */
