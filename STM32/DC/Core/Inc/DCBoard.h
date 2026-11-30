/*
 * DCBoard.h
 *
 *  Created on: 6 Jan 2022
 *      Author: agp
 */

#ifndef SRC_DCBOARD_H_
#define SRC_DCBOARD_H_

#include "stm32f4xx_hal.h"

/***************************************************************************************************
** DEFINES
***************************************************************************************************/

#define DC_BOARD_NUM_PORTS     6
#define MAX_MEASURABLE_CURRENT 6.25f  // [A]

/* Port index convention:
** - Internal code (arrays, masks, getTimerCCR, cal.currentLimits) uses 0-indexed ports 0..5.
** - User-facing side (pN / CAL N commands, Status, StatusDef, OutputDef, uptime names) uses
**   1-indexed ports 1..6.
** - Convert only at the boundary: -1 on input, +1 on output. */

/* Port output on: 0-indexed port x (0..5) -> bit x (bits 0-5) */
#define DC_BOARD_PORT_x_STATUS_Msk(x) (1U << (x))
#define DC_BOARD_PORTS_STATUS_Msk     ((1U << DC_BOARD_NUM_PORTS) - 1U)

/* Port e-fuse tripped: 0-indexed port x (0..5) -> bit 6+x (bits 6-11) */
#define DC_EFUSE_OVERCURRENT_Msk(x)  (1UL << (DC_BOARD_NUM_PORTS + (uint32_t)(x)))
#define DC_EFUSE_OVERCURRENT_ALL_Msk (0x3FUL << DC_BOARD_NUM_PORTS)

/* Define showing which bits are "errors" and which are only for information */
#define DC_BOARD_No_Error_Msk (BS_SYSTEM_ERRORS_Msk | DC_EFUSE_OVERCURRENT_ALL_Msk)

/***************************************************************************************************
** PUBLIC FUNCTIONS
***************************************************************************************************/

void DCBoardInit(ADC_HandleTypeDef* _hadc, CRC_HandleTypeDef* _hcrc, const char* bootMsg);
void DCBoardLoop(const char* bootMsg);

#endif /* SRC_DCBOARD_H_ */
