/* =============================================================================
 * HYDRA-UMC Firmware - host tests of the update flow of the CM4 and CM7 bootloaders, run from end to end
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The real bootloader_protocol.c of each core receives a start, the signature, the header, the image and the end, over a flash held at the real
 * addresses. The flash driver, the metadata store, the trust table and the signature check are stand-ins (the signature is "valid" when its first 32
 * bytes are the SHA-256 of the signed message), so what is exercised is the protocol: what is checked, in what order, and what reaches the main slot.
 * Evidence: simulator.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>

#if defined(__linux__) && defined(__x86_64__)
#include <sys/mman.h>

#include "stm32h7xx_hal.h"
#include "bootloader_common.h"
#include "bootloader_crypto.h"
#include "bootloader_flash.h"
#include "bootloader_trust.h"
#include "update_signature.h"
#include "ipc_mailbox.h"

static int failures;

#define CHECK(cond, msg) \
    do { \
        if (!(cond)) { \
            printf("  FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__); \
            failures++; \
        } \
    } while (0)

#define FLASH_LOW    0x08000000UL
#define FLASH_BYTES  0x00200000UL

/* ---- the chip ---------------------------------------------------------------------------------------------------------------- */
static uint32_t clock_ms;
static int resets;
static FDCAN_GlobalTypeDef fdcan_registers;
FDCAN_HandleTypeDef hfdcan1 = {&fdcan_registers};
SPI_HandleTypeDef hspi1;
IWDG_HandleTypeDef hiwdg;
FLASH_TypeDef host_flash_registers;
SCB_Type host_scb;
SysTick_Type host_systick;
GPIO_TypeDef host_gpioa, host_gpiob;

uint32_t HAL_GetTick(void) { return clock_ms++; }
void HAL_Delay(uint32_t ms) { clock_ms += ms; }
HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *h) { (void)h; return HAL_OK; }
uint32_t HAL_FDCAN_GetTxFifoFreeLevel(FDCAN_HandleTypeDef *h) { (void)h; return 8; }
HAL_StatusTypeDef HAL_FDCAN_AddMessageToTxFifoQ(FDCAN_HandleTypeDef *h, FDCAN_TxHeaderTypeDef *header, uint8_t *data) { (void)h; (void)header; (void)data; return HAL_OK; }
uint32_t HAL_FDCAN_GetRxFifoFillLevel(FDCAN_HandleTypeDef *h, uint32_t fifo) { (void)h; (void)fifo; return 0; }
HAL_StatusTypeDef HAL_FDCAN_GetRxMessage(FDCAN_HandleTypeDef *h, uint32_t fifo, FDCAN_RxHeaderTypeDef *header, uint8_t *data) { (void)h; (void)fifo; (void)header; (void)data; return HAL_ERROR; }
HAL_StatusTypeDef HAL_FDCAN_DeInit(FDCAN_HandleTypeDef *h) { (void)h; return HAL_OK; }
HAL_StatusTypeDef HAL_SPI_DeInit(SPI_HandleTypeDef *h) { (void)h; return HAL_OK; }
void HAL_NVIC_DisableIRQ(int irq) { (void)irq; }
void HAL_RCC_DeInit(void) {}
void HAL_DeInit(void) {}
uint32_t HAL_HSEM_IsSemTaken(uint32_t id) { (void)id; return 0; }
uint32_t HAL_HSEM_FastTake(uint32_t id) { (void)id; return 0; }
void HAL_HSEM_Release(uint32_t id, uint32_t process) { (void)id; (void)process; }
void __disable_irq(void) {}
void __set_MSP(uint32_t top) { (void)top; }
void NVIC_SystemReset(void) { resets++; }

/* ---- the flash driver and the metadata store ----------------------------------------------------------------------------------- */
static FirmwareMetadata_t stored_meta;
static int have_stored_meta;

static uint8_t *at(uint32_t address) { return (uint8_t *)(uintptr_t)address; }

uint32_t CRC32_Update(uint32_t crc, const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320UL & (0u - (crc & 1u)));
    }
    return crc;
}
uint32_t CRC32_Finalize(uint32_t crc) { return ~crc; }

