// =============================================================================
// HYDRA-UMC Kinematic Brain Bootloader (CM7) - mailbox-relayed protocol
// handlers, application validation, and jump
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see repo root LICENSE
//
// Ported from URTC's own proven bootloader_protocol.c via HYDRA-UMC's own
// G474 port. The one real structural difference: every OTHER bootloader in
// this project owns a physical bus (FDCAN1, or SPI1 on CM4) it sends/
// receives frames on directly. This core owns neither - IPC_SendResponse()
// below is the only "transmit" primitive, and it writes into the shared
// mailbox (../../Common/ipc_mailbox.h) instead of a peripheral FIFO, for
// CM4's own gateway loop to relay onward over whichever bus the original
// request actually arrived on (SPI1 from the CM5, in every case that
// reaches this core at all - see docs/architecture.md section 3).
// =============================================================================
#include "stm32h7xx_hal.h"
#include <string.h>
#include "bootloader_common.h"
#include "bootloader_protocol.h"
#include "bootloader_crypto.h"
#include "bootloader_flash.h"
#include "bootloader_nor.h"
#include "BootSpiMaster.h" // the bootloader as SPI master towards the Jetson (HYDRA_BOOT_SPI_MASTER, on where the CM7 owns the host link)
#include "update_signature.h"
#include "update_verify.h"
#include "readout_gate.h" // read-out protection gate for the read-back (off by default)
#include "bootloader_trust.h"
#include "flash_ecc.h"   // flash a power cut left unreadable
#include "ipc_mailbox.h"
#include "ipc_hal.h"

// Posts one answer for the gateway (the CM4) to relay onward. The post waits up to 100 ms for the answer channel to be free, i.e. for the previous answer to have been read and
// both halves of its handshake finished; when it is not free the answer is DROPPED rather than blocking indefinitely (the same "best-effort" reasoning as every other tier's own send
// helpers), and the frame is not touched. Single-producer/single-consumer: this core is the only writer of .resp. Every core releases only the semaphore it took itself (ipc_link.h).
// On the H757 this core owns the host link: it is the gateway of the mailbox, the CM4 posts the answers and nobody waits for one from here.
#define CM7_OWNS_HOST_LINK (HYDRA_OWNER_HOST_SPI == HYDRA_OWNER_CM7)
#if !CM7_OWNS_HOST_LINK
static uint8_t ipc_resp_seq;
#endif
#if HYDRA_BOOT_SPI_MASTER
static uint8_t bsm_quiet; // set while an attempt of the SPI master mode runs: its answers are not for the CM4 to relay
#endif
static void IPC_SendResponse(uint8_t frame_type, const uint8_t *data, uint8_t dlc) {
#if HYDRA_BOOT_SPI_MASTER
    if (bsm_quiet) return;
#endif
#if CM7_OWNS_HOST_LINK
    (void)frame_type;
    (void)data;
    (void)dlc;
#else
    (void)Ipc_PostResponse(&IPC_HAL_OPS, 0, IPC_MAILBOX, &ipc_resp_seq, frame_type, data, dlc);
#endif
}

void CAN_SendStatus(uint8_t status) {
    uint8_t d[1] = {status};
    IPC_SendResponse(OFS_STATUS, d, 1);
}

static void CAN_SendVerifyFailReason(uint8_t reason) {
    uint8_t d[2] = {STATUS_VERIFY_FAIL, reason};
    IPC_SendResponse(OFS_STATUS, d, 2);
}

static void CAN_SendPageAck(uint32_t page_index) {
    uint8_t d[4] = {
        (uint8_t)(page_index >> 24), (uint8_t)(page_index >> 16),
        (uint8_t)(page_index >> 8), (uint8_t)(page_index)
    };
    IPC_SendResponse(OFS_PAGE_ACK, d, 4);
}

void CAN_SendHeartbeat(uint8_t status, uint8_t progress_percent) {
#if CM7_OWNS_HOST_LINK
    (void)status;
    (void)progress_percent;
#else
    uint8_t d[2] = {status, progress_percent};
    (void)Ipc_PostResponseNow(&IPC_HAL_OPS, 0, IPC_MAILBOX, &ipc_resp_seq, OFS_HEARTBEAT, d, 2); // best-effort, never blocks - same as every other tier's own heartbeat sender
#endif
}

