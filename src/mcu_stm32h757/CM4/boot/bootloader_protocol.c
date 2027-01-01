// =============================================================================
// HYDRA-UMC Kinematic Brain Bootloader (CM4) - self-update handlers,
// application validation/jump, and the 3-way relay (self/CM7/STACK A)
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see repo root LICENSE
//
// The self-update state machine below (HandleStartUpdate..HandleEndUpdate,
// ApplicationIsValid, JumpToApplication) is the same one every other
// bootloader in this project already implements, ported via the CM7
// version (../../CM7/boot/bootloader_protocol.c) - see that file's own
// comments for the original, more heavily-annotated source this was
// derived from. What ONLY this core has: Relay_ToStackA/Relay_ToCM7 below,
// and CAN_SendStatus/CAN_SendHeartbeat writing into a pending-response
// buffer instead of transmitting directly - see bootloader_common.h's own
// header comment for why this core alone needs all of this.
// =============================================================================
#include "stm32h7xx_hal.h"
#include <string.h>
#include "bootloader_common.h"
#include "bootloader_protocol.h"
#include "bootloader_crypto.h"
#include "bootloader_flash.h"
#include "update_signature.h"
#include "update_verify.h"
#include "readout_gate.h" // read-out protection gate for the read-back (off by default)
#include "bootloader_trust.h"
#include "flash_ecc.h"   // flash a power cut left unreadable
#include "dlc_to_fdcan_data_length.h"
#include "boot_relay_wait.h" // which frame of a slot answers a relayed frame
#include "platform_profile.h" // which core owns the host link and the stack bus
#include "ipc_mailbox.h"
#include "ipc_hal.h"   // the operations on the mailbox (ipc_link.h) over the hardware semaphores

// -----------------------------------------------------------------------
// Pending-response buffer - see bootloader_protocol.h's own comment on
// CAN_SendStatus/CAN_SendHeartbeat. Single-slot (not a queue): the self-
// update handlers below only ever have one outstanding response at a time
// (they're called synchronously from bootloader_main.c's own SPI1 loop,
// one received frame fully handled before the next is read), so a queue
// would add complexity with nothing to actually queue.
// -----------------------------------------------------------------------
static SpiOtaFrame_t g_pending_response;
static uint8_t g_pending_response_dirty = 0;

static void StashResponse(uint8_t frame_type, const uint8_t *data, uint8_t dlc) {
    memset(&g_pending_response, 0, sizeof(g_pending_response));
    g_pending_response.target_tier = SPI_TARGET_SELF;
    g_pending_response.frame_type = frame_type;
    g_pending_response.dlc = dlc;
    if (dlc > 0) memcpy(g_pending_response.payload, data, dlc > 8 ? 8 : dlc);
    g_pending_response_dirty = 1;
#if HYDRA_OWNER_HOST_SPI != HYDRA_OWNER_CM4
    // This core has no bus: the answer goes to the gateway (the CM7) through the mailbox. A heartbeat never waits for the channel.
    static uint8_t ipc_resp_seq;
    if (frame_type == OFS_HEARTBEAT) (void)Ipc_PostResponseNow(&IPC_HAL_OPS, 0, IPC_MAILBOX, &ipc_resp_seq, frame_type, data, dlc);
    else (void)Ipc_PostResponse(&IPC_HAL_OPS, 0, IPC_MAILBOX, &ipc_resp_seq, frame_type, data, dlc);
#endif
}

void Protocol_StageSelfReply(uint8_t frame_type, const uint8_t *data, uint8_t dlc) {
    StashResponse(frame_type, data, dlc);
}

uint8_t Protocol_TakePendingResponse(SpiOtaFrame_t *out) {
    if (!g_pending_response_dirty) return 0;
    memcpy(out, &g_pending_response, sizeof(*out));
    g_pending_response_dirty = 0;
    return 1;
}

void CAN_SendStatus(uint8_t status) {
    uint8_t d[1] = {status};
    StashResponse(OFS_STATUS, d, 1);
}

static void CAN_SendVerifyFailReason(uint8_t reason) {
    uint8_t d[2] = {STATUS_VERIFY_FAIL, reason};
    StashResponse(OFS_STATUS, d, 2);
}

static void CAN_SendPageAck(uint32_t page_index) {
    uint8_t d[4] = {
        (uint8_t)(page_index >> 24), (uint8_t)(page_index >> 16),
        (uint8_t)(page_index >> 8), (uint8_t)(page_index)
    };
    StashResponse(OFS_PAGE_ACK, d, 4);
}

void CAN_SendHeartbeat(uint8_t status, uint8_t progress_percent) {
    uint8_t d[2] = {status, progress_percent};
    StashResponse(OFS_HEARTBEAT, d, 2);
}

