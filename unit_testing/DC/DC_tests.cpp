/*!
** @file   DC_tests.cpp
** @author Luke W
** @date   12/10/2023
*/

/* Linker script variables */
#include <inttypes.h>
extern "C" {
uint32_t _FlashAddrCal    = 0;
uint32_t _FlashAddrUptime = 0;
}

#include "caBoardUnitTests.h"
#include "serialStatus_tests.h"

/* Fakes */
#include "fake_StmGpio.h"

/* Real supporting units */
#include "ADCmonitor.c"
#include "CAProtocol.c"
#include "CAProtocolACDC.c"
#include "CAProtocolStm.c"
#include "calibration.c"
#include "uptime.c"

/* UUT */
#include "DCBoard.c"

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using namespace std;

/***************************************************************************************************
** OUTPUT STRINGS
***************************************************************************************************/

// Default flash calibration values, before any CAL command has been sent
static const string CAL_DEFAULT = "CAL 1,6.00 2,6.00 3,6.00 4,6.00 5,6.00 6,6.00\r";

// Calibration string containing only valid calibrations
static const string CAL_VALID = "CAL 1,1.00 2,2.00 3,3.00 4,4.00 5,5.00 6,5.50\r";

// Calibration string containing only invalid calibrations
static const string CAL_INVALID = "CAL 1,7.00 2,7.00 3,7.00 4,7.00 5,7.00 6,7.00\r";

/***************************************************************************************************
** TEST FIXTURES
***************************************************************************************************/

class DCBoard : public CaBoardUnitTest {
   protected:
    /*******************************************************************************************
    ** METHODS
    *******************************************************************************************/
    DCBoard() : CaBoardUnitTest(DCBoardLoop, DC_Board, {LATEST_MAJOR, LATEST_MINOR}) {
        hadc.Init.NbrOfConversion = ADC_CHANNELS;
    }

    void simTick() {
        if (tickCounter != 0 && (tickCounter % 100 == 0)) {
            if (tickCounter % 200 == 0) {
                HAL_ADC_ConvCpltCallback(&hadc);
            }
            else {
                HAL_ADC_ConvHalfCpltCallback(&hadc);
            }
        }
        DCBoardLoop(bootMsg);
    }

    void setADCChannelBuffer(int channel, int value) {
        /* Fill channel with ADC value */
        for (uint32_t i = 0; i < hadc.dma_length / ADC_CHANNELS; i++) {
            *((int16_t*)hadc.dma_address + (ADC_CHANNELS * i + channel)) = value;
        }
    }

    /* Normal board setup */
    void dcSetup() {
        DCBoardInit(&hadc, &hwcrc, bootMsg);

        /* Fill the current buffer with a sensible value
        ** According to default calibration, 2048 yields ~0 current */
        for (int i = 0; i < ADC_CHANNELS - 1; i++) {
            setADCChannelBuffer(i, 2048);
        }

        /* Fill the input voltage buffer with value resembling 24V input */
        setADCChannelBuffer(INPUT_V_CHANNEL_IDX, 800);

        /* All buttons automatically in "off" position */
        for (int i = 0; i < DC_BOARD_NUM_PORTS; i++) {
            stmSetGpio(buttonGpio[i], true);
        }
    }

    /*******************************************************************************************
    ** MEMBERS
    *******************************************************************************************/

    ADC_HandleTypeDef hadc;
    CRC_HandleTypeDef hwcrc;
    const char* bootMsg = "Boot Unit Test\r\n";

    SerialStatusTest sst = {.boundInit   = bind(DCBoardInit, &hadc, &hwcrc, bootMsg),
                            .testFixture = this};
};

/* ADC values for e-fuse tests.
** meanCurrent(adc) = (3.3/4096.0)/0.264 * adc - 6.25
** ADC_OVERCURRENT  = 4027 → ~6.04 A (above default 6 A limit)
** ADC_SAFE_CURRENT = 3000 → ~2.91 A (below default 6 A limit) */
static const int16_t ADC_OVERCURRENT  = 4027;
static const int16_t ADC_SAFE_CURRENT = 3000;

