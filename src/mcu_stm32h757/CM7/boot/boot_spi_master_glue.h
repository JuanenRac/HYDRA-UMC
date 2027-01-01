// =============================================================================
// HYDRA-UMC Kinematic Brain Bootloader (CM7) - boot_spi_master_glue.h: the staging and the verification of the SPI master mode
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see repo root LICENSE
//
// A text include of bootloader_protocol.c (after the handlers of the update, under HYDRA_BOOT_SPI_MASTER), because it works on the static state of that file. It fills the callbacks of SbmOps
// (Common/spi_boot_master_fsm.h) that are not the peripheral: the image that comes over SPI is fed to the SAME handlers a CAN update uses, so the staging area, the page buffer, the CRC, the
// signature chunks, the header, the downgrade token and the verdict are those of the CAN update, whole, and a signature, a downgrade rule, a hardware identifier or a minimum bootloader is never
// weaker over SPI than over CAN. The image of the host is header (64 bytes), image, signature (64 bytes): the header goes in as eight header chunks, the image as data frames of up to eight bytes, the
// signature as eight signature chunks, and a downgrade token (when the host has one) as eight token chunks; then END_UPDATE. HandleEndUpdate installs the image and resets the chip when the verdict is
// good, so `verify` below only ever returns when the image was NOT installed. While an attempt runs the answers of the handlers (status and page acknowledgements for the CM4 to relay) are not posted:
// nobody waits for them. Not run on a board.
// =============================================================================
#ifndef BOOT_SPI_MASTER_GLUE_H
#define BOOT_SPI_MASTER_GLUE_H

#if HYDRA_BOOT_SPI_MASTER

#include "spi_boot_master_fsm.h"

#define BSM_TARGET_NAME "H757-CM7"

static struct {
    uint32_t image_bytes;               // the image without its header and signature: what START_UPDATE announces
    uint32_t position;                  // bytes of the host's blob handed to the handlers so far
    uint8_t frame[8];
    uint8_t fill;
    uint8_t nonce[IMAGE_NONCE_SIZE];    // the one HELLO announced; a downgrade token is made for it
} g_bsm;

static void BsmNonce(void *ctx, uint8_t out[SBM_NONCE_BYTES]) {
    (void)ctx;
    MakeSessionNonce(g_bsm.nonce);
    memcpy(out, g_bsm.nonce, SBM_NONCE_BYTES);
}

static void BsmInvalidate(void *ctx) {
    (void)ctx;
    update_in_progress = 0; // nothing that was staged is believed any more; the next START_UPDATE erases it
    g_bsm.position = 0;
    g_bsm.fill = 0;
}

static int BsmBegin(void *ctx, uint32_t size) {
    (void)ctx;
    uint8_t start[8];
    g_bsm.image_bytes = size - SBM_IMAGE_OVERHEAD;
    g_bsm.position = 0;
    g_bsm.fill = 0;
    start[0] = (uint8_t)(g_bsm.image_bytes >> 24); start[1] = (uint8_t)(g_bsm.image_bytes >> 16);
    start[2] = (uint8_t)(g_bsm.image_bytes >> 8);  start[3] = (uint8_t)(g_bsm.image_bytes);
    start[4] = (uint8_t)(THIS_HARDWARE_ID >> 24); start[5] = (uint8_t)(THIS_HARDWARE_ID >> 16);
    start[6] = (uint8_t)(THIS_HARDWARE_ID >> 8);  start[7] = (uint8_t)(THIS_HARDWARE_ID);
    if (!HandleStartUpdate(start)) return 0;
    memcpy(update_nonce, g_bsm.nonce, IMAGE_NONCE_SIZE); // HandleStartUpdate drew a nonce of its own: the one the host was told is the one that counts
    return 1;
}

// Hands the bytes of the blob to the handlers, in order, by region: header chunks, data frames, signature chunks.
static int BsmWrite(void *ctx, uint32_t offset, const uint8_t *data, uint32_t length) {
    (void)ctx;
    if (offset != g_bsm.position) return 0; // the pages arrive in order; anything else is a bug of the machine
    const uint32_t image_end = (uint32_t)IMAGE_HEADER_SIZE + g_bsm.image_bytes;
    for (uint32_t i = 0; i < length; i++) {
        const uint32_t at = g_bsm.position;
        g_bsm.frame[g_bsm.fill++] = data[i];
        g_bsm.position++;
        if (at < IMAGE_HEADER_SIZE) {
            if (g_bsm.fill == 8U) {
                HandleImageHeaderChunk(g_bsm.frame);
                g_bsm.fill = 0;
            }
        } else if (at < image_end) {
            if (g_bsm.fill == 8U || g_bsm.position == image_end) {
                HandleData(g_bsm.frame, g_bsm.fill);
                g_bsm.fill = 0;
                if (update_failed) return 0;
            }
        } else if (g_bsm.fill == 8U) {
            HandleHmacChunk(g_bsm.frame);
            g_bsm.fill = 0;
        }
    }
    return 1;
}

