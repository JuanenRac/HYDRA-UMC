/*
 * =============================================================================
 * STM32H757XI_CM7_main.c - Kinematic Brain, Cortex-M7 application entry point
 * PROJECT: HYDRA-UMC (Kinematic Brain firmware, Tier 0 - STM32H745ZIT6)
 * AUTHOR: JuanenRac (Electro Hobby 3D) - electrohobby3d@gmail.com
 * LICENSE: GPL-3.0-or-later - see repo root LICENSE
 *
 * STARTING POINT ONLY - proves the toolchain/HAL/linker/FreeRTOS setup
 * documented in docs/COMPILE_STM32H745.md actually produces a working CM7
 * binary (a single FreeRTOS task toggling a GPIO), not the real
 * motion-engine firmware yet. Real work still needed here, tracked against
 * docs/architecture.md:
 *   - Real dual-core bring-up: D1/D2/D3 domain power sequencing, CM4 boot
 *     release (this chip's own BCM4 option byte / RCC_GetBootCM4() dance),
 *     HSEM (hardware semaphore) init for CM7<->CM4 synchronization - NONE
 *     of that is done here yet; this core boots standalone and never
 *     touches CM4 at all
 *   - I/D-cache enable (SCB_EnableICache/DCache) - matters a lot more on
 *     this core than a Cortex-M4 skeleton, left off here for a first smoke
 *     test's simplicity
 *   - Real tasks: S-curve kinematic engine, hardware timer pulse generation
 *     (this core's actual job per README.md section 5), SPI1 slave-mode IPC
 *     to the CM5 - vBlinkTask below is a placeholder for where those tasks
 *     will live, not itself one of them
 *   - Real clock tree config (PLL for 480 MHz) - left at HSI default below;
 *     update FreeRTOSConfig.h's own configCPU_CLOCK_HZ in the same commit
 *     that fixes this, or every FreeRTOS tick/delay silently goes wrong
 *
 * WATCHDOG NOTE (found auditing this file, not a pre-existing TODO): IWDG1
 * is independent hardware that, once started, survives NVIC_SystemReset()
 * AND a bootloader->application jump alike - HAL_DeInit()/HAL_RCC_DeInit()
 * (called by ../boot/bootloader_protocol.c's own JumpToApplication() right
 * before landing here) do not and cannot touch it. The bootloader
 * (../boot/bootloader_main.c) arms IWDG1 (Prescaler=32, Reload=4095, ~4s
 * timeout at the assumed 32kHz LSI) as literally its first action in
 * main() - so by the time this application's own main() below starts
 * running, that same countdown is already ticking with an unknown amount
 * of budget left, and nothing in this file used to touch IWDG1 at all.
 * Left unrefreshed, real hardware would reset roughly every 4 seconds
 * forever (bootloader re-arms, jumps back here, resets again) - the exact
 * same IWDG_Instance/Prescaler/Reload are reasserted below (re-asserting
 * matching values is a harmless no-op on already-running IWDG hardware)
 * purely so this file has its own local handle to refresh from the blink
 * task, not to change the timeout the bootloader already set.
 *
 * PIN: PG9 - one of the 3 explicitly-spare GPIOs in this chip's real
 * pinout (docs/PINOUT_STM32H745_KINEMATIC_BRAIN.md section 9c), used here
 * only because it's genuinely unclaimed - PB0 (the previous placeholder)
 * is now real hardware: X_DIR (see that pinout file's section 3c). Every
 * other real peripheral this core will eventually need (6x TMC5160A SPI4
 * daisy-chain + STEP/DIR/EN, 12x endstops, 3x fans, 10x pumps, 10x valves,
 * heated bed SSR+thermistors) is pinned out in that same file but NOT yet
 * initialized here - that's the "real tasks" work below, still not done.
 *
 * FreeRTOS note: SVC_Handler/PendSV_Handler/SysTick_Handler are deliberately
 * NOT defined in this file - see FreeRTOSConfig.h's own header comment.
 * =============================================================================
 */

#include "FreeRTOS.h"
#include "task.h"
#include "stm32h7xx_hal.h"
#include "Cm7Bringup.h" /* an empty unit while HYDRA_CM7_BRINGUP is 0 */
#include "GatewayCm7.h"  /* an empty unit while HYDRA_GATEWAY_CM7 is 0 */
#include "UiRuntimeTask.h" /* an empty unit while HYDRA_UI_RUNTIME_CM7 is 0 */
#include "EstopCm7.h"      /* an empty unit while HYDRA_ESTOP_CM7 is 0 */

