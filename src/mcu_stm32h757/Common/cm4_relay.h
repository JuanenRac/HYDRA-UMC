/* =============================================================================
 * HYDRA-UMC Kinematic Brain - the CM7 bootloader feeds the update of the CM4 (header-only, no HAL)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see repo root LICENSE
 * =============================================================================
 * On the H757 the CM7 owns the host link (SPI3) and the CM4 has no bus of its own: it takes its update from the mailbox between the cores (ipc_link.h). The bootloader of the CM7 is
 * the SPI master of the host (spi_boot_master_fsm.h); here the same state machine runs a second time with another staging: the pages of the CM4 image are turned into the frames of an
 * update (OFS_START_UPDATE, header chunks, data frames, signature chunks, OFS_END_UPDATE) and posted to the CM4 bootloader. The CM7 verifies and installs nothing: the CM4 bootloader
 * keeps its whole chain of trust (signature, CRC, hardware identifier, link address, vectors, stack pointer, anti-rollback) and answers each step. A downgrade is not possible this way
 * (the token is bound to a nonce of the CM4 that the host never sees): an older image is refused there, and SWD is the way back. Docs: docs/H757_CM4_UPDATE_PATH.md.
 *
 * The CM4 bootloader listens for 600 ms after its start and again after each command, so the CM7 asks it for its version first and keeps asking while it talks to the host. An update
 * that does not complete is closed with OFS_END_UPDATE, which the CM4 refuses; it then returns to its application by itself. Nothing here has run on a board.
 * ========================================================================== */
#ifndef HYDRA_UMC_CM4_RELAY_H
#define HYDRA_UMC_CM4_RELAY_H

#include "boot_protocol_ids.h" /* OFS_* and STATUS_* (the include path of the bootloader being built) */
#include "ipc_link.h"
#include "spi_boot_master_fsm.h"

#define CM4R_HW_ID           0x48374334UL /* THIS_HARDWARE_ID of CM4/boot/bootloader_common.h ("H7C4") */
#define CM4R_LINK_ADDRESS    0x08140000UL /* MAIN_APP_ADDR of the same header */
#define CM4R_TARGET_NAME     "H757-CM4"
#define CM4R_PAGE_BYTES      2048u        /* FLASH_PAGE_SIZE of the CM4: it acknowledges each page it writes */
#define CM4R_MAX_IMAGE_BYTES (HYDRA_MEM_FLASH_APP_CM4_LENGTH + SBM_IMAGE_OVERHEAD) /* the CM4 itself enforces its own, smaller, slot */

#define CM4R_HELLO_WAIT_MS   1500u        /* the CM4 may still be checking its application when the CM7 asks */
#define CM4R_PING_EVERY_MS   200u         /* well inside the 600 ms the CM4 listens after a command */
#define CM4R_POST_WAIT_MS    2000u
#define CM4R_ERASE_WAIT_MS   20000u       /* the erase of the staging slot */
#define CM4R_PAGE_WAIT_MS    3000u
#define CM4R_VERDICT_WAIT_MS 60000u       /* signature, erase of the application slot and copy */

typedef struct {
    const IpcOps *ipc;
    void *ipc_ctx;
    IpcMailbox_t *mailbox;
    const SbmOps *link;        /* only send, receive, ready and nonce are used: the SPI link to the host */
    void *link_ctx;
    uint8_t sequence;
    uint32_t last_post_ms;
    uint32_t image_bytes;      /* the image without its header and signature */
    uint32_t position;         /* bytes of the host's blob already passed on */
    uint32_t data_sent;        /* image bytes already passed on */
    uint32_t pages_acked;
    uint32_t crc;              /* running CRC-32 of the image bytes */
    uint8_t frame[8];
    uint8_t fill;
    uint8_t open;              /* the CM4 accepted the start and has not been told the end */
    uint8_t failed;            /* the CM4 reported an error or refused the image */
    uint8_t installed_ok;      /* the CM4 said STATUS_VERIFY_OK */
    uint16_t installed[3];
    uint16_t bootloader[3];
} Cm4Relay;

