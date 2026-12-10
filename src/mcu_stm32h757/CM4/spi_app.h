/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM4/spi_app.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The SPI slave service of the APPLICATION of the CM4 (HAL-free, host-testable). Until now only the bootloader answered the SPI link; once the
 * application started, the CM5 had nobody to talk to. This file is the logic of that service; SpiApp.c is the driver (SPI1 in slave mode and one
 * task) and tests/test_spi_app.c runs it on the PC against the real state machine of the brain (estop_brain.h) with a CM5 played by the test.
 *
 * What it does with a received 128-byte frame (the wire format of docs/SPI_FRAME_INTEGRITY.md):
 *   - the seal is checked (spi_frame_crc.h): a damaged frame is dropped and counted, a repeated sequence is a retry and is not run twice, a
 *     frame without the seal is accepted unless the build asks for it (HYDRA_SPI_REQUIRE_CRC);
 *   - a frame of the tier SELF that is one of the commands of spi_system.h goes to SpiSys_Handle; every other frame (relay to the stack, to the
 *     CM7, update frames) is not answered by the application: an update starts in the bootloader, never here;
 *   - the answer of a command is sealed and waits for the NEXT transaction (SPI moves data only when the master clocks it), as in the bootloader.
 *
 * The SPI task never touches the emergency stop. It leaves requests (stop with a reason, release, slot scan) that the STACK A task takes, because
 * every call of KinematicBrainCan_Estop* is made from that task only; the STACK A task in turn hands over the state of the stop and the counters of
 * the bus, and the verdicts of a scan. Each of those fields has one writer. Bytes only, so a read in the middle of a write is harmless.
 *
 * Switches (0 by default, so the firmware does not start the service until a build asks for it): HYDRA_SPI_APP. It also needs HYDRA_SPI_SYSTEM
 * (telemetry and probe) and, for stop and release, HYDRA_SPI_STOP_COMMAND. HYDRA_SPI_ZONES_HEARTBEAT makes the application stop the stack when the
 * heartbeat of the safety-zones chain (type 0x26, sent by the CM5 only while the chain is healthy) stops coming, and with HYDRA_ZONES_REQUIRED (on by
 * default) keep it stopped until a fresh heartbeat is there, from the start and after every loss. HYDRA_SPI_HEALTH answers the health query (0x27 / 0x2A) with the last health
 * frame of each board, which the STACK A task copies here (SpiApp_PublishHealth); it needs HYDRA_SPI_SYSTEM and is read only. docs/SPI_SYSTEM.md is the contract.
 * ========================================================================== */
#ifndef HYDRA_UMC_SPI_APP_H
#define HYDRA_UMC_SPI_APP_H

#include <stdint.h>
#include <string.h>

#include "spi_frame_crc.h"
#include "spi_system.h"

#ifndef HYDRA_SPI_APP
#define HYDRA_SPI_APP 0
#endif
#ifndef HYDRA_SPI_REQUIRE_CRC
#define HYDRA_SPI_REQUIRE_CRC 0
#endif
/* The full slot scan (probe, replies, duplicate / misplaced / noisy verdicts: slot_scan_sweep.h) instead of the query of AXIS_STATUS that only tells present from
 * absent. Off by default: the window of each slot is 100 ms, so a scan takes about a second, during which the stop frames keep being sent but no other query runs. */
#ifndef HYDRA_SPI_SLOT_SCAN
#define HYDRA_SPI_SLOT_SCAN 0
#endif
#ifndef HYDRA_SPI_SLOT_SCAN_WINDOW_MS
#define HYDRA_SPI_SLOT_SCAN_WINDOW_MS 100u /* docs/bus_contract.json, slot_scan.timing_ms.scan_window: a proposal until the bench row 15 confirms it */
#endif

/* On by default in every build whose SPI link may act on the stack (HYDRA_SPI_STOP_COMMAND): without that switch a heartbeat is not even counted, so the
 * watch would hold the stack for ever. */
#ifndef HYDRA_SPI_ZONES_HEARTBEAT
#define HYDRA_SPI_ZONES_HEARTBEAT HYDRA_SPI_STOP_COMMAND
#endif
#ifndef HYDRA_SPI_ZONES_MAX_AGE_MS
#define HYDRA_SPI_ZONES_MAX_AGE_MS 1000u /* the oldest heartbeat that still counts; the safety-zones service sends one every 100 ms */
#endif
/* With a zones check built in, the heartbeat is REQUIRED (the default): the stack stays stopped, and no release ends the stop, until a heartbeat has come
 * and while the last one is not fresh. HYDRA_ZONES_REQUIRED=0 goes back to a watch that only starts with the first heartbeat. */
