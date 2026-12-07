/*!
 * @file    calibration.h
 * @brief   Header file of calibration.c
 * @date    07/12/2026
 * @author  Timothé Dodin
 */

#ifndef INC_CALIBRATION_H_
#define INC_CALIBRATION_H_

#include <stdint.h>

#include "ACBoard.h"
#include "CAProtocol.h"
#include "faultHandlers.h"
#include "stm32f4xx_hal.h"

/***************************************************************************************************
** DEFINES
***************************************************************************************************/

typedef struct _FlashCalibration {
    float currentLimits[AC_BOARD_NUM_PORTS];  // [Arms] - E-fuse current limits
    faultInfo_t fault_info;                   // Fault info saved in Flash
} FlashCalibration_t;

/***************************************************************************************************
** PUBLIC FUNCTION DECLARATIONS
***************************************************************************************************/

void calibrate(int noOfCalibrations, const CACalibration* calibrations, FlashCalibration_t* cal);
void calibrationInit(CRC_HandleTypeDef* hcrc, FlashCalibration_t* cal, uint32_t size);
void printCal(FlashCalibration_t* cal);
void readCalFromFlash();
void writeCalToFlash(FlashCalibration_t* cal, uint32_t size);

#endif /* INC_CALIBRATION_H_ */