static inline void Cm4r_Note(Cm4Relay *r, const IpcMessage *m)
{
    if (m->frame_type != OFS_STATUS || m->dlc < 1u) return;
    if (m->payload[0] == STATUS_ERROR || m->payload[0] == STATUS_VERIFY_FAIL) r->failed = 1;
    if (m->payload[0] == STATUS_VERIFY_OK) r->installed_ok = 1;
}

/* Reads every answer that is waiting, so the CM4 never blocks on a full channel. */
static inline void Cm4r_Drain(Cm4Relay *r)
{
    IpcMessage m;
    for (uint32_t i = 0; i < 4u; i++) {
        if (Ipc_TakeResponse(r->ipc, r->ipc_ctx, r->mailbox, &m) != IPC_OK) break;
        Cm4r_Note(r, &m);
    }
}

static inline int Cm4r_Post(Cm4Relay *r, uint8_t type, const uint8_t *data, uint8_t dlc)
{
    const uint32_t start = r->ipc->tick_ms(r->ipc_ctx);
    for (;;) {
        Cm4r_Drain(r);
        if (Ipc_PostCommand(r->ipc, r->ipc_ctx, r->mailbox, &r->sequence, type, data, dlc) == IPC_OK) {
            r->last_post_ms = r->ipc->tick_ms(r->ipc_ctx);
            return 1;
        }
        if (r->ipc->tick_ms(r->ipc_ctx) - start > CM4R_POST_WAIT_MS) return 0;
    }
}

/* Waits for a frame of `type` (for OFS_STATUS: with `status` in its first byte); any other answer, heartbeats included, is read and passed over. 0 on a time-out or a refusal. */
static inline int Cm4r_Wait(Cm4Relay *r, uint8_t type, uint8_t status, uint32_t wait_ms, IpcMessage *out)
{
    const uint32_t start = r->ipc->tick_ms(r->ipc_ctx);
    while (r->ipc->tick_ms(r->ipc_ctx) - start < wait_ms) {
        r->ipc->refresh(r->ipc_ctx);
        if (Ipc_TakeResponse(r->ipc, r->ipc_ctx, r->mailbox, out) != IPC_OK) {
            if (r->failed) return 0;
            continue;
        }
        Cm4r_Note(r, out);
        if (out->frame_type == type && (type != OFS_STATUS || (out->dlc >= 1u && out->payload[0] == status))) return 1;
        if (r->failed) return 0;
    }
    return 0;
}

/* The installed version of the CM4 application and the version of its bootloader. 0 when no CM4 bootloader answers. */
static inline int Cm4r_Query(Cm4Relay *r)
{
    IpcMessage m;
    uint8_t which = 0;
    Cm4r_Drain(r);
    r->failed = 0;
    if (!Cm4r_Post(r, OFS_QUERY_VERSION, &which, 1) || !Cm4r_Wait(r, OFS_VERSION_RESPONSE, 0, CM4R_HELLO_WAIT_MS, &m) || m.dlc != 8u || m.payload[0] != 1u) return 0;
    r->installed[0] = (uint16_t)(((uint16_t)m.payload[5] << 8) | m.payload[6]);
    r->installed[1] = m.payload[7];
    which = 1;
    if (!Cm4r_Post(r, OFS_QUERY_VERSION, &which, 1) || !Cm4r_Wait(r, OFS_BOOTLOADER_VERSION, 0, CM4R_HELLO_WAIT_MS, &m) || m.dlc != 5u) return 0;
    for (uint32_t i = 0; i < 3u; i++) r->bootloader[i] = m.payload[i];
    r->installed[2] = (uint16_t)(((uint16_t)m.payload[3] << 8) | m.payload[4]);
    return 1;
}

/* Keeps the CM4 listening while the CM7 talks to the host. */
static inline void Cm4r_KeepListening(Cm4Relay *r)
{
    const uint8_t which = 0;
    Cm4r_Drain(r);
    if (!r->open && r->ipc->tick_ms(r->ipc_ctx) - r->last_post_ms >= CM4R_PING_EVERY_MS) (void)Cm4r_Post(r, OFS_QUERY_VERSION, &which, 1);
}