// The relay through the CM4 takes one answer for one request, so a query with payload byte 0 = 1 gets only OFS_BOOTLOADER_VERSION.
void HandleVersionQuery(uint8_t bootloader_frame_wanted) {
    FirmwareMetadata_t meta;
    uint8_t have_meta = Metadata_Read(&meta);
    uint32_t hw_id = have_meta ? meta.hardware_id : 0;
    uint16_t ver_major = have_meta ? (uint16_t)meta.version_major : 0;
    uint8_t ver_minor = have_meta ? (uint8_t)meta.version_minor : 0;

    uint8_t d[8];
    d[0] = 0x01;
    d[1] = (uint8_t)(hw_id >> 24); d[2] = (uint8_t)(hw_id >> 16);
    d[3] = (uint8_t)(hw_id >> 8);  d[4] = (uint8_t)(hw_id);
    d[5] = (uint8_t)(ver_major >> 8); d[6] = (uint8_t)(ver_major);
    d[7] = ver_minor;
    if (!bootloader_frame_wanted) IPC_SendResponse(OFS_VERSION_RESPONSE, d, 8);

    uint16_t ver_patch = have_meta ? METADATA_PATCH(meta) : 0;
    uint8_t d2[5] = {BOOTLOADER_VERSION_MAJOR, BOOTLOADER_VERSION_MINOR, BOOTLOADER_VERSION_PATCH, (uint8_t)(ver_patch >> 8), (uint8_t)(ver_patch)};
    IPC_SendResponse(OFS_BOOTLOADER_VERSION, d2, 5);
}

// This core has no bus/error-counter register of its own to read (the
// mailbox isn't a fault-confining protocol the way CAN is) - answers with
// zeros rather than omitting the response entirely, so a querying host
// still gets SOME reply instead of a silent timeout it can't tell apart
// from "this core is dead".
void HandleErrorCounterQuery(void) {
    uint8_t d[2] = {0, 0};
    IPC_SendResponse(OFS_ERROR_COUNTERS_RESPONSE, d, 2);
}

static uint8_t StackPointerInValidRAM(uint32_t sp) {
    // CM7's own D1-domain AXI SRAM: 512KB @ 0x24000000 (see ../STM32H745
    // ZITx_CM7_APP.ld) - this core's only private RAM region.
    return (sp >= D1_AXISRAM_BASE + 0x400UL && sp <= D1_AXISRAM_BASE + 0x80000UL);
}

// 1 when the application in flash is the one the metadata describes (size, CRC-32 and SHA-256).
static uint8_t ApplicationMatchesMetadata(const FirmwareMetadata_t *meta) {
    if (meta->size == 0 || meta->size > APP_MAX_SIZE) return 0;
    if (!FlashEcc_Readable((const void*)MAIN_APP_ADDR, meta->size)) return 0;   // not readable is not valid
    uint32_t crc = 0xFFFFFFFFUL;
    crc = CRC32_Update(crc, (const uint8_t*)MAIN_APP_ADDR, meta->size);
    crc = CRC32_Finalize(crc);
    if (crc != meta->crc32) return 0;

    uint8_t actual_digest[32];
    sha256_prefixed_flash_region(NULL, 0, MAIN_APP_ADDR, meta->size, actual_digest);
    return digest_constant_time_compare(actual_digest, meta->sha256, 32);
}

#if HYDRA_NOR_BACKUP
#if HYDRA_NOR_BACKUP_BEFORE_UPDATE
// An update is about to start: the application that runs is saved into the second region of the NOR first, but only when it is a good one (a broken one is not worth keeping and the update is its repair).
static uint8_t BackupRunningApplication(void) {
    FirmwareMetadata_t meta;
    uint8_t good = Metadata_Read(&meta) && meta.state == META_STATE_APP_VALID && meta.hardware_id == THIS_HARDWARE_ID && meta.size != 0 && meta.size <= APP_MAX_SIZE && ApplicationMatchesMetadata(&meta);
    return BootNor_BackupBeforeUpdate(good, good ? meta.size : 0UL, meta.version_major, meta.version_minor, meta.version_patch);
}