/***************************************************************************************************
** GENERIC CA TESTS
***************************************************************************************************/

TEST_F(DCBoard, incorrectBoard) {
    incorrectBoardTest(sst);
}

TEST_F(DCBoard, incorrectBoardVersion) {
    incorrectBoardVersionTest(sst);
}

// clang-format off
TEST_F(DCBoard, goldenPath) {
    dcSetup();

    goldenPathTest(sst, "0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x00000000\r");
}

TEST_F(DCBoard, printStatus) {
    statusPrintoutTest(sst, {
        "The board is operating normally.\r",
        "Port 1: On: 0, PWM percent: 0\r",
        "Port 2: On: 0, PWM percent: 0\r",
        "Port 3: On: 0, PWM percent: 0\r",
        "Port 4: On: 0, PWM percent: 0\r",
        "Port 5: On: 0, PWM percent: 0\r",
        "Port 6: On: 0, PWM percent: 0\r"
    });

    writeBoardMessage("p2 on\n");
    writeBoardMessage("p4 on\n");
    writeBoardMessage("p6 on\n");
    writeBoardMessage("Status\n");

    EXPECT_FLUSH_USB(ElementsAre(
        "Start of board status:\r",
        "The board is operating normally.\r",
        "Port 1: On: 0, PWM percent: 0\r",
        "Port 2: On: 1, PWM percent: 999\r",
        "Port 3: On: 0, PWM percent: 0\r",
        "Port 4: On: 1, PWM percent: 999\r",
        "Port 5: On: 0, PWM percent: 0\r",
        "Port 6: On: 1, PWM percent: 999\r",
        "End of board status.\r"));
}

TEST_F(DCBoard, printStatusDef) {
    statusDefPrintoutTest(sst, "0x7e000fc0,System errors\r", {
        "0x00000001,Port 1 state\r",
        "0x00000002,Port 2 state\r",
        "0x00000004,Port 3 state\r",
        "0x00000008,Port 4 state\r",
        "0x00000010,Port 5 state\r",
        "0x00000020,Port 6 state\r",
        "0x00000040,Port 1 e-fuse overcurrent\r",
        "0x00000080,Port 2 e-fuse overcurrent\r",
        "0x00000100,Port 3 e-fuse overcurrent\r",
        "0x00000200,Port 4 e-fuse overcurrent\r",
        "0x00000400,Port 5 e-fuse overcurrent\r",
        "0x00000800,Port 6 e-fuse overcurrent\r"
    });
}

TEST_F(DCBoard, printOutputDef) {
    outputDefPrintoutTest(sst, {
        "Current port 1,A\r",
        "Current port 2,A\r",
        "Current port 3,A\r",
        "Current port 4,A\r",
        "Current port 5,A\r",
        "Current port 6,A\r"
    });
}
// clang-format on

TEST_F(DCBoard, printSerial) {
    string calStr = "Calibration: " + CAL_DEFAULT;
    serialPrintoutTest(sst, "DC Board", calStr.c_str());
}

TEST_F(DCBoard, incorrectCommand) {
    incorrectCommandTest(sst);
}

TEST_F(DCBoard, upTime) {
    uptimeTest(sst, (uintptr_t)&_FlashAddrUptime);
}

TEST_F(DCBoard, calibration) {
    calibrationTest(sst, CAL_DEFAULT.c_str(), CAL_VALID.c_str(), CAL_INVALID.c_str());
}

/***************************************************************************************************
** OTHER TESTS
***************************************************************************************************/