static int Cm4r_Send(void *ctx, const uint8_t *tx, uint32_t tx_len)
{
    Cm4Relay *r = (Cm4Relay *)ctx;
    Cm4r_KeepListening(r);
    return r->link->send(r->link_ctx, tx, tx_len);
}

static int Cm4r_Receive(void *ctx, uint8_t *rx, uint32_t rx_len)
{
    Cm4Relay *r = (Cm4Relay *)ctx;
    return r->link->receive(r->link_ctx, rx, rx_len);
}

static int Cm4r_Ready(void *ctx)
{
    Cm4Relay *r = (Cm4Relay *)ctx;
    Cm4r_KeepListening(r);
    return r->link->ready(r->link_ctx);
}

static void Cm4r_Nonce(void *ctx, uint8_t out[SBM_NONCE_BYTES])
{
    Cm4Relay *r = (Cm4Relay *)ctx;
    r->link->nonce(r->link_ctx, out);
}

/* Closes a session the CM4 still has open: an end with a CRC that cannot be the image's, which it refuses. Nothing is installed. */
static void Cm4r_Invalidate(void *ctx)
{
    Cm4Relay *r = (Cm4Relay *)ctx;
    const uint8_t end[8] = {0};
    if (r->open && !r->installed_ok) (void)Cm4r_Post(r, OFS_END_UPDATE, end, 8);
    r->open = 0;
}

static int Cm4r_Begin(void *ctx, uint32_t size)
{
    Cm4Relay *r = (Cm4Relay *)ctx;
    IpcMessage m;
    uint8_t start[8];
    r->image_bytes = size - SBM_IMAGE_OVERHEAD;
    r->position = r->data_sent = r->pages_acked = 0;
    r->crc = 0xFFFFFFFFu;
    r->fill = 0;
    r->failed = r->installed_ok = 0;
    for (uint32_t i = 0; i < 4u; i++) {
        start[i] = (uint8_t)(r->image_bytes >> (24u - 8u * i));
        start[4u + i] = (uint8_t)(CM4R_HW_ID >> (24u - 8u * i));
    }
    Cm4r_Drain(r);
    r->failed = 0;
    r->open = 1; /* from here on the CM4 may have a session: a failure closes it */
    if (!Cm4r_Post(r, OFS_START_UPDATE, start, 8)) return 0;
    return Cm4r_Wait(r, OFS_STATUS, STATUS_RECEIVING, CM4R_ERASE_WAIT_MS, &m);
}

/* One frame of eight bytes (or the last, shorter, one of the image) of the region that `at` says. */
static inline int Cm4r_Flush(Cm4Relay *r, uint8_t type)
{
    IpcMessage m;
    const uint8_t length = r->fill;
    r->fill = 0;
    if (!Cm4r_Post(r, type, r->frame, length)) return 0;
    if (type == OFS_DATA) {
        r->data_sent += length;
        if (r->data_sent / CM4R_PAGE_BYTES > r->pages_acked) {
            if (!Cm4r_Wait(r, OFS_PAGE_ACK, 0, CM4R_PAGE_WAIT_MS, &m)) return 0;
            const uint32_t page = ((uint32_t)m.payload[0] << 24) | ((uint32_t)m.payload[1] << 16) | ((uint32_t)m.payload[2] << 8) | m.payload[3];
            if (page != r->pages_acked) return 0;
            r->pages_acked++;
        }
    }
    return !r->failed;
}

static int Cm4r_Write(void *ctx, uint32_t offset, const uint8_t *data, uint32_t length)
{
    Cm4Relay *r = (Cm4Relay *)ctx;
    const uint32_t header_end = 64u;
    const uint32_t image_end = header_end + r->image_bytes;
    if (offset != r->position) return 0;
    for (uint32_t i = 0; i < length; i++) {
        const uint32_t at = r->position++;
        r->frame[r->fill++] = data[i];
        if (at >= header_end && at < image_end) {
            r->crc ^= data[i];
            for (int bit = 0; bit < 8; bit++) r->crc = (r->crc >> 1) ^ (0xEDB88320u & (0u - (r->crc & 1u)));
            if ((r->fill == 8u || r->position == image_end) && !Cm4r_Flush(r, OFS_DATA)) return 0;
        } else if (r->fill == 8u && !Cm4r_Flush(r, at < header_end ? OFS_IMAGE_HEADER : OFS_HMAC_CHUNK)) {
            return 0;
        }
    }
    return 1;
}

