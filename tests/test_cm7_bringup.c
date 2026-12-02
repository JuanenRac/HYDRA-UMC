/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_cm7_bringup.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the order and the policy of the start-up of the CM7 (src/mcu_stm32h757/Common/cm7_bringup.h): the stages run in order, a stage that is not built is skipped, a stage
 * whose needs did not work is skipped, an optional failure is recorded and the start-up goes on, a required failure is fatal and stops everything after it, a required stage that
 * cannot run is fatal, the first failure is the one reported, and bad arguments run nothing. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -Isrc/mcu_stm32h757/Common -o test_cm7_bringup tests/test_cm7_bringup.c
 */
#include <stdio.h>
#include <string.h>

#include "cm7_bringup.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

static char order[CM7B_MAX_STAGES + 1u];
static unsigned order_count;

/* a stage that notes its letter and returns the number its context points to */
static int stage_result(void *ctx)
{
    const int *plan = (const int *)ctx;
    if (order_count < CM7B_MAX_STAGES) order[order_count++] = (char)('a' + plan[1]);
    return plan[0];
}

static void reset(void)
{
    memset(order, 0, sizeof order);
    order_count = 0u;
}

int main(void)
{
    static const int ok_a[2] = {0, 0}, ok_b[2] = {0, 1}, ok_c[2] = {0, 2};
    static const int bad_b[2] = {7, 1}, bad_c[2] = {9, 2}, bad_a[2] = {5, 0};
    Cm7BringupReport rep;
    Cm7Stage stages[CM7B_MAX_STAGES];

    /* everything works, in the order of the list */
    reset();
    memset(stages, 0, sizeof stages);
    stages[0] = (Cm7Stage){stage_result, (void *)ok_a, 1u, 0u};
    stages[1] = (Cm7Stage){stage_result, (void *)ok_b, 0u, 1u << 0};
    stages[2] = (Cm7Stage){stage_result, (void *)ok_c, 1u, (1u << 0) | (1u << 1)};
    CHECK(Cm7Bringup_Run(stages, 3u, &rep) == 0, "all stages worked");
    CHECK(strcmp(order, "abc") == 0, "the stages ran in order");
    CHECK(rep.ok == 0x7u && rep.failed == 0u && rep.skipped == 0u && !rep.fatal, "all three are ok");
    CHECK(rep.first_failed == CM7B_NO_STAGE && rep.first_error == 0, "no first failure");

    /* an optional stage fails: recorded, the next one that does not need it still runs, the one that needs it is skipped */
    reset();
    stages[1] = (Cm7Stage){stage_result, (void *)bad_b, 0u, 1u << 0};
    stages[2] = (Cm7Stage){stage_result, (void *)ok_c, 0u, 1u << 0};
    stages[3] = (Cm7Stage){stage_result, (void *)ok_a, 0u, 1u << 1};
    CHECK(Cm7Bringup_Run(stages, 4u, &rep) == 0, "an optional failure is not fatal");
    CHECK(strcmp(order, "acb") == 0 || strcmp(order, "abc") == 0, "the stage after the failure still ran");
    CHECK(rep.ok == ((1u << 0) | (1u << 2)) && rep.failed == (1u << 1) && rep.skipped == (1u << 3), "ok, failed and skipped masks");
    CHECK(rep.first_failed == 1u && rep.first_error == 7, "the first failure is reported with what it returned");
    CHECK(order_count == 3u, "the skipped stage did not run");

    /* a required stage fails: fatal, everything after it is skipped without running */
    reset();
    stages[0] = (Cm7Stage){stage_result, (void *)ok_a, 0u, 0u};
    stages[1] = (Cm7Stage){stage_result, (void *)bad_b, 1u, 0u};
    stages[2] = (Cm7Stage){stage_result, (void *)ok_c, 0u, 0u};
    CHECK(Cm7Bringup_Run(stages, 3u, &rep) == 1, "a required failure is fatal");
    CHECK(rep.fatal == 1u && rep.ok == 1u && rep.failed == 2u && rep.skipped == 4u, "the stage after the fatal one is skipped");
    CHECK(order_count == 2u, "and did not run");
    CHECK(rep.first_failed == 1u && rep.first_error == 7, "the failure is reported");

    /* only the first failure is kept */
    reset();
    stages[0] = (Cm7Stage){stage_result, (void *)bad_a, 0u, 0u};
    stages[1] = (Cm7Stage){stage_result, (void *)bad_c, 0u, 0u};
    CHECK(Cm7Bringup_Run(stages, 2u, &rep) == 0, "two optional failures are not fatal");
    CHECK(rep.first_failed == 0u && rep.first_error == 5 && rep.failed == 3u, "the first one is kept");

    /* a stage that is not built is skipped and is not a failure, even a required one; its dependents are skipped */
    reset();
    stages[0] = (Cm7Stage){NULL, NULL, 1u, 0u};
    stages[1] = (Cm7Stage){stage_result, (void *)ok_b, 0u, 1u << 0};
    stages[2] = (Cm7Stage){stage_result, (void *)ok_c, 0u, 0u};
    CHECK(Cm7Bringup_Run(stages, 3u, &rep) == 0, "a stage that is not built is not fatal");
    CHECK(rep.skipped == 0x3u && rep.ok == 0x4u && rep.failed == 0u, "it and its dependent are skipped, the independent one runs");

    /* a required stage that cannot run because of its need is fatal */
    reset();
    stages[0] = (Cm7Stage){stage_result, (void *)bad_a, 0u, 0u};
    stages[1] = (Cm7Stage){stage_result, (void *)ok_b, 1u, 1u << 0};
    stages[2] = (Cm7Stage){stage_result, (void *)ok_c, 0u, 0u};
    CHECK(Cm7Bringup_Run(stages, 3u, &rep) == 1, "a required stage with a missing need is fatal");
    CHECK(rep.skipped == 0x6u && rep.failed == 0x1u && order_count == 1u, "it was skipped and so was the one after it");

    /* an empty list works; the largest list works; one more refuses and runs nothing */
    CHECK(Cm7Bringup_Run(stages, 0u, &rep) == 0 && rep.ok == 0u && rep.skipped == 0u, "an empty list is fine");
    reset();
    for (unsigned i = 0; i < CM7B_MAX_STAGES; i++) stages[i] = (Cm7Stage){stage_result, (void *)ok_a, 0u, 0u};
    CHECK(Cm7Bringup_Run(stages, CM7B_MAX_STAGES, &rep) == 0 && rep.ok == 0xFFFFu && order_count == CM7B_MAX_STAGES, "sixteen stages all run");
    reset();
    CHECK(Cm7Bringup_Run(stages, CM7B_MAX_STAGES + 1u, &rep) == -1 && order_count == 0u && rep.ok == 0u, "seventeen are refused and nothing runs");
    CHECK(Cm7Bringup_Run(NULL, 2u, &rep) == -1 && order_count == 0u, "a missing list is refused");
    CHECK(Cm7Bringup_Run(stages, 2u, NULL) == -1 && order_count == 0u, "a missing report is refused");

    if (failures) {
        printf("cm7_bringup: %d check(s) failed\n", failures);
        return 1;
    }
    printf("cm7_bringup host logic tests passed\n");
    return 0;
}
