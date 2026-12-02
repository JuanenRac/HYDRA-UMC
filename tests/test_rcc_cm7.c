/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_rcc_cm7.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the real registers of the clock set-up of the CM7 (src/mcu_stm32h757/CM7/RccCm7.c) against register blocks that the test owns (tests/stubs/h7rcc): the voltage
 * scale and the flash wait states before the clock is raised, the values that reach each register (the same macros that Common/clock_config.h computes from the platform profile),
 * the fields that must keep what they had (the status of the core clock switch, the selectors of the other kernel clocks, the other bits of the flash register), and the refusal
 * at each step (a voltage scale that is not ready touches no clock register, a crystal or a PLL that is not ready leaves the core clock where it was). Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_PLATFORM_H757 -DHYDRA_RCC_CM7=1 -Itests/stubs/h7rcc -Isrc/mcu_stm32h757/CM7 -Isrc/mcu_stm32h757/Common \
 *      -o test_rcc_cm7 tests/test_rcc_cm7.c src/mcu_stm32h757/CM7/RccCm7.c
 */
#include <stdio.h>
#include <string.h>

#include "RccCm7.h"

#if !HYDRA_RCC_CM7
#error "this test is for the clock set-up with its switch on: build it with -DHYDRA_RCC_CM7=1"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

RCC_TypeDef stub_rcc;
FLASH_TypeDef stub_flash;
PWR_TypeDef stub_pwr;

#define ALL_READY (RCC_CR_HSERDY | RCC_CR_PLL1RDY | RCC_CR_PLL2RDY)
#define OTHER_D2CCIP1R_BITS 0x0000F000UL
#define FIELDS_D2CCIP1R ((3UL << 28) | (7UL << 16))
#define OTHER_D3CR_BITS 0x00000003UL
#define ACR_UPPER 0xFFFFFFC0UL

/* The state of the registers before the set-up: `cr` has the ready flags the oscillators will show, `sws_pll` makes the status of the core clock show PLL1, `vos_ready` the
 * ready flag of the voltage scale. The registers that must keep their other bits start with those bits set. */
static void preset(uint32_t cr, int sws_pll, int vos_ready)
{
    memset(&stub_rcc, 0, sizeof stub_rcc);
    memset(&stub_flash, 0, sizeof stub_flash);
    memset(&stub_pwr, 0, sizeof stub_pwr);
    stub_rcc.CR = cr;
    stub_rcc.CFGR = sws_pll ? (RCC_CFGR_SW_PLL1 << 3) : 0UL;
    stub_rcc.D2CCIP1R = OTHER_D2CCIP1R_BITS | FIELDS_D2CCIP1R;
    stub_flash.ACR = ACR_UPPER;
    stub_pwr.D3CR = OTHER_D3CR_BITS | (vos_ready ? (1UL << 13) : 0UL);
}