/* Grey box - has knowledge of adc to voltage function */
TEST_F(DCBoard, status24v) {
    dcSetup();

    for (int i = 0; i < 4096; i++) {
        /* Test input voltage buffer with ADC values from under to over voltage  */
        setADCChannelBuffer(INPUT_V_CHANNEL_IDX, i);
        double inputVoltage = adcToInputVoltage(i);
        /* Get the next printout */
        simTicks(200);

        if (inputVoltage < UNDER_VOLTAGE_THRESHOLD) {
            EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0xa0000000\r"));
        }
        else if (inputVoltage > OVER_VOLTAGE_THRESHOLD) {
            EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x90000000\r"));
        }
        else {
            EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x00000000\r"));
        }
    }
    // /* Fill buffer with ADC value resembling under voltage */
    // setADCChannelBuffer(INPUT_V_CHANNEL_IDX, UNDER_VOLTAGE_ADC-1);

    // /* Note: usb RX buffer is flushed during the first loop, so a single loop must be done before
    // ** printing anything */
    // goToTick(200);
    // EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0xa0000000"));

    // writeBoardMessage("Status\n");

    // EXPECT_FLUSH_USB(ElementsAre(
    //     "\r",
    //     "Start of board status:\r",
    //     "Under voltage. The board operates at too low voltage of 0.00V. Check power supply.\r",
    //     "Port 0: On: 0, PWM percent: 0\r",
    //     "Port 1: On: 0, PWM percent: 0\r",
    //     "Port 2: On: 0, PWM percent: 0\r",
    //     "Port 3: On: 0, PWM percent: 0\r",
    //     "Port 4: On: 0, PWM percent: 0\r",
    //     "Port 5: On: 0, PWM percent: 0\r",
    //     "\r",
    //     "End of board status. \r"
    // ));

    // /* Fill buffer with ADC value resembling over voltage */
    // setADCChannelBuffer(INPUT_V_CHANNEL_IDX, OVER_VOLTAGE_ADC+1);
    // goToTick(400);
    // EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0xb0000000"));
}

/* Grey box - uses getTimerCCR() */
TEST_F(DCBoard, portsNoTimeout) {
    dcSetup();

    goToTick(1);

    char cmd[100] = {0};
    for (int i = 0; i <= DC_BOARD_NUM_PORTS + 1; i++) {
        sprintf(cmd, "p%u on\n", i);
        writeBoardMessage(cmd);

        if (i == 0 || i == (DC_BOARD_NUM_PORTS + 1)) {
            for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
                ASSERT_EQ(*getTimerCCR(j), 0) << "j = " << j;
            }
            sprintf(cmd, "MISREAD: Invalid Pin: %d\r", i);
            EXPECT_FLUSH_USB(Contains(cmd));
        }
        else {
            for (int j = 1; j <= DC_BOARD_NUM_PORTS; j++) {
                if (j != i) {
                    ASSERT_EQ(*getTimerCCR(j - 1), 0) << "j = " << j;
                }
                else {
                    ASSERT_EQ(*getTimerCCR(j - 1), 999) << "j = " << j;
                }
            }
        }

        writeBoardMessage("all off\n");
    }
}

/* Grey box - uses getTimerCCR() */
TEST_F(DCBoard, portsPct) {
    dcSetup();
    goToTick(1);

    char cmd[100] = {0};
    for (int i = 0; i <= DC_BOARD_NUM_PORTS + 1; i++) {
        int pct     = (i + 1) * 10;
        int pct_ccr = (pct * 999) / 100;
        sprintf(cmd, "p%u on %u%%\n", i, pct);
        writeBoardMessage(cmd);

        if (i == 0 || i == (DC_BOARD_NUM_PORTS + 1)) {
            for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
                ASSERT_EQ(*getTimerCCR(j), 0) << "j = " << j;
            }
            sprintf(cmd, "MISREAD: Invalid Pin: %d\r", i);
            EXPECT_FLUSH_USB(Contains(cmd));
        }
        else {
            for (int j = 1; j <= DC_BOARD_NUM_PORTS; j++) {
                if (j != i) {
                    ASSERT_EQ(*getTimerCCR(j - 1), 0) << "j = " << j;
                }
                else {
                    ASSERT_EQ(*getTimerCCR(j - 1), pct_ccr) << "j = " << j;
                }
            }
        }

        writeBoardMessage("all off\n");
    }
}

