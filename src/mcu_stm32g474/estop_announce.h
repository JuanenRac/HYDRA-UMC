/*
 * =============================================================================
 * estop_announce.h - the silence of the brain, announced to the tool heads on identifier 0x002 (HAL-free, host-testable)
 * PROJECT: HYDRA-UMC
 * AUTHOR: JuanenRac (Electro Hobby 3D) - electrohobby3d@gmail.com
 * LICENSE: GPL-3.0-or-later - see repo root LICENSE
 *
 * The sender side of the frame that the tool heads of the URTC project can take (docs/ESTOP_ANNOUNCE.md of this repository, written from the frame description of that
 * project): the brain announces how long a head may go without hearing it before it goes back to its safe state, and the controller boards pass the frame on to their
 * tool head on the downlink, as they do with the stop frame. A head uses the LOWER of that value and its own, so the announcement can only make a head stop sooner.
 *
 * OFF by default (HYDRA_ESTOP_MASTER_ANNOUNCE 0): with the switch off the announcer never produces a frame and a controller board never passes one on, so the images
 * do not change. The same text is kept in src/mcu_stm32g474/ (controller board) and in src/mcu_stm32h757/CM4/ (kinematic brain), because each target builds from its
 * own folder; tests/test_node_headers_parity.py keeps the two copies identical.
 *
 * The origin byte is a claim, not a proof: the bus has no sender authentication. The identifier is 0x002, apart from the stop (0x001) and the safety-zones frame (0x004),
 * so both switches can be on in one build; the tunnel of the relay never sends it (relay_send_reassembly.h).
 * Not run on a board; this is not a certified safety function.
 * =============================================================================
 */
#ifndef ESTOP_ANNOUNCE_H
#define ESTOP_ANNOUNCE_H

#include <stdint.h>

#ifndef HYDRA_ESTOP_MASTER_ANNOUNCE
#define HYDRA_ESTOP_MASTER_ANNOUNCE 0 /* the switch: off by default */
#endif

/* The identifier the tool heads listen on, apart from the stop (0x001) and the safety-zones frame (0x004). Changing it needs the same change in the heads. */
#ifndef ESTOP_ANNOUNCE_CAN_ID
#define ESTOP_ANNOUNCE_CAN_ID 0x002u
#endif

#define ESTOP_ANNOUNCE_KIND         0x04u /* byte 0: the announcement of the silence */
#define ESTOP_ANNOUNCE_ORIGIN_BRAIN 0x00u /* byte 1: the brain; any other value is ignored by a head */
#define ESTOP_ANNOUNCE_MIN_MS       40u   /* a head takes 0 (its own value back) or 40..500 ms */
#define ESTOP_ANNOUNCE_MAX_MS       500u

/* The silence the brain announces and how often. Proposals until the bench row of docs/BENCH_TESTS.md measures them: 100 ms is the value a head has on its own, so by default the
 * announcement changes nothing; a smaller value (for instance 50) makes the heads stop sooner. The period has to stay well under the silence, as the heartbeat of the stop does. */
#ifndef ESTOP_ANNOUNCE_SILENCE_MS
#define ESTOP_ANNOUNCE_SILENCE_MS 100u
#endif
#ifndef ESTOP_ANNOUNCE_PERIOD_MS
#define ESTOP_ANNOUNCE_PERIOD_MS 50u
#endif

typedef char estop_announce_silence_is_in_range[(ESTOP_ANNOUNCE_SILENCE_MS == 0u || (ESTOP_ANNOUNCE_SILENCE_MS >= ESTOP_ANNOUNCE_MIN_MS && ESTOP_ANNOUNCE_SILENCE_MS <= ESTOP_ANNOUNCE_MAX_MS)) ? 1 : -1];
typedef char estop_announce_period_is_under_the_silence[(ESTOP_ANNOUNCE_PERIOD_MS >= 1u && (ESTOP_ANNOUNCE_SILENCE_MS == 0u || ESTOP_ANNOUNCE_PERIOD_MS * 2u <= ESTOP_ANNOUNCE_SILENCE_MS)) ? 1 : -1];