#ifndef HYDRA_ZONES_REQUIRED
#define HYDRA_ZONES_REQUIRED 1
#endif
#define SPI_APP_ZONES_REASON 0x04u /* ESTOP_REASON_SAFETY_ZONE of estop_can.h (tests/test_spi_app.py compares the two) */

#define SPI_APP_FRAME_SIZE 128u
#define SPI_APP_TARGET_SELF 0u
#define SPI_APP_FRAM_REQUEST  0x28u /* the F-RAM erase or self-test (fram_node.h, docs/FRAM_ERASE.md): 8 bytes, run by the STACK A task, answered with the next type */
#define SPI_APP_FRAM_RESPONSE 0x29u
#define SPI_APP_IDLE_TYPE 0xFFu /* the frame that goes out when there is nothing to say (the master ignores it) */

typedef struct {
    SpiSysConfig_t config;
    uint8_t require_crc;
    /* the sequence state of the link (spi_frame_crc.h) */
    uint8_t tx_seq;
    uint8_t rx_have_last;
    uint8_t rx_last;
    uint32_t crc_errors;
    uint32_t retries;
    uint32_t seq_gaps;
    uint32_t unsealed;
    uint32_t commands_run;
    uint32_t frames_ignored; /* sealed and fine, but not a command of this service */
    /* what goes out on the next transaction */
    uint8_t tx_wire[SPI_APP_FRAME_SIZE];
    /* written by the STACK A task, read here */
    volatile uint8_t estop_latched;
    volatile uint8_t can_tx_errors;
    volatile uint8_t can_rx_errors;
    volatile uint8_t link_ok;
    /* requests left by the SPI task for the STACK A task (one writer each side: set here, cleared by the Take functions) */
    volatile uint8_t trip_pending;
    volatile uint8_t trip_reason;
    volatile uint8_t release_pending;
    volatile uint8_t scan_pending;
    volatile uint8_t scan_id;
    /* the answer of a scan, written by the STACK A task */
    volatile uint8_t scan_done;
    volatile uint8_t scan_done_id;
    volatile uint8_t scan_verdicts[8];
    /* an F-RAM request left by the SPI task for the STACK A task, which owns the bus of the chip (one writer each side), and the answer it leaves back */
    volatile uint8_t fram_pending;
    uint8_t fram_request[8];
    volatile uint8_t fram_done;
    uint8_t fram_reply[8];
    /* the heartbeat of the safety-zones chain: the SPI task counts them, the STACK A task times them (it owns the clock) */
    volatile uint32_t zones_beat;
    uint32_t zones_beat_seen;
    uint32_t zones_last_ms;
    uint8_t zones_armed;
    /* the last health frame of each board, copied here by the STACK A task (the only writer) and read by the SPI task. A slot has a counter that is odd while
     * the STACK A task writes it, so the reader never answers with a half-written frame (see SpiApp_Snapshot). */
    volatile uint8_t health_gen[8];
    volatile uint8_t health_seen[8];
    volatile uint8_t health_age[8];
    volatile uint8_t health_frame[8][8];
} SpiApp_t;

static inline void SpiApp_SealIdle(SpiApp_t *app)
{
    memset(app->tx_wire, 0xFF, SPI_APP_FRAME_SIZE);
    app->tx_wire[0] = SPI_APP_TARGET_SELF;
    app->tx_wire[1] = 0u;
    app->tx_wire[2] = SPI_APP_IDLE_TYPE;
    app->tx_wire[3] = 0u;
    memset(&app->tx_wire[4], 0, 8);
    SpiWire_Seal(app->tx_wire, app->tx_seq++);
}

static inline void SpiApp_Init(SpiApp_t *app, const SpiSysConfig_t *config, uint8_t require_crc)
{
    memset(app, 0, sizeof *app);
    app->config = *config;
    app->require_crc = require_crc;
    app->link_ok = 1u;
    app->estop_latched = 1u; /* the brain starts latched (estop_brain.h) */
    SpiApp_SealIdle(app);
}

static inline void SpiApp_StageReply(SpiApp_t *app, uint8_t frame_type, const uint8_t *data, uint8_t dlc)
{
    memset(app->tx_wire, 0xFF, SPI_APP_FRAME_SIZE);
    app->tx_wire[0] = SPI_APP_TARGET_SELF;
    app->tx_wire[1] = 0u;
    app->tx_wire[2] = frame_type;
    app->tx_wire[3] = dlc;
    memset(&app->tx_wire[4], 0, 8);
    memcpy(&app->tx_wire[4], data, dlc > 8u ? 8u : dlc);
    SpiWire_Seal(app->tx_wire, app->tx_seq++);
}

