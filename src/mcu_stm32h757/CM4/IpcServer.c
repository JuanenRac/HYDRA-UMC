/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM4/IpcServer.c
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The server of the mailbox of the CM4 and the line of the emergency stop towards the CM7; see IpcServer.h, Common/ipc_server.h and Common/estop_link.h.
 * ========================================================================== */
#include "IpcServer.h"

#if HYDRA_CM4_MAILBOX_SERVER

#include "estop_link.h"
#include "ipc_hal.h"
#include "ipc_server.h"

#if !defined(HYDRA_ESTOP_LINE_CM4_PORT) || !defined(HYDRA_ESTOP_LINE_CM4_PIN) || !defined(HYDRA_ESTOP_LINE_CM4_CLOCK_ENABLE)
#error "the line of the emergency stop towards the CM7 needs its pin from the netlist: define HYDRA_ESTOP_LINE_CM4_PORT, HYDRA_ESTOP_LINE_CM4_PIN and HYDRA_ESTOP_LINE_CM4_CLOCK_ENABLE"
#endif

_Static_assert(HYDRA_OWNER_HOST_SPI == HYDRA_OWNER_CM7 && HYDRA_OWNER_FDCAN1 == HYDRA_OWNER_CM7 && HYDRA_OWNER_I2C4 == HYDRA_OWNER_CM7,
               "the mailbox server is for the platform where the CM7 owns the host link, FDCAN1 and I2C4 (the H757 profile)");
_Static_assert(IPC_BACKEND_CORE == HYDRA_OWNER_CM4, "the CM4 is the backend of the mailbox when the CM7 is the gateway");

static IpcServer_t g_server;
static EstopSource_t g_source;
static uint8_t g_ready;

void IpcServerCm4_Start(void)
{
    g_ready = 0u;
    EstopSource_Reset(&g_source); /* stopped, as at every power-up */
    HYDRA_ESTOP_LINE_CM4_CLOCK_ENABLE;
    GPIO_InitTypeDef gpio = {0};
    gpio.Pin = HYDRA_ESTOP_LINE_CM4_PIN;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(HYDRA_ESTOP_LINE_CM4_PORT, &gpio);
    HAL_GPIO_WritePin(HYDRA_ESTOP_LINE_CM4_PORT, HYDRA_ESTOP_LINE_CM4_PIN, GPIO_PIN_RESET); /* low = stopped */
    __HAL_RCC_HSEM_CLK_ENABLE();
    if (!IpcServer_Init(&g_server, &IPC_HAL_OPS, NULL, IPC_MAILBOX, EstopSource_Handle, EstopSource_OnMailboxFault, &g_source)) return;
    g_ready = 1u;
}

void IpcServerCm4_Step(void)
{
    if (g_ready) (void)IpcServer_Step(&g_server);
    /* a server that did not start leaves the line low: the CM7 then keeps the stack stopped */
    HAL_GPIO_WritePin(HYDRA_ESTOP_LINE_CM4_PORT, HYDRA_ESTOP_LINE_CM4_PIN, (g_ready && EstopSource_Permit(&g_source)) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

#endif /* HYDRA_CM4_MAILBOX_SERVER */
