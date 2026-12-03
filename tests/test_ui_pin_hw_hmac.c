/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_ui_pin_hw_hmac.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the hook with which the PBKDF2 of the operator PIN (src/ui_h757/core/ui_pin.c, built with -DUI_PIN_HW_HMAC) hands every HMAC-SHA256 to the hash peripheral of the board. The
 * peripheral is a double with a SHA-256 and an HMAC of its own, so the digest of the PBKDF2 is compared with the one of a reference (Python hashlib, written into this file). It checks that
 * the hook is called once per iteration with the key of the PIN (not padded) and the message of each step (the salt and the block number the first time, the 32 bytes of the last digest after
 * that), that a hook that answers "do it in software" still gives the very same digest, and that the digest of the hook is the one that is used. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -DUI_PIN_HW_HMAC -Isrc/ui_h757/core -o test_ui_pin_hw_hmac tests/test_ui_pin_hw_hmac.c src/ui_h757/core/ui_pin.c
 */
#include <stdio.h>
#include <string.h>

#include "ui_pin.h"

#ifndef UI_PIN_HW_HMAC
#error "this test is for ui_pin.c with the hook: build it with -DUI_PIN_HW_HMAC"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

/* ---- a SHA-256 and an HMAC of the double of the peripheral (independent of the one in ui_pin.c) ---- */
static const uint32_t k256[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u,
    0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u, 0xa831c66du,
    0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu,
    0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

static uint32_t ror(uint32_t v, unsigned n) { return (v >> n) | (v << (32u - n)); }

static void sha_block(uint32_t h[8], const uint8_t *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, hh;
    for (unsigned i = 0; i < 16; i++) w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) | ((uint32_t)p[4 * i + 2] << 8) | p[4 * i + 3];
    for (unsigned i = 16; i < 64; i++) {
        uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; hh = h[7];
    for (unsigned i = 0; i < 64; i++) {
        uint32_t t1 = hh + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + k256[i] + w[i];
        uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

static void sha256(const uint8_t *data, uint32_t length, uint8_t out[32])
{
    uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    uint8_t tail[192];
    uint32_t full = length / 64u, rest = length % 64u, total;
    for (uint32_t i = 0; i < full; i++) sha_block(h, data + 64u * i);
    memset(tail, 0, sizeof tail);
    memcpy(tail, data + 64u * full, rest);
    tail[rest] = 0x80u;
    total = rest < 56u ? 64u : 128u;
    for (unsigned i = 0; i < 8; i++) tail[total - 1u - i] = (uint8_t)(((uint64_t)length * 8u) >> (8 * i));
    for (uint32_t i = 0; i < total; i += 64u) sha_block(h, tail + i);
    for (unsigned i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(h[i] >> 24); out[4 * i + 1] = (uint8_t)(h[i] >> 16); out[4 * i + 2] = (uint8_t)(h[i] >> 8); out[4 * i + 3] = (uint8_t)h[i];
    }
}

static void hmac(const uint8_t *key, uint32_t key_length, const uint8_t *message, uint32_t length, uint8_t out[32])
{
    uint8_t inner[64 + 64], outer[64 + 32], digest[32];
    for (unsigned i = 0; i < 64; i++) {
        uint8_t k = i < key_length ? key[i] : 0u;
        inner[i] = (uint8_t)(k ^ 0x36u);
        outer[i] = (uint8_t)(k ^ 0x5Cu);
    }
    memcpy(inner + 64, message, length);
    sha256(inner, 64u + length, digest);
    memcpy(outer + 64, digest, 32);
    sha256(outer, 96u, out);
}

/* ---- the double of the hook ---- */
static unsigned calls;
static uint32_t first_message_length, later_message_length, key_length_seen;
static uint8_t key_seen[64];
static int mode; /* 0: the peripheral answers, 1: "do it in software", 2: the peripheral answers with a wrong digest */

int ui_pin_hw_hmac_sha256(const uint8_t *key, uint32_t key_length, const uint8_t *message, uint32_t message_length, uint8_t out[32])
{
    if (calls == 0u) first_message_length = message_length;
    else later_message_length = message_length;
    key_length_seen = key_length;
    memcpy(key_seen, key, 64);
    calls++;
    if (mode == 1) return 1;
    hmac(key, key_length, message, message_length, out);
    if (mode == 2) out[0] ^= 0x01u;
    return 0;
}

static const uint8_t SALT[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
static const uint8_t WANT3[32] = {0x8a, 0x95, 0xfb, 0x7e, 0x0e, 0x89, 0xe4, 0x08, 0x2d, 0x40, 0x7c, 0x2d, 0x20, 0x7a, 0x85, 0x9d, 0x90, 0x8e, 0xdd, 0x6e, 0x06, 0xd0, 0x86, 0xb1, 0x5f, 0x5f, 0x24, 0x5b, 0xee, 0x67, 0x11, 0x1b};
static const uint8_t WANT1[32] = {0xf9, 0x66, 0xdf, 0xf2, 0x37, 0x71, 0xc8, 0xfb, 0xc8, 0x20, 0xae, 0x08, 0x60, 0xd6, 0xbe, 0x62, 0x41, 0x99, 0x05, 0xb4, 0xf6, 0xb4, 0xaf, 0x76, 0x30, 0x8a, 0xa3, 0x89, 0xab, 0x97, 0x31, 0x7e};

int main(void)
{
    uint8_t out[32];

    /* the hardware answers: the digest is the reference one, one call per iteration */
    mode = 0;
    calls = 0;
    ui_pbkdf2_sha256((const uint8_t *)"4821", 4, SALT, 16, 3, out);
    CHECK(memcmp(out, WANT3, 32) == 0, "hardware: the digest of three iterations is the reference one");
    CHECK(calls == 3u, "hardware: one call per iteration");
    CHECK(first_message_length == 20u && later_message_length == 32u, "hardware: the first message is the salt and the block number, the others the 32 bytes of the last digest");
    CHECK(key_length_seen == 4u && memcmp(key_seen, "4821", 4) == 0 && key_seen[4] == 0u && key_seen[63] == 0u, "hardware: the key is the PIN, with zeros after it");

    calls = 0;
    ui_pbkdf2_sha256((const uint8_t *)"4821", 4, SALT, 16, 1, out);
    CHECK(memcmp(out, WANT1, 32) == 0 && calls == 1u, "hardware: one iteration is one call");

    /* the hardware says "do it in software": the same digest */
    mode = 1;
    calls = 0;
    ui_pbkdf2_sha256((const uint8_t *)"4821", 4, SALT, 16, 3, out);
    CHECK(memcmp(out, WANT3, 32) == 0, "software fallback: the very same digest");
    CHECK(calls == 3u, "software fallback: the hook was asked every time");

    /* the digest of the hardware is the one that is used */
    mode = 2;
    calls = 0;
    ui_pbkdf2_sha256((const uint8_t *)"4821", 4, SALT, 16, 3, out);
    CHECK(memcmp(out, WANT3, 32) != 0, "a wrong digest from the peripheral reaches the result (the hook is really in the path)");

    if (failures == 0) printf("UI_PIN_HW_HMAC=PASS\n");
    return failures == 0 ? 0 : 1;
}
