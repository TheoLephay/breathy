#include "ui_layout.h"

#include "font_nunito.h"

// Positions come from the mockup ("Air quality station – e-paper dashboard.html")
#define MARGIN      12
#define RIGHT       (GFX_WIDTH - MARGIN)

// Gauge: 270° clockwise from the bottom left, with the gap at the bottom
#define GAUGE_X     98
#define GAUGE_Y     151
#define GAUGE_R     74
#define GAUGE_START 135
#define GAUGE_SWEEP 270

static const uint8_t s_icon_bolt[] = {  // 10 x 15
    0b00000010, 0b00000000,
    0b00000110, 0b00000000,
    0b00000110, 0b00000000,
    0b00001100, 0b00000000,
    0b00011100, 0b00000000,
    0b00111100, 0b00000000,
    0b00111111, 0b10000000,
    0b01111111, 0b10000000,
    0b01111111, 0b00000000,
    0b00001110, 0b00000000,
    0b00001110, 0b00000000,
    0b00001100, 0b00000000,
    0b00011000, 0b00000000,
    0b00011000, 0b00000000,
    0b00010000, 0b00000000,
};

static const uint8_t s_icon_thermometer[] = {  // 14 x 16
    0b00000111, 0b10000000,
    0b00001111, 0b11000000,
    0b00001100, 0b11000000,
    0b00001100, 0b11000000,
    0b00001100, 0b11000000,
    0b00001100, 0b11000000,
    0b00001100, 0b11000000,
    0b00001100, 0b11000000,
    0b00001100, 0b11000000,
    0b00001100, 0b11000000,
    0b00011000, 0b01100000,
    0b00011011, 0b01100000,
    0b00110111, 0b10110000,
    0b00011011, 0b01100000,
    0b00011000, 0b01100000,
    0b00011111, 0b11100000,
};

static const uint8_t s_icon_droplet[] = {  // 14 x 16
    0b00000000, 0b00000000,
    0b00000011, 0b00000000,
    0b00000111, 0b10000000,
    0b00001111, 0b11000000,
    0b00011100, 0b11100000,
    0b00011000, 0b01100000,
    0b00111000, 0b01110000,
    0b00110000, 0b00110000,
    0b01100000, 0b00011000,
    0b01100000, 0b00011000,
    0b01100000, 0b00011000,
    0b01100000, 0b00011000,
    0b01110000, 0b00111000,
    0b00111000, 0b01110000,
    0b00011111, 0b11100000,
    0b00001111, 0b11000000,
};

static gfx_color_t ink(bool red)
{
    return red ? GFX_RED : GFX_BLACK;
}

static void text_centred(const gfx_canvas_t *c, int x, int baseline, const gfx_font_t *font, gfx_color_t color, const char *text)
{
    gfx_text(c, x - gfx_text_width(font, text) / 2, baseline, font, color, text);
}

// Returns the x where the text starts
static int text_right(const gfx_canvas_t *c, int x, int baseline, const gfx_font_t *font, gfx_color_t color, const char *text)
{
    x -= gfx_text_width(font, text);
    gfx_text(c, x, baseline, font, color, text);
    return x;
}

static void draw_tab_switch(const gfx_canvas_t *c)
{
    const gfx_font_t *font = &font_extrabold_13;
    const int pad = 12, baseline = 30;
    const int now_w = gfx_text_width(font, "Now") + 2 * pad;
    const int day_w = gfx_text_width(font, "24h") + 2 * pad;
    const int x = MARGIN + 4;  // border 2 + gap 2

    gfx_round_frame(c, MARGIN, 12, 4 + now_w + 2 + day_w + 4, 28, 14, GFX_BLACK);
    gfx_round_rect(c, x, 16, now_w, 20, 10, GFX_BLACK);
    gfx_text(c, x + pad, baseline, font, GFX_WHITE, "Now");
    gfx_text(c, x + now_w + 2 + pad, baseline, font, GFX_BLACK, "24h");
}

static void draw_battery(const gfx_canvas_t *c, const ui_view_t *v)
{
    const int x = RIGHT - 28;

    gfx_round_frame(c, x, 19, 24, 14, 4, GFX_BLACK);
    gfx_rect(c, x + 24, 23, 3, 6, GFX_BLACK);
    gfx_rect(c, x + 3, 22, (18 * v->battery_pct + 50) / 100, 8, ink(v->battery.red));

    const int text_x = text_right(c, x - 6, 30, &font_extrabold_13, ink(v->battery.red), v->battery.str);
    if (v->charging) gfx_bitmap(c, text_x - 6 - 10, 18, 10, 15, s_icon_bolt, GFX_BLACK);
}