#if HYDRA_GATEWAY_CM7 || HYDRA_ESTOP_CM7
#include "ipc_hal.h" /* the operations on the mailbox; it refreshes this watchdog (the handle below) while the gateway or the stop emitter waits for the other core */
IWDG_HandleTypeDef hiwdg;
#else
static IWDG_HandleTypeDef hiwdg;
#endif

#if HYDRA_CM7_BRINGUP
/* The millisecond counter of the start-up (boot_tick.h). The bootloader jumps here with interrupts disabled and they stay so until the scheduler starts: without a clock of its own no HAL
 * time-out of the start-up list could expire and a stage that gets no answer would hang until the watchdog. Once the scheduler starts the counter is the one of the tick again. */
#include "boot_tick.h"
static BootTick g_boot_tick;
static int g_tick_of_the_scheduler;

static void BootTickEnable(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->LAR = 0xC5ACCE55UL; /* the CM7 locks the counter until this key is written */
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  BootTick_Start(&g_boot_tick, DWT->CYCCNT);
}

uint32_t HAL_GetTick(void)
{
  if (g_tick_of_the_scheduler != 0) return uwTick;
  return BootTick_Now(&g_boot_tick, DWT->CYCCNT, SystemCoreClock);
}
#endif

static void GPIO_Init(void)
{
  __HAL_RCC_GPIOG_CLK_ENABLE();

  GPIO_InitTypeDef gpio = {0};
  gpio.Pin = GPIO_PIN_9;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOG, &gpio);
}

static void vBlinkTask(void *pvParameters)
{
  (void)pvParameters;
  for (;;) {
    HAL_IWDG_Refresh(&hiwdg); /* see this file's own header WATCHDOG NOTE - the bootloader's ~4s IWDG1 survives the jump into here unrefreshed otherwise */
    HAL_GPIO_TogglePin(GPIOG, GPIO_PIN_9);
    vTaskDelay(pdMS_TO_TICKS(250));
  }
}

#if HYDRA_GATEWAY_CM7
/* The task of the gateway (GatewayCm7.h): one step of the host link every millisecond. A request that waits for the other core or for the stack bus waits inside the step and
 * refreshes the watchdog there; the task of the blink keeps refreshing it the rest of the time. The status of the start is kept for the debug port: 0 is a gateway that runs. */
volatile int g_gateway_status = -1;

static void GatewayKick(void)
{
  HAL_IWDG_Refresh(&hiwdg);
}

