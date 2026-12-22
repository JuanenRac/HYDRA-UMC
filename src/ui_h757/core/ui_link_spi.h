/* =============================================================================
 * HYDRA-UMC Firmware - src/ui_h757/core/ui_link_spi.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The cable between one exchange of the display with the Jetson (ui_link_transact_t of ui_link.h: a request frame of up to 270 bytes in, an answer frame out) and the SPI3 of
 * the H757 board, which is the master of the link. No HAL and no malloc: the line is reached only through ui_link_spi_ops_t, so the host test runs the whole logic against a double.
 *
 * Every exchange is TWO transactions with the READY line of the host between them, the same shape as the boot exchange (docs/SPI_BOOT_MASTER.md): the request goes out in the first
 * one (what comes back on MISO is nothing), the host raises READY when its answer is ready, and a second transaction clocks a window of UI_LINK_SPI_ANSWER_WINDOW idle bytes in which
 * the answer starts at the first byte, the length field of its header saying how long the frame is. A frame that is damaged, belongs to another request or never starts, a failed
 * transaction, are tried again a bounded number of times (the same request, the same sequence: the requests of the interface are idempotent); a READY that never rises ends the
 * exchange at once, as no retry would help. The line is shared with the host link of the gateway, so the exchange asks for it first (`acquire`) and gives it back (`release`).
 *
 * Off by default: with HYDRA_UI_LINK_SPI 0 (as it ships) ui_link_spi.c compiles to an empty unit. The wire format is DEFINED IN THE SIMULATOR (docs/UI_LINK_SPI.md): nothing here has
 * run on a board or against a Jetson, and the READY pin, the speed and the Jetson side of the endpoint are still to be fixed. Evidence: simulator.
 * ========================================================================== */
#ifndef HYDRA_UMC_UI_LINK_SPI_H
#define HYDRA_UMC_UI_LINK_SPI_H

#include <stdint.h>

#include "ui_link.h"

#ifndef HYDRA_UI_LINK_SPI
#define HYDRA_UI_LINK_SPI 0
#endif

/* The window of the second transaction: as long as the longest frame of the link. */
#define UI_LINK_SPI_ANSWER_WINDOW UI_LINK_MAX_FRAME

/* The starting values (config/ui_link_spi.cfg keeps the same ones; a test keeps the two equal). Starting values for the bench, not measurements. */
#define UI_LINK_SPI_READY_KNOWN 0u
#define UI_LINK_SPI_MAX_ATTEMPTS 3u
#define UI_LINK_SPI_READY_TIMEOUT_POLLS 200u
#define UI_LINK_SPI_READY_POLL_MS 1u
#define UI_LINK_SPI_ANSWER_WAIT_MS 5u

#if HYDRA_UI_LINK_SPI

typedef struct {
    /* the line is free for an exchange (the host link of the gateway is between two transactions): 1 and it is ours until `release`; 0 and nothing is touched */
    int (*acquire)(void *ctx);
    void (*release)(void *ctx);
    /* first transaction: clock `length` bytes out and discard what comes in. 1 when the peripheral worked */
    int (*send)(void *ctx, const uint8_t *tx, uint32_t length);
    /* second transaction: clock `length` idle bytes and read what the host shifts out into `rx`. 1 when the peripheral worked */
    int (*receive)(void *ctx, uint8_t *rx, uint32_t length);
    int (*ready)(void *ctx);                    /* the READY line of the host: 1 when high; not called while ready_known is 0 */
    void (*pause_ms)(void *ctx, uint32_t ms);   /* may be 0: then the adapter does not wait between two reads of READY */
} ui_link_spi_ops_t;

typedef struct {
    uint8_t ready_known;              /* 1 when the READY line is wired and `ready` can be read */
    uint8_t max_attempts;             /* tries of one exchange, the first included (1..10) */
    uint32_t ready_timeout_polls;     /* reads of READY before the exchange gives up (1..100000) */
    uint32_t ready_poll_ms;           /* pause between two reads (0..100) */
    uint32_t answer_wait_ms;          /* with no READY line: the wait after the request before the answer window is clocked (0..1000) */
} ui_link_spi_config_t;

typedef struct {
    uint32_t exchanges;               /* calls of ui_link_spi_transact that reached the line */
    uint32_t transactions;            /* SPI transactions started */
    uint32_t answered;                /* exchanges that returned a frame */
    uint32_t retries;                 /* tries after the first */
    uint32_t line_busy;               /* exchanges refused because the line was not free */
    uint32_t ready_timeouts;
    uint32_t spi_failures;
    uint32_t no_frame;                /* windows that held no frame */
    uint32_t bad_crc;                 /* frames whose CRC or shape was wrong */
    uint32_t wrong_sequence;          /* frames that answered another request */
    uint32_t gave_up;                 /* exchanges that returned -1 after reaching the line */
} ui_link_spi_counters_t;

typedef struct {
    ui_link_spi_config_t cfg;
    ui_link_spi_ops_t ops;
    void *ctx;
    ui_link_spi_counters_t counters;
    uint8_t window[UI_LINK_SPI_ANSWER_WINDOW];
} ui_link_spi_t;

/* The starting configuration of this file. */
void ui_link_spi_default_config(ui_link_spi_config_t *cfg);

/* 1 when the numbers can work and the line operations are given (`pause_ms` may be 0); on 0 nothing was stored and ui_link_spi_transact answers -1. */
int ui_link_spi_init(ui_link_spi_t *a, const ui_link_spi_config_t *cfg, const ui_link_spi_ops_t *ops, void *ctx);

/* A ui_link_transact_t: pass `a` as the context of ui_link_init. Returns the length of the answer frame written to `answer`, or -1 when no whole right answer came back. */
int32_t ui_link_spi_transact(void *context, const uint8_t *request, uint32_t request_length, uint8_t *answer, uint32_t capacity, uint64_t now_ms);

/* The length of the frame that starts a window, or 0 when the window does not start with one (too short, no sync byte, a length no frame can have, or a frame that would not fit). */
uint32_t ui_link_spi_answer_length(const uint8_t *window, uint32_t available);

#endif /* HYDRA_UI_LINK_SPI */

#endif /* HYDRA_UMC_UI_LINK_SPI_H */