/* Grey box - uses getTimerCCR() */
TEST_F(DCBoard, portsTimeout) {
    dcSetup();
    goToTick(1);

    char cmd[100] = {0};
    for (int i = 0; i <= DC_BOARD_NUM_PORTS + 1; i++) {
        int timeout_secs  = i + 1;
        int timeout_ticks = timeout_secs * 1000;
        sprintf(cmd, "p%u on %u\n", i, timeout_secs);
        writeBoardMessage(cmd);

        if (i == 0 || i == (DC_BOARD_NUM_PORTS + 1)) {
            for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
                ASSERT_EQ(*getTimerCCR(j), 0) << "j = " << j << ", tick = " << tickCounter;
            }
            sprintf(cmd, "MISREAD: Invalid Pin: %d\r", i);
            EXPECT_FLUSH_USB(Contains(cmd));
        }
        else {
            simTicks(timeout_ticks);
            for (int j = 1; j <= DC_BOARD_NUM_PORTS; j++) {
                if (j != i) {
                    ASSERT_EQ(*getTimerCCR(j - 1), 0) << "j = " << j << ", tick = " << tickCounter;
                }
                else {
                    ASSERT_EQ(*getTimerCCR(j - 1), 999)
                        << "j = " << j << ", tick = " << tickCounter;
                    simTicks();
                    ASSERT_EQ(*getTimerCCR(j - 1), 0) << "j = " << j << ", tick = " << tickCounter;
                }
            }
        }

        writeBoardMessage("all off\n");
    }
}

/* Grey box - uses getTimerCCR() */
TEST_F(DCBoard, onboardButtons) {
    dcSetup();
    goToTick(1);

    for (int i = 0; i < DC_BOARD_NUM_PORTS; i++) {
        /* All ports initially off */
        for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
            ASSERT_EQ(*getTimerCCR(j), 0) << "j = " << j;
        }

        /* Press a button */
        stmSetGpio(buttonGpio[i], false);
        simTicks(100); /* Should respond within 100 ms */

        /* Only the requested port should be on */
        for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
            if (j != i) {
                ASSERT_EQ(*getTimerCCR(j), 0) << "j = " << j;
            }
            else {
                ASSERT_EQ(*getTimerCCR(j), 999) << "j = " << j;
            }
        }

        /* Check status bit updated correctly. Could take up to 100 ms for another print */
        simTicks(100);
        switch (i) {
            case 0:
                EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x00000001\r"));
                break;
            case 1:
                EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x00000002\r"));
                break;
            case 2:
                EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x00000004\r"));
                break;
            case 3:
                EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x00000008\r"));
                break;
            case 4:
                EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x00000010\r"));
                break;
            case 5:
                EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x00000020\r"));
                break;
            default:
                FAIL();
        }

        /* Release button */
        stmSetGpio(buttonGpio[i], true);
        simTicks(100); /* Should respond within 100 ms */
    }
}