// The single pending-response buffer holds one frame, so the query says which one it wants: payload byte 0 = 1 asks for OFS_BOOTLOADER_VERSION.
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
    if (!bootloader_frame_wanted) {
        StashResponse(OFS_VERSION_RESPONSE, d, 8);
        return;
    }
    uint16_t ver_patch = have_meta ? METADATA_PATCH(meta) : 0;
    uint8_t d2[5] = {BOOTLOADER_VERSION_MAJOR, BOOTLOADER_VERSION_MINOR, BOOTLOADER_VERSION_PATCH, (uint8_t)(ver_patch >> 8), (uint8_t)(ver_patch)};
    StashResponse(OFS_BOOTLOADER_VERSION, d2, 5);
}

void HandleErrorCounterQuery(void) {
#if HYDRA_OWNER_HOST_SPI == HYDRA_OWNER_CM4
    uint32_t ecr = hfdcan1.Instance->ECR;
#else
    uint32_t ecr = 0; // the stack bus belongs to the other core
#endif
    uint8_t tec = (uint8_t)(ecr & 0xFF);
    uint8_t rec = (uint8_t)((ecr >> 8) & 0x7F);
    uint8_t d[2] = {tec, rec};
    StashResponse(OFS_ERROR_COUNTERS_RESPONSE, d, 2);
}

static uint8_t StackPointerInValidRAM(uint32_t sp) {
    // CM4's own D2-domain SRAM1+2+3: 288KB @ 0x30000000 (see ../STM32H745
    // ZITx_CM4_APP.ld).
    return (sp >= D2_AHBSRAM_BASE + 0x400UL && sp <= D2_AHBSRAM_BASE + 0x48000UL); // 0x30000000, the RAM the app links against - not the 0x10000000 alias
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
        if (!Flash_CopyRegion(MAIN_APP_ADDR, BACKUP_APP_ADDR, meta.size)) {
            return 0;
        }
        FirmwareMetadata_t done = meta;
        done.state = META_STATE_APP_VALID;
        if (!Metadata_EraseAndWrite(&done)) return 0;
        meta = done;
    }

    return ApplicationMatchesMetadata(&meta);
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

    HAL_NVIC_DisableIRQ(FDCAN1_IT0_IRQn);
#if HYDRA_OWNER_HOST_SPI == HYDRA_OWNER_CM4
    HAL_FDCAN_DeInit(&hfdcan1);
    HAL_SPI_DeInit(&hspi1);
    // Without a bus of its own this core set up no clock and no peripheral: these two would reset those the CM7 is using.
    HAL_RCC_DeInit();
    HAL_DeInit();
#endif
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
// Self-update flow - identical state machine to every other bootloader in
// this project.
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
    StashResponse(OFS_DOWNGRADE_NONCE_RESPONSE, half, 8);
}

#include "boot_update_glue.h" // the update flow that is the same in the three bootloaders
#include "boot_update_core_impl.h" // the page buffer, the start of an update, the confirmation of a healthy start and the data frames



