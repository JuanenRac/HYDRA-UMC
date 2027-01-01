// =============================================================================
// HYDRA-UMC Kinematic Brain Bootloader (CM7) - BootSpiMaster.h: the bootloader as SPI master towards the Jetson
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see repo root LICENSE
//
// The part of the mode that touches the board: SPI3 as master (SCK PB3, MISO PB4, MOSI PB5, chip select PA15 by software) and the READY line of the host, under the state machine of
// Common/spi_boot_master_fsm.h (docs/SPI_BOOT_MASTER.md). Every exchange is TWO transactions with the READY line between them: BootSpiMaster_Send clocks the order, the host raises READY when its
// answer is ready, BootSpiMaster_Ready tells the machine so, and BootSpiMaster_Receive clocks a window of SBM_ANSWER_WINDOW idle bytes in which the answer comes. The numbers are those of
// config/boot_spi_master.cfg (Common/boot_spi_master_cfg.h). On by default on the H757 profile, off on the H745: with HYDRA_BOOT_SPI_MASTER 0 BootSpiMaster.c compiles to nothing, no pin is touched and the
// bootloader is the one without the mode. The staging and the verification are the ones of the CAN update (boot_spi_master_glue.h, included by bootloader_protocol.c): the same chain of trust.
// Not run on a board: the physical test of docs/SPI_BOOT_MASTER.md remains.
// =============================================================================
#ifndef BOOT_SPI_MASTER_H
#define BOOT_SPI_MASTER_H

#include <stdint.h>

#include "spi_boot_master_fsm.h" // the default of HYDRA_BOOT_SPI_MASTER (on where the CM7 owns the host link)

#if HYDRA_BOOT_SPI_MASTER

#include "boot_spi_master_cfg.h"

// Starts SPI3 and the READY pin from the numbers of config/boot_spi_master.cfg. 1 when they were accepted; on 0 nothing was touched and the bootloader goes on as without the mode. Safe to call twice.
uint8_t BootSpiMaster_Open(void);
// The READY line is high now, or (when it is not wired) 1: an attempt is made once per start and the host answers with REFUSE when it has nothing.
uint8_t BootSpiMaster_HostHasSomething(void);
// The numbers in use (the compiled-in starting values of the file).
const BootSpiMasterCfg *BootSpiMaster_Cfg(void);

// The three operations of SbmOps that touch the peripheral (the driver; the staging is in the glue).
int BootSpiMaster_Send(void *ctx, const uint8_t *tx, uint32_t tx_len);
int BootSpiMaster_Receive(void *ctx, uint8_t *rx, uint32_t rx_len);
int BootSpiMaster_Ready(void *ctx);

// One whole attempt to receive a signed image (boot_spi_master_glue.h, in bootloader_protocol.c). It returns only when the attempt did not end in an installed image: an accepted image
// is installed and the chip reset by the same code as over CAN (HandleEndUpdate), so there is nothing to return to. The value is the SbmResult.
uint8_t BootSpiMaster_Attempt(void);

// The same for the image of the CM4 (H757 only, where this core owns the host link): it is passed on to the CM4 bootloader through the mailbox (Common/cm4_relay.h).
uint8_t BootSpiMaster_AttemptCm4(void);

#endif // HYDRA_BOOT_SPI_MASTER

#endif // BOOT_SPI_MASTER_H
