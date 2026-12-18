/* =============================================================================
 * HYDRA-UMC - src/mcu_stm32h757/CM4/IpcServer.h
 * Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
 * GPL-3.0-or-later - see LICENSE
 * =============================================================================
 * The application of the CM4 as the backend of the mailbox of the H757 board. With HYDRA_CM4_MAILBOX_SERVER 1 the CM7 is the gateway and owns SPI3, FDCAN1 and I2C4 (the platform profile),
 * so the main of the CM4 starts none of them (no FDCAN1 task, no SPI service) and its task serves the mailbox instead:
 *   IpcServerCm4_Start  sets the line of the emergency stop up (low: stopped), the stop state (stopped, as at every power-up) and the server of Common/ipc_server.h over the mailbox of
 *                       the hardware semaphores;
 *   IpcServerCm4_Step   one step of the server (a command the gateway posted is answered) and the level of the line follows the stop state (Common/estop_link.h).
 * The line is a GPIO of this core that the CM7 reads; its port, pin and clock have no default because the pin comes from the netlist of the board: a build that turns the switch on names them
 * (HYDRA_ESTOP_LINE_CM4_PORT, HYDRA_ESTOP_LINE_CM4_PIN and HYDRA_ESTOP_LINE_CM4_CLOCK_ENABLE, the statement that enables the clock of the port) or does not compile.
 * With the switch at 0, as it ships, this file compiles to nothing and the application of the CM4 is the one it always was. Not run on a board; the frames of the stop on 0x001 are
 * put on the bus by the CM7 (Common/estop_link.h).
 * ========================================================================== */
#ifndef HYDRA_UMC_CM4_IPC_SERVER_H
#define HYDRA_UMC_CM4_IPC_SERVER_H

#ifndef HYDRA_CM4_MAILBOX_SERVER
#define HYDRA_CM4_MAILBOX_SERVER 0
#endif

#if HYDRA_CM4_MAILBOX_SERVER

void IpcServerCm4_Start(void);
void IpcServerCm4_Step(void);

#endif /* HYDRA_CM4_MAILBOX_SERVER */

#endif /* HYDRA_UMC_CM4_IPC_SERVER_H */
