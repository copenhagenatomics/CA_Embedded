/*
 * ACBoard.c
 */

#include <ctype.h>
#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "ACBoard.h"
#include "ADCMonitor.h"
#include "CAProtocol.h"
#include "CAProtocolACDC.h"
#include "CAProtocolStm.h"
#include "HeatCtrl.h"
#include "StmGpio.h"
#include "USBprint.h"
#include "calibration.h"
#include "faultHandlers.h"
#include "githash.h"
#include "main.h"
#include "pcbversion.h"
#include "systemInfo.h"
#include "uptime.h"

/***************************************************************************************************
** DEFINES
***************************************************************************************************/

#define ADC_CHANNELS         8  // 4 current + 4 temperature
#define ADC_CHANNEL_BUF_SIZE 400
#define NUM_CURRENT_CHANNELS 4
#define NUM_TEMP_CHANNELS    4

#define MAX_TEMPERATURE     70
#define MAX_ON_TIME_REQUEST 10  // seconds

#define USB_COMMS_TIMEOUT_MS 5000

/* Custom uptime channel indices (after the NUM_DEFAULT_CHANNELS defaults) */
#define AC_NUM_CUSTOM_UPTIME_CHANNELS (AC_BOARD_NUM_PORTS * 2)
#define AC_UPTIME_FULL_ON_CH(port)    (NUM_DEFAULT_CHANNELS + (port) * 2)
#define AC_UPTIME_PWM_ON_CH(port)     (NUM_DEFAULT_CHANNELS + (port) * 2 + 1)
#define UPTIME_1_MIN_MS               60000

/***************************************************************************************************
** PRIVATE TYPEDEFS
***************************************************************************************************/

typedef struct ActuationInfo {
    int pin;  // pins 0-3 are interpreted as single ports - pin '-1' is interpreted as all
    int pwmDutyCycle;
    int timeOn;  // time on is in seconds
    bool isInputValid;
} ActuationInfo;

/***************************************************************************************************
** PRIVATE FUNCTION DECLARATIONS
***************************************************************************************************/

static void printUptime(const char* input);
static void printHeader();
static void printStatus();
static void printStatusDef();
static void printOutputDef();
static void userInput(const char* input);

static void calibration(int noOfCalibrations, const CACalibration* calibrations);
static void readCalibrationFromRAM();
static void readCalibrationFromFlash();

static void efuseLoop();
static void updatePortUptime();
static void GpioInit();
static float ADCtoCurrent(float adc_val);
static float ADCtoTemperature(float adc_val);
static void adcToFloat(int16_t* pData);
static void printCurrentArray(int16_t* pData, int noOfChannels, int noOfSamples);
static void actuatePins(ActuationInfo actuationInfo);
static void CAallOn(bool isOn, int duration);
static void clearOvercurrentFields(int field);
static void CAportState(int port, bool state, int percent, int duration);
static void heatSinkLoop();
static void mainsMeasurementLoop();
static void updateBoardStatus();

/***************************************************************************************************
** PRIVATE OBJECTS
***************************************************************************************************/

/* GPIO settings. */
static struct {
    StmGpio heater;
    StmGpio button;
} heaterPorts[AC_BOARD_NUM_PORTS];
static StmGpio fanCtrl;
static StmGpio powerStatus;

// Physical values from ADC readings
static float heatSinkTemperatures[NUM_TEMP_CHANNELS];  // [degC] - Temperatures of each channel
static float currents[NUM_CURRENT_CHANNELS];           // [Arms] - RMS current of each channel

static float heatSinkMaxTemp  = 0;  // [degC] - Max temperature accross all channels
static float isMainsConnected = 0;
static bool isFanForceOn      = false;

/* Per-port uptime tracking */
static const char* acUptimeChannelDesc[AC_NUM_CUSTOM_UPTIME_CHANNELS] = {
    "Port 1 full on minutes", "Port 1 PWM on minutes",  "Port 2 full on minutes",
    "Port 2 PWM on minutes",  "Port 3 full on minutes", "Port 3 PWM on minutes",
    "Port 4 full on minutes", "Port 4 PWM on minutes",
};
static uint32_t portFullOnCounter[AC_BOARD_NUM_PORTS] = {0};
static uint32_t portPwmOnCounter[AC_BOARD_NUM_PORTS]  = {0};
static uint32_t last_uptime_check                     = 0;

