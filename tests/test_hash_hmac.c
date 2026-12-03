/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_hash_hmac.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the sequence that makes the hash peripheral compute an HMAC-SHA256 (src/mcu_stm32h757/Common/hash_hmac.h) against a model of the peripheral: the model records every register
 * write in order, keeps the words of the three phases (the key, the message, the key again) with the number of valid bits of each last word, shows BUSY for a number of reads after each DCAL, and
 * shows the digest-complete flag after the third phase. It checks the control word, the order of the writes, the words (the first byte of the data in the lowest byte of its word, the last
 * word padded), the number of valid bits, the big-endian bytes read back from the digest words, the refusal of every bad argument without a single register access and the time-out of
 * each of the three waits. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -Isrc/mcu_stm32h757/Common -o test_hash_hmac tests/test_hash_hmac.c
 */
#include <stdio.h>
#include <string.h>

#include "hash_hmac.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

#define WORDS_MAX 1100u

typedef struct {
    uint32_t cr;
    unsigned cr_writes;
    unsigned phase;                        /* 0 before the first DCAL, then 1, 2, 3 after each */
    uint32_t words[4][WORDS_MAX];          /* the words written in each phase (index 0 .. 2) */
    unsigned count[4];
    uint32_t nblw[4];
    unsigned busy[3];                      /* reads that show BUSY after the DCAL that ends phase 1, 2 and 3 */
    unsigned busy_left;
    int never_clear_busy;
    int never_digest;
    unsigned sr_reads;
    unsigned hr_reads;
    uint32_t hr_order[8];
    uint32_t digest[8];
    char log[2048];
    unsigned log_len;
    unsigned str_writes;
} Model;

static void note(Model *m, char c)
{
    if (m->log_len + 1u < sizeof m->log) m->log[m->log_len++] = c;
    m->log[m->log_len] = '\0';
}

static void m_cr(void *ctx, uint32_t v) { Model *m = (Model *)ctx; m->cr = v; m->cr_writes++; note(m, 'C'); }
static void m_din(void *ctx, uint32_t w) { Model *m = (Model *)ctx; if (m->count[m->phase] < WORDS_MAX) m->words[m->phase][m->count[m->phase]++] = w; note(m, 'D'); }
static void m_str(void *ctx, uint32_t v)
{
    Model *m = (Model *)ctx;
    m->str_writes++;
    if ((v & HASH_STR_DCAL) != 0UL) {
        m->nblw[m->phase] = v & ~HASH_STR_DCAL;
        m->phase++;
        m->busy_left = m->busy[m->phase - 1u];
        note(m, 'A');
    } else {
        note(m, 'N');
    }
}
static uint32_t m_sr(void *ctx)
{
    Model *m = (Model *)ctx;
    m->sr_reads++;
    if (m->never_clear_busy) return HASH_SR_BUSY;
    if (m->busy_left > 0u) {
        m->busy_left--;
        return HASH_SR_BUSY;
    }
    return (m->phase == 3u && !m->never_digest) ? HASH_SR_DCIS : 0UL;
}
static uint32_t m_hr(void *ctx, uint32_t i) { Model *m = (Model *)ctx; m->hr_order[m->hr_reads++] = i; return m->digest[i]; }

static void model_init(Model *m)
{
    memset(m, 0, sizeof *m);
    m->busy[0] = m->busy[1] = m->busy[2] = 2u;
    for (uint32_t i = 0; i < 8u; i++) m->digest[i] = 0x01020304u * (i + 1u) + 0x0A0B0C0Du;
}

static HashOps ops_of(Model *m)
{
    HashOps o = {m_cr, m_din, m_str, m_sr, m_hr, m};
    return o;
}

