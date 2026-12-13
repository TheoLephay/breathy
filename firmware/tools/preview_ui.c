// Draws the UI on a PC, with the same model, layout and fonts as the firmware.
// Compiled and run by preview_ui.py. Writes <name>.bin for each case: black/white buffer, then red buffer.

#include <stdio.h>

#include "ui_layout.h"
#include "ui_model.h"

static const struct {
    const char *name;
    ui_input_t in;
} s_cases[] = {
    {"good", {
        .air_ok = true, .accuracy = 3, .iaq = 87, .co2_ppm = 640, .hum_pct = 43,
        .temp_ok = true, .temp_c = 21.1f, .battery_ok = true, .battery_pct = 78}},
    {"poor_air_low_battery", {
        .air_ok = true, .accuracy = 1, .iaq = 187, .co2_ppm = 1640, .hum_pct = 58,
        .temp_ok = true, .temp_c = 23.4f, .battery_ok = true, .battery_pct = 12}},
    {"calibrating_charging", {
        .air_ok = true, .accuracy = 0, .iaq = 50, .co2_ppm = 500, .hum_pct = 43,
        .temp_ok = true, .temp_c = 21.1f, .battery_ok = true, .battery_pct = 64, .charging = true}},
    {"sensor_error", {
        .temp_ok = true, .temp_c = 21.1f, .battery_ok = true, .battery_pct = 78}},
    {"widest_texts", {
        .air_ok = true, .accuracy = 2, .iaq = 500, .co2_ppm = 10000, .hum_pct = 100,
        .temp_ok = true, .temp_c = -10.5f, .battery_ok = true, .battery_pct = 100, .charging = true}},
    {"nothing_works", {0}},
};

int main(int argc, char **argv)
{
    static uint8_t bw[GFX_BUF_SIZE], red[GFX_BUF_SIZE];
    const gfx_canvas_t canvas = {.bw = bw, .red = red};

    if (argc != 2) return 1;

    for (int i = 0; i < (int)(sizeof(s_cases) / sizeof(s_cases[0])); i++) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.bin", argv[1], s_cases[i].name);

        ui_model_update(&s_cases[i].in, (i + 1) * UI_REDRAW_PERIOD_S);  // far apart: always a redraw
        ui_layout_draw_now(&canvas, ui_model_view());

        FILE *f = fopen(path, "wb");
        if (f == NULL) return 1;
        fwrite(bw, 1, sizeof(bw), f);
        fwrite(red, 1, sizeof(red), f);
        fclose(f);
    }
    return 0;
}
