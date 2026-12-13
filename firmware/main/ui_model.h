#pragma once

#include <stdbool.h>
#include <stdint.h>

// Data layer of the UI: raw measurements in, texts and colours ready to draw out.
// It decides when the screen has to change. It assumes that the caller then draws the new view:
// nothing comes back from the layout or the display.
// Plain C without ESP-IDF, so that it also runs on a PC (tools/preview_ui.py).

// A measurement changes the screen once it differs from the displayed one by at least this much
#define UI_IAQ_STEP             5
#define UI_CO2_STEP_PPM         100
#define UI_TEMP_STEP_C          0.2f
#define UI_HUM_STEP_PCT         2
#define UI_BATTERY_STEP_PCT     2
#define UI_BATTERY_LOW_STEP_PCT 1       // instead of UI_BATTERY_STEP_PCT, when the battery is low

// Shown in red
#define UI_IAQ_RED              150     // above
#define UI_CO2_RED_PPM          1500    // above
#define UI_BATTERY_LOW_PCT      15      // up to


// History of the raw measurements, for the 24 h tab
#define UI_HISTORY_PERIOD_S     300
#define UI_HISTORY_LEN          288     // 24 h

typedef struct {
    // Air sensor
    bool air_ok;            // false: no measurement, the fields below are not used
    uint8_t accuracy;       // 0 = calibrating, 1 = low, 2 = medium, 3 = high
    float iaq;
    float co2_ppm;
    float hum_pct;

    bool temp_ok;
    float temp_c;

    bool battery_ok;
    float battery_pct;
    bool charging;
} ui_input_t;

typedef struct {
    char str[24];           // UTF-8
    bool red;
} ui_text_t;

typedef struct {
    ui_text_t iaq;
    float gauge;            // 0 to 1
    bool gauge_red;
    ui_text_t rating;       // "Good", "Calibrating…", "Sensor error"...
    ui_text_t temp;         // without the unit, like hum and co2
    ui_text_t hum;
    ui_text_t co2;
    ui_text_t accuracy;
    uint8_t accuracy_dots;  // 0 to 3
    ui_text_t battery;      // with the %
    uint8_t battery_pct;
    bool charging;
} ui_view_t;

typedef struct {
    uint16_t iaq;           // UI_NO_IAQ, UI_NO_TEMP, UI_NO_HUM: no measurement
    int16_t temp_c10;       // 0.1 °C
    uint8_t hum_pct;
} ui_sample_t;

#define UI_NO_IAQ   UINT16_MAX
#define UI_NO_TEMP  INT16_MIN
#define UI_NO_HUM   UINT8_MAX

// To call regularly. now_s: time since boot.
// Returns true if the screen has to be redrawn with ui_model_view().
bool ui_model_update(const ui_input_t *in, uint32_t now_s);

// What the screen shows. Only changes when ui_model_update() returns true.
const ui_view_t *ui_model_view(void);

// History: i = 0 is the oldest sample, ui_model_history_count() - 1 the latest one
uint16_t ui_model_history_count(void);
ui_sample_t ui_model_history(uint16_t i);