// The previous application is back in the flash: the metadata describes it again, with the version its copy kept in the NOR (0.0.0 for a copy made before the version was kept). The rollback
// counter keeps its floor, so nothing signed with a lower counter installs; the boot attempts start again.
static uint8_t AdoptPreviousApplication(FirmwareMetadata_t *meta, uint32_t length, uint32_t crc, const uint32_t version[3]) {
    FirmwareMetadata_t adopted = *meta;
    adopted.state = META_STATE_APP_VALID;
    adopted.size = length;
    adopted.crc32 = crc;
    adopted.version_major = version[0];
    adopted.version_minor = version[1];
    adopted.version_patch = version[2];
    adopted.boot_attempts = 0;
    sha256_prefixed_flash_region(NULL, 0, MAIN_APP_ADDR, length, adopted.sha256);
    if (!Metadata_EraseAndWrite(&adopted)) return 0;
    *meta = adopted;
    return ApplicationMatchesMetadata(meta);
}
#endif
#endif

uint8_t ApplicationIsValid(void) {
    FirmwareMetadata_t meta;
    if (!Metadata_Read(&meta)) {
        if (!FlashEcc_Readable((const void*)MAIN_APP_ADDR, APP_MAX_SIZE)) return 0;   // a cut write may have left words that fault when read
        uint32_t app_stack = *(volatile uint32_t*)MAIN_APP_ADDR;
        if (!StackPointerInValidRAM(app_stack)) return 0;

        FirmwareMetadata_t adopted = {0};
        adopted.magic = METADATA_MAGIC_VALID;
        adopted.state = META_STATE_APP_VALID;
        adopted.hardware_id = THIS_HARDWARE_ID;
        adopted.version_major = FIRMWARE_VERSION_MAJOR;
        adopted.version_minor = FIRMWARE_VERSION_MINOR;
        adopted.version_patch = FIRMWARE_VERSION_PATCH;
        adopted.size = APP_MAX_SIZE;
        uint32_t crc = 0xFFFFFFFFUL;
        crc = CRC32_Update(crc, (const uint8_t*)MAIN_APP_ADDR, APP_MAX_SIZE);
        adopted.crc32 = CRC32_Finalize(crc);
        adopted.counter = Trust_MinCounter();
        sha256_prefixed_flash_region(NULL, 0, MAIN_APP_ADDR, APP_MAX_SIZE, adopted.sha256);
        return Metadata_EraseAndWrite(&adopted) ? 1 : 0;
    }

    if (meta.hardware_id != THIS_HARDWARE_ID) return 0;
    if (meta.size == 0 || meta.size > APP_MAX_SIZE) return 0;

    if (meta.state == META_STATE_COPY_PENDING) {
        CAN_SendStatus(STATUS_COPYING);
#if HYDRA_NOR_BACKUP
        if (!BootNor_Commit(meta.size, meta.crc32)) {   // the copy in the NOR is the staged image: it must be the one of this metadata
            return 0;
        }
#else
        if (!Flash_CopyRegion(MAIN_APP_ADDR, BACKUP_APP_ADDR, meta.size)) {
            return 0;
        }
#endif
        FirmwareMetadata_t done = meta;
        done.state = META_STATE_APP_VALID;
        if (!Metadata_EraseAndWrite(&done)) return 0;
        meta = done;
    }

#if HYDRA_NOR_BACKUP
    if (ApplicationMatchesMetadata(&meta)) return 1;
    // The application is damaged. With the long slot the copy lives in the NOR: it replaces the application only when it is the image this metadata describes, and the result is checked again.
    CAN_SendStatus(STATUS_COPYING);
#if HYDRA_NOR_BACKUP_BEFORE_UPDATE
    // With the backup before the update there are two copies: the current one (when it is the image of the metadata) and the application that ran before the update.
    uint32_t restored_length = 0, restored_crc = 0, restored_version[3] = {0, 0, 0};
    uint8_t rolled_back = 0;
    if (!BootNor_RecoverAtStart(meta.size, meta.crc32, &restored_length, &restored_crc, restored_version, &rolled_back)) return 0;
    if (rolled_back) return AdoptPreviousApplication(&meta, restored_length, restored_crc, restored_version);
#else
    if (!BootNor_RestoreIfLost(meta.size, meta.crc32)) return 0;
#endif
    return ApplicationMatchesMetadata(&meta);
#else
    return ApplicationMatchesMetadata(&meta);
#endif
}