int main(void)
{
    Model m;
    HashOps o;
    uint8_t out[32];
    const uint8_t key[5] = {'a', 'b', 'c', 'd', 'e'};
    const uint8_t msg[3] = {'x', 'y', 'z'};

    CHECK(HASH_CR_ALGO_SHA256 == ((1UL << 7) | (1UL << 18)) && HASH_CR_MODE_HMAC == 0x40UL && HASH_CR_INIT == 4UL && HASH_CR_DATATYPE_BYTES == 0x20UL, "the bits of the control word");

    /* a whole HMAC: the order of the writes, the words, the valid bits and the digest read back */
    model_init(&m);
    o = ops_of(&m);
    memset(out, 0, sizeof out);
    CHECK(HashHmac_Sha256(&o, 100u, key, sizeof key, msg, sizeof msg, out) == HASH_OK, "a good call");
    CHECK(m.cr == (HASH_CR_ALGO_SHA256 | HASH_CR_MODE_HMAC | HASH_CR_DATATYPE_BYTES | HASH_CR_INIT) && m.cr_writes == 1u, "one control word with the algorithm, the HMAC mode, the data type and INIT");
    CHECK(strcmp(m.log, "CDDNADNADDNA") == 0, "the order: control, key (two words, valid bits, DCAL), message (one word), key again");
    CHECK(m.count[0] == 2u && m.words[0][0] == 0x64636261UL && m.words[0][1] == 0x00000065UL && m.nblw[0] == 8UL, "phase 1: the key as little-endian words, the last one padded, 8 valid bits");
    CHECK(m.count[1] == 1u && m.words[1][0] == 0x007A7978UL && m.nblw[1] == 24UL, "phase 2: the message, 24 valid bits");
    CHECK(m.count[2] == 2u && m.words[2][0] == m.words[0][0] && m.words[2][1] == m.words[0][1] && m.nblw[2] == 8UL, "phase 3: the same key again");
    CHECK(m.str_writes == 6u, "two writes of the string register per phase: the valid bits, then DCAL");
    CHECK(m.sr_reads == 9u, "per phase: one read thrown away, then the polls until the flag reads as wanted");
    CHECK(m.hr_reads == 8u && m.hr_order[0] == 0u && m.hr_order[7] == 7u, "the eight digest words, in order");
    CHECK(out[0] == (uint8_t)(m.digest[0] >> 24) && out[1] == (uint8_t)(m.digest[0] >> 16) && out[2] == (uint8_t)(m.digest[0] >> 8) && out[3] == (uint8_t)m.digest[0], "first word, byte by byte");
    CHECK(out[28] == (uint8_t)(m.digest[7] >> 24) && out[31] == (uint8_t)m.digest[7], "last word, byte by byte");

    /* lengths that are a multiple of four: all bits of the last word valid; the longest key and the longest message */
    {
        static uint8_t big[HASH_HMAC_MESSAGE_MAX];
        uint8_t long_key[HASH_HMAC_KEY_MAX];
        memset(big, 0x5A, sizeof big);
        memset(long_key, 0xC3, sizeof long_key);
        model_init(&m);
        o = ops_of(&m);
        CHECK(HashHmac_Sha256(&o, 100u, long_key, 8u, big, HASH_HMAC_MESSAGE_MAX, out) == HASH_OK, "an 8-byte key and the longest message");
        CHECK(m.nblw[0] == 0UL && m.nblw[1] == 0UL && m.nblw[2] == 0UL && m.count[0] == 2u && m.count[1] == 1024u, "a multiple of four: 0 means every bit of the last word is valid");
        CHECK(m.words[1][1023] == 0x5A5A5A5AUL, "the longest message arrives whole");
        model_init(&m);
        o = ops_of(&m);
        CHECK(HashHmac_Sha256(&o, 100u, long_key, HASH_HMAC_KEY_MAX, msg, sizeof msg, out) == HASH_OK && m.count[0] == 16u, "the longest key is 16 words");
    }

    /* a peripheral that is never ready: each wait times out and the later phases are not started */
    model_init(&m);
    m.never_clear_busy = 1;
    o = ops_of(&m);
    CHECK(HashHmac_Sha256(&o, 3u, key, sizeof key, msg, sizeof msg, out) == HASH_E_TIMEOUT, "BUSY never clears in the key phase: time-out");
    CHECK(strcmp(m.log, "CDDNA") == 0 && m.sr_reads == 4u && m.hr_reads == 0u, "nothing after the key: one read thrown away and three polls, no digest read");

    /* a peripheral that is ready at once in the key phase and slower than the limit in the message phase */
    model_init(&m);
    m.busy[0] = 0u;
    m.busy[1] = 50u;
    o = ops_of(&m);
    CHECK(HashHmac_Sha256(&o, 3u, key, sizeof key, msg, sizeof msg, out) == HASH_E_TIMEOUT && m.phase == 2u, "the message phase times out");
    CHECK(strcmp(m.log, "CDDNADNA") == 0 && m.hr_reads == 0u, "the key was not sent again and no digest word was read");

    /* the digest-complete flag never rises after the third phase */
    model_init(&m);
    m.busy[0] = 1u;
    m.busy[1] = 1u;
    m.busy[2] = 1u;
    m.never_digest = 1;
    o = ops_of(&m);
    CHECK(HashHmac_Sha256(&o, 3u, key, sizeof key, msg, sizeof msg, out) == HASH_E_TIMEOUT, "the digest-complete flag never rises: time-out");
    CHECK(m.phase == 3u && m.hr_reads == 0u, "all three phases were run and no digest word was read");

    /* a peripheral that is ready at once */
    model_init(&m);
    m.busy[0] = m.busy[1] = m.busy[2] = 0u;
    o = ops_of(&m);
    CHECK(HashHmac_Sha256(&o, 1u, key, sizeof key, msg, sizeof msg, out) == HASH_OK, "ready at once: one poll per phase is enough");

    /* every bad argument is refused before a register is touched */
    {
        Model b;
        model_init(&b);
        o = ops_of(&b);
        CHECK(HashHmac_Sha256(0, 100u, key, sizeof key, msg, sizeof msg, out) == HASH_E_ARG, "no operations");
        CHECK(HashHmac_Sha256(&o, 100u, 0, sizeof key, msg, sizeof msg, out) == HASH_E_ARG, "no key");
        CHECK(HashHmac_Sha256(&o, 100u, key, sizeof key, 0, sizeof msg, out) == HASH_E_ARG, "no message");
        CHECK(HashHmac_Sha256(&o, 100u, key, sizeof key, msg, sizeof msg, 0) == HASH_E_ARG, "no output");
        CHECK(HashHmac_Sha256(&o, 0u, key, sizeof key, msg, sizeof msg, out) == HASH_E_ARG, "no spins");
        CHECK(HashHmac_Sha256(&o, 100u, key, 0u, msg, sizeof msg, out) == HASH_E_ARG, "an empty key");
        CHECK(HashHmac_Sha256(&o, 100u, key, HASH_HMAC_KEY_MAX + 1u, msg, sizeof msg, out) == HASH_E_ARG, "a key longer than a block");
        CHECK(HashHmac_Sha256(&o, 100u, key, sizeof key, msg, 0u, out) == HASH_E_ARG, "an empty message");
        CHECK(HashHmac_Sha256(&o, 100u, key, sizeof key, msg, HASH_HMAC_MESSAGE_MAX + 1u, out) == HASH_E_ARG, "a message that is too long");
        CHECK(b.cr_writes == 0u && b.str_writes == 0u && b.sr_reads == 0u && b.log_len == 0u, "not a single register was touched");
    }

    if (failures == 0) printf("HASH_HMAC=PASS\n");
    return failures == 0 ? 0 : 1;
}
