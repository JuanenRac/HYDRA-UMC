/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/HashCm7.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The real registers of the HMAC of the hash peripheral; see HashCm7.h and Common/hash_hmac.h. The digest registers are the block HASH_DIGEST of the family (HR0 to HR7), not the
 * five of HASH->HR, which are those of the older algorithms.
 * ========================================================================== */
#include "HashCm7.h"

#if HYDRA_PIN_HASH_CM7

#include "stm32h7xx_hal.h"
#include "hash_hmac.h"
#include "pin_hash_cfg.h"

#define HASHCM7_AHB2ENR_HASHEN (1UL << 5)

static PinHashCfg g_cfg;
static uint8_t g_ready;

static void HashCm7_WriteCr(void *ctx, uint32_t value) { (void)ctx; HASH->CR = value; }
static void HashCm7_WriteDin(void *ctx, uint32_t word) { (void)ctx; HASH->DIN = word; }
static void HashCm7_WriteStr(void *ctx, uint32_t value) { (void)ctx; HASH->STR = value; }
static uint32_t HashCm7_ReadSr(void *ctx) { (void)ctx; return HASH->SR; }
static uint32_t HashCm7_ReadHr(void *ctx, uint32_t index) { (void)ctx; return HASH_DIGEST->HR[index]; }

static const HashOps HASHCM7_OPS = {HashCm7_WriteCr, HashCm7_WriteDin, HashCm7_WriteStr, HashCm7_ReadSr, HashCm7_ReadHr, 0};

int HashCm7_Init(void)
{
    PinHashCfg_Defaults(&g_cfg);
    g_ready = 0;
    if (!PinHashCfg_Valid(&g_cfg)) return 0;
    RCC->AHB2ENR |= HASHCM7_AHB2ENR_HASHEN;
    (void)RCC->AHB2ENR; /* the enable has taken effect before the first access */
    g_ready = 1;
    return 1;
}

int ui_pin_hw_hmac_sha256(const uint8_t *key, uint32_t key_length, const uint8_t *message, uint32_t message_length, uint8_t out[32])
{
    if (!g_ready) return 1;
    return HashHmac_Sha256(&HASHCM7_OPS, g_cfg.spin_limit, key, key_length, message, message_length, out) == HASH_OK ? 0 : 1;
}

#endif /* HYDRA_PIN_HASH_CM7 */
