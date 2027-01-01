/*
 * =============================================================================
 * flash_ecc.h - reading flash that a power cut may have left unreadable (ECC)
 * PROJECT: HYDRA-UMC
 * AUTHOR: JuanenRac (Electro Hobby 3D) - electrohobby3d@gmail.com
 * LICENSE: GPL-3.0-or-later - see repo root LICENSE
 *
 * One copy for the three bootloaders (firmware_base/boot, kept identical in each chip directory by tools/sync_firmware_base.py). Include it after the
 * HAL header of the chip.
 *
 * The flash of both chips keeps a correction code with every word. A write or an erase that loses power may leave a word whose code is wrong in two bits,
 * and reading it is then not a wrong value but a fault: a bus fault on the STM32H7, an NMI on the STM32G4. A bootloader that reads such a word without
 * care restarts for ever. FlashEcc_Copy() reads with the fault held back and says so, and the caller treats that place as holding nothing.
 *   H7: FAULTMASK plus SCB->CCR.BFHFNMIGN make the load finish; FLASH->SR1/SR2.DBECCERR says that it was bad.
 *   G4: the NMI cannot be masked; NMI_Handler calls FlashEcc_OnNmi(), which clears FLASH->ECCR.ECCD and remembers it.
 * On a PC the three hooks do nothing, unless the test provides them (FLASH_ECC_TEST_HOOKS).
 * Evidence: simulator. The real cut of the power is bench row 25 of docs/BENCH_TESTS.md.
 * =============================================================================
 */
#ifndef FLASH_ECC_H
#define FLASH_ECC_H

#include <stdint.h>
#include <string.h>

#define FLASH_ECC_CHUNK 256u

#if defined(FLASH_ECC_TEST_HOOKS)
void FlashEccHook_Enter(void);
uint8_t FlashEccHook_TookError(const void *address, uint32_t length);
void FlashEccHook_Leave(void);
#elif defined(__arm__) && defined(FLASH_SR_DBECCERR)
static uint32_t flash_ecc_saved_ccr, flash_ecc_saved_faultmask;

static inline void FlashEccHook_Enter(void) {
    flash_ecc_saved_faultmask = __get_FAULTMASK();
    __set_FAULTMASK(1);
    flash_ecc_saved_ccr = SCB->CCR;
    SCB->CCR = flash_ecc_saved_ccr | SCB_CCR_BFHFNMIGN_Msk;
    FLASH->CCR1 = FLASH_CCR_CLR_DBECCERR;
#if defined(DUAL_BANK)
    FLASH->CCR2 = FLASH_CCR_CLR_DBECCERR;
#endif
    __DSB();
    __ISB();
}

static inline uint8_t FlashEccHook_TookError(const void *address, uint32_t length) {
    (void)address;
    (void)length;
    __DSB();
    uint32_t status = FLASH->SR1 & FLASH_SR_DBECCERR;
    FLASH->CCR1 = FLASH_CCR_CLR_DBECCERR;
#if defined(DUAL_BANK)
    status |= FLASH->SR2 & FLASH_SR_DBECCERR;
    FLASH->CCR2 = FLASH_CCR_CLR_DBECCERR;
#endif
    return status != 0u;
}

static inline void FlashEccHook_Leave(void) {
    SCB->CCR = flash_ecc_saved_ccr;
    __DSB();
    __ISB();
    __set_FAULTMASK(flash_ecc_saved_faultmask);
}
#elif defined(__arm__) && defined(FLASH_ECCR_ECCD)
void FlashEcc_OnNmi(void);               // defined by bootloader_flash.c, called by NMI_Handler
extern volatile uint8_t flash_ecc_nmi_seen;

static inline void FlashEccHook_Enter(void) {
    flash_ecc_nmi_seen = 0;
    __DSB();
}

static inline uint8_t FlashEccHook_TookError(const void *address, uint32_t length) {
    (void)address;
    (void)length;
    __DSB();
    __ISB();
    return flash_ecc_nmi_seen;
}

static inline void FlashEccHook_Leave(void) {
}
#else
static inline void FlashEccHook_Enter(void) {
}

static inline uint8_t FlashEccHook_TookError(const void *address, uint32_t length) {
    (void)address;
    (void)length;
    return 0;
}

static inline void FlashEccHook_Leave(void) {
}
#endif

// Copies `length` bytes of flash. 0 when the flash could not be read there: `out` is then not what is stored.
static inline uint8_t FlashEcc_Copy(void *out, const void *flash, uint32_t length) {
    FlashEccHook_Enter();
    memcpy(out, flash, length);
    const uint8_t bad = FlashEccHook_TookError(flash, length);
    FlashEccHook_Leave();
    return (uint8_t)!bad;
}

// 1 when every byte of the range can be read: ask before a CRC or a hash runs straight over it.
static inline uint8_t FlashEcc_Readable(const void *flash, uint32_t length) {
    uint8_t chunk[FLASH_ECC_CHUNK];
    const uint8_t *from = (const uint8_t*)flash;
    for (uint32_t done = 0; done < length; done += FLASH_ECC_CHUNK) {
        const uint32_t left = length - done;
        if (!FlashEcc_Copy(chunk, from + done, left < FLASH_ECC_CHUNK ? left : FLASH_ECC_CHUNK)) return 0;
    }
    return 1;
}

#endif /* FLASH_ECC_H */
