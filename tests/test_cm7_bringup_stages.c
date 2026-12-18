/* =============================================================================
 * HYDRA-UMC Firmware - tests/test_cm7_bringup_stages.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * Host test of the stages of the peripherals of the start-up of the CM7 (src/mcu_stm32h757/CM7/Cm7Bringup.c): ADC, DAC, I2C1 to I2C3, SPI6, USB host, DSI, HASH and the cycle counter
 * of the PIN bench, with the units themselves replaced by doubles that write down what they were asked. Cases: every stage runs once and in the order of the list (after the clock and
 * the memory), the DAC is opened first and only ever asked for 0 V on both outputs, each unit gets the starting values of its own file in config/, every stage that fails is recorded
 * and the others still run (nothing here is fatal), and a clock that does not come up leaves every one of them untouched. That the stages are not built while their switches are off
 * (as they ship) is the case of tests/test_cm7_bringup_start.c. Evidence: simulator.
 *
 *   cc -std=c11 -Wall -Wextra -DHYDRA_PLATFORM_H757 -DHYDRA_CM7_BRINGUP=1 -DHYDRA_RCC_CM7=1 -DHYDRA_SDRAM_FMC=1 -DHYDRA_ADC_CM7=1 -DHYDRA_DAC_CM7=1 -DHYDRA_I2C_BUSES_CM7=1 \
 *      -DHYDRA_TMC_CARD_SPI6=1 -DHYDRA_USB_HOST_CM7=1 -DHYDRA_DSI_HOST=1 -DHYDRA_PIN_HASH_CM7=1 -DHYDRA_PIN_BENCH_CM7=1 -Itests/stubs/h7bringupall -Isrc/mcu_stm32h757/CM7 \
 *      -Isrc/mcu_stm32h757/Common -o test_cm7_bringup_stages tests/test_cm7_bringup_stages.c src/mcu_stm32h757/CM7/Cm7Bringup.c
 */
#include <stdio.h>
#include <string.h>

#include "Cm7Bringup.h"
#include "RccCm7.h"
#include "SdramFmc.h"

#if !HYDRA_CM7_BRINGUP || !HYDRA_ADC_CM7 || !HYDRA_DAC_CM7 || !HYDRA_I2C_BUSES_CM7 || !HYDRA_TMC_CARD_SPI6 || !HYDRA_USB_HOST_CM7 || !HYDRA_DSI_HOST || !HYDRA_PIN_HASH_CM7 || !HYDRA_PIN_BENCH_CM7
#error "this test is for the list of stages with the units of the peripherals on: see the command line in the header of this file"
#endif

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", (msg), __LINE__); failures++; } } while (0)

/* what the doubles were asked, in the order they were asked */
static char order[64];
static unsigned order_length;
static void note(char c)
{
    if (order_length + 1u < sizeof order) order[order_length++] = c;
    order[order_length] = '\0';
}

static int fail_clock, fail_sdram, fail_adc_number, fail_dac_open, fail_dac_set_channel, fail_i2c_bus, fail_spi6, fail_usb, fail_dsi, fail_hash;
static unsigned adc_numbers[4], adc_count;
static AdcpConfig adc_seen;
static DacpConfig dac_seen;
static unsigned dac_sets, dac_channels[4];
static uint32_t dac_values[4], dac_highest;
static uint32_t i2c_timing[3];
static unsigned i2c_buses[4], i2c_count;
static TmcCardSpi6Config spi6_seen;
static UsbpConfig usb_seen;
static DsipConfig dsi_config_seen;
static DsipPlan dsi_plan_seen;

