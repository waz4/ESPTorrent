#pragma once

#ifdef BOARD_LCD349
// Waveshare ESP32-S3-Touch-LCD-3.49 (V1: LCD reset on GPIO21). Pins from
// Waveshare's examples (user_config.h, 04_SD_Card, 01_ADC_Test).
#define LCD_SDIO0 11
#define LCD_SDIO1 12
#define LCD_SDIO2 13
#define LCD_SDIO3 14
#define LCD_SCLK 10
#define LCD_CS 9
#define LCD_RST 21
#define LCD_BL 8        // backlight, PWM, inverted (duty 0 = full)
#define LCD_WIDTH 172
#define LCD_HEIGHT 640

#define IIC_SDA 47      // RTC, IMU, TCA9554
#define IIC_SCL 48
#define TP_SDA 17       // touch, a bus of its own
#define TP_SCL 18
#define TP_ADDR 0x3B

#define PWR_KEY 16      // low while held
#define BAT_ADC 4       // battery through a 1/3 divider
#define EXIO_SYS_EN 6   // TCA9554 line that keeps the board on from the battery

const int SDMMC_CLK = 41;
const int SDMMC_CMD = 39;
const int SDMMC_DATA = 40;
#else

#define XPOWERS_CHIP_AXP2101

#define LCD_SDIO0 4
#define LCD_SDIO1 5
#define LCD_SDIO2 6
#define LCD_SDIO3 7
#define LCD_SCLK 11
#define LCD_CS 12
#define LCD_WIDTH 368
#define LCD_HEIGHT 448

// TOUCH
#define IIC_SDA 15
#define IIC_SCL 14
#define TP_INT 21

// ES8311
#define I2S_MCK_IO 16
#define I2S_BCK_IO 9
#define I2S_DI_IO 10
#define I2S_WS_IO 45
#define I2S_DO_IO 8

#define MCLKPIN             16
#define BCLKPIN              9
#define WSPIN               45
#define DOPIN               10
#define DIPIN                8
#define PA                  46

// SD
const int SDMMC_CLK = 2;
const int SDMMC_CMD = 1;
const int SDMMC_DATA = 3;
#endif