/* The 8 data bytes: kind, origin, silence (little endian), sequence (little endian), then the complement of the two silence bytes. */
static inline void EstopAnnounce_Encode(uint8_t out[8], uint16_t silence_ms, uint16_t seq)
{
    out[0] = ESTOP_ANNOUNCE_KIND;
    out[1] = ESTOP_ANNOUNCE_ORIGIN_BRAIN;
    out[2] = (uint8_t)(silence_ms & 0xFFu);
    out[3] = (uint8_t)(silence_ms >> 8);
    out[4] = (uint8_t)(seq & 0xFFu);
    out[5] = (uint8_t)(seq >> 8);
    out[6] = (uint8_t)(out[2] ^ 0xFFu);
    out[7] = (uint8_t)(out[3] ^ 0xFFu);
}

/* 1 and the values when the bytes are an announcement of the brain that a head would take (right length, kind, origin, complement and range), 0 for anything else. */
static inline uint8_t EstopAnnounce_Decode(const uint8_t *data, uint8_t dlc, uint16_t *silence_ms, uint16_t *seq)
{
    if (data == 0 || dlc != 8u || data[0] != ESTOP_ANNOUNCE_KIND || data[1] != ESTOP_ANNOUNCE_ORIGIN_BRAIN) return 0;
    if (data[6] != (uint8_t)(data[2] ^ 0xFFu) || data[7] != (uint8_t)(data[3] ^ 0xFFu)) return 0;
    const uint16_t ms = (uint16_t)(data[2] | ((uint16_t)data[3] << 8));
    if (ms != 0u && (ms < ESTOP_ANNOUNCE_MIN_MS || ms > ESTOP_ANNOUNCE_MAX_MS)) return 0;
    if (silence_ms) *silence_ms = ms;
    if (seq) *seq = (uint16_t)(data[4] | ((uint16_t)data[5] << 8));
    return 1;
}

/* The controller board: pass on to the tool head a frame heard on the stack bus? Only an announcement that a head would take, and only in a build with the switch on. */
static inline uint8_t EstopAnnounce_ShouldForward(uint32_t can_id, const uint8_t *data, uint8_t dlc)
{
    if (!HYDRA_ESTOP_MASTER_ANNOUNCE || can_id != ESTOP_ANNOUNCE_CAN_ID) return 0;
    return EstopAnnounce_Decode(data, dlc, 0, 0);
}

/* The brain: one frame every period, the sequence counted for this identifier only (the first frame carries 1; the heads take only a newer one, and a head that stopped
 * forgets it, so a brain that restarts can count again). Time is in milliseconds and may wrap (32 bits). */
typedef struct {
    uint16_t seq;
    uint32_t next_ms;
} EstopAnnouncer_t;

static inline void EstopAnnouncer_Reset(EstopAnnouncer_t *a, uint32_t now_ms)
{
    a->seq = 0u;
    a->next_ms = now_ms;
}

/* 1 and the 8 data bytes of one frame to send on ESTOP_ANNOUNCE_CAN_ID when one is due, else 0; always 0 in a build with the switch off. */
static inline uint8_t EstopAnnouncer_Tick(EstopAnnouncer_t *a, uint32_t now_ms, uint8_t out[8])
{
    if (!HYDRA_ESTOP_MASTER_ANNOUNCE) return 0;
    if ((int32_t)(now_ms - a->next_ms) < 0) return 0;
    a->next_ms = (uint32_t)(now_ms + ESTOP_ANNOUNCE_PERIOD_MS);
    a->seq = (uint16_t)(a->seq + 1u);
    EstopAnnounce_Encode(out, ESTOP_ANNOUNCE_SILENCE_MS, a->seq);
    return 1;
}

#endif /* ESTOP_ANNOUNCE_H */