int RccCm7_Run(void)
{
    note('R');
    return fail_clock ? RCCM7_E_VOLTAGE : 0;
}
int SdramFmc_Start(void)
{
    note('S');
    return fail_sdram ? 5 : 0;
}
int AdcReader_Open(uint8_t adc, const AdcpConfig *config)
{
    note('A');
    if (adc_count < 4u) adc_numbers[adc_count] = adc;
    adc_count++;
    adc_seen = *config;
    return (fail_adc_number != 0 && adc == (uint8_t)fail_adc_number) ? ADCR_E_HAL : ADCR_OK;
}
int DacOut_Open(const DacpConfig *config)
{
    note('D');
    dac_seen = *config;
    return fail_dac_open ? DACO_E_HAL : DACO_OK;
}
int DacOut_SetMillivolts(unsigned channel, uint32_t millivolts)
{
    note('z');
    if (dac_sets < 4u) {
        dac_channels[dac_sets] = channel;
        dac_values[dac_sets] = millivolts;
    }
    dac_sets++;
    if (millivolts > dac_highest) dac_highest = millivolts;
    return (fail_dac_set_channel != 0 && channel == (unsigned)fail_dac_set_channel) ? DACO_E_HAL : DACO_OK;
}
int I2cBuses_Open(unsigned bus, uint32_t timingr)
{
    note('I');
    if (i2c_count < 4u) i2c_buses[i2c_count] = bus;
    i2c_count++;
    if (bus < 3u) i2c_timing[bus] = timingr;
    return (fail_i2c_bus != 0 && bus == (unsigned)(fail_i2c_bus - 1)) ? 0 : 1; /* the unit answers 1 when the bus is up */
}
int TmcCardSpi6_Init(const TmcCardSpi6Config *cfg)
{
    note('T');
    spi6_seen = *cfg;
    if (cfg->delay_us != NULL) cfg->delay_us(1u); /* the busy wait the stage hands over must come back */
    return fail_spi6 ? 0 : 1;
}
int UsbHostFs_Open(const UsbpConfig *config)
{
    note('U');
    usb_seen = *config;
    return fail_usb ? USBH_E_HAL : USBH_OK;
}
int DsiHost_Open(const DsipConfig *config, const DsipPlan *plan)
{
    note('Y');
    dsi_config_seen = *config;
    dsi_plan_seen = *plan;
    return fail_dsi ? DSIH_E_HAL : DSIH_OK;
}
int HashCm7_Init(void)
{
    note('H');
    return fail_hash ? 0 : 1; /* the unit answers 1 when it is ready */
}
void DwtCycles_Enable(void)
{
    note('B');
}

static void reset(void)
{
    order_length = 0u;
    order[0] = '\0';
    fail_clock = fail_sdram = fail_adc_number = fail_dac_open = fail_dac_set_channel = fail_i2c_bus = fail_spi6 = fail_usb = fail_dsi = fail_hash = 0;
    adc_count = dac_sets = i2c_count = 0u;
    dac_highest = 0u;
    memset(adc_numbers, 0, sizeof adc_numbers);
    memset(dac_channels, 0, sizeof dac_channels);
    memset(dac_values, 0, sizeof dac_values);
    memset(i2c_timing, 0, sizeof i2c_timing);
    memset(i2c_buses, 0, sizeof i2c_buses);
}

#define BIT(stage) (1u << (stage))
#define EVERY_BIT ((1u << CM7B_STAGE_COUNT) - 1u)
#define PERIPHERAL_BITS (BIT(CM7B_STAGE_ADC) | BIT(CM7B_STAGE_DAC) | BIT(CM7B_STAGE_I2C_BUSES) | BIT(CM7B_STAGE_SPI6) | BIT(CM7B_STAGE_USB_HOST) | BIT(CM7B_STAGE_DSI) | BIT(CM7B_STAGE_HASH) | BIT(CM7B_STAGE_PIN_BENCH))
#define BUILT_BITS (BIT(CM7B_STAGE_CLOCK) | BIT(CM7B_STAGE_SDRAM) | PERIPHERAL_BITS)
#define BUS_BITS (BIT(CM7B_STAGE_STACK_BUS) | BIT(CM7B_STAGE_FRAM) | BIT(CM7B_STAGE_FIELD_BUS))