static void draw_gauge(const gfx_canvas_t *c, const ui_view_t *v)
{
    gfx_arc(c, GAUGE_X, GAUGE_Y, GAUGE_R, 2, GAUGE_START, GAUGE_SWEEP, GFX_BLACK);
    if (!v->gauge_red) {
        gfx_line(c, 76.2f, 88.7f, 71.9f, 76.5f, 3, GFX_RED);  // mark at UI_IAQ_RED: 3 bands out of 7
    }
    if (v->gauge > 0) {
        gfx_arc(c, GAUGE_X, GAUGE_Y, GAUGE_R, 13, GAUGE_START, v->gauge * GAUGE_SWEEP, ink(v->gauge_red));
    }

    text_centred(c, GAUGE_X, 118, &font_extrabold_13, GFX_BLACK, "IAQ");
    text_centred(c, GAUGE_X, 174, &font_black_64, ink(v->iaq.red), v->iaq.str);

    const gfx_font_t *font = &font_extrabold_13;
    const int w = gfx_text_width(font, v->rating.str) + 2 * 11;
    gfx_round_rect(c, GAUGE_X - w / 2, 213, w, 22, 11, ink(v->rating.red));
    gfx_text(c, GAUGE_X - w / 2 + 11, 228, font, GFX_WHITE, v->rating.str);
}

static void draw_card(const gfx_canvas_t *c, int y, const uint8_t *icon, const char *label, const ui_text_t *value, const char *unit)
{
    const int x = 200;

    gfx_round_frame(c, x, y, RIGHT - x, 96, 16, GFX_BLACK);
    gfx_bitmap(c, x + 16, y + 12, 14, 16, icon, GFX_BLACK);
    gfx_text(c, x + 36, y + 24, &font_extrabold_13, GFX_BLACK, label);

    const int end = gfx_text(c, x + 16, y + 78, &font_black_46, ink(value->red), value->str);
    gfx_text(c, end + 3, y + 78, &font_black_18, ink(value->red), unit);
}

static void draw_accuracy(const gfx_canvas_t *c, const ui_view_t *v)
{
    const gfx_color_t color = ink(v->accuracy.red);
    const char *label = "Accuracy";
    const int pad = 12, gap = 7, dot = 8, dot_pitch = 11;

    const int dots_x = MARGIN + pad + gfx_text_width(&font_extrabold_13, label) + gap;
    const int state_x = dots_x + 2 * dot_pitch + dot + gap;
    const int w = state_x + gfx_text_width(&font_extrabold_13, v->accuracy.str) + pad - MARGIN;

    gfx_round_frame(c, MARGIN, 262, w, 26, 13, color);
    gfx_text(c, MARGIN + pad, 279, &font_extrabold_13, color, label);
    for (int i = 0; i < 3; i++) {
        const int x = dots_x + i * dot_pitch;
        if (i < v->accuracy_dots) gfx_round_rect(c, x, 271, dot, dot, dot / 2, color);
        else                      gfx_round_frame(c, x, 271, dot, dot, dot / 2, color);
    }
    gfx_text(c, state_x, 279, &font_extrabold_13, color, v->accuracy.str);
}

static void draw_co2(const gfx_canvas_t *c, const ui_view_t *v)
{
    const gfx_color_t color = ink(v->co2.red);
    const int baseline = 281, gap = 5;

    int x = text_right(c, RIGHT, baseline, &font_extrabold_13, color, "ppm");
    x = text_right(c, x - gap, baseline, &font_black_18, color, v->co2.str);
    text_right(c, x - gap, baseline, &font_extrabold_13, color, "CO₂eq est.");
}

void ui_layout_draw_now(const gfx_canvas_t *c, const ui_view_t *v)
{
    gfx_clear(c);
    draw_tab_switch(c);
    draw_battery(c, v);
    draw_gauge(c, v);
    draw_card(c, 50, s_icon_thermometer, "Temperature", &v->temp, "°C");
    draw_card(c, 156, s_icon_droplet, "Humidity", &v->hum, "%");
    draw_accuracy(c, v);
    draw_co2(c, v);
}