static int BsmVerify(void *ctx, uint32_t size, const uint16_t version[3], const uint8_t nonce[SBM_NONCE_BYTES], const uint8_t *token, uint32_t token_length) {
    (void)ctx;
    (void)size;
    (void)nonce;
    if (token_length == IMAGE_SIGNATURE_SIZE) {
        uint8_t chunk[8];
        for (uint32_t i = 0; i < UPDATE_TOKEN_CHUNKS; i++) {
            memcpy(chunk, token + 8U * i, 8);
            HandleDowngradeTokenChunk(chunk);
        }
    }
    const uint32_t crc = CRC32_Finalize(update_running_crc); // the CRC of the image is checked against the one of the signed header by the verdict itself
    uint8_t end[8];
    end[0] = (uint8_t)(crc >> 24); end[1] = (uint8_t)(crc >> 16); end[2] = (uint8_t)(crc >> 8); end[3] = (uint8_t)(crc);
    end[4] = (uint8_t)(version[0] >> 8); end[5] = (uint8_t)version[0];
    end[6] = (uint8_t)(version[1] >> 8); end[7] = (uint8_t)version[1];
    HandleEndUpdate(end); // a good verdict installs the image and resets the chip: control does not come back
    return 0;
}

static void BsmMarkValid(void *ctx, const uint16_t version[3]) {
    (void)ctx;
    (void)version; // never reached: the installation and the reset are inside HandleEndUpdate
}

static const SbmOps BSM_OPS = {BootSpiMaster_Send, BootSpiMaster_Receive, BootSpiMaster_Ready, BsmNonce, BsmInvalidate, BsmBegin, BsmWrite, BsmVerify, BsmMarkValid};
static SbmSession g_bsm_session;

uint8_t BootSpiMaster_Attempt(void) {
    SbmConfig config;
    FirmwareMetadata_t meta;
    memset(&config, 0, sizeof config);
    config.enabled = HYDRA_BOOT_SPI_MASTER;
    config.hw_id = THIS_HARDWARE_ID;
    config.link_address = MAIN_APP_ADDR;
    config.bootloader_version[0] = BOOTLOADER_VERSION_MAJOR;
    config.bootloader_version[1] = BOOTLOADER_VERSION_MINOR;
    config.bootloader_version[2] = BOOTLOADER_VERSION_PATCH;
    config.target = BSM_TARGET_NAME;
    config.max_image_bytes = (uint32_t)APP_MAX_SIZE + SBM_IMAGE_OVERHEAD;
    config.ready_timeout_polls = BootSpiMaster_Cfg()->ready_timeout_polls;
    if (Metadata_Read(&meta) && (meta.state == META_STATE_APP_VALID || meta.state == META_STATE_COPY_PENDING)) {
        config.installed_version[0] = (uint16_t)meta.version_major;
        config.installed_version[1] = (uint16_t)meta.version_minor;
        config.installed_version[2] = METADATA_PATCH(meta);
        config.token_wanted = 1; // an image older than the installed one needs the signed downgrade token; the host answers with an empty one when it has none
    }
    bsm_quiet = 1;
    const SbmResult result = Sbm_Receive(&g_bsm_session, &config, &BSM_OPS, 0);
    bsm_quiet = 0;
    return (uint8_t)result;
}

#if HYDRA_OWNER_HOST_SPI == HYDRA_OWNER_CM7
#include "cm4_relay.h"

// The same attempt for the CM4, which has no bus: its image goes on to its bootloader through the mailbox (cm4_relay.h). An accepted image resets the chip from the CM4's side.
uint8_t BootSpiMaster_AttemptCm4(void) {
    static Cm4Relay relay;
    relay.ipc = &IPC_HAL_OPS;
    relay.mailbox = IPC_MAILBOX;
    relay.link = &BSM_OPS;
    const SbmResult result = Cm4r_Attempt(&relay, &g_bsm_session, HYDRA_BOOT_SPI_MASTER, BootSpiMaster_Cfg()->ready_timeout_polls);
    if (result == SBM_RESULT_ACCEPTED) {
        const uint32_t since = HAL_GetTick();
        while (HAL_GetTick() - since < 1000u) HAL_IWDG_Refresh(&hiwdg); // the CM4 resets the chip: do not start another exchange in the middle of it
    }
    return (uint8_t)result;
}
#endif

#endif // HYDRA_BOOT_SPI_MASTER

#endif // BOOT_SPI_MASTER_GLUE_H
