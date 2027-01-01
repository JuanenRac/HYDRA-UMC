/* =============================================================================
 * HYDRA-UMC Firmware - host tests of the metadata log when a power cut left a word that cannot be read (flash_ecc.h)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The H7 answers a read of such a word with a bus fault. Here the 4 KB page that holds it has no access at all, so a read that is not guarded ends the
 * test with a segmentation fault, as the bootloader would end in its fault loop. The hooks of flash_ecc.h open the page for the guarded read and report
 * the error; an erase of the sector makes the word good again. Compiled against the bootloader_flash.c of the CM4 and of the CM7, with the log in one
 * sector and in two (HYDRA_META_AB). Evidence: simulator; the real cut of the power is bench row 25 of docs/BENCH_TESTS.md.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>

#if defined(__linux__) && defined(__x86_64__)
#include <sys/mman.h>
#include <ucontext.h>

#include "stm32h7xx_hal.h"

#define FLASH_ALL_BASE   0x08000000UL
#define FLASH_ALL_BYTES  0x00200000UL
#define PAGE_BYTES       4096UL
#define WORD_BYTES       32u

static int failures;

#define CHECK(cond, msg) \
    do { \
        if (!(cond)) { \
            printf("  FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__); \
            failures++; \
        } \
    } while (0)

SPI_HandleTypeDef hspi1;
FDCAN_HandleTypeDef hfdcan1;
IWDG_HandleTypeDef hiwdg;

static uint8_t *flash_mem;
static uintptr_t bad_word;   /* address of the flash word that cannot be read; 0 = none */
static uintptr_t flaky_word; /* a flash word that reads `flaky_good_reads` times and then no more; 0 = none */
static unsigned flaky_good_reads;

static void page_access(int protection)
{
    if (bad_word) mprotect((void *)(bad_word & ~(PAGE_BYTES - 1UL)), PAGE_BYTES, protection);
}

static void spoil(uint32_t address)
{
    page_access(PROT_READ | PROT_WRITE);
    bad_word = address & ~(uint32_t)(WORD_BYTES - 1u);
    page_access(PROT_NONE);
}

static void heal(void)
{
    page_access(PROT_READ | PROT_WRITE);
    bad_word = 0;
}

void FlashEccHook_Enter(void) { page_access(PROT_READ); }
void FlashEccHook_Leave(void) { page_access(PROT_NONE); }

uint8_t FlashEccHook_TookError(const void *address, uint32_t length)
{
    const uintptr_t from = (uintptr_t)address;
    if (flaky_word && from < flaky_word + WORD_BYTES && flaky_word < from + length) {
        if (flaky_good_reads == 0u) return 1;
        flaky_good_reads--;
    }
    return bad_word && from < bad_word + WORD_BYTES && bad_word < from + length;
}

HAL_StatusTypeDef HAL_FLASH_Unlock(void) { return HAL_OK; }
HAL_StatusTypeDef HAL_FLASH_Lock(void) { return HAL_OK; }
HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *h) { (void)h; return HAL_OK; }
void CAN_SendHeartbeat(uint8_t status, uint8_t progress_percent) { (void)status; (void)progress_percent; }

HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef *init, uint32_t *sector_error)
{
    const uint32_t start = (init->Banks == FLASH_BANK_2 ? 0x08100000UL : 0x08000000UL) + init->Sector * FLASH_SECTOR_SIZE;
    *sector_error = 0xFFFFFFFFUL;
    if (bad_word >= start && bad_word < start + FLASH_SECTOR_SIZE) heal();
    memset(flash_mem + (start - FLASH_ALL_BASE), 0xFF, FLASH_SECTOR_SIZE);
    return HAL_OK;
}

HAL_StatusTypeDef HAL_FLASH_Program(uint32_t type, uint32_t address, uint32_t data_address)
{
    (void)type;
    uint8_t *cell = flash_mem + (address - FLASH_ALL_BASE);
    for (unsigned i = 0; i < WORD_BYTES; i++) {
        if (cell[i] != 0xFF) return HAL_ERROR;
    }
    memcpy(cell, (const void *)(uintptr_t)data_address, WORD_BYTES);
    return HAL_OK;
}

#include "bootloader_flash.c"

static void reset_world(void)
{
    heal();
    memset(flash_mem, 0xFF, FLASH_ALL_BYTES);
}

static FirmwareMetadata_t state(uint32_t patch)
{
    FirmwareMetadata_t meta;
    memset(&meta, 0, sizeof(meta));
    meta.magic = METADATA_MAGIC_VALID;
    meta.state = META_STATE_APP_VALID;
    meta.version_patch = patch;
    return meta;
}

static uint32_t stored_patch(void)
{
    FirmwareMetadata_t meta;
    return Metadata_Read(&meta) ? meta.version_patch : 0xFFFFFFFFu;
}

