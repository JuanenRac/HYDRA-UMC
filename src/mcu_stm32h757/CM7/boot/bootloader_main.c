// =============================================================================
// HYDRA-UMC Kinematic Brain Bootloader (CM7) - mailbox polling main loop
// and interrupt handlers
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see repo root LICENSE
//
// Ported from URTC's own proven bootloader_main.c via HYDRA-UMC's own G474
// port - same listening-window/update/heartbeat/timeout structure. Real
// difference: this core has no bus of its own to initialize or poll (no
// MX_xxx_Init() here) - it polls the CM7<->CM4 IPC mailbox's own
// IPC_HSEM_CMD_ID instead of a peripheral RX FIFO. Every command this
// bootloader ever processes was relayed here by CM4's own bootloader
// (../../CM4/boot/bootloader_main.c) after arriving over SPI1 from the
// CM5 - see docs/architecture.md section 3.
//
// D1/D2 domain clock-tree bring-up (CM7 and CM4 both individually reset
// into their own default HSI64 state on this dual-core chip - see docs/
// COMPILE_STM32H745.md section 6) is still TODO exactly as flagged
// throughout this project; SystemClock_Config() below is a placeholder for
// where that goes, same convention as every other bootloader here.
// =============================================================================
#include "stm32h7xx_hal.h"
#include <string.h>
#include "bootloader_common.h"
#include "bootloader_crypto.h"
#include "bootloader_flash.h"
#include "bootloader_protocol.h"
#include "ipc_mailbox.h"
#include "ipc_hal.h"
#include "boot_decision.h"
#include "BootSpiMaster.h"

// The core that owns the host link posts commands to the mailbox (cm4_relay.h) and takes none from it; on the H745 it is the other way round.
#define CM7_OWNS_HOST_LINK (HYDRA_OWNER_HOST_SPI == HYDRA_OWNER_CM7)

IWDG_HandleTypeDef hiwdg;

void SystemClock_Config(void) {
    // HSI64 reset default - TODO once a real dual-core clock tree exists,
    // see this file's own header comment.
}

static uint32_t last_heartbeat_tick = 0 - 1000;

#if !CM7_OWNS_HOST_LINK
static void DispatchCommand(uint8_t ofs, uint8_t *data, uint8_t dlc) {
    if (ofs == OFS_QUERY_VERSION) {
        HandleVersionQuery((uint8_t)(dlc >= 1 && data[0] == 1));
    } else if (ofs == OFS_QUERY_ERROR_COUNTERS) {
        HandleErrorCounterQuery();
    } else if (ofs == OFS_BACKUP_READ_REQUEST) {
        HandleReadbackStart();
    } else if (ofs == OFS_HMAC_CHUNK && dlc == 8) {
        HandleHmacChunk(data);
    } else if (ofs == OFS_IMAGE_HEADER && dlc == 8) {
        HandleImageHeaderChunk(data);
    } else if (ofs == OFS_DOWNGRADE_TOKEN && dlc == 8) {
        HandleDowngradeTokenChunk(data);
    } else if (ofs == OFS_DOWNGRADE_NONCE_REQUEST && dlc == 1) {
        HandleDowngradeNonceRequest(data, dlc);
    } else if (ofs == OFS_DATA) {
        HandleData(data, dlc);
    } else if (ofs == OFS_END_UPDATE && dlc == 8) {
        HandleEndUpdate(data);
    } else if (ofs == OFS_AUTHORIZE_DOWNGRADE && dlc == 4) {
        HandleAuthorizeDowngrade(data);
    } else if (ofs == OFS_CONFIRM_HEALTHY) {
        HandleConfirmHealthy();
    }
}
#endif