void JumpToApplication(void) {
    typedef void (*pFunction)(void);
    uint32_t app_stack = *(volatile uint32_t*)MAIN_APP_ADDR;
    uint32_t app_reset_vector = *(volatile uint32_t*)(MAIN_APP_ADDR + 4);

    if (!StackPointerInValidRAM(app_stack) ||
        (app_stack & 0x3UL) != 0 ||
        (app_reset_vector & 0x1UL) == 0 ||
        app_reset_vector < MAIN_APP_ADDR ||
        app_reset_vector >= MAIN_APP_ADDR + APP_MAX_SIZE) {
        return;
    }

    HAL_RCC_DeInit();
    HAL_DeInit();
    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL = 0;
    SCB->ICSR |= SCB_ICSR_PENDSTCLR_Msk;

    __disable_irq();
    SCB->VTOR = MAIN_APP_ADDR;
    __DSB();
    __ISB();

    pFunction app_entry = (pFunction)app_reset_vector;
    __set_MSP(app_stack);
    app_entry();
}

// -----------------------------------------------------------------------
// Update flow - identical state machine to every other bootloader in this
// project (see G474's own bootloader_protocol.c for the more heavily-
// commented original this was ported from). Backup slot only until fully
// verified; main slot untouched until then.
// -----------------------------------------------------------------------
uint32_t update_total_size = 0;
uint32_t update_bytes_received = 0;
static uint32_t update_running_crc = 0xFFFFFFFFUL;
static uint8_t  update_signature[IMAGE_SIGNATURE_SIZE];     // the Ed25519 signature of the image (eight OFS_HMAC_CHUNK frames)
static uint8_t  update_signature_chunks_received = 0;
static uint8_t  update_header[IMAGE_HEADER_SIZE];          // the signed header (eight OFS_IMAGE_HEADER frames)
static uint8_t  update_header_chunks_received = 0;
static uint8_t  update_nonce[IMAGE_NONCE_SIZE];            // the nonce of this session; a downgrade token is bound to it
static uint8_t  update_token[IMAGE_SIGNATURE_SIZE];        // the optional downgrade token, a signature too (eight OFS_DOWNGRADE_TOKEN frames)
static uint8_t  update_token_chunks_received = 0;
static uint32_t update_session_counter = 0;
static uint8_t  page_buffer[FLASH_PAGE_SIZE];
static uint32_t page_buffer_fill = 0;
static uint32_t current_page_index = 0;
uint8_t  update_in_progress = 0;
uint32_t update_last_activity_tick = 0;
uint8_t  update_failed = 0;


static void SendNonceHalf(const uint8_t half[8]) {
    IPC_SendResponse(OFS_DOWNGRADE_NONCE_RESPONSE, half, 8);
}

#include "boot_update_glue.h" // the update flow that is the same in the three bootloaders
#include "boot_update_core_impl.h" // the page buffer, the start of an update, the confirmation of a healthy start and the data frames



// Backup readback over the mailbox: CM4 relays a BACKUP_READ_REQUEST
// command in, this core streams the main slot back as a sequence of
// IPC_SendResponse(OFS_BACKUP_READ_RESPONSE, ...) frames, pausing after
// each logical page to wait for CM4 to post a BACKUP_READ_PAGE_ACK command
// (the SAME pacing every other tier's own readback uses, just carried by
// the mailbox's .cmd slot instead of a bus frame). update_in_progress is
// checked so a readback never interleaves with an active update - same
// rule every other tier's HandleReadbackStart enforces.
static uint8_t WaitForReadbackPageAck(uint32_t page_index) {
    uint32_t wait_start = HAL_GetTick();
    while ((HAL_GetTick() - wait_start) < 3000) {
        HAL_IWDG_Refresh(&hiwdg);
        IpcMessage ack;
        const IpcStatus ack_status = Ipc_TakeCommand(&IPC_HAL_OPS, 0, IPC_MAILBOX, &ack);   // the command is always acknowledged once read, even when it is not the ACK we wait for:
        if (ack_status == IPC_OK) {                                                          // leaving it unread would make the same stale frame show up on every pass
            const uint8_t frame_type = ack.frame_type;
            const uint8_t dlc = ack.dlc;
            const uint32_t acked = ((uint32_t)ack.payload[0] << 24) | ((uint32_t)ack.payload[1] << 16) | ((uint32_t)ack.payload[2] << 8) | ack.payload[3];
            if (frame_type == OFS_BACKUP_READ_PAGE_ACK && dlc == 4) {
                if (acked == page_index) return 1;
                return 0; // desynced ack for the wrong page - abandon rather than guess
            }
            // Not the ACK we're waiting for - discard and keep waiting.
        }
    }
    return 0;
}