static inline SpiSysSnapshot_t SpiApp_Snapshot(const SpiApp_t *app)
{
    SpiSysSnapshot_t snap;
    memset(&snap, 0, sizeof snap);
    snap.crc_errors = app->crc_errors;
    snap.retries = app->retries;
    snap.seq_gaps = app->seq_gaps;
    snap.can_tx_errors = app->can_tx_errors;
    snap.can_rx_errors = app->can_rx_errors;
    snap.state = SPI_SYS_STATE_APPLICATION;
    snap.link_ok = app->link_ok;
    snap.estop_latched = app->estop_latched;
    for (int slot = 0; slot < 8; slot++) snap.scan_verdicts[slot] = app->scan_verdicts[slot];
    for (int slot = 0; slot < 8; slot++) {
        /* up to three tries to read a slot between two writes; a slot still being written is reported as not heard yet, which is the safe reading */
        for (int attempt = 0; attempt < 3; attempt++) {
            const uint8_t before = app->health_gen[slot];
            if (before & 1u) continue;
            const uint8_t seen = app->health_seen[slot];
            const uint8_t age = app->health_age[slot];
            uint8_t frame[8];
            for (int index = 0; index < 8; index++) frame[index] = app->health_frame[slot][index];
            if (app->health_gen[slot] != before) continue;
            snap.health_seen[slot] = seen;
            snap.health_age[slot] = age;
            memcpy(snap.health[slot], frame, 8);
            break;
        }
    }
    return snap;
}

/* One frame received from the CM5. Returns 1 when it was a command that this service ran, 0 for everything else (damaged, a retry, refused for
 * the missing seal, not a command, a switch that is off). Call it after every transaction; then clock the next one out of tx_wire. */
static inline uint8_t SpiApp_OnReceive(SpiApp_t *app, const uint8_t rx_wire[SPI_APP_FRAME_SIZE])
{
    uint8_t seq = 0u;
    switch (SpiWire_Judge(rx_wire, app->rx_have_last, app->rx_last, &seq)) {
    case SPI_ACCEPT_BAD_CRC:
        app->crc_errors++;
        return 0u;
    case SPI_ACCEPT_DUPLICATE:
        app->retries++;
        return 0u;
    case SPI_ACCEPT_UNSEALED:
        app->unsealed++;
        if (app->require_crc) return 0u;
        break;
    default:
        if (app->rx_have_last && (uint8_t)(seq - app->rx_last) != 1u) app->seq_gaps++;
        app->rx_have_last = 1u;
        app->rx_last = seq;
        break;
    }
    const uint8_t tier = rx_wire[0];
    const uint8_t frame_type = rx_wire[2];
    uint8_t dlc = rx_wire[3];
    if (tier == SPI_APP_TARGET_SELF && frame_type == SPI_APP_FRAM_REQUEST) {
        /* not one of the commands of spi_system.h: the chip is the STACK A task's to touch, so the request is only left for it */
        if (!app->config.telemetry_enabled || dlc != 8u) {
            app->frames_ignored++;
            return 0u;
        }
        memcpy(app->fram_request, &rx_wire[4], 8);
        app->fram_done = 0u;
        app->fram_pending = 1u;
        app->commands_run++;
        return 1u;
    }
    if (tier != SPI_APP_TARGET_SELF || !SpiSys_IsCommand(frame_type) || dlc > 8u) {
        app->frames_ignored++;
        return 0u;
    }
    const SpiSysSnapshot_t snap = SpiApp_Snapshot(app);
    uint8_t reply_type = 0u, reply[8], reply_dlc = 0u;
    const SpiSysAction action = SpiSys_Handle(&app->config, &snap, frame_type, &rx_wire[4], dlc, &reply_type, reply, &reply_dlc);
    switch (action) {
    case SPI_SYS_ACT_REPLY:
        SpiApp_StageReply(app, reply_type, reply, reply_dlc);
        break;
    case SPI_SYS_ACT_TRIP:
        app->trip_reason = reply[0];
        app->trip_pending = 1u;
        app->release_pending = 0u; /* a stop asked for after a release that still waits wins: the STACK A task takes the stop first and would start that release after it */
        break;
    case SPI_SYS_ACT_REQUEST_RELEASE:
        app->release_pending = 1u;
        break;
    case SPI_SYS_ACT_START_SCAN:
        app->scan_id = reply[0];
        app->scan_done = 0u;
        app->scan_pending = 1u;
        break;
    case SPI_SYS_ACT_ZONES_HEARTBEAT:
        app->zones_beat = app->zones_beat + 1u;
        break;
    default:
        app->frames_ignored++;
        return 0u;
    }
    app->commands_run++;
    return 1u;
}

/* The SPI task calls this between transactions: a finished scan becomes the answer of the probe, a finished F-RAM request the answer of the request. */
static inline void SpiApp_Service(SpiApp_t *app)
{
    if (app->fram_done) {
        app->fram_done = 0u;
        SpiApp_StageReply(app, SPI_APP_FRAM_RESPONSE, app->fram_reply, 8u);
    }
    if (app->scan_done) {
        uint8_t answer_type, answer[8], answer_dlc;
        SpiSysSnapshot_t snap = SpiApp_Snapshot(app);
        SpiSys_ProbeAnswer(&snap, app->scan_done_id, &answer_type, answer, &answer_dlc);
        app->scan_done = 0u;
        SpiApp_StageReply(app, answer_type, answer, answer_dlc);
    }
}

