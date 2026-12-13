#pragma once

#include "driver/gpio.h"

// Pin map, from hardware/breathy netlist (U2 = ESP32-C6-MINI-1)

// Power / charger
#define PIN_USB_CONN        GPIO_NUM_0   // in:  VBUS divider (R8/R11+R12), high when USB plugged
#define PIN_CHRG_END_IND_N  GPIO_NUM_1   // in:  charge-end indicator via R1 (node pulled to VBUS)
#define PIN_BATT_ALRT       GPIO_NUM_2   // in:  MAX17048 ALRT, open-drain, active low
#define PIN_CHRG_END_REQ    GPIO_NUM_23  // out: Q9 gate, high = force charge end. No external pull-down!

// I2C bus (external 5.1k pull-ups R3/R4)
#define PIN_I2C_SDA         GPIO_NUM_6
#define PIN_I2C_SCL         GPIO_NUM_7
#define I2C_ADDR_MAX17048   0x36
#define I2C_ADDR_BME690     0x76         // SDO tied to GND

// 1-Wire (DS18B20, 5.1k pull-up R2)
#define PIN_ONEWIRE         GPIO_NUM_14

// E-paper (J2), SPI
#define PIN_EPD_SCK         GPIO_NUM_18
#define PIN_EPD_MOSI        GPIO_NUM_15
#define PIN_EPD_CS          GPIO_NUM_19
#define PIN_EPD_DC          GPIO_NUM_20
#define PIN_EPD_RST         GPIO_NUM_21
#define PIN_EPD_BUSY        GPIO_NUM_22
