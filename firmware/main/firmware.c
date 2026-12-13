// Breathy board bring-up.
// Boot: runs each check once and prints a PASS/FAIL summary.
// Then: prints readings every 2 s and GPIO changes as they happen.
// Keys (USB serial): c = toggle chrg_end_req, s = I2C scan, r = reboot, h = help

#include <stdio.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_idf_version.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_sleep.h"
#include "esp_pm.h"
#include "nvs_flash.h"

#include "board.h"
#include "power.h"
#include "i2c_bus.h"
#include "max17048.h"
#include "Battery_Task.h"
#include "Sensor_Task.h"
#include "Display_Task.h"

#include "bsec_interface.h"
#include "bsec_iaq.h"
#include "bme69x.h"
#include "bme69x_defs.h"

//TODO optimise EPD lib for light sleep.

static const char *TAG = "Main";

#define POLL_MS   1000
#define REPORT_MS 2000


esp_pm_config_t pm = {
    .max_freq_mhz = 160,
    .min_freq_mhz = 40,
    .light_sleep_enable = false,
};

static const char *reset_reason_str(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "external pin";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "interrupt watchdog";
    case ESP_RST_TASK_WDT:  return "task watchdog";
    case ESP_RST_WDT:       return "other watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep wake";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_USB:       return "USB";
    case ESP_RST_JTAG:      return "JTAG";
    default:                return "unknown";
    }
}


static void console_init(void)
{
    esp_sleep_set_console_uart_handling_mode(ESP_SLEEP_ALWAYS_FLUSH_UART);

    #if (defined(CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG) || defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG))
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&cfg));
    usb_serial_jtag_vfs_use_driver();
    #endif
}

void app_main(void)
{
    power_init();  // first: puts Q9 gate in a known state
    console_init();
    ESP_ERROR_CHECK(esp_pm_configure(&pm));

    vTaskDelay(pdMS_TO_TICKS(1000));  // let the host reopen the port after reset
    ESP_LOGI(TAG, "===== Breathy bring-up =====");
    ESP_LOGI(TAG, "reset reason: %s", reset_reason_str(esp_reset_reason()));

    // 2. I2C bus
    i2c_master_bus_handle_t bus = NULL;
    ESP_ERROR_CHECK(i2c_bus_init(&bus));

    // 3. Battery monitoring
    if (xTaskCreate(Battery_Task, "battery", BATT_TASK_STACK_SIZE, bus, BATT_TASK_PRIORITY, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to create the battery task");
    }

    // 4. Environmental sensor (BSEC config and state are kept in NVS)
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    if (xTaskCreate(Sensor_Task, "sensor", SENSOR_TASK_STACK_SIZE, bus, SENSOR_TASK_PRIORITY, NULL) != pdPASS) {  // TODO prio
        ESP_LOGE(TAG, "failed to create the sensor task");
    }


    if (xTaskCreate(Display_Task, "display", DISPLAY_TASK_STACK_SIZE, NULL, DISPLAY_TASK_PRIORITY, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to create the display task");
    }
}