uint8_t Flash_ErasePages(uint32_t start, uint32_t pages) { memset(at(start), 0xFF, pages * FLASH_PAGE_SIZE); return 1; }
uint8_t Flash_WriteVerified(uint32_t address, const uint8_t *buffer, uint32_t length) { memcpy(at(address), buffer, length); return 1; }
uint8_t Flash_CopyRegion(uint32_t dest, uint32_t src, uint32_t length) { memcpy(at(dest), at(src), length); return 1; }
uint8_t Metadata_Read(FirmwareMetadata_t *out)
{
    if (have_stored_meta) *out = stored_meta; else memset(out, 0, sizeof(*out));
    return (uint8_t)have_stored_meta;
}
uint8_t Metadata_EraseAndWrite(const FirmwareMetadata_t *meta) { stored_meta = *meta; have_stored_meta = 1; return 1; }

/* ---- the trust table and the signature ------------------------------------------------------------------------------------------ */
static const TrustKeys_t trust_keys = {1, {TRUST_FLAG_CURRENT, 0}, {{1, 2, 3, 4, 5, 6, 7, 8}, {0}}, {{9}, {0}}};
const TrustKeys_t *Trust_Active(void) { return &trust_keys; }
uint32_t Trust_MinCounter(void) { return 0; }

int UpdateSignature_Verify(const uint8_t *msg, uint32_t len, const uint8_t signature[UPDATE_SIGNATURE_SIZE], const uint8_t public_key[UPDATE_PUBLIC_KEY_SIZE])
{
    uint8_t digest[32];
    (void)public_key;
    sha256_buffer(msg, len, digest);
    return memcmp(digest, signature, 32) == 0;
}

#include "bootloader_protocol.c"

/* ---- an update --------------------------------------------------------------------------------------------------------------- */
#define IMAGE_SIZE 5000u

typedef struct {
    uint8_t image[IMAGE_SIZE];
    uint8_t header[IMAGE_HEADER_SIZE];
    uint8_t signature[IMAGE_SIGNATURE_SIZE];
    uint32_t crc;
    uint16_t major, minor, patch;
} Update;

static void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_le32(uint8_t *p, uint32_t v) { put_le16(p, (uint16_t)v); put_le16(p + 2, (uint16_t)(v >> 16)); }

#if defined(HYDRA_TEST_CM7)
#define RAM_BASE D1_AXISRAM_BASE
#else
#define RAM_BASE D2_AHBSRAM_BASE
#endif

static void make_update(Update *u, uint16_t major, uint16_t minor, uint16_t patch)
{
    memset(u, 0, sizeof(*u));
    for (uint32_t i = 0; i < IMAGE_SIZE; i++) u->image[i] = (uint8_t)(i * 7u + patch);
    const uint32_t sp = RAM_BASE + 0x8000UL, reset = MAIN_APP_ADDR + 0x101UL;
    put_le32(u->image, sp);
    put_le32(u->image + 4, reset);
    u->crc = CRC32_Finalize(CRC32_Update(0xFFFFFFFFUL, u->image, IMAGE_SIZE));
    u->major = major;
    u->minor = minor;
    u->patch = patch;
    put_le32(u->header + 0, IMAGE_HEADER_MAGIC);
    put_le16(u->header + 4, IMAGE_HEADER_FORMAT_2);
    put_le32(u->header + 8, THIS_HARDWARE_ID);
    put_le16(u->header + 12, major);
    put_le16(u->header + 14, minor);
    put_le16(u->header + 16, patch);
    put_le32(u->header + 20, IMAGE_SIZE);
    put_le32(u->header + 24, MAIN_APP_ADDR);
    put_le32(u->header + 28, sp);
    put_le32(u->header + 32, reset);
    put_le32(u->header + 36, u->crc);
    put_le32(u->header + 40, 1u);
    memcpy(u->header + 44, trust_keys.key_id[0], IMAGE_KEY_ID_SIZE);

    uint8_t signed_bytes[IMAGE_HEADER_SIZE + IMAGE_SIZE], digest[32], message[IMAGE_MESSAGE_2_LEN];
    memcpy(signed_bytes, u->header, IMAGE_HEADER_SIZE);
    memcpy(signed_bytes + IMAGE_HEADER_SIZE, u->image, IMAGE_SIZE);
    sha256_buffer(signed_bytes, sizeof(signed_bytes), digest);
    ImageHeader_SignatureMessage2(digest, message);
    sha256_buffer(message, sizeof(message), u->signature);
}