/* The verdict is the CM4's: the end of the update is posted and its answer awaited. 1 only for STATUS_VERIFY_OK (the CM4 then resets the chip). */
static int Cm4r_Verify(void *ctx, uint32_t size, const uint16_t version[3], const uint8_t nonce[SBM_NONCE_BYTES], const uint8_t *token, uint32_t token_length)
{
    Cm4Relay *r = (Cm4Relay *)ctx;
    IpcMessage m;
    const uint32_t crc = ~r->crc;
    uint8_t end[8];
    (void)size;
    (void)nonce;
    (void)token;
    (void)token_length;
    for (uint32_t i = 0; i < 4u; i++) end[i] = (uint8_t)(crc >> (24u - 8u * i));
    end[4] = (uint8_t)(version[0] >> 8);
    end[5] = (uint8_t)version[0];
    end[6] = (uint8_t)(version[1] >> 8);
    end[7] = (uint8_t)version[1];
    if (r->failed || !Cm4r_Post(r, OFS_END_UPDATE, end, 8)) return 0;
    r->open = 0; /* the end was said: nothing else to close */
    return Cm4r_Wait(r, OFS_STATUS, STATUS_VERIFY_OK, CM4R_VERDICT_WAIT_MS, &m);
}

static void Cm4r_MarkValid(void *ctx, const uint16_t version[3])
{
    (void)ctx;
    (void)version; /* the CM4 installed it before it said VERIFY_OK */
}

static const SbmOps CM4R_OPS = {Cm4r_Send, Cm4r_Receive, Cm4r_Ready, Cm4r_Nonce, Cm4r_Invalidate, Cm4r_Begin, Cm4r_Write, Cm4r_Verify, Cm4r_MarkValid};

/* One whole attempt to bring the CM4 an image from the host. `enabled` is the switch of the mode. The result is that of the state machine; with no CM4 bootloader answering it is
 * SBM_RESULT_FAILED and the host has not been asked. After SBM_RESULT_ACCEPTED the CM4 resets the chip. */
static inline SbmResult Cm4r_Attempt(Cm4Relay *r, SbmSession *session, int enabled, uint32_t ready_timeout_polls)
{
    SbmConfig config = {0};
    if (!enabled) return SBM_RESULT_DISABLED;
    r->open = r->failed = r->installed_ok = 0;
    if (!Cm4r_Query(r)) return SBM_RESULT_FAILED;
    config.enabled = 1;
    config.hw_id = CM4R_HW_ID;
    config.link_address = CM4R_LINK_ADDRESS;
    for (uint32_t i = 0; i < 3u; i++) {
        config.installed_version[i] = r->installed[i];
        config.bootloader_version[i] = r->bootloader[i];
    }
    config.target = CM4R_TARGET_NAME;
    config.max_image_bytes = CM4R_MAX_IMAGE_BYTES;
    config.ready_timeout_polls = ready_timeout_polls;
    const SbmResult result = Sbm_Receive(session, &config, &CM4R_OPS, r);
    /* finish the handshake of the last frame, so that the mailbox is left free */
    const uint32_t start = r->ipc->tick_ms(r->ipc_ctx);
    while ((r->ipc->sem_taken(r->ipc_ctx, IPC_HSEM_CMD_ID) || r->ipc->sem_taken(r->ipc_ctx, IPC_HSEM_CMD_DONE_ID)) && r->ipc->tick_ms(r->ipc_ctx) - start < CM4R_PING_EVERY_MS) {
        r->ipc->refresh(r->ipc_ctx);
        Cm4r_Drain(r);
    }
    return result;
}

#endif /* HYDRA_UMC_CM4_RELAY_H */