/* Grey box - uses getTimerCCR() */
TEST_F(DCBoard, onboardButtonsOff) {
    dcSetup();
    goToTick(1);

    for (int i = 0; i < DC_BOARD_NUM_PORTS; i++) {
        /* All ports initially on */
        writeBoardMessage("all on 5\n");

        for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
            ASSERT_EQ(*getTimerCCR(j), 999) << "j = " << j;
        }

        /* Put one port on a timer */
        char cmd[100] = {0};
        sprintf(cmd, "p%u on %u\n", i + 1, 1);
        writeBoardMessage(cmd);

        /* Press a button */
        stmSetGpio(buttonGpio[i], false);
        simTicks(100); /* Should respond within 100 ms */

        /* There should be no effect */
        for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
            ASSERT_EQ(*getTimerCCR(j), 999) << "j = " << j;
        }

        simTicks(100); /* Could take up to 100 ms for another print */
        /* Check status bit updated correctly */
        EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x0000003f\r"));

        /* Release button */
        stmSetGpio(buttonGpio[i], true);
        simTicks(100); /* Should respond within 100 ms */

        /* Timer port should turn off 1 second after the start of the test */
        simTicks(700);
        ASSERT_EQ(*getTimerCCR(i), 999) << "i = " << i;
        simTicks();
        ASSERT_EQ(*getTimerCCR(i), 0) << "i = " << i;
    }
}

/* Grey box - uses getTimerCCR() */
TEST_F(DCBoard, onboardButtonsPortDurationExpiresDuringOnPeriod) {
    dcSetup();
    goToTick(1);

    for (int i = 0; i < DC_BOARD_NUM_PORTS; i++) {
        /* All ports initially on */
        writeBoardMessage("all on 5\n");

        for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
            ASSERT_EQ(*getTimerCCR(j), 999) << "j = " << j;
        }

        /* Put one port on a shorter timer */
        char cmd[100] = {0};
        sprintf(cmd, "p%u on %u\n", i + 1, 1);
        writeBoardMessage(cmd);

        /* Press a button */
        stmSetGpio(buttonGpio[i], false);
        simTicks(100); /* Should respond within 100 ms */

        /* There should be no effect */
        for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
            ASSERT_EQ(*getTimerCCR(j), 999) << "j = " << j;
        }

        simTicks(100); /* Could take up to 100 ms for another print */
        /* Check status bit updated correctly */
        EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x0000003f\r"));

        /* Timer port should time out after 1 second but not turn off because button is pressed */
        simTicks(800);
        simTicks();
        ASSERT_EQ(*getTimerCCR(i), 999) << "i = " << i;

        /* Release button */
        stmSetGpio(buttonGpio[i], true);
        simTicks(100); /* Should respond within 100 ms */
        ASSERT_EQ(*getTimerCCR(i), 0) << "i = " << i;
    }
}

TEST_F(DCBoard, testCurrentBuffer) {
    dcSetup();
    goToTick(100);

    EXPECT_FLUSH_USB(Contains("0.00, 0.00, 0.00, 0.00, 0.00, 0.00, 0x00000000\r"));

    for (int h = 0; h < 4096; h++) {
        /* Fill with current */
        for (int i = 0; i < ADC_CHANNELS - 1; i++) {
            setADCChannelBuffer(i, h);
        }

        /* Get the next printout */
        simTicks(100);

        char buf[100] = {0};
        double curr   = ((h / 4096.0) * 3.3 - 1.65) / 0.264;
        /* Match only the current values — status word varies once e-fuse trips */
        sprintf(buf, "%.2f, %.2f, %.2f, %.2f, %.2f, %.2f,", curr, curr, curr, curr, curr, curr);
        EXPECT_FLUSH_USB(Contains(::testing::HasSubstr(buf)));
    }
}

/* Test that ports are shut off when disconnecting USB */
TEST_F(DCBoard, testPortShutOffAtUSBDisconnect) {
    dcSetup();
    goToTick(1);

    writeBoardMessage("all on 20\n");

    /* All ports should be on */
    for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
        ASSERT_EQ(*getTimerCCR(j), 999) << "j = " << j;
    }

    goToTick(5000);
    /* All ports should still be on */
    for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
        ASSERT_EQ(*getTimerCCR(j), 999) << "j = " << j;
    }

    goToTick(20002);
    /* All ports should be shut off after 20 seconds */
    for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
        ASSERT_EQ(*getTimerCCR(j), 0) << "j = " << j;
    }

    // Reset timer and turn on ports on again
    writeBoardMessage("all on 20\n");

    /* All ports should be on */
    for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
        ASSERT_EQ(*getTimerCCR(j), 999) << "j = " << j;
    }

    /* Disconnect USB */
    hostUSBDisconnect();
    goToTick(22500);
    /* Ports should not turn off until 5 seconds after USB disconnect */
    for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
        ASSERT_EQ(*getTimerCCR(j), 999) << "j = " << j;
    }

    // Takes a 100 ticks to go to the ADC callback function
    goToTick(25100);
    /* Ports should not turn off until 5 seconds after USB disconnect */
    for (int j = 0; j < DC_BOARD_NUM_PORTS; j++) {
        ASSERT_EQ(*getTimerCCR(j), 0) << "j = " << j;
    }
}