// Backup readback: simplified relative to every other tier's own version
// (no separate page-ack pacing loop) - the pending-response single-slot
// buffer already provides natural backpressure, since this core can't
// stash a NEW page until the CM5 has clocked out the previous SPI1
// transaction and asked again. Each call sends ONE more chunk; the CM5
// side re-issues OFS_BACKUP_READ_REQUEST per chunk it wants, rather than
// this bootloader streaming the whole thing unprompted the way the CAN-
// bus-based tiers do (SPI1 is master-clocked - this core cannot push data
// the CM5 hasn't asked for by clocking a transaction).
// The CM5 says where it wants to read from (payload: offset, 4 bytes big-endian), so a read that was cut and started again cannot be given the
// middle of the image as its beginning. A request without an offset answers the size (0: nothing to read). At or past the end the answer is a
// frame of its own type with the length and the CRC32 of the whole image.
void HandleReadbackStart(const uint8_t *data, uint8_t dlc) {
    if (update_in_progress) return;

    FirmwareMetadata_t meta;
    uint32_t total_size = 0;
    // Same guard ApplicationIsValid() applies before trusting meta.size -
    // Metadata_Read() only checks `magic`, so a torn-write metadata page
    // could otherwise leave state==META_STATE_APP_VALID with hardware_id/
    // size still reading as erased flash, and the memcpy below would then
    // read past the end of real flash. Reachable over SPI1 from the CM5,
    // unauthenticated.
    if (Metadata_Read(&meta) && meta.state == META_STATE_APP_VALID &&
        meta.hardware_id == THIS_HARDWARE_ID &&
        meta.size > 0 && meta.size <= APP_MAX_SIZE) {
        total_size = meta.size;
    }

#if HYDRA_READBACK_GATE
    // On a board with the read-out protection on, the bootloader does not serve the application (readout_gate.h): the answer is a length of 0.
    if (!H7_ReadbackAllowed(FLASH->OPTSR_CUR, 1)) total_size = 0;
#endif

    if (data == NULL || dlc != 4) {
        uint8_t d[4] = {
            (uint8_t)(total_size >> 24), (uint8_t)(total_size >> 16),
            (uint8_t)(total_size >> 8), (uint8_t)(total_size)
        };
        StashResponse(OFS_BACKUP_READ_RESPONSE, d, 4);
        return;
    }

    const uint32_t offset = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) | ((uint32_t)data[2] << 8) | data[3];
    if (offset >= total_size) {
        const uint32_t crc = total_size ? CRC32_Finalize(CRC32_Update(0xFFFFFFFFUL, (const uint8_t *)MAIN_APP_ADDR, total_size)) : 0u;
        uint8_t d[8] = {
            (uint8_t)(total_size >> 24), (uint8_t)(total_size >> 16), (uint8_t)(total_size >> 8), (uint8_t)(total_size),
            (uint8_t)(crc >> 24), (uint8_t)(crc >> 16), (uint8_t)(crc >> 8), (uint8_t)(crc)
        };
        StashResponse(OFS_BACKUP_READ_END, d, 8);
        return;
    }

    uint8_t chunk_len = (uint8_t)((total_size - offset < 8) ? (total_size - offset) : 8);
    uint8_t d[8] = {0};
    memcpy(d, (const void*)(MAIN_APP_ADDR + offset), chunk_len);
    StashResponse(OFS_BACKUP_READ_RESPONSE, d, chunk_len);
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
    input.expect.ram_lo = D2_AHBSRAM_BASE + 0x400UL;       // the same range StackPointerInValidRAM() accepts: the D2-domain SRAM this core's application links against
    input.expect.ram_hi = D2_AHBSRAM_BASE + 0x48000UL;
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
    // Unlike every other tier, this core does NOT HAL_Delay()+
    // NVIC_SystemReset() immediately - the success status still needs to
    // go out over SPI1 on the NEXT transaction (this function only
    // stashed it above), and resetting now would lose it. bootloader_
    // main.c's own SPI1 loop checks update_in_progress/STATUS_VERIFY_OK
    // and performs the actual delayed reset AFTER that transaction
    // completes - see it for the real reset trigger.
}