int main(void) {
    // IWDG armed as the very first action in main(), before HAL_Init() -
    // if HAL_Init()/SystemClock_Config() themselves ever got stuck, the
    // watchdog is already ticking and will still recover the board
    // instead of leaving the chip wedged with no independent watchdog
    // running yet. Safe this early: IWDG1 runs off its own always-on LSI
    // domain (no RCC/clock-tree dependency). HAL_IWDG_Init() waits for the
    // PVU/RVU register-update flags and does time that wait with
    // HAL_GetTick(); before HAL_Init() the tick does not advance, so that
    // timeout cannot fire here - the wait ends when the hardware clears the
    // flags (a few LSI cycles) and would spin on if it never did. Same IWDG shape as every other bootloader in
    // this project - see this file's own header comment on why the exact
    // prescaler/reload is still a placeholder.
    hiwdg.Instance = IWDG1; // CM7 owns IWDG1, CM4 owns IWDG2 - two independent watchdogs, matching this chip's own dual-core independence (docs/architecture.md section 2)
    hiwdg.Init.Prescaler = IWDG_PRESCALER_32;
    hiwdg.Init.Reload = 4095; // generous placeholder - TODO tune against real 128KB sector-erase timing once measured on real hardware, see bootloader_flash.c's own header
    hiwdg.Init.Window = IWDG_WINDOW_DISABLE; // full-range window: a zero window would reset the chip on the first refresh
    if (HAL_IWDG_Init(&hiwdg) != HAL_OK) {
        // Without an armed watchdog nothing recovers a stuck core: stop with the interrupts off instead of running unguarded.
        __disable_irq();
        for (;;) { }
    }

    HAL_Init();

    // What kind of reset brought the board here, read before anything clears it (see boot_decision.h): only a watchdog reset counts against the application.
    const uint8_t reset_kind = (__HAL_RCC_C1_GET_FLAG(RCC_FLAG_IWDG1RST) || __HAL_RCC_C1_GET_FLAG(RCC_FLAG_WWDG1RST)) ? BOOT_RESET_WATCHDOG : BOOT_RESET_CLEAN;
    __HAL_RCC_C1_CLEAR_RESET_FLAGS(); // this core's own copy of the reset status: the other core still sees its own
    SystemClock_Config();
    __HAL_RCC_HSEM_CLK_ENABLE();

#if HYDRA_BOOT_SPI_MASTER && CM7_OWNS_HOST_LINK
    // The CM4 first: its bootloader waits only a short time for a command (docs/H757_CM4_UPDATE_PATH.md), and the check of this core's application takes a while.
    if (BootSpiMaster_Open() && BootSpiMaster_HostHasSomething()) {
        (void)BootSpiMaster_AttemptCm4();
    }
#endif

    uint8_t app_valid = ApplicationIsValid();

#if HYDRA_BOOT_SPI_MASTER
    // The bootloader as SPI master (docs/SPI_BOOT_MASTER.md): when the host has something to offer, ask for it. An accepted image is installed and the chip reset inside the attempt; every other end comes back here
    // and the start goes on as without the mode (the update over CAN is never taken away).
    if (BootSpiMaster_Open() && BootSpiMaster_HostHasSomething()) {
        (void)BootSpiMaster_Attempt();
        app_valid = ApplicationIsValid();
    }
#endif

    // Listening window: same ~600ms as every other bootloader, except here
    // it's "wait for CM4 to relay a command" instead of "wait for a bus
    // frame" - CM4's own bootloader only starts relaying once IT has
    // decided this core needs updating (its own SPI1 dispatch logic), so
    // in the common case (no update requested) this window elapses with
    // nothing arriving, same as every other tier's own idle listening
    // window elapsing with no traffic.
    uint32_t listen_start = HAL_GetTick();
    uint8_t enter_update_mode = 0;

    while ((HAL_GetTick() - listen_start) < 600) {
        HAL_IWDG_Refresh(&hiwdg);
#if !CM7_OWNS_HOST_LINK
        IpcMessage cmd;
        const IpcStatus cmd_status = Ipc_TakeCommand(&IPC_HAL_OPS, 0, IPC_MAILBOX, &cmd);   // also finishes the handshake of the last frame; this core releases only what it took
        if (cmd_status == IPC_DAMAGED) continue;   // a damaged command is dropped (and acknowledged); the CM4 side times out and reports the error to the CM5
        if (cmd_status == IPC_OK) {
            uint8_t ofs = cmd.frame_type;
            uint8_t dlc = cmd.dlc;
            uint8_t data[8];
            memcpy(data, cmd.payload, 8);

            if (ofs == OFS_START_UPDATE && dlc == 8) {
                // Only an accepted request takes the core out of its normal
                // start-up; a refused one leaves the listening window running.
                if (HandleStartUpdate(data)) {
                    enter_update_mode = 1;
                    break;
                }
            } else {
                DispatchCommand(ofs, data, dlc);
            }
        }
#endif
        if (HAL_GetTick() - last_heartbeat_tick >= 1000) {
            last_heartbeat_tick = HAL_GetTick();
            CAN_SendHeartbeat(STATUS_LISTENING, 0xFF);
        }
    }

    // see mcu_stm32g474/boot/bootloader_main.c's own
    // comment for the full design.
    uint8_t should_jump = 0;
    if (!enter_update_mode && app_valid) {
        FirmwareMetadata_t boot_meta;
        uint8_t have_meta = Metadata_Read(&boot_meta) && boot_meta.magic == METADATA_MAGIC_VALID;
        const uint32_t stored_attempts = have_meta ? boot_meta.boot_attempts : 0;
        const uint32_t boot_attempts = BootDecision_EffectiveAttempts(stored_attempts, reset_kind);
        should_jump = BootDecision_ShouldJump(app_valid, boot_attempts);
        if (should_jump && have_meta) {
            const uint32_t next_attempts = BootDecision_NextAttempts(boot_attempts, reset_kind);
            if (next_attempts != stored_attempts) {   // a clean start with the count already at 0 writes nothing
                boot_meta.boot_attempts = next_attempts;
                Metadata_EraseAndWrite(&boot_meta);
            }
        }
    }

    if (should_jump) {
        JumpToApplication();
    } else if (!enter_update_mode && app_valid) {
        CAN_SendHeartbeat(STATUS_ROLLBACK_SUSPECT, 0xFF);
    }

    CAN_SendStatus(STATUS_LISTENING);
    uint8_t update_session = 0;   // an accepted update that has not been settled yet (boot_decision.h)
    while (1) {
        HAL_IWDG_Refresh(&hiwdg);
#if !CM7_OWNS_HOST_LINK
        IpcMessage cmd;
        const IpcStatus cmd_status = Ipc_TakeCommand(&IPC_HAL_OPS, 0, IPC_MAILBOX, &cmd);
        if (cmd_status == IPC_DAMAGED) continue;   // a damaged command is dropped (and acknowledged); the CM4 side times out and reports the error to the CM5
        if (cmd_status == IPC_OK) {
            uint8_t ofs = cmd.frame_type;
            uint8_t dlc = cmd.dlc;
            uint8_t data[8];
            memcpy(data, cmd.payload, 8);

            if (ofs == OFS_START_UPDATE && dlc == 8) {
                HandleStartUpdate(data);
            } else {
                DispatchCommand(ofs, data, dlc);
            }
        }
#endif

        if (HAL_GetTick() - last_heartbeat_tick >= 1000) {
            last_heartbeat_tick = HAL_GetTick();
            uint8_t pct = 0xFF;
            uint8_t hb_status = STATUS_LISTENING;
            if (update_in_progress && !update_failed && update_total_size > 0) {
                pct = (uint8_t)(((uint64_t)update_bytes_received * 100) / update_total_size);
                hb_status = STATUS_RECEIVING;
            }
            CAN_SendHeartbeat(hb_status, pct);
        }

        if (update_in_progress && !update_failed &&
            (HAL_GetTick() - update_last_activity_tick > 10000)) {
            update_in_progress = 0;
            update_failed = 0;
            CAN_SendStatus(STATUS_LISTENING);
        }

        // An update that did not happen gives the board back to its application, when that is still good.
        if (BootDecision_GiveBack(&update_session, update_in_progress, update_failed, HAL_GetTick() - update_last_activity_tick) && ApplicationIsValid()) {
            NVIC_SystemReset();
        }
    }
}

void HardFault_Handler(void) { while (1) { } }
void MemManage_Handler(void) { while (1) { } }
void BusFault_Handler(void) { while (1) { } }
void UsageFault_Handler(void) { while (1) { } }
void NMI_Handler(void) { }
void SVC_Handler(void) { }
void DebugMon_Handler(void) { }
void PendSV_Handler(void) { }
void SysTick_Handler(void) { HAL_IncTick(); }