/* DC_EFUSE_OVERCURRENT_Msk() takes a 0-indexed port: Msk(0) = port 1 = "p1". */
TEST_F(DCBoard, efuse_tripOnOvercurrent) {
    dcSetup();
    goToTick(1);

    /* Turn port on while ADC buffer still has safe current, then expose overcurrent. */
    writeBoardMessage("p1 on 30\n");
    EXPECT_EQ(*getTimerCCR(0), 999);
    setADCChannelBuffer(0, ADC_OVERCURRENT);

    /* Three ADC callbacks guarantee the error bit appears in USB regardless of initial
    ** ADC sync state: one may be wasted, the next trips the efuse, the third prints the error. */
    simTicks(300);

    uint32_t status = flushAndGetUSBStatus();
    EXPECT_TRUE(status & DC_EFUSE_OVERCURRENT_Msk(0));
    EXPECT_TRUE(status & BS_OVER_CURRENT_Msk);
    EXPECT_EQ(*getTimerCCR(0), 0);
    /* Other channels must not be affected */
    for (int i = 1; i < DC_BOARD_NUM_PORTS; i++) {
        EXPECT_FALSE(status & DC_EFUSE_OVERCURRENT_Msk(i));
    }
}

TEST_F(DCBoard, efuse_noTripBelowLimit) {
    dcSetup();
    goToTick(1);

    /* Set channel 0 to ~2.9 A (below the 6 A default limit) */
    setADCChannelBuffer(0, ADC_SAFE_CURRENT);
    writeBoardMessage("p1 on 30\n");

    /* Run well past a full window */
    simTicks(2000);

    EXPECT_EQ(*getTimerCCR(0), 999);
    EXPECT_FALSE(flushAndGetUSBStatus() & DC_EFUSE_OVERCURRENT_Msk(0));
}

TEST_F(DCBoard, efuse_clearOnNextCommand) {
    dcSetup();
    goToTick(1);

    /* Trip the e-fuse on channel 1 */
    writeBoardMessage("p1 on 30\n");
    EXPECT_EQ(*getTimerCCR(0), 999);
    setADCChannelBuffer(0, ADC_OVERCURRENT);
    simTicks(300);
    ASSERT_TRUE(flushAndGetUSBStatus() & DC_EFUSE_OVERCURRENT_Msk(0));

    /* Drop current to safe level */
    setADCChannelBuffer(0, ADC_SAFE_CURRENT);
    simTicks(200);

    /* Bit must still be set — only a command clears it */
    EXPECT_TRUE(flushAndGetUSBStatus() & DC_EFUSE_OVERCURRENT_Msk(0));

    /* New command clears the bit and re-enables the channel */
    writeBoardMessage("p1 on 10\n");
    simTicks(100);

    EXPECT_EQ(*getTimerCCR(0), 999);
    uint32_t status = flushAndGetUSBStatus();
    EXPECT_FALSE(status & DC_EFUSE_OVERCURRENT_Msk(0));
    EXPECT_FALSE(status & BS_OVER_CURRENT_Msk);
}