void HandleReadbackStart(void) {
    if (update_in_progress) return;

    FirmwareMetadata_t meta;
    uint32_t total_size = 0;
    // Same guard ApplicationIsValid() applies before trusting meta.size -
    // Metadata_Read() only checks `magic`, so a torn-write metadata page
    // could otherwise leave state==META_STATE_APP_VALID with hardware_id/
    // size still reading as erased flash, and the page loop below would
    // then read past the end of real flash. Reachable via the CM5 mailbox
    // relay, unauthenticated.
    if (Metadata_Read(&meta) && meta.state == META_STATE_APP_VALID &&
        meta.hardware_id == THIS_HARDWARE_ID &&
        meta.size > 0 && meta.size <= APP_MAX_SIZE) {
        total_size = meta.size;
    }

#if HYDRA_READBACK_GATE
    // On a board with the read-out protection on, the bootloader does not serve the application (readout_gate.h): the answer is a length of 0.
    if (!H7_ReadbackAllowed(FLASH->OPTSR_CUR, 1)) total_size = 0;
#endif

    uint8_t d[4] = {
        (uint8_t)(total_size >> 24), (uint8_t)(total_size >> 16),
        (uint8_t)(total_size >> 8), (uint8_t)(total_size)
    };
    IPC_SendResponse(OFS_BACKUP_READ_RESPONSE, d, 4);
    if (total_size == 0) return;

    uint32_t num_pages = (total_size + FLASH_PAGE_SIZE - 1) / FLASH_PAGE_SIZE;
    uint32_t offset = 0;
    for (uint32_t p = 0; p < num_pages; p++) {
        uint32_t page_len = FLASH_PAGE_SIZE;
        if (offset + page_len > total_size) page_len = total_size - offset;

        for (uint32_t i = 0; i < page_len; i += 8) {
            uint8_t chunk_len = (uint8_t)((page_len - i < 8) ? (page_len - i) : 8);
            uint8_t d2[8] = {0};
            memcpy(d2, (const void*)(MAIN_APP_ADDR + offset + i), chunk_len);
            IPC_SendResponse(OFS_BACKUP_READ_RESPONSE, d2, chunk_len);
        }
        offset += page_len;

        if (!WaitForReadbackPageAck(p)) return;
    }
}


