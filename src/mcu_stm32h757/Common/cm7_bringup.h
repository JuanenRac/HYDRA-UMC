// =============================================================================
// HYDRA-UMC Kinematic Brain - the order and the policy of the start-up of the CM7 of the STM32H757 board, header-only and free of the HAL
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see repo root LICENSE
//
// The CM7 of the H757 board brings up several units one after the other: the clock, the external memory, the buses. This header runs a list of stages in order and decides what a
// failure means, so the rule is written once and tested on the host, and each unit only has to say whether it worked:
//   - a stage that is not built into the image (no function) is skipped and is not a failure;
//   - a stage lists the stages it needs (a bit mask); when one of them did not succeed, the stage is skipped and does not run;
//   - a stage that fails and is optional is recorded and the start-up goes on (the memory may be missing and the board still moves);
//   - a stage that fails and is required is fatal: the stages after it are skipped and the caller must keep the machine in its safe state; a required stage that cannot run because
//     a stage it needs did not succeed is fatal as well.
// The report says which stages worked, failed or were skipped and what the first failure returned. At most 16 stages. Nothing here has run on a board.
// =============================================================================
#ifndef HYDRA_CM7_BRINGUP_H
#define HYDRA_CM7_BRINGUP_H

#include <stddef.h>
#include <stdint.h>

#define CM7B_MAX_STAGES 16u
#define CM7B_NO_STAGE 0xFFu

typedef struct {
    int (*run)(void *ctx); /* 0: the stage worked; anything else: it failed; NULL: not built into this image */
    void *ctx;
    uint8_t required;      /* 1: a failure (or a skip for a missing need) is fatal */
    uint16_t needs;        /* bit i set: stage i has to have worked first */
} Cm7Stage;

typedef struct {
    uint16_t ok;           /* bit i: stage i worked */
    uint16_t failed;       /* bit i: stage i ran and failed */
    uint16_t skipped;      /* bit i: stage i did not run */
    uint8_t fatal;         /* 1: a required stage failed or could not run */
    uint8_t first_failed;  /* the index of the first stage that failed, or CM7B_NO_STAGE */
    int first_error;       /* what that stage returned */
} Cm7BringupReport;

/* Runs the stages in order. Returns 0 when nothing fatal happened (optional failures included), 1 when a required stage failed or could not run, and -1 for a missing list or
 * report or more than CM7B_MAX_STAGES stages (nothing runs then). */
static inline int Cm7Bringup_Run(const Cm7Stage *stages, unsigned count, Cm7BringupReport *report)
{
    if (report == NULL) return -1;
    report->ok = report->failed = report->skipped = 0u;
    report->fatal = 0u;
    report->first_failed = CM7B_NO_STAGE;
    report->first_error = 0;
    if (stages == NULL || count > CM7B_MAX_STAGES) return -1;
    for (unsigned i = 0; i < count; i++) {
        const uint16_t bit = (uint16_t)(1u << i);
        const Cm7Stage *s = &stages[i];
        if (report->fatal || s->run == NULL) {
            report->skipped |= bit;
            continue;
        }
        if ((s->needs & (uint16_t)~report->ok) != 0u) {
            report->skipped |= bit;
            if (s->required) report->fatal = 1u;
            continue;
        }
        const int result = s->run(s->ctx);
        if (result == 0) {
            report->ok |= bit;
            continue;
        }
        report->failed |= bit;
        if (report->first_failed == CM7B_NO_STAGE) {
            report->first_failed = (uint8_t)i;
            report->first_error = result;
        }
        if (s->required) report->fatal = 1u;
    }
    return report->fatal ? 1 : 0;
}

#endif // HYDRA_CM7_BRINGUP_H