static void test_full_run(void)
{
    preset(ALL_READY, 1, 1);
    CHECK(RccCm7_Run() == RCC_OK, "a set-up with everything ready succeeds");
    CHECK(stub_pwr.D3CR == (OTHER_D3CR_BITS | (3UL << 14) | (1UL << 13)), "the voltage scale 1 is selected and the other bits stay");
    CHECK(stub_flash.ACR == (ACR_UPPER | 2UL | (2UL << 4)), "the bus clock of 200 MHz takes 2 wait states and a programming delay of 2, the other bits stay");
    CHECK((stub_rcc.CR & (RCC_CR_HSEON | RCC_CR_PLL1ON | RCC_CR_PLL2ON)) == (RCC_CR_HSEON | RCC_CR_PLL1ON | RCC_CR_PLL2ON), "the crystal and both PLLs are switched on");
    CHECK((stub_rcc.CR & ALL_READY) == ALL_READY, "the ready flags are not cleared");
    CHECK(stub_rcc.PLLCKSELR == (uint32_t)RCC_PLLCKSELR_VALUE, "PLLCKSELR");
    CHECK(stub_rcc.PLLCFGR == (uint32_t)RCC_PLLCFGR_VALUE, "PLLCFGR");
    CHECK(stub_rcc.PLL1DIVR == (uint32_t)RCC_PLL1DIVR_VALUE, "PLL1DIVR");
    CHECK(stub_rcc.PLL2DIVR == (uint32_t)RCC_PLL2DIVR_VALUE, "PLL2DIVR");
    CHECK(stub_rcc.D1CFGR == (uint32_t)RCC_D1CFGR_VALUE, "D1CFGR");
    CHECK(stub_rcc.D2CFGR == (uint32_t)RCC_D2CFGR_VALUE, "D2CFGR");
    CHECK(stub_rcc.D3CFGR == (uint32_t)RCC_D3CFGR_VALUE, "D3CFGR");
    CHECK(stub_rcc.D2CCIP1R == (OTHER_D2CCIP1R_BITS | ((uint32_t)RCC_D2CCIP1R_VALUE & FIELDS_D2CCIP1R)), "only the FDCAN and SPI5 selectors of D2CCIP1R are written");
    CHECK((stub_rcc.CFGR & 7UL) == RCC_CFGR_SW_PLL1, "the core clock is switched to PLL1");
    CHECK(((stub_rcc.CFGR >> 3) & 7UL) == RCC_CFGR_SW_PLL1, "the status field of the switch is not overwritten");
}

static void test_voltage_not_ready(void)
{
    preset(ALL_READY, 1, 0);
    CHECK(RccCm7_Run() == RCCM7_E_VOLTAGE, "a voltage scale that never becomes ready is reported");
    CHECK(stub_rcc.CR == ALL_READY, "no clock register is touched");
    CHECK(stub_flash.ACR == ACR_UPPER, "the flash wait states are not touched");
    CHECK(stub_rcc.PLLCKSELR == 0UL && (stub_rcc.CFGR & 7UL) == 0UL, "the core clock stays where it was");
}

static void test_crystal_not_ready(void)
{
    preset(0UL, 0, 1);
    CHECK(RccCm7_Run() == RCC_ERR_HSE, "a crystal that never becomes ready is reported");
    CHECK((stub_rcc.CR & RCC_CR_HSEON) != 0UL, "the crystal was switched on");
    CHECK(stub_rcc.PLLCKSELR == 0UL && stub_rcc.PLL1DIVR == 0UL, "no PLL register is written");
    CHECK((stub_rcc.CFGR & 7UL) == 0UL, "the core clock stays where it was");
}

static void test_pll_not_ready(void)
{
    preset(RCC_CR_HSERDY, 0, 1);
    CHECK(RccCm7_Run() == RCC_ERR_PLL, "a PLL that never becomes ready is reported");
    CHECK(stub_rcc.PLL1DIVR == (uint32_t)RCC_PLL1DIVR_VALUE, "the PLLs were set up before the wait");
    CHECK(stub_rcc.D1CFGR == 0UL && stub_rcc.D2CCIP1R == (OTHER_D2CCIP1R_BITS | FIELDS_D2CCIP1R), "no bus divider and no kernel selector is written");
    CHECK((stub_rcc.CFGR & 7UL) == 0UL, "the core clock stays where it was");
}

static void test_switch_not_confirmed(void)
{
    preset(ALL_READY, 0, 1);
    CHECK(RccCm7_Run() == RCC_ERR_SWITCH, "a switch that the status field does not confirm is reported");
    CHECK((stub_rcc.CFGR & 7UL) == RCC_CFGR_SW_PLL1, "the switch was asked for");
}

