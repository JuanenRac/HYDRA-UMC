/* =============================================================================
 * HYDRA-UMC Firmware - host tests of the update of the CM4 through the CM7 on the H757 (Common/cm4_relay.h)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The whole CM4 bootloader (bootloader_main.c and bootloader_protocol.c, H757 profile) runs in one thread and the CM7 side (the state machine of the SPI master and the relay) in
 * another, over one mailbox and hardware semaphores that only their owner can release. The host of the SPI link is a double that speaks its frames. The flash is held at the real
 * addresses; the flash driver, the metadata store, the trust table and the signature check are stand-ins (the signature is "valid" when its first 32 bytes are the SHA-256 of the
 * signed message). The clock of the chip runs TIME_SCALE times faster than the host's, so the waits of seconds of the bootloader take less.
 * Evidence: simulator.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>

#if defined(__linux__) && defined(__x86_64__)
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <sys/mman.h>
#include <time.h>

#include "stm32h7xx_hal.h"
#include "bootloader_common.h"
#include "bootloader_crypto.h"
#include "bootloader_flash.h"
#include "bootloader_trust.h"
#include "update_signature.h"
#include "ipc_mailbox.h"
#include "cm4_relay.h"

#define TIME_SCALE 5u
#define CORE_CM4_ID 4
#define CORE_CM7_ID 7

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
enum { CM4_RUNNING = 0, CM4_JUMPED = 1, CM4_RESET = 2, CM4_STOPPED = 3 };

static __thread int this_core = CORE_CM7_ID;
static jmp_buf cm4_exit;
static volatile int cm4_end, cm4_stop;
static volatile int peripheral_resets;  /* HAL_DeInit / HAL_RCC_DeInit from the CM4: they would reset what the CM7 is using */
static int semaphore[32];

FDCAN_HandleTypeDef hfdcan1;
SPI_HandleTypeDef hspi1;
FLASH_TypeDef host_flash_registers;
SCB_Type host_scb;
SysTick_Type host_systick;
GPIO_TypeDef host_gpioa, host_gpiob;