static void vGatewayTask(void *pvParameters)
{
  (void)pvParameters;
  for (;;) {
    (void)GatewayCm7_Step(HAL_GetTick());
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}
#endif

#if HYDRA_ESTOP_CM7
#if !HYDRA_CM7_BRINGUP || !HYDRA_FDCAN1_START
#error "the stop emitter needs the stack bus of the start-up list: build it with HYDRA_CM7_BRINGUP=1 and HYDRA_FDCAN1_START=1"
#endif
/* The task of the stop emitter (EstopCm7.h), above every other task: a request of the gateway that waits for the bus never delays a TRIP or the heartbeat. The status of the start is kept
 * for the debug port: 0 is an emitter that runs. When it does not start nothing is sent on 0x001, which the boards treat as a stop. */
volatile int g_estop_status = -1;
static volatile uint8_t g_mailbox_busy; /* set by the gateway around its use of the mailbox, which the emitter shares */

#if HYDRA_UI_RUNTIME_CM7
static void EstopPumpUi(uint32_t now_ms)
{
  (void)UiRuntimeTask_PumpStop(now_ms); /* the STOP button of the display: kept by the task of the interface until the emitter takes it */
}
#endif

static void vEstopTask(void *pvParameters)
{
  (void)pvParameters;
  for (;;) {
    EstopCm7_Step(HAL_GetTick());
    vTaskDelay(pdMS_TO_TICKS(ESTOPCM7_STEP_MS));
  }
}
#endif

#if HYDRA_UI_RUNTIME_CM7
/* The task of the interface (UiRuntimeTask.h): the poll of the link and the view-model at a priority below the gateway, so the check of the PIN never delays a frame of the stop. The status of
 * the start is kept for the debug port: 0 is a task that runs. A task that does not start changes nothing else: the stop input, the stack bus and the gateway do not depend on it. */
volatile int g_ui_runtime_status = -1;
static uint8_t g_ui_picture[URT_PICTURE_BYTES];

static uint32_t UiRuntimeNow(void)
{
  return HAL_GetTick();
}

static void vUiRuntimeTask(void *pvParameters)
{
  (void)pvParameters;
  for (;;) {
    const uint32_t sleep_ms = UiRuntimeTask_Step();
    vTaskDelay(pdMS_TO_TICKS(sleep_ms != 0u ? sleep_ms : URT_STEP_MS));
  }
}
#endif

int main(void)
{
  /* Re-arm/refresh this same IWDG1 the bootloader already started (see
   * this file's own header WATCHDOG NOTE) as the very first action here,
   * before HAL_Init() - same "don't leave an already-ticking countdown
   * unattended any longer than necessary" reasoning the bootloader itself
   * applies to its own first line of main(). */
  hiwdg.Instance = IWDG1;
  hiwdg.Init.Prescaler = IWDG_PRESCALER_32;
  hiwdg.Init.Reload = 4095;
  hiwdg.Init.Window = IWDG_WINDOW_DISABLE; /* full-range window: a zero window would reset the chip on the first refresh */
  if (HAL_IWDG_Init(&hiwdg) != HAL_OK) {
    __disable_irq();
    for (;;) { }
  }

#if HYDRA_CM7_BRINGUP
  BootTickEnable();
#endif
  HAL_Init();

#if HYDRA_GATEWAY_CM7 || HYDRA_ESTOP_CM7
  FDCAN_HandleTypeDef *stack_bus = NULL; /* FDCAN1 as the stack-bus stage left it, when that stage worked */
#endif
#if HYDRA_GATEWAY_CM7
  FDCAN_HandleTypeDef *field_bus = NULL; /* FDCAN2 as the field-bus stage left it, when that stage worked */
#endif
#if HYDRA_CM7_BRINGUP
  /* The start-up of the H757 board (clock first, then the external memory; Cm7Bringup.h). A required stage that failed leaves the machine in its safe state: nothing
   * else is started and the watchdog resets the chip. The tick of the scheduler follows the clock the first stage set up (FreeRTOSConfig.h). */
  {
    Cm7BringupReport bringup;
    if (Cm7Bringup_Start(&bringup) != 0) {
      __disable_irq();
      for (;;) { }
    }
#if (HYDRA_GATEWAY_CM7 || HYDRA_ESTOP_CM7) && HYDRA_FDCAN1_START
    if ((bringup.ok >> CM7B_STAGE_STACK_BUS) & 1u) stack_bus = Cm7Bringup_StackBus();
#endif
#if HYDRA_GATEWAY_CM7 && HYDRA_FDCAN2_START
    if ((bringup.ok >> CM7B_STAGE_FIELD_BUS) & 1u) field_bus = Cm7Bringup_FieldBus();
#endif
  }
#endif

  /* Real clock tree (HSE + PLL1 to 480 MHz) and dual-core bring-up (CM4
   * release, D3 domain, HSEM) both still TODO - see this file's own header.
   * Left at HSI default for this smoke test. */

  GPIO_Init();

  xTaskCreate(vBlinkTask, "blink", configMINIMAL_STACK_SIZE, NULL, tskIDLE_PRIORITY + 1, NULL);

#if HYDRA_ESTOP_CM7
  /* The stop emitter of the CM7 (EstopCm7.h): it starts stopped, asks the CM4 over the mailbox and reads its line, and takes the stop frames from RX FIFO1 of FDCAN1. */
  __HAL_RCC_HSEM_CLK_ENABLE();
  {
    EstopCm7Config estop = {0};
    estop.bus = stack_bus;
    estop.ipc = &IPC_HAL_OPS;
    estop.mailbox = IPC_MAILBOX;
#if HYDRA_GATEWAY_CM7
    estop.mailbox_busy = &g_mailbox_busy;
#endif
#if HYDRA_UI_RUNTIME_CM7
    estop.pump = EstopPumpUi;
#endif
    g_estop_status = (int)EstopCm7_Init(&estop, HAL_GetTick());
    if (g_estop_status == (int)ESTOPCM7_OK) xTaskCreate(vEstopTask, "estop", 4u * configMINIMAL_STACK_SIZE, NULL, tskIDLE_PRIORITY + 3, NULL);
  }
#endif

#if HYDRA_GATEWAY_CM7
  /* The gateway of the CM7 (GatewayCm7.h): it binds the stack tier to the FDCAN1 the stages left started (none: the host gets STATUS_ERROR for that tier), builds the dispatch over the
   * mailbox of the hardware semaphores and starts SPI3 last. A gateway that does not start leaves the status below set and the host link silent; nothing else changes, and the
   * emergency stop does not depend on it. */
  __HAL_RCC_HSEM_CLK_ENABLE();
  {
    GatewayCm7Config gateway;
    GatewayCm7_Defaults(&gateway, stack_bus, &IPC_HAL_OPS, NULL, IPC_MAILBOX);
    gateway.kick = GatewayKick;
    gateway.field_bus = field_bus; /* NULL unless the field-bus stage worked and the field tier is built (HYDRA_GATEWAY_FDCAN2): tier 3 is then not routed */
#if HYDRA_ESTOP_CM7
    gateway.mailbox_busy = &g_mailbox_busy;
#endif
#if HYDRA_CM7_BRINGUP && HYDRA_FDCAN1_START
    if (stack_bus != NULL) {
      gateway.error_counters = Fdcan1Start_ErrorCounters;
      gateway.error_ctx = stack_bus;
    }
#endif
    g_gateway_status = (int)GatewayCm7_Init(&gateway);
    if (g_gateway_status == (int)GWCM7_OK) xTaskCreate(vGatewayTask, "gateway", 8u * configMINIMAL_STACK_SIZE, NULL, tskIDLE_PRIORITY + 2, NULL);
  }
#endif

#if HYDRA_UI_RUNTIME_CM7
  {
    UiRuntimeTaskConfig ui;
    UiRuntimeTask_Defaults(&ui, UiRuntimeNow, g_ui_picture, sizeof(g_ui_picture));
#if HYDRA_CM7_BRINGUP && HYDRA_FRAM_I2C4_CM7
    ui.fram_bus = Cm7Bringup_FramBus(); /* NULL when the stage did not work: then no PIN is accepted */
#endif
    /* No touch controller is joined to UiRuntimeTask_TouchPoint here yet, so stop_touch_wired stays 0: the task answers URT_E_NO_TOUCH and is not started. */
    /* With the stop emitter built (HYDRA_ESTOP_CM7) a request of the STOP button goes to it; without it the sink stays NULL and the request is kept, never sent from here. The physical stop
     * input does not depend on it. */
#if HYDRA_ESTOP_CM7
    ui.stop_sink = EstopCm7_RequestTrip;
#endif
    g_ui_runtime_status = (int)UiRuntimeTask_Init(&ui);
    if (g_ui_runtime_status == (int)URT_OK) xTaskCreate(vUiRuntimeTask, "ui_runtime", URT_TASK_STACK_FACTOR * configMINIMAL_STACK_SIZE, NULL, tskIDLE_PRIORITY + URT_TASK_PRIORITY, NULL);
  }
#endif

#if HYDRA_CM7_BRINGUP
  uwTick = HAL_GetTick(); /* the tick of the scheduler goes on from the time of the start-up */
  g_tick_of_the_scheduler = 1;
#endif
  vTaskStartScheduler();

  /* Only reached if vTaskStartScheduler() itself failed. */
  __disable_irq();
  for (;;) { }
}

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
  (void)xTask; (void)pcTaskName;
  __disable_irq();
  while (1) { }
}

void vApplicationMallocFailedHook(void)
{
  __disable_irq();
  while (1) { }
}

/* FreeRTOS now owns SysTick - HAL_IncTick() has to be driven from somewhere
 * else, or HAL_GetTick()/HAL_Delay() silently stop advancing. See
 * ../../mcu_stm32g474/STM32G474RE_main.c's own note on this same gotcha. */
void vApplicationTickHook(void)
{
  HAL_IncTick();
}

void HAL_MspInit(void)
{
  __HAL_RCC_SYSCFG_CLK_ENABLE();
}

void NMI_Handler(void) { }
void HardFault_Handler(void) { while (1) { } }
void MemManage_Handler(void) { while (1) { } }
void BusFault_Handler(void) { while (1) { } }
void UsageFault_Handler(void) { while (1) { } }
