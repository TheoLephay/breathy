#pragma once

#include <stdint.h>

// Drawing into the two 1-bit buffers of the black/white/red display.
// Plain C without ESP-IDF, so that it also runs on a PC (tools/preview_ui.py).
//
// x goes right, y goes down, (0, 0) is the top left pixel. Pixels outside the screen are ignored.

#define GFX_WIDTH       400
#define GFX_HEIGHT      300
#define GFX_BUF_SIZE    (GFX_WIDTH * GFX_HEIGHT / 8)

// Buffer format of the display: one row after the other, MSB = left pixel
typedef struct {
    uint8_t *bw;   // GFX_BUF_SIZE bytes, 1 = white, 0 = black
    uint8_t *red;  // GFX_BUF_SIZE bytes, 1 = red, whatever is in bw
} gfx_canvas_t;

typedef enum { GFX_WHITE, GFX_BLACK, GFX_RED } gfx_color_t;

typedef struct {
    uint16_t code;     // Unicode
    uint16_t offset;   // of the bitmap in gfx_font_t.bits
    uint8_t w, h;      // of the bitmap
    int8_t dx, dy;     // from the pen position on the baseline to the top left corner of the bitmap
    uint8_t advance;   // from this pen position to the next one
} gfx_glyph_t;

typedef struct {
    const uint8_t *bits;
    const gfx_glyph_t *glyphs;
    uint16_t n_glyphs;
} gfx_font_t;

// Makes everything white
void gfx_clear(const gfx_canvas_t *c);

void gfx_rect(const gfx_canvas_t *c, int x, int y, int w, int h, gfx_color_t color);

// Filled, with corners of radius r
void gfx_round_rect(const gfx_canvas_t *c, int x, int y, int w, int h, int r, gfx_color_t color);

// 2 px border, white inside
void gfx_round_frame(const gfx_canvas_t *c, int x, int y, int w, int h, int r, gfx_color_t color);

// Straight line with round ends
void gfx_line(const gfx_canvas_t *c, float x0, float y0, float x1, float y1, float width, gfx_color_t color);

// Arc with round ends. r is the radius at the middle of the width.
// Angles in degrees, 0 = right, clockwise. The sweep goes from 0 to 360.
void gfx_arc(const gfx_canvas_t *c, int cx, int cy, int r, int width, float start, float sweep, gfx_color_t color);

// Draws the 1 bits only. Same format as the display: MSB = left pixel, each row starts a new byte.
void gfx_bitmap(const gfx_canvas_t *c, int x, int y, int w, int h, const uint8_t *bits, gfx_color_t color);

// UTF-8 text starting at x, returns the x where it ends. Characters missing in the font are skipped.
// To centre or right-align: subtract gfx_text_width() / 2 or gfx_text_width() from x.
int gfx_text(const gfx_canvas_t *c, int x, int baseline, const gfx_font_t *font, gfx_color_t color, const char *text);
int gfx_text_width(const gfx_font_t *font, const char *text);