TEST_F(DCBoard, efuse_buttonHeldThroughTrip) {
    dcSetup();
    goToTick(1);

    /* Press and hold button; wait for the press edge to be detected (fires at 100 ms) before
    ** introducing overcurrent, so the edge does not arrive after the trip and clear the error */
    stmSetGpio(buttonGpio[0], false);
    simTicks(200);

    /* Now introduce overcurrent and issue the port command */
    setADCChannelBuffer(0, ADC_OVERCURRENT);
    writeBoardMessage("p1 on 30\n");
    EXPECT_EQ(*getTimerCCR(0), 999);

    /* Wait for e-fuse to trip (instantaneous check on first ADC callback at 100 ms).
    ** Two ADC callbacks needed: trip fires at the first, error bit appears in USB at the second. */
    simTicks(300);

    /* Channel must be off — efuse wins over held button */
    EXPECT_EQ(*getTimerCCR(0), 0);
    EXPECT_TRUE(flushAndGetUSBStatus() & DC_EFUSE_OVERCURRENT_Msk(0));

    /* Channel must stay off while button remains held */
    simTicks(200);
    EXPECT_EQ(*getTimerCCR(0), 0);
    EXPECT_TRUE(flushAndGetUSBStatus() & DC_EFUSE_OVERCURRENT_Msk(0));
}

TEST_F(DCBoard, efuse_buttonPressAfterTripClearsAndEnables) {
    dcSetup();
    goToTick(1);

    /* Trip the e-fuse on channel 1 */
    writeBoardMessage("p1 on 30\n");
    EXPECT_EQ(*getTimerCCR(0), 999);
    setADCChannelBuffer(0, ADC_OVERCURRENT);
    simTicks(300);
    ASSERT_TRUE(flushAndGetUSBStatus() & DC_EFUSE_OVERCURRENT_Msk(0));
    EXPECT_EQ(*getTimerCCR(0), 0);

    /* Drop to safe current */
    setADCChannelBuffer(0, ADC_SAFE_CURRENT);
    simTicks(200);

    /* Error bit must still be set — only a command clears it */
    ASSERT_TRUE(flushAndGetUSBStatus() & DC_EFUSE_OVERCURRENT_Msk(0));

    /* Button press is a command: clears error and enables channel */
    stmSetGpio(buttonGpio[0], false);
    simTicks(100);
    uint32_t status = flushAndGetUSBStatus();
    EXPECT_FALSE(status & DC_EFUSE_OVERCURRENT_Msk(0));
    EXPECT_FALSE(status & BS_OVER_CURRENT_Msk);
    EXPECT_EQ(*getTimerCCR(0), 999);

    /* Release button — no pending SW command so channel turns off */
    stmSetGpio(buttonGpio[0], true);
    simTicks(100);
    EXPECT_EQ(*getTimerCCR(0), 0);
}

TEST_F(DCBoard, efuse_configurableLimit) {
    dcSetup();
    goToTick(1);

    /* Raise channel 1 limit to 6.1 A via calibration command */
    writeBoardMessage("CAL 1,6.1,0,0\n");

    /* Set current to ~6.04 A — above the default 6 A but below the new 6.1 A limit */
    setADCChannelBuffer(0, ADC_OVERCURRENT);
    writeBoardMessage("p1 on 30\n");

    /* Must not trip — current is above default 6 A but below the new 6.1 A limit */
    simTicks(2000);

    EXPECT_FALSE(flushAndGetUSBStatus() & DC_EFUSE_OVERCURRENT_Msk(0));
}

/* Hard-coded hex (not the macro): detects an index offset in the mask or its callers. */
TEST_F(DCBoard, efuse_port6TripBit) {
    dcSetup();
    goToTick(1);

    /* Trip the e-fuse on port 6 (ADC channel 5) */
    writeBoardMessage("p6 on 30\n");
    EXPECT_EQ(*getTimerCCR(5), 999);
    setADCChannelBuffer(5, ADC_OVERCURRENT);
    simTicks(300);

    /* Port 6 e-fuse is bit 11. Bit 12 is outside the DC bit map and must stay clear. */
    uint32_t status = flushAndGetUSBStatus();
    EXPECT_EQ(status & 0x00000FC0U, 0x00000800U);
    EXPECT_FALSE(status & 0x00001000U);
    EXPECT_TRUE(status & BS_OVER_CURRENT_Msk);
    EXPECT_EQ(*getTimerCCR(5), 0);
}

