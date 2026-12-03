/* =============================================================================
 * HYDRA-UMC Firmware - src/mcu_stm32h757/Common/hash_hmac.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * hash_hmac.h - the sequence that makes the hash peripheral of the H757 compute one HMAC-SHA256 (HAL-free, host-testable). The peripheral keeps its own padded-key states, so one call
 * is three phases through the registers of HashOps: the key, the message and the key again, each ended by DCAL with the number of valid bits of its last word (NBLW), then the digest is
 * read word by word. The data type is 8 bits with the bytes swapped, so a word is the four bytes of the data as the core loads them (the first byte in the lowest byte of the word) and
 * the digest words are the big-endian words of the hash. HashCm7.c gives the callbacks the real registers; the test of the repository gives them a model of the peripheral that checks
 * every word that arrives. The layout of the registers and the order of the phases follow the family reference and are still to be confirmed on the board (bench row 46); a call that
 * does not finish in `spin_limit` reads of the status register returns HASH_E_TIMEOUT and the caller goes on in software, which gives the very same digest. Evidence: simulator.
 * ============================================================================= */
#ifndef HYDRA_UMC_HASH_HMAC_H
#define HYDRA_UMC_HASH_HMAC_H

#include <stdint.h>

#define HASH_CR_INIT (1UL << 2)
#define HASH_CR_DATATYPE_BYTES (2UL << 4) /* 8-bit data, bytes swapped */
#define HASH_CR_MODE_HMAC (1UL << 6)
#define HASH_CR_ALGO_SHA256 ((1UL << 7) | (1UL << 18))
#define HASH_STR_DCAL (1UL << 8)
#define HASH_SR_DINIS (1UL << 0)
#define HASH_SR_DCIS (1UL << 1)
#define HASH_SR_BUSY (1UL << 3)

#define HASH_HMAC_KEY_MAX 64U       /* a longer key would have to be hashed first (the PIN has at most 32 digits) */
#define HASH_HMAC_MESSAGE_MAX 4096U

typedef enum { HASH_OK = 0, HASH_E_ARG = 1, HASH_E_TIMEOUT = 2 } HashStatus;

typedef struct {
    void (*write_cr)(void *ctx, uint32_t value);
    void (*write_din)(void *ctx, uint32_t word);
    void (*write_str)(void *ctx, uint32_t value);
    uint32_t (*read_sr)(void *ctx);
    uint32_t (*read_hr)(void *ctx, uint32_t index); /* word `index` (0..7) of the digest */
    void *ctx;
} HashOps;

/* Reads the status register until (status & mask) == want; 1 when it did within `spins` reads. */
static inline int HashHmac_Wait(const HashOps *ops, uint32_t mask, uint32_t want, uint32_t spins)
{
    for (uint32_t i = 0; i < spins; i++) {
        if ((ops->read_sr(ops->ctx) & mask) == want) return 1;
    }
    return 0;
}

/* Writes the bytes as words, the first byte in the lowest byte of its word, the last word padded with zeros. */
static inline void HashHmac_Feed(const HashOps *ops, const uint8_t *data, uint32_t length)
{
    for (uint32_t i = 0; i < length; i += 4U) {
        uint32_t word = 0;
        for (uint32_t b = 0; b < 4U && i + b < length; b++) word |= (uint32_t)data[i + b] << (8U * b);
        ops->write_din(ops->ctx, word);
    }
}

/* One phase: the words, the number of valid bits of the last one, DCAL, and the wait for `mask` to read `want`. A read of the status register that is thrown away comes first, so that the
 * start of the processing shows in BUSY before it is polled. */
static inline int HashHmac_Phase(const HashOps *ops, const uint8_t *data, uint32_t length, uint32_t mask, uint32_t want, uint32_t spins)
{
    const uint32_t nblw = (length % 4U) * 8U; /* 0: every bit of the last word is valid */
    HashHmac_Feed(ops, data, length);
    ops->write_str(ops->ctx, nblw);
    ops->write_str(ops->ctx, nblw | HASH_STR_DCAL);
    (void)ops->read_sr(ops->ctx);
    return HashHmac_Wait(ops, mask, want, spins);
}

/* HMAC-SHA256 of `message` under `key`; the 32 bytes of the digest go to `out`. */
static inline HashStatus HashHmac_Sha256(const HashOps *ops, uint32_t spin_limit, const uint8_t *key, uint32_t key_length, const uint8_t *message, uint32_t message_length, uint8_t out[32])
{
    if (ops == 0 || key == 0 || message == 0 || out == 0 || spin_limit < 1U) return HASH_E_ARG;
    if (key_length < 1U || key_length > HASH_HMAC_KEY_MAX || message_length < 1U || message_length > HASH_HMAC_MESSAGE_MAX) return HASH_E_ARG;
    ops->write_cr(ops->ctx, HASH_CR_ALGO_SHA256 | HASH_CR_MODE_HMAC | HASH_CR_DATATYPE_BYTES | HASH_CR_INIT);
    if (!HashHmac_Phase(ops, key, key_length, HASH_SR_BUSY, 0UL, spin_limit)) return HASH_E_TIMEOUT;
    if (!HashHmac_Phase(ops, message, message_length, HASH_SR_BUSY, 0UL, spin_limit)) return HASH_E_TIMEOUT;
    if (!HashHmac_Phase(ops, key, key_length, HASH_SR_DCIS, HASH_SR_DCIS, spin_limit)) return HASH_E_TIMEOUT;
    for (uint32_t i = 0; i < 8U; i++) {
        const uint32_t word = ops->read_hr(ops->ctx, i);
        out[4U * i] = (uint8_t)(word >> 24);
        out[4U * i + 1U] = (uint8_t)(word >> 16);
        out[4U * i + 2U] = (uint8_t)(word >> 8);
        out[4U * i + 3U] = (uint8_t)word;
    }
    return HASH_OK;
}

#endif /* HYDRA_UMC_HASH_HMAC_H */