// Calibration and fault info
static FlashCalibration_t cal;

// Array for all ADC readings, filled by DMA
static int16_t ADCBuffer[ADC_CHANNELS * ADC_CHANNEL_BUF_SIZE * 2];

// Print buffer shared
static char buff[600];

// Library protocols
static ACDCProtocolCtx acProto = {.allOn = CAallOn, .portState = CAportState};
static CAProtocolCtx caProto   = {.undefined                = userInput,
                                  .printHeader              = printHeader,
                                  .printStatus              = printStatus,
                                  .printStatusDef           = printStatusDef,
                                  .printOutputDef           = printOutputDef,
                                  .jumpToBootLoader         = HALJumpToBootloader,
                                  .calibration              = calibration,
                                  .readCalibrationFromRAM   = readCalibrationFromRAM,
                                  .readCalibrationFromFlash = readCalibrationFromFlash,
                                  .writeCalibrationToFlash  = writeCalibrationToFlash,
                                  .logging                  = NULL,
                                  .otpRead                  = CAotpRead,
                                  .uptime                   = printUptime};

/***************************************************************************************************
** PRIVATE FUNCTIONS
***************************************************************************************************/

/*!
** @brief Handles the "uptime" command
*/
static void printUptime(const char* input) {
    uptime_inputHandler(input, printHeader);
}

/*!
** @brief Definition of what is printed when the 'Serial' command is received
*/
static void printHeader() {
    CAPrintHeader();
    readCalibrationFromRAM();
}

/*!
** @brief Definition of status information when the 'Status' command is received
*/
static void printStatus() {
    int len = 0;

    CA_SNPRINTF(buff, len, "Fan     On: %d\r\n", (bool)bsGetField(AC_FAN_STATUS_Msk));
    for (int i = 0; i < AC_BOARD_NUM_PORTS; i++) {
        CA_SNPRINTF(buff, len, "Port %d: On: %d, PWM percent: %d\r\n", i,
                    (bool)bsGetField(AC_PORT_x_STATUS_Msk(i)), getPWMPinPercent(i));
    }

    CA_SNPRINTF(buff, len, "Power   On: %d\r\n", !bsGetField(AC_POWER_ERROR_Msk));

    writeUSB(buff, len);
}

/*!
 * @brief Definition of status definition information when the 'StatusDef' command is received
 */
static void printStatusDef() {
    int len = 0;

    CA_SNPRINTF(buff, len, "0x%08" PRIx32 ",Mains not-connected error\r\n",
                (uint32_t)AC_POWER_ERROR_Msk);

    for (int i = 0; i < AC_BOARD_NUM_PORTS; i++) {
        CA_SNPRINTF(buff, len, "0x%08" PRIx32 ",Port %d switching state\r\n",
                    (uint32_t)AC_PORT_x_STATUS_Msk(i), i + 1);
    }
    CA_SNPRINTF(buff, len, "0x%08" PRIx32 ",Fan state\r\n", (uint32_t)AC_FAN_STATUS_Msk);
    for (int i = 0; i < AC_BOARD_NUM_PORTS; i++) {
        CA_SNPRINTF(buff, len, "0x%08" PRIx32 ",Port %d e-fuse overcurrent error\r\n",
                    (uint32_t)AC_EFUSE_OVERCURRENT_Msk(i), i + 1);
    }

    writeUSB(buff, len);
}

/*!
 * @brief Definition of output printed when the 'OutputDef' command is received
 */
static void printOutputDef() {
    int len = 0;

    for (int i = 0; i < AC_BOARD_NUM_PORTS; i++) {
        CA_SNPRINTF(buff, len, "Current port %d,Arms\r\n", i + 1);
    }
    for (int i = 0; i < AC_BOARD_NUM_PORTS; i++) {
        CA_SNPRINTF(buff, len, "Temperature port %d,degC\r\n", i + 1);
    }

    writeUSB(buff, len);
}