#if HYDRA_OWNER_HOST_SPI == HYDRA_OWNER_CM4 // the relays belong to the gateway core
// -----------------------------------------------------------------------
// Relay to a Robot Controller Board (or, via ITS own RELAY_SEND/RELAY_RECV
// tunnel, to a URTC Tool Head / Advanced Expansion Board one or two hops
// further - opaque to this function, see bootloader_common.h's own header)
// -----------------------------------------------------------------------
void Relay_ToStackA(uint8_t slot, const SpiOtaFrame_t *in, SpiOtaFrame_t *out) {
    // BOARD_ID[2:0] is a 3-bit local DIP switch (docs/PINOUT_STM32G474_
    // ROBOT_CONTROLLER.md section 1c) - only slots 0-7 can ever exist on
    // the bus. slot >= 16 would push target_id past the 11-bit standard
    // CAN ID range (undefined HAL behavior); this rejects anything past
    // the actually-addressable range instead of only the ones that would
    // overflow the ID width, matching how the rest of this codebase
    // validates its other externally-supplied inputs explicitly.
    // in->frame_type is also externally supplied (the CM5's own SPI1 frame,
    // byte 2 - no CRC on the raw wire frame, see bootloader_main.c's own
    // WireToFrame) and is used below as a raw ADDEND onto this slot's own
    // base ID. Without this check, frame_type >= STACKA_SLOT_WINDOW (0x40)
    // pushes target_id PAST this slot's own 64-ID window and into the NEXT
    // slot's (or a further slot's) command space - e.g. slot=0 with a
    // corrupted frame_type=0x21 computes the exact same ID as slot=1's own
    // +0x01 (START_UPDATE), silently addressing a DIFFERENT robot than the
    // one the CM5 actually asked for. A bit-flipped or malformed SPI1 frame
    // must not be able to steer a command onto an unrelated robot's own
    // command ID - reject out-of-window offsets the same way slot>7 is
    // already rejected above, rather than only bounding the slot number.
    if (slot > 7 || in->frame_type >= STACKA_SLOT_WINDOW) {
        memset(out, 0, sizeof(*out));
        out->target_tier = SPI_TARGET_STACKA;
        out->target_slot = slot;
        out->frame_type = OFS_STATUS;
        out->dlc = 1;
        out->payload[0] = STATUS_ERROR;
        return;
    }
    uint32_t slot_base = CAN_ID_STACKA_BASE + (uint32_t)slot * STACKA_SLOT_WINDOW;
    uint32_t target_id = slot_base + in->frame_type;
    // One emitter per identifier (tools/can_ids.py): the identifiers the controller board answers on, and the ones the bootloader itself transmits, are never
    // transmitted from here, whatever the CM5 asked for. A POLL_STATUS frame is the CM5 asking to be handed the next frame of the board: it puts nothing on the bus.
    // listen_only: see boot_relay_wait.h.
    uint8_t transmitted_by_the_board = (in->frame_type == OFS_AXIS_STATUS_RESPONSE || in->frame_type == OFS_RELAY_RECV_RESPONSE ||
                                        in->frame_type == OFS_PAGE_ACK || in->frame_type == OFS_STATUS || in->frame_type == OFS_HEARTBEAT ||
                                        in->frame_type == OFS_VERSION_RESPONSE || in->frame_type == OFS_BOOTLOADER_VERSION ||
                                        in->frame_type == OFS_ERROR_COUNTERS_RESPONSE || in->frame_type == OFS_BACKUP_READ_RESPONSE ||
                                        in->frame_type == OFS_DOWNGRADE_NONCE_RESPONSE ||
                                        in->frame_type == OFS_FRAM_ERASE_RESPONSE || in->frame_type == OFS_FRAM_SELFTEST_RESPONSE ||
                                        in->frame_type == OFS_AXIS_STEP_TELEMETRY || in->frame_type == OFS_ESTOP_STATE || in->frame_type == OFS_SLOT_SCAN_REPLY);
    if (transmitted_by_the_board) {
        memset(out, 0, sizeof(*out));
        out->target_tier = SPI_TARGET_STACKA;
        out->target_slot = slot;
        out->frame_type = OFS_STATUS;
        out->dlc = 1;
        out->payload[0] = STATUS_ERROR;
        return;
    }

    FDCAN_TxHeaderTypeDef txHeader;
    txHeader.Identifier = target_id;
    txHeader.IdType = FDCAN_STANDARD_ID;
    txHeader.TxFrameType = FDCAN_DATA_FRAME;
    txHeader.DataLength = DlcToFdcanDataLength(in->dlc); // the HAL takes the plain DLC code and shifts it itself
    txHeader.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
    txHeader.BitRateSwitch = FDCAN_BRS_OFF;
    txHeader.FDFormat = FDCAN_CLASSIC_CAN;
    txHeader.TxEventFifoControl = FDCAN_NO_TX_EVENTS;
    txHeader.MessageMarker = 0;
    uint8_t txData[8] = {0};
    memcpy(txData, (const void*)in->payload, in->dlc > 8 ? 8 : in->dlc);
    memset(out, 0, sizeof(*out));
    out->target_tier = SPI_TARGET_STACKA;
    out->target_slot = slot;
    out->frame_type = OFS_STATUS;
    out->dlc = 1;
    out->payload[0] = STATUS_ERROR; // default if the slot does not answer - that IS meaningful information to relay to the CM5
    // A listen_only frame puts nothing on the bus; which frame of the slot counts as the answer, and which frames have none, is in boot_relay_wait.h.
    BootRelay_Exchange(&hfdcan1, &hiwdg, slot_base, in, &txHeader, txData, out);
}

// -----------------------------------------------------------------------
// Relay to CM7 over the IPC mailbox (../../Common/ipc_mailbox.h)
// -----------------------------------------------------------------------
void Relay_ToCM7(const SpiOtaFrame_t *in, SpiOtaFrame_t *out) {
    // The honest error comes first: whatever goes wrong below leaves it in `out` and relays it to the CM5.
    memset(out, 0, sizeof(*out));
    out->target_tier = SPI_TARGET_CM7;
    out->frame_type = OFS_STATUS;
    out->dlc = 1;
    out->payload[0] = STATUS_ERROR;

    // The post waits up to 50 ms for the channel to be free; if it is not, it returns WITHOUT touching .cmd (ipc_mailbox.h's single-writer
    // rule: .cmd is written only while the other core cannot be reading it). Every core releases only the semaphore it took itself
    // (ipc_mailbox.h, ipc_link.h): the old protocol had the CM7 release the one this core took, which the hardware ignores.
    static uint8_t ipc_cmd_seq;
    if (Ipc_PostCommand(&IPC_HAL_OPS, 0, IPC_MAILBOX, &ipc_cmd_seq, in->frame_type, (const uint8_t *)in->payload, in->dlc) != IPC_OK) return;

    // Up to 200 ms for the answer; a damaged one (bad seal) leaves the STATUS_ERROR set above.
    IpcMessage answer;
    if (Ipc_WaitResponse(&IPC_HAL_OPS, 0, IPC_MAILBOX, &answer) == IPC_OK) {
        out->frame_type = answer.frame_type;
        out->dlc = answer.dlc;
        memcpy(out->payload, answer.payload, 8);
    }
}
#endif