void HandleEndUpdate(uint8_t *data) {
    if (!update_in_progress || update_failed) return;
    update_last_activity_tick = HAL_GetTick();

    if (page_buffer_fill > 0) {
        if (!FlushPageBuffer()) {
            CAN_SendStatus(STATUS_ERROR);
            update_in_progress = 0;
            update_failed = 1;
            return;
        }
    }

    uint32_t expected_crc = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16)
                           | ((uint32_t)data[2] << 8) | data[3];
    uint16_t version_major = ((uint16_t)data[4] << 8) | data[5];
    uint16_t version_minor = ((uint16_t)data[6] << 8) | data[7];
    uint32_t actual_crc = CRC32_Finalize(update_running_crc);

    CAN_SendStatus(STATUS_VERIFYING);

    // The signature covers the digest of the 64-byte header and then the image, so the version, the hardware id, the size and the vectors
    // cannot be changed without breaking it. It is only worth a pass over the image when everything arrived (otherwise the verdict is
    // "incomplete").
    uint8_t actual_digest[IMAGE_DIGEST_SIZE];
    memset(actual_digest, 0, sizeof(actual_digest));
    if (update_bytes_received == update_total_size && update_signature_chunks_received == UPDATE_SIGNATURE_CHUNKS &&
        update_header_chunks_received == UPDATE_HEADER_CHUNKS) {
        BOOT_STAGE_DIGEST(update_header, IMAGE_HEADER_SIZE, update_total_size, actual_digest);
    }

    UpdateVerify2Input_t input;
    memset(&input, 0, sizeof(input));
    input.bytes_received = update_bytes_received;
    input.total_size = update_total_size;
    input.signature_chunks = update_signature_chunks_received;
    input.header_chunks = update_header_chunks_received;
    input.token_chunks = update_token_chunks_received;
    input.declared_crc = expected_crc;
    input.actual_crc = actual_crc;
    input.declared_major = version_major;
    input.declared_minor = version_minor;
    input.header = update_header;
    input.signature = update_signature;
    input.actual_digest = actual_digest;
    input.token = update_token;
    input.nonce = update_nonce;
    input.expect.hw_id = THIS_HARDWARE_ID;
    input.expect.link_address = MAIN_APP_ADDR;
    input.expect.first_word = BOOT_STAGE_WORD(0UL);
    input.expect.second_word = BOOT_STAGE_WORD(4UL);
    input.expect.ram_lo = D1_AXISRAM_BASE + 0x400UL;       // the same range StackPointerInValidRAM() accepts: this core's AXI SRAM
    input.expect.ram_hi = D1_AXISRAM_BASE + 0x80000UL;
    const TrustKeys_t *trust = Trust_Active();
    input.key_count = trust->count;
    input.key_ids = (const uint8_t (*)[IMAGE_KEY_ID_SIZE])trust->key_id;
    input.keys = (const uint8_t (*)[32])trust->keys;
    input.verify = UpdateSignatureUnderTheKey;

    FirmwareMetadata_t current_meta;
    uint8_t have_meta = Metadata_Read(&current_meta);
    input.counter_floor = Trust_MinCounter();
    if (have_meta && current_meta.counter > input.counter_floor) input.counter_floor = current_meta.counter;
    // COPY_PENDING counts as installed: that version passed the signature and the copy over the application only has to be finished.
    if (have_meta && (current_meta.state == META_STATE_APP_VALID || current_meta.state == META_STATE_COPY_PENDING)) {
        input.have_installed = 1;
        input.installed.major = (uint16_t)current_meta.version_major;
        input.installed.minor = (uint16_t)current_meta.version_minor;
        input.installed.patch = METADATA_PATCH(current_meta);
        input.installed_damaged = !ApplicationMatchesMetadata(&current_meta);
    }

    ImageHeader2_t header;
    UpdateVerdict_t verdict = UpdateVerify_Decide2(&input, &header);
    if (verdict != UPDATE_VERDICT_OK) {
        CAN_SendVerifyFailReason(VerifyFailReasonOf(verdict));
        update_in_progress = 0;
        update_failed = 1;
        return;
    }

    // The staged update is complete and verified: the place it was staged in seals it (nothing, for the backup slot of the internal flash).
    if (!BOOT_STAGE_FINISH(update_total_size, actual_crc)) {
        CAN_SendStatus(STATUS_ERROR);
        update_in_progress = 0;
        update_failed = 1;
        return;
    }

    // What the boot-time check of ApplicationIsValid() compares with is the SHA-256 of the image as it sits in the main slot, without the
    // header (the header is never stored), so that is what the metadata keeps; it needs no key, the signature was checked above.
    uint8_t image_digest[32];
    BOOT_STAGE_DIGEST(NULL, 0, update_total_size, image_digest);

    FirmwareMetadata_t pending = {0};
    pending.magic = METADATA_MAGIC_VALID;
    pending.state = META_STATE_COPY_PENDING;
    pending.hardware_id = THIS_HARDWARE_ID;
    pending.version_major = header.base.version.major;
    pending.version_minor = header.base.version.minor;
    pending.version_patch = header.base.version.patch;
    pending.size = update_total_size;
    pending.crc32 = actual_crc;
    memcpy(pending.sha256, image_digest, 32);
    pending.counter = header.rollback_counter;   // the new floor: nothing signed with a lower counter installs again
    if (!Metadata_EraseAndWrite(&pending)) {
        CAN_SendStatus(STATUS_ERROR);
        update_in_progress = 0;
        update_failed = 1;
        return;
    }

    CAN_SendStatus(STATUS_COPYING);
    if (!BOOT_STAGE_COMMIT(update_total_size, actual_crc)) {
        CAN_SendStatus(STATUS_ERROR);
        update_in_progress = 0;
        update_failed = 1;
        return;
    }

    FirmwareMetadata_t done = pending;
    done.state = META_STATE_APP_VALID;
    if (!Metadata_EraseAndWrite(&done)) {
        CAN_SendStatus(STATUS_ERROR);
        update_in_progress = 0;
        update_failed = 1;
        return;
    }

    CAN_SendStatus(STATUS_VERIFY_OK);
    HAL_Delay(600); // let the status frame actually get out before resetting
    NVIC_SystemReset();
}

#if HYDRA_BOOT_SPI_MASTER
#include "boot_spi_master_glue.h" // the staging and the verification of the SPI master mode: the handlers of the CAN update, fed from the SPI link
#endif
