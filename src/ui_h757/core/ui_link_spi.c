/* =============================================================================
 * HYDRA-UMC Firmware - src/ui_h757/core/ui_link_spi.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The cable between the exchange of the display with the Jetson and SPI3, behind HYDRA_UI_LINK_SPI (off by default); read ui_link_spi.h. Evidence: simulator.
 * ========================================================================== */
#include "ui_link_spi.h"

#if HYDRA_UI_LINK_SPI

#include <string.h>

void ui_link_spi_default_config(ui_link_spi_config_t *cfg)
{
    cfg->ready_known = UI_LINK_SPI_READY_KNOWN;
    cfg->max_attempts = UI_LINK_SPI_MAX_ATTEMPTS;
    cfg->ready_timeout_polls = UI_LINK_SPI_READY_TIMEOUT_POLLS;
    cfg->ready_poll_ms = UI_LINK_SPI_READY_POLL_MS;
    cfg->answer_wait_ms = UI_LINK_SPI_ANSWER_WAIT_MS;
}

int ui_link_spi_init(ui_link_spi_t *a, const ui_link_spi_config_t *cfg, const ui_link_spi_ops_t *ops, void *ctx)
{
    if (a == 0) {
        return 0;
    }
    memset(a, 0, sizeof *a); /* a unit that was not started answers -1 */
    if (cfg == 0 || ops == 0) {
        return 0;
    }
    if (cfg->ready_known > 1u || cfg->max_attempts < 1u || cfg->max_attempts > 10u || cfg->ready_timeout_polls < 1u || cfg->ready_timeout_polls > 100000u
        || cfg->ready_poll_ms > 100u || cfg->answer_wait_ms > 1000u) {
        return 0;
    }
    if (ops->acquire == 0 || ops->release == 0 || ops->send == 0 || ops->receive == 0 || (cfg->ready_known && ops->ready == 0)) {
        return 0;
    }
    a->cfg = *cfg;
    a->ops = *ops;
    a->ctx = ctx;
    return 1;
}

uint32_t ui_link_spi_answer_length(const uint8_t *window, uint32_t available)
{
    uint32_t declared;
    if (available < 6u || window[0] != UI_LINK_SYNC) {
        return 0;
    }
    declared = (uint32_t)window[4] | ((uint32_t)window[5] << 8);
    if (declared > UI_LINK_MAX_PAYLOAD || UI_LINK_FRAME_OVERHEAD + declared > available) {
        return 0;
    }
    return UI_LINK_FRAME_OVERHEAD + declared;
}

static void pause_for(ui_link_spi_t *a, uint32_t ms)
{
    if (a->ops.pause_ms != 0 && ms != 0u) {
        a->ops.pause_ms(a->ctx, ms);
    }
}

/* 1 when READY is high (at once when the line is not wired: the wait of the configuration is made instead); 0 when it never rose. */
static int wait_for_answer(ui_link_spi_t *a)
{
    uint32_t polls = 0;
    if (!a->cfg.ready_known) {
        pause_for(a, a->cfg.answer_wait_ms);
        return 1;
    }
    while (!a->ops.ready(a->ctx)) {
        polls++;
        if (polls >= a->cfg.ready_timeout_polls) {
            return 0;
        }
        pause_for(a, a->cfg.ready_poll_ms);
    }
    return 1;
}

int32_t ui_link_spi_transact(void *context, const uint8_t *request, uint32_t request_length, uint8_t *answer, uint32_t capacity, uint64_t now_ms)
{
    ui_link_spi_t *a = (ui_link_spi_t *)context;
    int32_t result = -1;
    uint16_t wanted;
    uint32_t attempt;
    (void)now_ms;
    if (a == 0 || a->ops.send == 0 || request == 0 || answer == 0 || request_length < UI_LINK_FRAME_OVERHEAD || request_length > UI_LINK_MAX_FRAME || capacity < UI_LINK_MAX_FRAME) {
        return -1;
    }
    wanted = (uint16_t)((uint32_t)request[2] | ((uint32_t)request[3] << 8));
    if (!a->ops.acquire(a->ctx)) {
        a->counters.line_busy++;
        return -1;
    }
    a->counters.exchanges++;
    for (attempt = 0; attempt < a->cfg.max_attempts && result < 0; attempt++) {
        uint32_t length;
        uint8_t kind = 0;
        uint16_t sequence = 0;
        const uint8_t *payload = 0;
        uint32_t payload_length = 0;
        if (attempt > 0u) {
            a->counters.retries++;
        }
        a->counters.transactions++;
        if (!a->ops.send(a->ctx, request, request_length)) {
            a->counters.spi_failures++;
            continue;
        }
        if (!wait_for_answer(a)) {
            a->counters.ready_timeouts++;
            break; /* the host never raised READY: no retry would help */
        }
        a->counters.transactions++;
        if (!a->ops.receive(a->ctx, a->window, UI_LINK_SPI_ANSWER_WINDOW)) {
            a->counters.spi_failures++;
            continue;
        }
        length = ui_link_spi_answer_length(a->window, UI_LINK_SPI_ANSWER_WINDOW);
        if (length == 0u) {
            a->counters.no_frame++;
            continue;
        }
        if (!ui_link_decode_frame(a->window, length, &kind, &sequence, &payload, &payload_length)) {
            a->counters.bad_crc++;
            continue;
        }
        if (sequence != wanted) {
            a->counters.wrong_sequence++;
            continue;
        }
        memcpy(answer, a->window, length);
        result = (int32_t)length;
    }
    a->ops.release(a->ctx);
    if (result < 0) {
        a->counters.gave_up++;
    } else {
        a->counters.answered++;
    }
    return result;
}

#endif /* HYDRA_UI_LINK_SPI */