static uint64_t host_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}
static void host_sleep_ms(uint32_t ms)
{
    const struct timespec t = {(time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L};
    nanosleep(&t, NULL);
}

static void cm4_leave(int how)
{
    cm4_end = how;
    longjmp(cm4_exit, 1);
}

uint32_t HAL_GetTick(void) { return (uint32_t)(host_us() * TIME_SCALE / 1000u); }
void HAL_Delay(uint32_t ms) { host_sleep_ms(ms / TIME_SCALE + 1u); }
HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *h)
{
    (void)h;
    if (this_core == CORE_CM4_ID && cm4_stop) cm4_leave(CM4_STOPPED);
    sched_yield();
    return HAL_OK;
}
uint32_t HAL_HSEM_IsSemTaken(uint32_t id) { return __atomic_load_n(&semaphore[id], __ATOMIC_SEQ_CST) != 0; }
uint32_t HAL_HSEM_FastTake(uint32_t id)
{
    int expected = 0;
    return __atomic_compare_exchange_n(&semaphore[id], &expected, this_core, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST) ? HAL_OK : HAL_ERROR;
}
void HAL_HSEM_Release(uint32_t id, uint32_t process)
{
    int expected = this_core;
    (void)process;
    (void)__atomic_compare_exchange_n(&semaphore[id], &expected, 0, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
uint32_t HAL_FDCAN_GetTxFifoFreeLevel(FDCAN_HandleTypeDef *h) { (void)h; return 8; }
HAL_StatusTypeDef HAL_FDCAN_AddMessageToTxFifoQ(FDCAN_HandleTypeDef *h, FDCAN_TxHeaderTypeDef *header, uint8_t *data) { (void)h; (void)header; (void)data; return HAL_OK; }
uint32_t HAL_FDCAN_GetRxFifoFillLevel(FDCAN_HandleTypeDef *h, uint32_t fifo) { (void)h; (void)fifo; return 0; }
HAL_StatusTypeDef HAL_FDCAN_GetRxMessage(FDCAN_HandleTypeDef *h, uint32_t fifo, FDCAN_RxHeaderTypeDef *header, uint8_t *data) { (void)h; (void)fifo; (void)header; (void)data; return HAL_ERROR; }
HAL_StatusTypeDef HAL_FDCAN_DeInit(FDCAN_HandleTypeDef *h) { (void)h; return HAL_OK; }
HAL_StatusTypeDef HAL_SPI_DeInit(SPI_HandleTypeDef *h) { (void)h; return HAL_OK; }
void HAL_NVIC_DisableIRQ(int irq) { (void)irq; }
void HAL_RCC_DeInit(void) { peripheral_resets++; }
void HAL_DeInit(void) { peripheral_resets++; }
void __disable_irq(void) {}
void __set_MSP(uint32_t top) { (void)top; cm4_leave(CM4_JUMPED); } /* the last thing before the application starts */
void NVIC_SystemReset(void) { cm4_leave(CM4_RESET); }

/* ---- what bootloader_main.c needs beyond the protocol ------------------------------------------------------------------------- */
#define IWDG2 ((void *)2)
#define IWDG_PRESCALER_32 3u
#define IWDG_WINDOW_DISABLE 0x0FFFu
#define RCC_FLAG_IWDG2RST 0
#define RCC_FLAG_WWDG2RST 1
#define __HAL_RCC_C2_GET_FLAG(flag) ((void)(flag), 0)
#define __HAL_RCC_C2_CLEAR_RESET_FLAGS() ((void)0)
#define __HAL_RCC_HSEM_CLK_ENABLE() ((void)0)
HAL_StatusTypeDef HAL_IWDG_Init(IWDG_HandleTypeDef *h) { (void)h; return HAL_OK; }
HAL_StatusTypeDef HAL_Init(void) { return HAL_OK; }
void HAL_IncTick(void) {}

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
#define main cm4_boot_main
#include "bootloader_main.c"
#undef main

/* ---- the image the host holds: header, image, signature ------------------------------------------------------------------------- */
#define IMAGE_SIZE 5000u
#define BLOB_SIZE (IMAGE_HEADER_SIZE + IMAGE_SIZE + IMAGE_SIGNATURE_SIZE)

static uint8_t blob[BLOB_SIZE];
static uint16_t offered[3];

static void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_le32(uint8_t *p, uint32_t v) { put_le16(p, (uint16_t)v); put_le16(p + 2, (uint16_t)(v >> 16)); }

static void make_blob(uint16_t major, uint16_t minor, uint16_t patch)
{
    uint8_t *header = blob, *image = blob + IMAGE_HEADER_SIZE, *signature = image + IMAGE_SIZE;
    static uint8_t signed_bytes[IMAGE_HEADER_SIZE + IMAGE_SIZE];
    uint8_t digest[32], message[IMAGE_MESSAGE_2_LEN];
    memset(blob, 0, sizeof blob);
    for (uint32_t i = 0; i < IMAGE_SIZE; i++) image[i] = (uint8_t)(i * 7u + patch);
    const uint32_t sp = D2_AHBSRAM_BASE + 0x8000UL, reset = MAIN_APP_ADDR + 0x101UL;
    put_le32(image, sp);
    put_le32(image + 4, reset);
    const uint32_t crc = CRC32_Finalize(CRC32_Update(0xFFFFFFFFUL, image, IMAGE_SIZE));
    put_le32(header + 0, IMAGE_HEADER_MAGIC);
    put_le16(header + 4, IMAGE_HEADER_FORMAT_2);
    put_le32(header + 8, THIS_HARDWARE_ID);
    put_le16(header + 12, major);
    put_le16(header + 14, minor);
    put_le16(header + 16, patch);
    put_le32(header + 20, IMAGE_SIZE);
    put_le32(header + 24, MAIN_APP_ADDR);
    put_le32(header + 28, sp);
    put_le32(header + 32, reset);
    put_le32(header + 36, crc);
    put_le32(header + 40, 1u);
    memcpy(header + 44, trust_keys.key_id[0], IMAGE_KEY_ID_SIZE);
    memcpy(signed_bytes, header, IMAGE_HEADER_SIZE);
    memcpy(signed_bytes + IMAGE_HEADER_SIZE, image, IMAGE_SIZE);
    sha256_buffer(signed_bytes, sizeof signed_bytes, digest);
    ImageHeader_SignatureMessage2(digest, message);
    sha256_buffer(message, sizeof message, signature);
    offered[0] = major;
    offered[1] = minor;
    offered[2] = patch;
}

/* ---- the host of the SPI link ---------------------------------------------------------------------------------------------------- */
static struct {
    int refuse;               /* nothing to offer */
    uint32_t think_ms;        /* how long READY takes after the HELLO, in the clock of the chip */
    int die_after_pages;      /* the link stops answering after this many pages (0: never) */
    int hellos, pages;
    uint32_t hello_hw_id, hello_link;
    uint16_t hello_installed[3];
    uint8_t answer[SBM_MAX_FRAME];
    uint32_t answer_length;
    uint32_t ready_at;
} host;

static int HostSend(void *ctx, const uint8_t *tx, uint32_t tx_len)
{
    uint8_t type = 0;
    uint16_t sequence = 0, length = 0;
    const uint8_t *payload = NULL;
    (void)ctx;
    host.answer_length = 0;
    host.ready_at = HAL_GetTick();
    if (Sbm_Decode(tx, tx_len, 0, &type, &sequence, &payload, &length) != SBM_OK) return 1;
    if (type == SBM_T_HELLO) {
        host.hellos++;
        host.ready_at += host.think_ms;
        host.hello_hw_id = Sbm_Get32(payload);
        host.hello_link = Sbm_Get32(payload + 4);
        for (uint32_t i = 0; i < 3u; i++) host.hello_installed[i] = Sbm_Get16(payload + 8 + 2u * i);
        if (host.refuse) {
            host.answer_length = Sbm_Encode(host.answer, SBM_T_REFUSE, sequence, NULL, 0);
        } else {
            uint8_t offer[SBM_OFFER_BYTES] = {0};
            Sbm_Put32(offer, BLOB_SIZE);
            for (uint32_t i = 0; i < 3u; i++) Sbm_Put16(offer + 4 + 2u * i, offered[i]);
            memcpy(offer + 16, "H757-CM4", 8);
            host.answer_length = Sbm_Encode(host.answer, SBM_T_OFFER, sequence, offer, sizeof offer);
        }
    } else if (type == SBM_T_GET_PAGE) {
        uint8_t page[4u + SBM_PAGE_BYTES];
        const uint32_t offset = Sbm_Get32(payload), want = Sbm_Get32(payload + 4);
        if (host.die_after_pages && host.pages >= host.die_after_pages) return 1;
        host.pages++;
        Sbm_Put32(page, offset);
        memcpy(page + 4, blob + offset, want);
        host.answer_length = Sbm_Encode(host.answer, SBM_T_PAGE, sequence, page, (uint16_t)(4u + want));
    } else {
        host.answer_length = Sbm_Encode(host.answer, SBM_T_REFUSE, sequence, NULL, 0);
    }
    return 1;
}
static int HostReady(void *ctx)
{
    (void)ctx;
    host_sleep_ms(1);
    return HAL_GetTick() >= host.ready_at;
}
static int HostReceive(void *ctx, uint8_t *rx, uint32_t rx_len)
{
    (void)ctx;
    memset(rx, 0xFF, rx_len);
    memcpy(rx, host.answer, host.answer_length);
    return 1;
}
static void HostNonce(void *ctx, uint8_t out[SBM_NONCE_BYTES]) { (void)ctx; memset(out, 0x5A, SBM_NONCE_BYTES); }
static const SbmOps HOST_LINK = {HostSend, HostReceive, HostReady, HostNonce, NULL, NULL, NULL, NULL, NULL};

/* ---- the two cores -------------------------------------------------------------------------------------------------------------- */
static uint32_t Cm7Tick(void *ctx) { (void)ctx; return HAL_GetTick(); }
static void Cm7Refresh(void *ctx) { (void)ctx; sched_yield(); }
static int Cm7Taken(void *ctx, uint32_t c) { (void)ctx; return (int)HAL_HSEM_IsSemTaken(c); }
static int Cm7Take(void *ctx, uint32_t c) { (void)ctx; return HAL_HSEM_FastTake(c) == HAL_OK; }
static void Cm7Release(void *ctx, uint32_t c) { (void)ctx; HAL_HSEM_Release(c, 0); }
static void Cm7Barrier(void *ctx) { (void)ctx; __sync_synchronize(); }
static const IpcOps CM7_IPC = {Cm7Tick, Cm7Refresh, Cm7Taken, Cm7Take, Cm7Release, Cm7Barrier};

static void *cm4_thread(void *arg)
{
    (void)arg;
    this_core = CORE_CM4_ID;
    if (setjmp(cm4_exit) == 0) (void)cm4_boot_main();
    return NULL;
}

static pthread_t cm4;
static Cm4Relay relay;
static SbmSession session;

static void power_on(void)
{
    memset(semaphore, 0, sizeof semaphore);
    memset((void *)IPC_MAILBOX, 0, sizeof(*IPC_MAILBOX));
    update_in_progress = 0;
    update_failed = 0;
    cm4_end = CM4_RUNNING;
    cm4_stop = 0;
    peripheral_resets = 0;
    memset(&host, 0, sizeof host);
    pthread_create(&cm4, NULL, cm4_thread, NULL);
}

static SbmResult attempt(void)
{
    memset(&relay, 0, sizeof relay);
    relay.ipc = &CM7_IPC;
    relay.mailbox = IPC_MAILBOX;
    relay.link = &HOST_LINK;
    return Cm4r_Attempt(&relay, &session, 1, 100000u);
}

/* Waits for the CM4 to leave its bootloader; 0 when it is still there after `ms` of the clock of the chip (it is then stopped). */
static int cm4_left(uint32_t ms)
{
    const uint32_t start = HAL_GetTick();
    while (cm4_end == CM4_RUNNING && HAL_GetTick() - start < ms) host_sleep_ms(2);
    const int left = cm4_end != CM4_RUNNING;
    cm4_stop = 1;
    pthread_join(cm4, NULL);
    return left;
}

static void forget_the_application(void)
{
    memset((void *)FLASH_LOW, 0xFF, FLASH_BYTES);
    memset(&stored_meta, 0, sizeof stored_meta);
    have_stored_meta = 0;
}

static int application_is(uint16_t patch)
{
    static uint8_t image[IMAGE_SIZE];
    for (uint32_t i = 0; i < IMAGE_SIZE; i++) image[i] = (uint8_t)(i * 7u + patch);
    put_le32(image, D2_AHBSRAM_BASE + 0x8000UL);
    put_le32(image + 4, MAIN_APP_ADDR + 0x101UL);
    return stored_meta.state == META_STATE_APP_VALID && stored_meta.version_patch == patch && memcmp(at(MAIN_APP_ADDR), image, IMAGE_SIZE) == 0;
}

static void test_a_cm4_with_no_application_gets_one_from_the_host(void)
{
    printf("  a CM4 with no application takes the image of the host\n");
    forget_the_application();
    make_blob(1, 2, 3);
    power_on();
    const SbmResult result = attempt();
    CHECK(result == SBM_RESULT_ACCEPTED, "the CM4 verified and installed it");
    CHECK(cm4_left(5000) && cm4_end == CM4_RESET, "and reset the chip");
    CHECK(application_is(3), "the image is in the main slot and the metadata says so");
    CHECK(host.hello_hw_id == 0x48374334u && host.hello_link == 0x08140000u, "the host was asked for the CM4");
}

static void test_the_cm4_waits_while_the_cm7_talks_to_a_slow_host(void)
{
    printf("  a host that takes longer than the listening window of the CM4\n");
    make_blob(1, 2, 4);
    power_on();
    host.think_ms = 1500;
    const SbmResult result = attempt();
    CHECK(result == SBM_RESULT_ACCEPTED, "the CM4 was still listening");
    CHECK(cm4_left(5000) && cm4_end == CM4_RESET && application_is(4), "the update is installed");
    CHECK(host.hello_installed[0] == 1 && host.hello_installed[1] == 2 && host.hello_installed[2] == 3, "the HELLO carried the installed version of the CM4");
}

static void test_nothing_to_offer_leaves_the_cm4_to_start_its_application(void)
{
    printf("  a host with nothing to offer\n");
    power_on();
    host.refuse = 1;
    CHECK(attempt() == SBM_RESULT_REFUSED, "refused by the host");
    CHECK(cm4_left(5000) && cm4_end == CM4_JUMPED, "the CM4 starts its application");
    CHECK(peripheral_resets == 0, "without resetting the peripherals the CM7 is using");
    CHECK(application_is(4), "the application is the same");
}

static void test_a_refused_image_changes_nothing_and_does_not_reset_the_chip(void)
{
    printf("  a damaged signature\n");
    make_blob(1, 2, 5);
    blob[BLOB_SIZE - 60] ^= 1u;
    power_on();
    CHECK(attempt() == SBM_RESULT_REFUSED && session.why == SBM_WHY_VERIFY, "the CM4 refused it");
    CHECK(cm4_left(30000) && cm4_end == CM4_JUMPED, "the CM4 returns to its application with no reset of the chip (a reset would ask the host again, for ever)");
    CHECK(application_is(4), "and the application is untouched");
}

static void test_an_older_version_is_refused_by_the_cm4(void)
{
    printf("  an older version\n");
    make_blob(1, 2, 2);
    power_on();
    CHECK(attempt() == SBM_RESULT_REFUSED, "the anti-rollback of the CM4 decides");
    CHECK(cm4_left(30000) && cm4_end == CM4_JUMPED && application_is(4), "the application is untouched");
}

static void test_a_link_cut_half_way_leaves_the_application_and_can_be_retried(void)
{
    printf("  the link cut half way\n");
    make_blob(1, 2, 6);
    power_on();
    host.die_after_pages = 12;
    CHECK(attempt() == SBM_RESULT_FAILED, "the attempt failed");
    CHECK(cm4_left(30000) && cm4_end == CM4_JUMPED && application_is(4), "the CM4 closes the update and starts the application it had");
    power_on();
    CHECK(attempt() == SBM_RESULT_ACCEPTED, "the next start brings the whole image");
    CHECK(cm4_left(5000) && cm4_end == CM4_RESET && application_is(6), "and it is installed");
}

static void test_a_silent_cm4_does_not_involve_the_host(void)
{
    printf("  no CM4 bootloader answers\n");
    memset(semaphore, 0, sizeof semaphore);
    memset((void *)IPC_MAILBOX, 0, sizeof(*IPC_MAILBOX));
    memset(&host, 0, sizeof host);
    CHECK(attempt() == SBM_RESULT_FAILED && host.hellos == 0, "the host is not asked");
    CHECK(Cm4r_Attempt(&relay, &session, 0, 10u) == SBM_RESULT_DISABLED, "with the switch off nothing is done");
}

int main(void)
{
    printf("HYDRA-UMC host tests - update of the CM4 through the CM7 (H757)\n");
    void *flash = mmap((void *)FLASH_LOW, FLASH_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    void *mailbox = mmap((void *)IPC_MAILBOX_BASE, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (flash != (void *)FLASH_LOW || mailbox != (void *)IPC_MAILBOX_BASE) {
        printf("  SKIP: cannot map the addresses of the chip on this host\n");
        return 0;
    }
    test_a_cm4_with_no_application_gets_one_from_the_host();
    test_the_cm4_waits_while_the_cm7_talks_to_a_slow_host();
    test_nothing_to_offer_leaves_the_cm4_to_start_its_application();
    test_a_refused_image_changes_nothing_and_does_not_reset_the_chip();
    test_an_older_version_is_refused_by_the_cm4();
    test_a_link_cut_half_way_leaves_the_application_and_can_be_retried();
    test_a_silent_cm4_does_not_involve_the_host();
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("all CM4 relay tests passed\n");
    return 0;
}

#else

int main(void)
{
    printf("HYDRA-UMC host tests - update of the CM4 through the CM7: skipped (needs Linux on x86-64)\n");
    return 0;
}

#endif
