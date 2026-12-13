#include "gfx.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#define DEG_TO_RAD  0.01745329f

static void set_pixel(const gfx_canvas_t *c, int x, int y, gfx_color_t color)
{
    if (x < 0 || x >= GFX_WIDTH || y < 0 || y >= GFX_HEIGHT) return;

    const int i = (y * GFX_WIDTH + x) / 8;
    const uint8_t mask = 0x80 >> (x % 8);

    // Always write both buffers, so that the last colour drawn wins
    if (color == GFX_BLACK) c->bw[i] &= ~mask;
    else                    c->bw[i] |= mask;
    if (color == GFX_RED)   c->red[i] |= mask;
    else                    c->red[i] &= ~mask;
}

void gfx_clear(const gfx_canvas_t *c)
{
    memset(c->bw, 0xFF, GFX_BUF_SIZE);
    memset(c->red, 0x00, GFX_BUF_SIZE);
}

void gfx_rect(const gfx_canvas_t *c, int x, int y, int w, int h, gfx_color_t color)
{
    gfx_round_rect(c, x, y, w, h, 0, color);
}

// How far the centre of pixel i is inside a corner zone of a side of n pixels, in half pixels.
// 0 between the corners.
static int corner_dist(int i, int n, int r)
{
    const int centre = 2 * i + 1;
    if (centre < 2 * r) return 2 * r - centre;
    if (centre > 2 * (n - r)) return centre - 2 * (n - r);
    return 0;
}

void gfx_round_rect(const gfx_canvas_t *c, int x, int y, int w, int h, int r, gfx_color_t color)
{
    for (int j = 0; j < h; j++) {
        const int dy = corner_dist(j, h, r);
        for (int i = 0; i < w; i++) {
            const int dx = corner_dist(i, w, r);
            if (dx * dx + dy * dy <= 4 * r * r) set_pixel(c, x + i, y + j, color);
        }
    }
}

void gfx_round_frame(const gfx_canvas_t *c, int x, int y, int w, int h, int r, gfx_color_t color)
{
    gfx_round_rect(c, x, y, w, h, r, color);
    gfx_round_rect(c, x + 2, y + 2, w - 4, h - 4, r - 2, GFX_WHITE);
}

void gfx_line(const gfx_canvas_t *c, float x0, float y0, float x1, float y1, float width, gfx_color_t color)
{
    const float r = width / 2;
    const float dx = x1 - x0, dy = y1 - y0;
    const float len2 = dx * dx + dy * dy;

    // Pixels closer than half the width to the segment
    for (int y = (int)floorf(fminf(y0, y1) - r); y <= (int)ceilf(fmaxf(y0, y1) + r); y++) {
        for (int x = (int)floorf(fminf(x0, x1) - r); x <= (int)ceilf(fmaxf(x0, x1) + r); x++) {
            const float px = x + 0.5f - x0, py = y + 0.5f - y0;
            float t = len2 > 0 ? (px * dx + py * dy) / len2 : 0;  // closest point: 0 = start, 1 = end
            t = fminf(fmaxf(t, 0), 1);
            const float ex = px - t * dx, ey = py - t * dy;
            if (ex * ex + ey * ey <= r * r) set_pixel(c, x, y, color);
        }
    }
}

void gfx_arc(const gfx_canvas_t *c, int cx, int cy, int r, int width, float start, float sweep, gfx_color_t color)
{
    const float a0 = start * DEG_TO_RAD, a1 = (start + sweep) * DEG_TO_RAD;
    const float cos0 = cosf(a0), sin0 = sinf(a0), cos1 = cosf(a1), sin1 = sinf(a1);

    // The ESP32-C6 has no FPU: only integers in the loop. Distances are in half pixels.
    const int x0 = lroundf(1024 * cos0), y0 = lroundf(1024 * sin0);
    const int x1 = lroundf(1024 * cos1), y1 = lroundf(1024 * sin1);
    const int r_in = 2 * r - width, r_out = 2 * r + width;
    const int half = r + width / 2 + 1;

    for (int y = -half; y < half; y++) {
        for (int x = -half; x < half; x++) {
            const int dx = 2 * x + 1, dy = 2 * y + 1;
            const int d2 = dx * dx + dy * dy;
            if (d2 < r_in * r_in || d2 > r_out * r_out) continue;

            // Less than half a turn after the start / before the end
            const bool after_start = x0 * dy - y0 * dx >= 0;
            const bool before_end = dx * y1 - dy * x1 >= 0;
            if (sweep <= 180 ? (after_start && before_end) : (after_start || before_end)) {
                set_pixel(c, cx + x, cy + y, color);
            }
        }
    }

    // Round ends: lines of length 0
    gfx_line(c, cx + r * cos0, cy + r * sin0, cx + r * cos0, cy + r * sin0, width, color);
    gfx_line(c, cx + r * cos1, cy + r * sin1, cx + r * cos1, cy + r * sin1, width, color);
}

void gfx_bitmap(const gfx_canvas_t *c, int x, int y, int w, int h, const uint8_t *bits, gfx_color_t color)
{
    const int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (bits[j * stride + i / 8] & (0x80 >> (i % 8))) set_pixel(c, x + i, y + j, color);
        }
    }
}

// Reads one character and moves the pointer after it. Up to 3 bytes: all of the characters we use.
static uint16_t next_utf8(const char **text)
{
    const uint8_t *s = (const uint8_t *)*text;
    int len = 1;
    uint16_t code = s[0];

    if ((s[0] & 0xE0) == 0xC0 && s[1]) {
        code = (s[0] & 0x1F) << 6 | (s[1] & 0x3F);
        len = 2;
    } else if ((s[0] & 0xF0) == 0xE0 && s[1] && s[2]) {
        code = (s[0] & 0x0F) << 12 | (s[1] & 0x3F) << 6 | (s[2] & 0x3F);
        len = 3;
    }
    *text += len;
    return code;
}

// c = NULL: only computes where the text ends
int gfx_text(const gfx_canvas_t *c, int x, int baseline, const gfx_font_t *font, gfx_color_t color, const char *text)
{
    while (*text) {
        const uint16_t code = next_utf8(&text);
        for (int i = 0; i < font->n_glyphs; i++) {
            const gfx_glyph_t *g = &font->glyphs[i];
            if (g->code != code) continue;
            if (c != NULL) gfx_bitmap(c, x + g->dx, baseline + g->dy, g->w, g->h, font->bits + g->offset, color);
            x += g->advance;
            break;
        }
    }
    return x;
}

int gfx_text_width(const gfx_font_t *font, const char *text)
{
    return gfx_text(NULL, 0, 0, font, GFX_BLACK, text);
}
