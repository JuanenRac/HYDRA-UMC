/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM7/HashCm7.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The registers behind the HMAC-SHA256 of the hash peripheral of the CM7, for the PBKDF2 of the operator PIN (src/ui_h757/core/ui_pin.c). Common/hash_hmac.h runs the sequence through the
 * callbacks of HashOps; this unit gives those callbacks the real registers (HASH, HASH_DIGEST, the clock of the peripheral in RCC->AHB2ENR) and, when ui_pin.c is built with
 * -DUI_PIN_HW_HMAC, is the function it calls for every HMAC of the PBKDF2: a call that cannot be made (the peripheral not started, a bad argument, a time-out) returns 1 and ui_pin.c does that
 * HMAC in software, which gives the same digest. OFF by default: with HYDRA_PIN_HASH_CM7 0 (as it ships) HashCm7.c compiles to an empty unit and ui_pin.c is the code it always was. Nothing here has
 * run on a board (bench row 46 compares the digests and measures the cycles).
 * ========================================================================== */
#ifndef HYDRA_UMC_HASH_CM7_H
#define HYDRA_UMC_HASH_CM7_H

#ifndef HYDRA_PIN_HASH_CM7
#define HYDRA_PIN_HASH_CM7 0
#endif

#if HYDRA_PIN_HASH_CM7

#include <stdint.h>

/* Starts the clock of the peripheral from the numbers of config/pin_hash.cfg (Common/pin_hash_cfg.h). 1 when they were accepted; on 0 the hook below keeps answering 1 (software). */
int HashCm7_Init(void);

/* The HMAC-SHA256 of the hardware, in the form ui_pin.c calls it: 0 when `out` holds the digest, 1 when the caller has to do it in software. */
int ui_pin_hw_hmac_sha256(const uint8_t *key, uint32_t key_length, const uint8_t *message, uint32_t message_length, uint8_t out[32]);

#endif /* HYDRA_PIN_HASH_CM7 */

#endif /* HYDRA_UMC_HASH_CM7_H */