/*!
** @brief Command handler
*/
static void userInput(const char* input) {
    if (strncmp(input, "fan on", 6) == 0) {
        isFanForceOn = true;
        stmSetGpio(fanCtrl, true);
    }
    else if (strncmp(input, "fan off", 7) == 0) {
        isFanForceOn = false;
        stmSetGpio(fanCtrl, false);
    }
    else {
        ACDCInputHandler(&acProto, input);
    }
}

/*!
 * @brief Applies the calibration sent by the user
 * @param noOfCalibrations Number of calibrations
 * @param calibrations Pointer to the calibration structure
 */
static void calibration(int noOfCalibrations, const CACalibration* calibrations) {
    calibrate(noOfCalibrations, calibrations, &cal);
}

/*!
 * @brief Prints the calibration stored in RAM
 * @note  Used when "Serial" or "CAL r" is received
 */
static void readCalibrationFromRAM() {
    printCal(&cal);
}

/*!
 * @brief Prints the calibration stored in flash
 * @note  Used when "CAL m" is received
 */
static void readCalibrationFromFlash() {
    readCalFromFlash();
}

/*!
** @brief Checks per-channel RMS current and trips the e-fuse if exceeded.
*/
static void efuseLoop() {
    for (int i = 0; i < AC_BOARD_NUM_PORTS; i++) {
        if (currents[i] > cal.currentLimits[i]) {
            turnOffPin(i);
            bsSetError(AC_EFUSE_OVERCURRENT_Msk(i));
            bsSetError(BS_OVER_CURRENT_Msk);
        }
    }
}

/*!
** @brief Increments per-port uptime counters based on the current PWM state.
*/
static void updatePortUptime() {
    uint32_t now      = HAL_GetTick();
    uint32_t diff     = now - last_uptime_check;
    last_uptime_check = now;

    for (int i = 0; i < AC_BOARD_NUM_PORTS; i++) {
        uint8_t pct = getPWMPinPercent(i);

        if (pct == 100) {
            portFullOnCounter[i] += diff;
            if (portFullOnCounter[i] >= UPTIME_1_MIN_MS) {
                uptime_incChannel(AC_UPTIME_FULL_ON_CH(i));
                portFullOnCounter[i] -= UPTIME_1_MIN_MS;
            }
        }
        else if (pct > 0) {
            portPwmOnCounter[i] += diff;
            if (portPwmOnCounter[i] >= UPTIME_1_MIN_MS) {
                uptime_incChannel(AC_UPTIME_PWM_ON_CH(i));
                portPwmOnCounter[i] -= UPTIME_1_MIN_MS;
            }
        }
    }
}

/*!
 * @brief GPIO initialization
 */
static void GpioInit() {
    const int noPorts                    = AC_BOARD_NUM_PORTS;
    static GPIO_TypeDef* const pinsBlk[] = {ctrl1_GPIO_Port, ctrl2_GPIO_Port, ctrl3_GPIO_Port,
                                            ctrl4_GPIO_Port};
    static const uint16_t pins[]         = {ctrl1_Pin, ctrl2_Pin, ctrl3_Pin, ctrl4_Pin};

    for (int i = 0; i < noPorts; i++) {
        stmGpioInit(&heaterPorts[i].heater, pinsBlk[i], pins[i], STM_GPIO_OUTPUT);
        heatCtrlAdd(&heaterPorts[i].heater, &heaterPorts[i].button);
    }

    stmGpioInit(&fanCtrl, fanctrl_GPIO_Port, fanctrl_Pin, STM_GPIO_OUTPUT);
    stmGpioInit(&powerStatus, powerStatus_GPIO_Port, powerStatus_Pin, STM_GPIO_INPUT);
}

/*!
 * @brief Converts ADC to current
 * @param adc_val RMS ADC value
 * @return Current in Arms
 */