/* The STACK A task side. Each Take returns 1 once per request. */
static inline uint8_t SpiApp_TakeTrip(SpiApp_t *app, uint8_t *reason)
{
    if (!app->trip_pending) return 0u;
    *reason = app->trip_reason;
    app->trip_pending = 0u;
    return 1u;
}

static inline uint8_t SpiApp_TakeRelease(SpiApp_t *app)
{
    if (!app->release_pending) return 0u;
    app->release_pending = 0u;
    return 1u;
}

static inline uint8_t SpiApp_TakeScan(SpiApp_t *app, uint8_t *scan_id)
{
    if (!app->scan_pending) return 0u;
    *scan_id = app->scan_id;
    app->scan_pending = 0u;
    return 1u;
}

/* The heartbeat watchdog, from the STACK A task with its clock in milliseconds: 1 when a heartbeat came before and none has come for more than max_age_ms,
 * once per loss (the watchdog is armed again by the next heartbeat). The caller stops the stack with SPI_APP_ZONES_REASON. Never 1 before the first heartbeat. */
static inline uint8_t SpiApp_ZonesTick(SpiApp_t *app, uint32_t now_ms, uint32_t max_age_ms)
{
    const uint32_t beat = app->zones_beat;
    if (beat != app->zones_beat_seen) {
        app->zones_beat_seen = beat;
        app->zones_last_ms = now_ms;
        app->zones_armed = 1u;
        return 0u;
    }
    if (!app->zones_armed) return 0u;
    if ((uint32_t)(now_ms - app->zones_last_ms) > max_age_ms) {
        app->zones_armed = 0u;
        return 1u;
    }
    return 0u;
}

/* 1 while the stack must be held stopped because the zones chain is required and has no fresh heartbeat: none came yet, it was lost, or it is too old.
 * The caller trips on every pass while this is 1, which also cancels a release in progress. Always 0 with HYDRA_ZONES_REQUIRED=0. */
static inline uint8_t SpiApp_ZonesHold(const SpiApp_t *app, uint32_t now_ms, uint32_t max_age_ms)
{
    if (!HYDRA_ZONES_REQUIRED) return 0u;
    if (!app->zones_armed) return 1u;
    return (uint8_t)((uint32_t)(now_ms - app->zones_last_ms) > max_age_ms ? 1u : 0u);
}

/* The STACK A task side of an F-RAM request: 1 once per request, with its 8 bytes. */
static inline uint8_t SpiApp_TakeFram(SpiApp_t *app, uint8_t request[8])
{
    if (!app->fram_pending) return 0u;
    memcpy(request, app->fram_request, 8);
    app->fram_pending = 0u;
    return 1u;
}

static inline void SpiApp_FramDone(SpiApp_t *app, const uint8_t reply[8])
{
    memcpy(app->fram_reply, reply, 8);
    app->fram_done = 1u;
}

static inline void SpiApp_ScanDone(SpiApp_t *app, uint8_t scan_id, const uint8_t verdicts[8])
{
    for (int slot = 0; slot < 8; slot++) app->scan_verdicts[slot] = verdicts[slot];
    app->scan_done_id = scan_id;
    app->scan_done = 1u;
}

/* The STACK A task hands over the last health frame of a slot (NULL while none has been heard) and its age in units of 100 ms. Called once per pass for each
 * slot, only when the build has HYDRA_SPI_HEALTH on. */
static inline void SpiApp_PublishHealth(SpiApp_t *app, uint8_t slot, const uint8_t frame[8], uint8_t age)
{
    if (slot >= 8u) return;
    app->health_gen[slot] = (uint8_t)(app->health_gen[slot] + 1u); /* odd: being written */
    app->health_seen[slot] = frame != NULL ? 1u : 0u;
    app->health_age[slot] = age;
    for (int index = 0; index < 8; index++) app->health_frame[slot][index] = frame != NULL ? frame[index] : 0u;
    app->health_gen[slot] = (uint8_t)(app->health_gen[slot] + 1u); /* even again */
}

static inline void SpiApp_PublishBrainState(SpiApp_t *app, uint8_t estop_latched, uint8_t can_tx_errors, uint8_t can_rx_errors, uint8_t link_ok)
{
    app->estop_latched = estop_latched;
    app->can_tx_errors = can_tx_errors;
    app->can_rx_errors = can_rx_errors;
    app->link_ok = link_ok;
}

#endif /* HYDRA_UMC_SPI_APP_H */