static void test_ops(void)
{
    const RccOps *ops = RccCm7_Ops();
    CHECK(ops != NULL && ops == RccCm7_Ops(), "the callbacks are one table");
    CHECK(ops->flash_latency != NULL && ops->write_reg != NULL && ops->set_bits != NULL && ops->read_reg != NULL, "every callback is there");

    preset(0UL, 0, 1);
    ops->flash_latency(NULL, 70000000UL);
    CHECK(stub_flash.ACR == ACR_UPPER, "70 MHz needs no wait state");
    ops->flash_latency(NULL, 100000000UL);
    CHECK(stub_flash.ACR == (ACR_UPPER | 1UL | (1UL << 4)), "100 MHz needs one");
    ops->flash_latency(NULL, 140000000UL);
    CHECK((stub_flash.ACR & 0x3FUL) == (1UL | (1UL << 4)), "140 MHz still needs one");
    ops->flash_latency(NULL, 210000000UL);
    CHECK((stub_flash.ACR & 0x3FUL) == (2UL | (2UL << 4)), "210 MHz needs two");
    ops->flash_latency(NULL, 240000000UL);
    CHECK((stub_flash.ACR & 0x3FUL) == (3UL | (3UL << 4)), "above 210 MHz needs three");
    CHECK((stub_flash.ACR & ACR_UPPER) == ACR_UPPER, "the other bits of the flash register stay");

    ops->write_reg(NULL, RCC_REG_CR, 0x00000011UL);
    CHECK(ops->read_reg(NULL, RCC_REG_CR) == 0x00000011UL && stub_rcc.CR == 0x00000011UL, "a write to CR is a plain write");
    ops->set_bits(NULL, RCC_REG_CR, 0x00000100UL);
    CHECK(stub_rcc.CR == 0x00000111UL, "set_bits adds to CR");
    ops->write_reg(NULL, RCC_REG_PLLCKSELR, 0x11UL);
    ops->write_reg(NULL, RCC_REG_PLLCFGR, 0x22UL);
    ops->write_reg(NULL, RCC_REG_PLL1DIVR, 0x33UL);
    ops->write_reg(NULL, RCC_REG_PLL2DIVR, 0x44UL);
    ops->write_reg(NULL, RCC_REG_D1CFGR, 0x55UL);
    ops->write_reg(NULL, RCC_REG_D2CFGR, 0x66UL);
    ops->write_reg(NULL, RCC_REG_D3CFGR, 0x77UL);
    CHECK(stub_rcc.PLLCKSELR == 0x11UL && stub_rcc.PLLCFGR == 0x22UL && stub_rcc.PLL1DIVR == 0x33UL && stub_rcc.PLL2DIVR == 0x44UL, "the PLL registers get their values");
    CHECK(stub_rcc.D1CFGR == 0x55UL && stub_rcc.D2CFGR == 0x66UL && stub_rcc.D3CFGR == 0x77UL, "the domain registers get their values");
    CHECK(ops->read_reg(NULL, RCC_REG_PLL2DIVR) == 0x44UL, "read_reg reads the register that write_reg wrote");

    stub_rcc.CFGR = 0x000000C0UL;
    ops->write_reg(NULL, RCC_REG_CFGR, 0xFFFFFFFBUL);
    CHECK(stub_rcc.CFGR == 0x000000C3UL, "a write to CFGR changes only the three bits of the switch");
    stub_rcc.D2CCIP1R = 0UL;
    ops->write_reg(NULL, RCC_REG_D2CCIP1R, 0xFFFFFFFFUL);
    CHECK(stub_rcc.D2CCIP1R == FIELDS_D2CCIP1R, "a write to D2CCIP1R changes only the two selectors");
}

int main(void)
{
    test_full_run();
    test_voltage_not_ready();
    test_crystal_not_ready();
    test_pll_not_ready();
    test_switch_not_confirmed();
    test_ops();
    if (failures) {
        printf("rcc_cm7: %d check(s) failed\n", failures);
        return 1;
    }
    printf("rcc_cm7 host logic tests passed\n");
    return 0;
}