/* Records 1..count, one after another from the start of the log. */
static void write_records(uint32_t count)
{
    for (uint32_t i = 1; i <= count; i++) {
        const FirmwareMetadata_t meta = state(i);
        CHECK(Metadata_EraseAndWrite(&meta) == 1, "a record is written");
    }
}

static void test_a_record_that_stops_reading_after_it_was_found_gives_nothing(void)
{
    printf("  a record that reads when it is searched for and not when it is copied\n");
    int refused = 0;
    for (unsigned good = 0; good < 16u; good++) {
        reset_world();
        write_records(1);
        FirmwareMetadata_t meta;
        memset(&meta, 0x5A, sizeof(meta));
        flaky_word = (uintptr_t)METADATA_ADDR;
        flaky_good_reads = good;
        const uint8_t read = Metadata_Read(&meta);
        flaky_word = 0;
        CHECK(read ? meta.version_patch == 1u : (meta.magic == 0u && meta.version_patch == 0u), "the whole record or nothing");
        if (!read && good > 0u) refused = 1;
    }
    CHECK(refused == 1, "a record lost between the search and the copy is not used");
}

static void test_a_cut_record_falls_back_and_the_log_goes_on(void)
{
    printf("  a record cut by a power loss, not readable\n");
    reset_world();
    write_records(128);   /* the last one ends where a page ends: what is written next does not share its page */
    spoil(METADATA_ADDR + 127u * META_RECORD_SIZE + 64u);
    CHECK(stored_patch() == 127u, "the previous record is the state");
    const FirmwareMetadata_t next = state(500);
    CHECK(Metadata_EraseAndWrite(&next) == 1, "a new record is written after the unreadable one");
    CHECK(stored_patch() == 500u, "and is the state");
}

#if HYDRA_META_AB
static void test_a_cut_erase_of_the_other_sector(void)
{
    printf("  the other sector left unreadable by a cut erase\n");
    reset_world();
    write_records(META_RECORD_SLOTS);
    spoil(METADATA_B_ADDR);
    CHECK(stored_patch() == META_RECORD_SLOTS, "the full sector is still the state");
    const FirmwareMetadata_t next = state(7000);
    CHECK(Metadata_EraseAndWrite(&next) == 1, "the unreadable sector is erased and takes the record");
    CHECK(bad_word == 0, "it was erased, not written over");
    CHECK(stored_patch() == 7000u, "and the record is the state");
}
#endif

static void test_an_application_with_an_unreadable_word(void)
{
    printf("  an application image with an unreadable word\n");
    reset_world();
    CHECK(FlashEcc_Readable((const void *)(uintptr_t)MAIN_APP_ADDR, 10000u) == 1, "a good image reads");
    spoil(MAIN_APP_ADDR + 8000u);
    CHECK(FlashEcc_Readable((const void *)(uintptr_t)MAIN_APP_ADDR, 10000u) == 0, "a spoilt one is said to be so");
    CHECK(FlashEcc_Readable((const void *)(uintptr_t)MAIN_APP_ADDR, 4000u) == 1, "up to the bad word it reads");
}

static ucontext_t main_context, test_context;

static void run_all(void)
{
    test_a_record_that_stops_reading_after_it_was_found_gives_nothing();
    test_a_cut_record_falls_back_and_the_log_goes_on();
#if HYDRA_META_AB
    test_a_cut_erase_of_the_other_sector();
#endif
    test_an_application_with_an_unreadable_word();
}

int main(void)
{
    printf("HYDRA-UMC host tests - metadata log and unreadable flash\n");
    flash_mem = mmap((void *)FLASH_ALL_BASE, FLASH_ALL_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (flash_mem == MAP_FAILED || (uintptr_t)flash_mem != FLASH_ALL_BASE) {
        printf("  SKIP: cannot map the flash address range on this host\n");
        return 0;
    }
    /* the flash-word call takes the source address as 32 bits: run on a stack in the low 2 GB */
    const size_t stack_bytes = 4u * 1024u * 1024u;
    void *stack = mmap(NULL, stack_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (stack == MAP_FAILED || getcontext(&test_context) != 0) {
        printf("  SKIP: no low stack on this host\n");
        return 0;
    }
    test_context.uc_stack.ss_sp = stack;
    test_context.uc_stack.ss_size = stack_bytes;
    test_context.uc_link = &main_context;
    makecontext(&test_context, run_all, 0);
    if (swapcontext(&main_context, &test_context) != 0) {
        printf("  FAIL: cannot switch to the low stack\n");
        return 1;
    }
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("all unreadable flash tests passed\n");
    return 0;
}

#else

int main(void)
{
    printf("HYDRA-UMC host tests - unreadable flash: skipped (needs Linux on x86-64)\n");
    return 0;
}

#endif
