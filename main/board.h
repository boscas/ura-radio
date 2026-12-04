// Waveshare ESP32-S3-Touch-LCD-3.49 V2 (Rev1.1)
#pragma once
#include <ctime>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_io_expander.h"

namespace board {

// I2C0: razširjevalnik TCA9554, avdio kodek ES8311, ura PCF85063
constexpr gpio_num_t I2C_SDA = GPIO_NUM_47, I2C_SCL = GPIO_NUM_48;
// I2C1: dotik (AXS15231B)
constexpr gpio_num_t TOUCH_SDA = GPIO_NUM_17, TOUCH_SCL = GPIO_NUM_18;
constexpr uint8_t TOUCH_ADDR = 0x3B, RTC_ADDR = 0x51;
// LCD QSPI
constexpr gpio_num_t LCD_CS = GPIO_NUM_9, LCD_CLK = GPIO_NUM_10, LCD_D0 = GPIO_NUM_11, LCD_D1 = GPIO_NUM_12,
                     LCD_D2 = GPIO_NUM_13, LCD_D3 = GPIO_NUM_14;
constexpr gpio_num_t LCD_BACKLIGHT = GPIO_NUM_42;  // V1 uporablja drug pin!
// I2S
constexpr gpio_num_t I2S_MCLK = GPIO_NUM_7, I2S_BCLK = GPIO_NUM_15, I2S_WS = GPIO_NUM_46,
                     I2S_DOUT = GPIO_NUM_45, I2S_DIN = GPIO_NUM_6;
// tipki
constexpr gpio_num_t KEY_BOOT = GPIO_NUM_0, KEY_PWR = GPIO_NUM_16;
// biti na TCA9554
constexpr uint32_t EXIO_BL_EN = 1u << 1, EXIO_LCD_RST = 1u << 5, EXIO_SYS_EN = 1u << 6, EXIO_SPK_EN = 1u << 7;

void init();
i2c_master_bus_handle_t i2cBus();
i2c_master_dev_handle_t touchDevice();
void exio(uint32_t mask, bool level);
void backlight(int percent);  // 0..100
void speakerEnable(bool on);
void powerOff();
int batteryPercent();  // -1, če baterije ni
bool rtcRead(time_t& utc);
bool rtcWrite(time_t utc);

}  // namespace board