static float ADCtoCurrent(float adc_val) {
    // TODO: change method for calibration?
    static float current_scalar = 0.013138;
    static float current_bias   = -0.01;  //-0.058;

    return current_scalar * adc_val + current_bias;
}

/*!
 * @brief Converts ADC to temperature
 * @param adc_val ADC value
 * @return Temperature in degC
 */
static float ADCtoTemperature(float adc_val) {
    static const float TEMP_SCALAR = 0.0806;
    static const float TEMP_BIAS   = -50.0;

    return TEMP_SCALAR * adc_val + TEMP_BIAS;
}

/*!
 * @brief Converts ADC values into floats
 * @param pData Half buffer ready to be used
 */
static void adcToFloat(int16_t* pData) {
    // Make calibration static since this should be done only once.
    static bool isCalibrationDone = false;
    static int16_t current_calibration[ADC_CHANNELS];

    // Temperature calculation
    float maxTemp = FLT_MIN;
    for (int i = 0; i < NUM_TEMP_CHANNELS; i++) {
        heatSinkTemperatures[i] = ADCtoTemperature((float)ADCMean(pData, i + NUM_CURRENT_CHANNELS));
        if (heatSinkTemperatures[i] > maxTemp) {
            maxTemp = heatSinkTemperatures[i];
        }
    }
    heatSinkMaxTemp = maxTemp;

    // Current offset compensation
    if (!isCalibrationDone) {
        for (int i = 0; i < NUM_CURRENT_CHANNELS; i++) {
            // finding the average of each channel array to subtract from the readings
            current_calibration[i] = -ADCMean(pData, i);
        }
        isCalibrationDone = true;
    }

    // Set bias for each current channel.
    for (int i = 0; i < NUM_CURRENT_CHANNELS; i++) {
        ADCSetOffset(pData, current_calibration[i], i);
    }

    // RMS current computation
    for (int i = 0; i < NUM_CURRENT_CHANNELS; i++) {
        currents[i] = ADCtoCurrent((float)ADCrms(pData, i));
    }
}

/*!
 * @brief ADC callback called at 10 Hz
 * @param pData Half buffer ready to be used
 * @param noOfChannels Number of ADC channels
 * @param noOfSamples Number of ADC samples per channel
 */
static void printCurrentArray(int16_t* pData, int noOfChannels, int noOfSamples) {
    static uint32_t port_close_time = 0;

    // If the version is incorrect, don't do anything
    if (bsGetField(BS_VERSION_ERROR_Msk)) {
        if (isUsbPortOpen()) {
            USBnprintf("0x%08" PRIx32 "\r\n", bsGetStatus());
        }
        return;
    }

    // Compute the temperatures and currents
    adcToFloat(pData);

    // Fan control
    heatSinkLoop();

    // Updates e-fuse states
    efuseLoop();

    // Update status bits
    updateBoardStatus();

    /* If the USB port is not open, no messages should be printed. Also if the USB port has been
    ** closed for more than a timeout, everything should be turned off as a safety measure */
    if (!isUsbPortOpen()) {
        if (port_close_time == 0) {
            port_close_time = HAL_GetTick();
        }
        else if ((HAL_GetTick() - port_close_time) >= USB_COMMS_TIMEOUT_MS) {
            allOff();
        }
        return;
    }
    port_close_time = 0;

    int len = 0;

    for (int i = 0; i < NUM_CURRENT_CHANNELS; i++) {
        CA_SNPRINTF(buff, len, "%.4f, ", currents[i]);
    }
    for (int i = 0; i < NUM_CURRENT_CHANNELS; i++) {
        CA_SNPRINTF(buff, len, "%.2f, ", heatSinkTemperatures[i]);
    }
    CA_SNPRINTF(buff, len, "0x%08" PRIx32 "\r\n", bsGetStatus());

    writeUSB(buff, len);
}