int main(void)
{
    Cm7BringupReport rep;

    CHECK(CM7B_STAGE_ADC == CM7B_STAGE_FRAM + 1u && CM7B_STAGE_DAC == CM7B_STAGE_ADC + 1u && CM7B_STAGE_I2C_BUSES == CM7B_STAGE_DAC + 1u && CM7B_STAGE_SPI6 == CM7B_STAGE_I2C_BUSES + 1u
          && CM7B_STAGE_USB_HOST == CM7B_STAGE_SPI6 + 1u && CM7B_STAGE_DSI == CM7B_STAGE_USB_HOST + 1u && CM7B_STAGE_HASH == CM7B_STAGE_DSI + 1u && CM7B_STAGE_PIN_BENCH == CM7B_STAGE_HASH + 1u,
          "the stages of the peripherals follow the buses in the order: ADC, DAC, I2C1 to I2C3, SPI6, USB host, DSI, HASH, the cycle counter");
    CHECK(CM7B_STAGE_COUNT <= CM7B_MAX_STAGES, "the list fits the stages the runner accepts");

    /* everything works */
    reset();
    CHECK(Cm7Bringup_Start(&rep) == 0, "the start-up with every unit working succeeds");
    CHECK(strcmp(order, "RSAAADzzIIITUYHB") == 0, "the units were started once and in order: clock, memory, ADC1 to ADC3, DAC and its two zeros, I2C1 to I2C3, SPI6, USB, DSI, HASH, counter");
    CHECK(rep.ok == BUILT_BITS && rep.failed == 0u && rep.skipped == BUS_BITS && !rep.fatal && rep.first_failed == CM7B_NO_STAGE && rep.first_error == 0, "every built stage worked, the buses that are not built were skipped");
    CHECK(adc_count == 3u && adc_numbers[0] == 1u && adc_numbers[1] == 2u && adc_numbers[2] == 3u, "ADC1, ADC2 and ADC3 were opened, in that order");
    CHECK(adc_seen.vref_mv == 3300u && adc_seen.bits == 16u && adc_seen.samples == 8u && adc_seen.timeout_ms == 10u && adc_seen.sample_code == 1u, "the ADCs got the values of config/adc.cfg");
    CHECK(dac_seen.vref_mv == 3300u && dac_seen.gain_num == 186u && dac_seen.gain_den == 61u && dac_seen.ceiling_mv[0] == 9900u && dac_seen.ceiling_mv[1] == 9900u, "the DAC got the values of config/dac.cfg");
    CHECK(dac_sets == 2u && dac_channels[0] == 1u && dac_channels[1] == 2u && dac_values[0] == 0u && dac_values[1] == 0u, "both outputs of the DAC were asked for 0 V, one after the other");
    CHECK(dac_highest == 0u, "the DAC was never asked for anything above 0 V");
    CHECK(order[5] == 'D' && order[6] == 'z' && order[7] == 'z' && order[4] == 'A', "the DAC is opened (at code 0) before its zeros and after the converters");
    CHECK(i2c_count == 3u && i2c_buses[0] == 0u && i2c_buses[1] == 1u && i2c_buses[2] == 2u, "the three I2C buses were opened in order");
    CHECK(i2c_timing[0] != 0u && i2c_timing[1] != 0u && i2c_timing[2] != 0u && i2c_timing[0] != i2c_timing[1] && i2c_timing[0] == i2c_timing[2], "each bus got the timing word of its own speed (the second bus is the fast one)");
    CHECK(spi6_seen.settle_us == 5u && spi6_seen.transfer_timeout_ms == 20u && spi6_seen.delay_us != NULL, "SPI6 got the values of config/tmc_card.cfg and a busy wait");
    CHECK(usb_seen.host_channels == 8u && usb_seen.vbus_sensing == 1u && usb_seen.sof_output == 0u && usb_seen.irq_priority == 5u, "the USB host got the values of config/usb_host.cfg");
    CHECK(dsi_config_seen.lanes == 2u && dsi_config_seen.lane_kbps == 600000u && dsi_config_seen.width == 1280u && dsi_config_seen.height == 720u && dsi_config_seen.bpp == 16u, "the DSI host got the link of config/panel.cfg");
    CHECK(dsi_plan_seen.idf >= 1u && dsi_plan_seen.ndiv >= 1u && dsi_plan_seen.vact == 720u, "the DSI host got a plan that was worked out from it");

    /* a clock that does not come up is fatal and leaves every peripheral untouched */
    reset();
    fail_clock = 1;
    CHECK(Cm7Bringup_Start(&rep) == 1, "a clock that does not come up is fatal");
    CHECK(strcmp(order, "R") == 0 && rep.fatal == 1u && rep.failed == BIT(CM7B_STAGE_CLOCK) && rep.skipped == (EVERY_BIT & ~BIT(CM7B_STAGE_CLOCK)) && rep.ok == 0u, "only the clock was tried: no memory, converter, bus or display was touched");
    CHECK(dac_sets == 0u && adc_count == 0u && i2c_count == 0u, "no output was set and no input was read");

    /* the memory that does not come up is not fatal and the peripherals still start */
    reset();
    fail_sdram = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_SDRAM) && rep.ok == (BUILT_BITS & ~BIT(CM7B_STAGE_SDRAM)) && strcmp(order, "RSAAADzzIIITUYHB") == 0, "a refused memory is recorded and the peripherals go on");

    /* each peripheral that fails is recorded with its own error and the others still start */
    reset();
    fail_adc_number = 2;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_ADC) && rep.first_failed == CM7B_STAGE_ADC, "an ADC that is refused is recorded and is not fatal");
    CHECK(rep.first_error == (int)(CM7B_ERR_ADC | (2 << 4) | ADCR_E_HAL) && adc_count == 2u, "the error names the ADC and the next one is not tried");
    CHECK(rep.ok == (BUILT_BITS & ~BIT(CM7B_STAGE_ADC)) && strcmp(order, "RSAADzzIIITUYHB") == 0, "the DAC and the rest still started");

    reset();
    fail_dac_open = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_DAC) && rep.first_error == (int)(CM7B_ERR_DAC | DACO_E_HAL), "a DAC that is refused is recorded");
    CHECK(dac_sets == 0u && dac_highest == 0u, "a DAC that did not open is not asked for any voltage");

    reset();
    fail_dac_set_channel = 2;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_DAC) && rep.first_error == (int)(CM7B_ERR_DAC | DACO_E_HAL) && dac_sets == 2u, "a zero that the DAC refuses is recorded");

    reset();
    fail_dac_set_channel = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_DAC) && dac_sets == 1u, "a first zero that is refused ends the stage");

    reset();
    fail_i2c_bus = 2; /* the second bus */
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_I2C_BUSES) && rep.first_error == (int)(CM7B_ERR_I2C_OPEN | 1) && i2c_count == 2u, "an I2C bus that is refused is recorded with its number and the next one is not tried");

    reset();
    fail_spi6 = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_SPI6) && rep.first_error == CM7B_ERR_SPI6, "a SPI6 that is refused is recorded");

    reset();
    fail_usb = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_USB_HOST) && rep.first_error == (int)(CM7B_ERR_USB | USBH_E_HAL), "a USB host that is refused is recorded");

    reset();
    fail_dsi = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_DSI) && rep.first_error == (int)(CM7B_ERR_DSI_OPEN | DSIH_E_HAL), "a DSI host that is refused is recorded");

    reset();
    fail_hash = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == BIT(CM7B_STAGE_HASH) && rep.first_error == CM7B_ERR_HASH, "a hash unit that is refused is recorded");
    CHECK(rep.ok == (BUILT_BITS & ~BIT(CM7B_STAGE_HASH)) && order[order_length - 1u] == 'B', "the cycle counter still started after it");

    /* several refused: the report keeps the first one in the order of the list */
    reset();
    fail_usb = 1;
    fail_dsi = 1;
    fail_hash = 1;
    CHECK(Cm7Bringup_Start(&rep) == 0 && rep.failed == (BIT(CM7B_STAGE_USB_HOST) | BIT(CM7B_STAGE_DSI) | BIT(CM7B_STAGE_HASH)) && rep.first_failed == CM7B_STAGE_USB_HOST, "with three refused the report keeps the first stage that failed");

    if (failures) {
        printf("cm7_bringup_stages: %d check(s) failed\n", failures);
        return 1;
    }
    printf("cm7_bringup_stages host logic tests passed\n");
    return 0;
}