TEST_F(DCBoard, efuse_otherPortCmdKeepsOverCurrent) {
    dcSetup();
    goToTick(1);

    /* Trip the e-fuse on port 6 (ADC channel 5) */
    writeBoardMessage("p6 on 30\n");
    setADCChannelBuffer(5, ADC_OVERCURRENT);
    simTicks(300);
    ASSERT_TRUE(flushAndGetUSBStatus() & 0x00000800U);

    /* Drop to safe current, so only the latched bits remain */
    setADCChannelBuffer(5, ADC_SAFE_CURRENT);
    simTicks(200);
    ASSERT_TRUE(flushAndGetUSBStatus() & 0x00000800U);

    /* A command on port 1 must not clear port 6 e-fuse or the generic over-current bit */
    writeBoardMessage("p1 on 30\n");
    simTicks(200);

    uint32_t status = flushAndGetUSBStatus();
    EXPECT_TRUE(status & 0x00000800U);
    EXPECT_TRUE(status & BS_OVER_CURRENT_Msk);
    EXPECT_EQ(*getTimerCCR(0), 999);
    EXPECT_EQ(*getTimerCCR(5), 0);
}

TEST_F(DCBoard, portUptimeChannelsLongOn) {
    dcSetup();
    goToTick(1);  // Handle first-write boot message before sending commands

    /* Verify no uptime data exists initially */
    writeBoardMessage("uptime\n");
    vector<string> ss = hostUSBread(true);
    EXPECT_THAT(ss, Contains("Port 1 full on minutes, 4, 0, 0\r"));
    EXPECT_THAT(ss, Contains("Port 1 PWM on minutes, 5, 0, 0\r"));

    /* Turn port 1 on at 100% and advance one minute */
    writeBoardMessage("p1 on\n");
    simTicks(60001);

    writeBoardMessage("uptime\n");
    EXPECT_FLUSH_USB(Contains("Port 1 full on minutes, 4, 0, 1\r"));

    /* Switch port 1 to 50% PWM and advance another minute */
    writeBoardMessage("p1 on 50%\n");
    simTicks(60001);

    writeBoardMessage("uptime\n");
    EXPECT_FLUSH_USB(Contains("Port 1 PWM on minutes, 5, 0, 1\r"));
}

TEST_F(DCBoard, portUptimeChannelsShortOn) {
    dcSetup();
    goToTick(1);  // Handle first-write boot message before sending commands

    /* Verify no uptime data exists initially */
    writeBoardMessage("uptime\n");
    vector<string> ss = hostUSBread(true);
    EXPECT_THAT(ss, Contains("Port 1 full on minutes, 4, 0, 0\r"));
    EXPECT_THAT(ss, Contains("Port 2 PWM on minutes, 7, 0, 0\r"));

    /* Turn port 1 on at 100% and advance one second, wait a second. Repeat 60 times */
    for (int i = 0; i < 60; i++) {
        writeBoardMessage("p1 on 1\n");
        writeBoardMessage("p2 on 1 50%\n");
        simTicks(2000);
    }

    /* Flush massive buffer */
    (void)hostUSBread(true);

    /* Evaluate uptime */
    writeBoardMessage("uptime\n");
    ss = hostUSBread(true);
    EXPECT_THAT(ss, Contains("Port 1 full on minutes, 4, 0, 1\r"));
    EXPECT_THAT(ss, Contains("Port 2 PWM on minutes, 7, 0, 1\r"));
}