static void start(uint32_t size)
{
    uint8_t d[8];
    d[0] = (uint8_t)(size >> 24); d[1] = (uint8_t)(size >> 16); d[2] = (uint8_t)(size >> 8); d[3] = (uint8_t)size;
    const uint32_t hw = THIS_HARDWARE_ID;
    d[4] = (uint8_t)(hw >> 24); d[5] = (uint8_t)(hw >> 16); d[6] = (uint8_t)(hw >> 8); d[7] = (uint8_t)hw;
    (void)HandleStartUpdate(d);
}

static void send(const Update *u)
{
    uint8_t d[8];
    start(IMAGE_SIZE);
    for (int i = 0; i < 8; i++) { memcpy(d, u->signature + 8 * i, 8); HandleHmacChunk(d); }
    for (int i = 0; i < 8; i++) { memcpy(d, u->header + 8 * i, 8); HandleImageHeaderChunk(d); }
    for (uint32_t off = 0; off < IMAGE_SIZE; off += 8) {
        const uint32_t n = IMAGE_SIZE - off < 8 ? IMAGE_SIZE - off : 8;
        memset(d, 0, sizeof(d));
        memcpy(d, u->image + off, n);
        HandleData(d, n);
    }
    d[0] = (uint8_t)(u->crc >> 24); d[1] = (uint8_t)(u->crc >> 16); d[2] = (uint8_t)(u->crc >> 8); d[3] = (uint8_t)u->crc;
    d[4] = (uint8_t)(u->major >> 8); d[5] = (uint8_t)u->major; d[6] = (uint8_t)(u->minor >> 8); d[7] = (uint8_t)u->minor;
    HandleEndUpdate(d);
}

static int installed(const Update *u)
{
    return stored_meta.state == META_STATE_APP_VALID && stored_meta.version_patch == u->patch && memcmp(at(MAIN_APP_ADDR), u->image, IMAGE_SIZE) == 0;
}

static void reset_world(void)
{
    memset((void *)FLASH_LOW, 0xFF, FLASH_BYTES);
    memset(&stored_meta, 0, sizeof(stored_meta));
    have_stored_meta = 0;
    update_in_progress = 0;
    update_failed = 0;
    resets = 0;
}

static Update first, second;

static void test_a_signed_update_installs(void)
{
    printf("  a signed update installs\n");
    reset_world();
    make_update(&first, 1, 2, 3);
    send(&first);
    CHECK(installed(&first), "the image is in the main slot and the metadata says so");
    CHECK(ApplicationIsValid() == 1, "and it is the application that starts");
}

static void test_a_wrong_signature_never_reaches_the_main_slot(void)
{
    printf("  a wrong signature\n");
    reset_world();
    make_update(&first, 1, 2, 3);
    first.signature[5] ^= 1u;
    send(&first);
    CHECK(update_failed == 1, "the update is refused");
    CHECK(at(MAIN_APP_ADDR)[0] == 0xFF && !have_stored_meta, "and neither the main slot nor the metadata was written");
}

static void test_the_same_version_is_refused_over_a_good_application_and_repairs_a_damaged_one(void)
{
    printf("  the same version: refused over a good application, accepted over a damaged one\n");
    reset_world();
    make_update(&first, 1, 2, 3);
    send(&first);
    update_in_progress = 0;
    send(&first);
    CHECK(update_failed == 1, "the same version is not installed over a good application");
    at(MAIN_APP_ADDR)[100] ^= 0x40u;
    update_in_progress = 0;
    send(&first);
    CHECK(update_failed == 0 && installed(&first), "it repairs a damaged one");
    at(MAIN_APP_ADDR)[100] ^= 0x40u;
    update_in_progress = 0;
    make_update(&second, 1, 2, 2);
    send(&second);
    CHECK(update_failed == 1, "an older version is still refused over a damaged one");
}

static void test_a_new_start_gives_up_a_pending_copy(void)
{
    printf("  a new start over a copy that was still pending\n");
    reset_world();
    make_update(&first, 1, 2, 3);
    send(&first);
    stored_meta.state = META_STATE_COPY_PENDING;
    update_in_progress = 0;
    start(IMAGE_SIZE);
    CHECK(stored_meta.state != META_STATE_COPY_PENDING, "the start-up will not copy the erased staging area");
}