/*!
** @brief Calls appropriate backend function based on inputs
**
** Depending on the inputs (which are received from communication link), chooses the appropriate
** backend function and calls it.
*/
static void actuatePins(ActuationInfo actuationInfo) {
    /* All pins functions */
    if (actuationInfo.pin == -1) {
        if (actuationInfo.pwmDutyCycle == 0) {
            // all off (pin == -1 means all pins)
            allOff();
        }
        else if (actuationInfo.pwmDutyCycle == 100) {
            // all on (pin == -1 means all pins)
            allOn(actuationInfo.timeOn);
        }
        /* It doesn't really make sense to allow setting all pins to the same PWM */
    }
    else {
        if (actuationInfo.pwmDutyCycle == 0) {
            // pX off
            turnOffPin(actuationInfo.pin);
        }
        else if (actuationInfo.pwmDutyCycle == 100) {
            // pX on YY
            turnOnPin(actuationInfo.pin, actuationInfo.timeOn);
        }
        else {
            // pX on ZZZ%
            setPWMPin(actuationInfo.pin, actuationInfo.pwmDutyCycle, actuationInfo.timeOn);
        }
    }
}

/*!
 * @brief Callback when the "all on/off" command is received
 * @param isOn true if "all on" received
 * @param duration Time to keep the output on in seconds
 * @return Current in Arms
 */
static void CAallOn(bool isOn, int duration) {
    if (isOn) {
        if (duration <= 0) {
            char buffer[20] = {0};
            snprintf(buffer, 20, "all on %d", duration);
            HALundefined(buffer);
        }
        else {
            bsClearField(AC_EFUSE_OVERCURRENT_ALL_Msk);
            allOn(1000 * duration);
        }
    }
    else {
        allOff();
    }
}

/*!
** @brief Clears the overcurrent fields for a specific port and clears the generic overcurrent
**        error if no ports are currently in overcurrent anymore.
**
** @param field The field to clear.
*/
static void clearOvercurrentFields(int field) {
    bsClearField(AC_EFUSE_OVERCURRENT_Msk(field));

    if (!(bsGetField(AC_EFUSE_OVERCURRENT_ALL_Msk))) {
        bsClearField(BS_OVER_CURRENT_Msk);
    }
}

/*!
 * @brief Callback when "pX on Y" is received
 * @param port Output port 1-indexed
 * @param state True if the port has to turn on
 * @param percent Duty cycle
 * @param duration Time to keep the output on in seconds
 * @return Current in Arms
 */
static void CAportState(int port, bool state, int percent, int duration) {
    // If heat sink has reached the maximum allowed temperature and user
    // tries to heat the system further up then disregard the input command
    if (heatSinkMaxTemp > MAX_TEMPERATURE) {
        return;
    }

    if ((duration <= 0) && (percent != 0)) {
        char buffer[20] = {0};
        snprintf(buffer, 20, "p%d on %d", port, duration);
        HALundefined(buffer);
    }
    else {
        clearOvercurrentFields(port - 1);

        if (duration > MAX_ON_TIME_REQUEST) {
            duration = MAX_ON_TIME_REQUEST;
            bsSetField(AC_LIMIT_ON_TIME_STATUS_Msk);
        }
        else {
            bsClearField(AC_LIMIT_ON_TIME_STATUS_Msk);
        }
        actuatePins((ActuationInfo){port - 1, percent, 1000 * duration, true});
    }
}

/*!
** @brief Loop for controlling board temperature.
**
** Loops keeping the board cool using the attached fan. If the board gets too hot, starts to reduce
** the power on all ports by reducing the PWM
*/
static void heatSinkLoop() {
    // Turn on fan if temp > 55 and turn of when temp < 50.
    if (heatSinkMaxTemp <= MAX_TEMPERATURE) {
        if (heatSinkMaxTemp < 50 && !isFanForceOn) {
            stmSetGpio(fanCtrl, false);
        }
        else if (heatSinkMaxTemp > 55) {
            stmSetGpio(fanCtrl, true);
        }

        bsClearField(BS_OVER_TEMPERATURE_Msk);
    }
    else {
        /* Board is running above max temperature
        ** NOTE: As the max on time per request is 10 seconds, it is deemed safe
        **       to let the board run until the next timeout (<=10 sec) occurs.
        **       While the board is above max temperature it ignores any new requests. */
        stmSetGpio(fanCtrl, true);
        bsSetError(BS_OVER_TEMPERATURE_Msk);
    }

    setBoardTemp(heatSinkMaxTemp);
}

