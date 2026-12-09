/*
 * ACBoard.h
 *
 *  Created on: 6 Jan 2022
 *      Author: agp
 */

#ifndef SRC_ACBOARD_H_
#define SRC_ACBOARD_H_

#include "stm32f4xx_hal.h"

/***************************************************************************************************
** DEFINES
***************************************************************************************************/

/* AC board status register definitions */

/* Fan state */
#define AC_FAN_STATUS_Msk (1UL)

/* Each of the 4 ports can be on or off (0-indexed) */
#define AC_PORT_x_STATUS_Msk(x) (1UL << (1UL + (uint32_t)(x)))

/* Is on when there is mains is not connected to the board */
#define AC_POWER_ERROR_Msk (1UL << 5UL)

/* Is on if user requests more than 10 seconds on time for a port until next request */
#define AC_LIMIT_ON_TIME_STATUS_Msk (1UL << 6UL)

/* Per-channel e-fuse overcurrent error bits: channel x (0-indexed) occupies bit 7+x (bits 7-10) */
#define AC_EFUSE_OVERCURRENT_Msk(x)  (1UL << (7UL + (uint32_t)(x)))
#define AC_EFUSE_OVERCURRENT_ALL_Msk (0xFUL << 7UL)

/* Define showing which bits are "errors" and which are only for information */
#define AC_BOARD_No_Error_Msk \
    (BS_SYSTEM_ERRORS_Msk | AC_POWER_ERROR_Msk | AC_EFUSE_OVERCURRENT_ALL_Msk)

/* Common definitions for AC Board */
#define AC_BOARD_NUM_PORTS 4

#define MAX_MEASURABLE_CURRENT 20.0f  // [A] - Range of current sensor (peak)

/***************************************************************************************************
** PUBLIC OBJECTS
***************************************************************************************************/

extern uint32_t _FlashAddrCal;  // Variable defined in ld linker script.

/***************************************************************************************************
** PUBLIC FUNCTIONS
***************************************************************************************************/

void writeCalibrationToFlash();
void ACBoardInit(ADC_HandleTypeDef* hadc, CRC_HandleTypeDef* hcrc, const char* bootMsg);
void ACBoardLoop(const char* startMsg);

#endif /* SRC_ACBOARD_H_ */