#if !defined(HYDRA_TEST_CM7)
static void read_at(uint32_t offset, SpiOtaFrame_t *out)
{
    const uint8_t d[4] = {(uint8_t)(offset >> 24), (uint8_t)(offset >> 16), (uint8_t)(offset >> 8), (uint8_t)offset};
    HandleReadbackStart(d, 4);
    CHECK(Protocol_TakePendingResponse(out) == 1, "every read is answered");
}

static void test_a_read_back_cut_half_way_starts_again_at_the_beginning(void)
{
    static uint8_t copy[IMAGE_SIZE];
    SpiOtaFrame_t frame;
    printf("  a read-back that was cut and asked again\n");
    reset_world();
    make_update(&first, 1, 2, 3);
    send(&first);
    update_in_progress = 0;
    (void)Protocol_TakePendingResponse(&frame);
    HandleReadbackStart(NULL, 0);
    CHECK(Protocol_TakePendingResponse(&frame) == 1 && frame.dlc == 4 && frame.payload[2] == (IMAGE_SIZE >> 8) && frame.payload[3] == (IMAGE_SIZE & 0xFFu), "a request without an offset tells the size");
    for (uint32_t off = 0; off < 80u; off += 8) read_at(off, &frame); /* ten pieces, then the host gives up */
    for (uint32_t off = 0; off < IMAGE_SIZE; off += frame.dlc) {
        read_at(off, &frame);
        CHECK(frame.frame_type == OFS_BACKUP_READ_RESPONSE && frame.dlc > 0 && frame.dlc <= 8, "a piece");
        if (frame.frame_type != OFS_BACKUP_READ_RESPONSE || frame.dlc == 0) return;
        memcpy(copy + off, frame.payload, frame.dlc);
    }
    CHECK(memcmp(copy, first.image, IMAGE_SIZE) == 0, "what was read is the image");
    read_at(IMAGE_SIZE, &frame);
    const uint32_t crc = ((uint32_t)frame.payload[4] << 24) | ((uint32_t)frame.payload[5] << 16) | ((uint32_t)frame.payload[6] << 8) | frame.payload[7];
    CHECK(frame.frame_type == OFS_BACKUP_READ_END && frame.dlc == 8 && frame.payload[3] == (IMAGE_SIZE & 0xFFu) && crc == first.crc, "the end says the length and the CRC");
}
#endif

#if !defined(HYDRA_TEST_CM7) && HYDRA_OWNER_HOST_SPI != HYDRA_OWNER_CM4
/* H757: the CM4 has no bus of its own, so an answer must reach the gateway through the mailbox. */
static void test_an_answer_goes_to_the_gateway_through_the_mailbox(void)
{
    printf("  the answers go through the mailbox\n");
    reset_world();
    memset((void *)IPC_MAILBOX, 0, sizeof(*IPC_MAILBOX));
    HandleErrorCounterQuery();
    CHECK(IPC_MAILBOX->resp.frame_type == OFS_ERROR_COUNTERS_RESPONSE && IPC_MAILBOX->resp.dlc == 2, "the answer is posted for the gateway");
}
#endif

int main(void)
{
    printf("HYDRA-UMC host tests - H745 bootloader update flow\n");
    void *flash = mmap((void *)FLASH_LOW, FLASH_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    void *mailbox = mmap((void *)IPC_MAILBOX_BASE, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (flash != (void *)FLASH_LOW || mailbox != (void *)IPC_MAILBOX_BASE) {
        printf("  SKIP: cannot map the addresses of the chip on this host\n");
        return 0;
    }
    test_a_signed_update_installs();
    test_a_wrong_signature_never_reaches_the_main_slot();
    test_the_same_version_is_refused_over_a_good_application_and_repairs_a_damaged_one();
    test_a_new_start_gives_up_a_pending_copy();
#if !defined(HYDRA_TEST_CM7)
    test_a_read_back_cut_half_way_starts_again_at_the_beginning();
#endif
#if !defined(HYDRA_TEST_CM7) && HYDRA_OWNER_HOST_SPI != HYDRA_OWNER_CM4
    test_an_answer_goes_to_the_gateway_through_the_mailbox();
#endif
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("all H745 update flow tests passed\n");
    return 0;
}

#else

int main(void)
{
    printf("HYDRA-UMC host tests - H745 update flow: skipped (needs Linux on x86-64)\n");
    return 0;
}

#endif