/*!
 * @brief Measures mains GPIO
 */
static void mainsMeasurementLoop() {
    static int const FILTER_LEN = 1000;

    /* Heavily averaged signal of the last 1000 samples to smooth out large dips
    ** The gpio input is not supposed to change value generally so should be fine to use a large
    ** filter. Note: When power is toggled the status code changes within one print cycle */
    isMainsConnected += (stmGetGpio(powerStatus) - isMainsConnected) / FILTER_LEN;
}

/*!
** @brief Updates the global error/status object.
**
** Adds the port and fan status bits into the error field, and clears the error bit if there are no
** more errors.
*/
static void updateBoardStatus() {
    bsUpdateField(AC_FAN_STATUS_Msk, stmGetGpio(fanCtrl));

    for (int i = 0; i < AC_BOARD_NUM_PORTS; i++) {
        bsUpdateField(AC_PORT_x_STATUS_Msk(i), stmGetGpio(heaterPorts[i].heater));
    }

    bsUpdateError(AC_POWER_ERROR_Msk, isMainsConnected < 0.5f, AC_BOARD_No_Error_Msk);
}

/***************************************************************************************************
** PUBLIC FUNCTIONS
***************************************************************************************************/

/*!
 * @brief Write the calibration stored in RAM into flash
 * @note  Used when "CAL w" is received
 */
void writeCalibrationToFlash() {
    writeCalToFlash(&cal, sizeof(cal));
}

/*!
** @brief Setup function called at startup
**
** Checks the hardware matches this FW version, starts the USB communication and starts the ADC.
** Printing is synchronised with ADC, so it must be started in order to print anything over the USB
** link
*/
void ACBoardInit(ADC_HandleTypeDef* hadc, CRC_HandleTypeDef* hcrc, const char* bootMsg) {
    // CA protocol
    initCAProtocol(&caProto, usbRx);

    // ADC
    ADCMonitorInit(hadc, ADCBuffer, sizeof(ADCBuffer) / sizeof(int16_t));

    // Board type and version check
    if (boardSetup(AC_Board, (pcbVersion){BREAKING_MAJOR, BREAKING_MINOR}, AC_BOARD_No_Error_Msk) !=
        0) {
        return;
    }

    // GPIO
    GpioInit();

    // Calibration and fault
    calibrationInit(hcrc, &cal, sizeof(cal));
    setLocalFaultInfo(&cal.fault_info);

    // Uptime
    uptime_init(hcrc, AC_NUM_CUSTOM_UPTIME_CHANNELS, acUptimeChannelDesc, bootMsg, GIT_VERSION);
    last_uptime_check = HAL_GetTick();
}

/*!
** @brief Loop function called repeatedly throughout
**
** * Responds to user input
** * Checks for ADC buffer switches (the ADC sample rate is synchronised with USB print rate - the
**   USB print rate should be 10 Hz, so every 400 ADC samples the buffer switches).
** * Runs the closed loop control system for board temperature and PWMs the heaters as per user
**   input
*/
void ACBoardLoop(const char* bootMsg) {
    // Always allow communication
    bool firstWriteHappened = CAhandleUserInputs(&caProto, bootMsg);

    // ADC handling
    ADCMonitorLoop(printCurrentArray);

    // Don't continue in case of version error
    if (bsGetField(BS_VERSION_ERROR_Msk)) {
        return;
    }

    // If a serious fault that required a reset occurs, print the stack trace immediately upon boot
    if (firstWriteHappened) {
        if (printFaultInfo()) {
            clearFaultInfo();
            writeCalibrationToFlash();
        }
    }

    // Mains measurement
    mainsMeasurementLoop();

    // Uptime
    uptime_update();
    updatePortUptime();

    // Toggle pins if needed when in pwm mode
    heaterLoop();
}
