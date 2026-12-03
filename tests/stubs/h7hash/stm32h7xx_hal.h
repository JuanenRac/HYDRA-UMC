/* =============================================================================
 * HYDRA-UMC Firmware - Host test stand-in for the STM32H7 device header (the hash peripheral and the clock enable of its bus)
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Just enough of the vendor header for the HMAC driver of the CM7 (src/mcu_stm32h757/CM7/HashCm7.c) to compile with the host's plain gcc. The register blocks are plain structures that the
 * test owns: it presets the status and the digest and reads back what the driver wrote.
 */
#ifndef HYDRA_UMC_HOST_STUB_H7_HASH_HAL_H
#define HYDRA_UMC_HOST_STUB_H7_HASH_HAL_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    volatile uint32_t AHB2ENR;
} RCC_TypeDef;

typedef struct {
    volatile uint32_t CR, DIN, STR, HR[5], IMR, SR;
} HASH_TypeDef;

typedef struct {
    volatile uint32_t HR[8];
} HASH_DIGEST_TypeDef;

extern RCC_TypeDef stub_rcc;
extern HASH_TypeDef stub_hash;
extern HASH_DIGEST_TypeDef stub_digest;
#define RCC (&stub_rcc)
#define HASH (&stub_hash)
#define HASH_DIGEST (&stub_digest)

#endif /* HYDRA_UMC_HOST_STUB_H7_HASH_HAL_H */
