#include "Display_Task.h"

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "epd_gdey042t81.h"

#include "Battery_Task.h"
#include "Sensor_Task.h"
#include "board.h"
#include "power.h"
#include "ui_layout.h"
#include "ui_model.h"

_Static_assert(GFX_WIDTH == EPD_WIDTH && GFX_HEIGHT == EPD_HEIGHT, "the layout is made for another display");

static const char *TAG = "Display";

static DMA_ATTR uint8_t s_bw[EPD_ARRAY];
static DMA_ATTR uint8_t s_red[EPD_ARRAY];

static esp_err_t Display_Init(void)
{
    epd_config_t cfg = {
        .host = SPI2_HOST,
        .mosi = PIN_EPD_MOSI,
        .sclk = PIN_EPD_SCK,
        .cs = PIN_EPD_CS,
        .dc = PIN_EPD_DC,
        .rst = PIN_EPD_RST,
        .busy = PIN_EPD_BUSY
    };
    ESP_RETURN_ON_ERROR(epd_spi_init(&cfg), TAG, "SPI init");
    return ESP_OK;
}

static void Display_ReadSensors(ui_input_t *in, int64_t now_us)
{
    *in = (ui_input_t){0};

    sensor_data_t air;
    if (Sensor_GetLatest(&air) && now_us - air.timestamp_us < DISPLAY_SENSOR_TIMEOUT_S * 1000000LL) {
        in->air_ok = true;
        in->accuracy = air.stabilized && air.run_in_done ? air.iaq_accuracy : 0;
        in->iaq = air.iaq;
        in->co2_ppm = air.co2_eq_ppm;
        in->hum_pct = air.hum_pct;
        in->temp_ok = true;
        in->temp_c = air.temp_c;
    }

    battery_data_t battery;
    if (Battery_GetLatest(&battery)) {
        in->battery_ok = true;
        in->battery_pct = battery.soc_pct;
        in->charging = battery.charging;
    }
}

// Blocks until the end of the refresh. The image then stays with the display in deep sleep.
static esp_err_t Display_Refresh(void)
{
    esp_err_t err = DISPLAY_FAST_REFRESH ? epd_init_color_fast() : epd_init_color();  // also wakes it up
    if (err == ESP_OK) err = epd_display_color(s_bw, s_red);

    esp_err_t sleep_err = epd_sleep();
    return err != ESP_OK ? err : sleep_err;
}

void Display_Task(void *arg)
{
    const gfx_canvas_t canvas = {.bw = s_bw, .red = s_red};

    esp_err_t err = Display_Init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "init failed: %s", esp_err_to_name(err));
        vTaskDelete(NULL);
    }
    vTaskDelay(pdMS_TO_TICKS(DISPLAY_START_DELAY_MS));

    TickType_t last_wake = xTaskGetTickCount();
    while (true) {
        const int64_t now_us = esp_timer_get_time();
        ui_input_t in;
        Display_ReadSensors(&in, now_us);

        if (ui_model_update(&in, now_us / 1000000)) {
            ui_layout_draw_now(&canvas, ui_model_view());
            ESP_LOGI(TAG, "refresh");
            power_critical_enter();  // a refresh is not cut by deep sleep
            err = Display_Refresh();
            power_critical_exit();
            if (err != ESP_OK) ESP_LOGE(TAG, "refresh failed: %s", esp_err_to_name(err));
        }
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(DISPLAY_PERIOD_S * 1000));
    }
}
