# Air quality station – display spec

Dec 13, 2026 · @Théo

## Overview

The display module turns one display state struct into two 1-bit buffers, black and red. It then passes them to the existing draw library. It runs on an ESP32-C6 under ESP-IDF; sensor and battery logic stay outside it.

- Panel: 400×300 px, black/white/red, full refresh only (about 10 s).
- Buffers: 400 × 300 / 8 = 15,000 bytes each, 30,000 bytes total. Allocate them statically once; the C6 has 512 KB of SRAM.
- Colour of a pixel: red bit set → red; else black bit set → black; else white. When drawing red, also clear the black bit, so the two buffers never disagree.
- One render function per screen: `render_now(state, black, red)` and `render_history(state, black, red)`. Each clears both buffers and draws the whole screen; there are no partial updates.
- Reference for every pixel: the [dashboard design](https://claude.ai/artifact/SKhu8g9Ukni27KZUgKwCbn). Coordinates below are read from it and may be off by 1 px.

## Inputs

The render functions read one struct and nothing else. Your sensor and battery tasks fill it; the display task takes a copy under a mutex before rendering.

```c
typedef enum { ACC_RUN_IN, ACC_LOW, ACC_MEDIUM, ACC_HIGH } accuracy_t;
typedef enum { TAB_NOW, TAB_HISTORY } tab_t;

typedef struct {
    tab_t      tab;

    /* current values */
    uint16_t   iaq;            /* 0..500 */
    uint16_t   co2eq_ppm;
    int16_t    temp_c10;       /* 0.1 °C, e.g. 211 = 21.1 °C */
    uint8_t    rh_pct;
    accuracy_t accuracy;
    bool       sensor_ok;

    /* battery (from battery task events) */
    uint8_t    battery_pct;
    bool       charging;

    /* times in seconds */
    uint32_t   uptime_s;            /* since boot */
    uint32_t   since_charge_s;      /* since last charge stop; UINT32_MAX = no charge since boot */
    uint32_t   last_charge_dur_s;   /* duration of last finished charge; UINT32_MAX = none */
    uint32_t   charging_for_s;      /* valid while charging */

    /* 24 h history: 288 samples, oldest first, last = now */
    const uint16_t *hist_iaq;       /* 0xFFFF = no sample */
    const int16_t  *hist_temp_c10;
    const uint8_t  *hist_rh;
    uint16_t        hist_count;     /* 0..288 valid samples */
} display_state_t;
```

Uptime comes from `esp_timer_get_time()`. The three charge times come from the timestamps of your battery task's charge start and stop events.

## When to redraw

The display task redraws the current tab on four events and ignores everything else.

| Event | Action |
| --- | --- |
| New sensor sample | Redraw current tab |
| Button press | Toggle `tab`, redraw at once (no auto switch back) |
| Charge start / charge stop | Redraw current tab (bolt icon and Tab 2 stats change) |
| Battery % readout | No redraw; the new % shows on the next redraw |

While a refresh is running (about 10 s), keep only the latest pending request and run it once the panel is free. Two button presses during one refresh therefore cancel out.

## Tab 1 layout

Tab 1 has a 12 px margin all round and three bands: header (y 12–40), content (y 50–252) and footer (y 262–288). Positions are x, y of the top-left corner unless noted.

| Element | Position (px) | Details |
| --- | --- | --- |
| Tab switch | 12, 12, 110 × 28 | Rounded rect r 14, 2 px border. Active pill inset 2 px, 20 px high, r 10, filled black, white text. Labels "Now" / "24h", 13 px |
| Battery icon | 360, 19, 28 × 14 | Body 22 × 12 r 3.5, 2 px border; nub 3 × 5 on the right; fill 7 px high, 0–17 px wide by % |
| Battery % | right edge x 354, centre y 26 | 13 px; charging bolt 10 × 15 drawn 6 px left of the text |
| IAQ gauge | centre 98, 151; r 74 | 270° arc from 135° to 405° clockwise (screen angles, y down), gap at the bottom. Track 2 px; value arc 13 px with round caps, length = 270° × gauge fraction |
| 150 tick | 76, 89 → 72, 77 | Red line, 3 px, round caps, drawn before the value arc |
| "IAQ" label | centre x 98, top y 105 | 13 px |
| IAQ number | centre x 98, top y 117, 72 px line | 64 px |
| Rating pill | centre x 98, top y 213, 22 px high | r 11, 11 px side padding, white 13 px text on black or red |
| Temperature card | 200, 50, 188 × 96 | r 16, 2 px border. Icon at 214, 61 (14 × 16); label at x 234; value 46 px, baseline ≈ y 128; unit 18 px, 3 px after the value |
| Humidity card | 200, 156, 188 × 96 | Same as temperature, 106 px lower (value baseline ≈ y 234) |
| Accuracy chip | 12, 262, auto × 26 | r 13, 2 px border. "Accuracy" 11 px, then 3 dots 8 × 8 (3 px apart), then state name 13 px |
| CO₂eq | right edge x 388, baseline ≈ y 281 | "CO₂eq est." 11 px, value 18 px, "ppm" 11 px |

Gauge fraction: find the IAQ band i (0–6) and the position f inside it (0–1); fraction = (i + f) / 7. Band edges: 0, 50, 100, 150, 200, 250, 350, 500.

## Tab 2 layout

Tab 2 stacks a header, a stats row, three plot rows and an axis row. It uses the full width with no outer margin.

| Band | y (px) | Content |
| --- | --- | --- |
| Header | 0–26 | Tab switch at 6, 1 (24 px high, r 12, "24h" active); battery icon and % right-aligned to x 394; 2 px line at y 24 |
| Stats row | 26–44 | Starts at x 8, items 14 px apart, baseline ≈ y 38; 2 px line at y 42 |
| IAQ row | 44–124 | Plot top y 50 |
| Temperature row | 124–204 | Plot top y 130 |
| Humidity row | 204–284 | Plot top y 210 |
| Time axis | 284–300 | 11 px labels, baseline y 296 |

Each plot row ends with a 2 px line at its bottom.

Stats row content:

- Not charging: "Uptime **12d 4h**" · "Since charge **3d 2h**" · "Last charge took **2h 15m**"
- Charging: "Uptime **12d 4h**" · "Charging for **0h 42m**"
- Labels in Bold 11 px, values in ExtraBold 13 px.

Inside each plot row:

- Left column at x 8: name 13 px (top + 5), current value 24 px, then "min …" and "max …" at 11 px. All black.
- Plot area: x 88–375, 64 px high. Sample i goes in column x = 88 + i. With fewer than 288 samples, they end at x 375 and the left stays blank.
- Axes: 2 px vertical line at x 88 and 2 px horizontal line at the plot bottom. No grid lines.
- Data line: 2 px, black, joining neighbouring columns. Skip the segment around a 0xFFFF sample.
- Pixel row: y = top + 64 − round(64 × (v − min) / (max − min)), clamped to the plot.
- Scale labels at x 378, 11 px: max at the top, middle value, min at the bottom.

| Plot | Range | Middle label | Extra |
| --- | --- | --- | --- |
| IAQ | 0–500 | 150 (red) | Red dashed line at 150 (y = top + 45), 2 px, 4 on / 3 off. Line segments above it drawn red |
| Temperature | 16–24 °C | 20° | – |
| Humidity | 20–70 % | 45% | – |

Time axis labels: "−24 h" left-aligned at x 88, "−18 h" centred at 160, "−12 h" at 232, "−6 h" at 304, "now" right-aligned at 376.

## Formatting and red

Red means "look at this" and is used for these cases only:

| Condition | Red element |
| --- | --- |
| IAQ > 150 | Gauge value arc, rating pill |
| Accuracy = run-in | Rating pill (text "Calibrating…"), accuracy chip |
| Accuracy = low | Accuracy chip (border, dots, text) |
| CO₂eq > 1500 ppm | CO₂eq text in the footer |
| Battery ≤ 15 % | Battery % and icon fill (both tabs) |
| Always | 150 tick on the gauge; 150 line, label and IAQ line above it on Tab 2 |
| Sensor error (`sensor_ok` false) | Rating pill with text "Sensor error" |

Number formats:

| Value | Format | Example |
| --- | --- | --- |
| IAQ | integer | 87 |
| Temperature | 1 decimal | 21.1 |
| Humidity | integer | 43 |
| CO₂eq | integer | 640 |
| Battery | integer + % | 78% |
| Durations under 1 h | `<m>m` | 42m |
| Durations under 24 h | `<h>h <m>m` | 2h 15m |
| Durations of 24 h or more | `<d>d <h>h` | 12d 4h |
| No value (UINT32\_MAX) | em dash | — |

Rating text by IAQ band: Excellent, Good, Lightly polluted, Moderately polluted, Heavily polluted, Severely polluted, Extremely polluted. Accuracy names: Run-in, Low, Medium, High, with 0, 1, 2, 3 dots filled.

## Fonts and primitives

Both screens need 6 bitmap fonts, all Nunito, and 9 drawing primitives, all 1-bit with no antialiasing. Convert the fonts to 1 bpp with a font converter (for example `lv_font_conv` or Adafruit `fontconvert`). Include only the glyphs listed below, so they fit in flash.

| Font | Glyphs | Used for |
| --- | --- | --- |
| Nunito Black 64 px | 0–9 | IAQ number |
| Nunito Black 46 px | 0–9 . − | Temperature and humidity values (Tab 1) |
| Nunito Black 24 px | 0–9 . − ° % | Current values (Tab 2) |
| Nunito Black 18 px | 0–9 ° C % | CO₂eq value, units in the Tab 1 cards |
| Nunito ExtraBold 13 px | ASCII + … | Tab labels, battery %, IAQ label, rating, card labels, accuracy state, Tab 2 plot names, stats values |
| Nunito Bold 11 px | ASCII + ₂ ° − — | Accuracy and CO₂eq labels, "ppm", stats labels, min/max, scale and time-axis labels |

Primitives, each taking a colour (black or red):

1. Filled rectangle and 1–2 px horizontal / vertical lines
2. Dashed horizontal line (on/off lengths)
3. Rounded rectangle, outline (2 px) and filled
4. Filled circle (dots, round caps)
5. Thick line with round caps (gauge tick, plot line)
6. Thick arc between two angles with round caps (gauge)
7. Polyline over one column per sample, with gaps (plots)
8. Text with left / centre / right alignment on a given baseline
9. Small icons as 1-bit bitmaps: bolt, thermometer, droplet

The design uses a few 1.5 px strokes. Draw those at 2 px: the panel has no half pixels.

## Open questions

- [ ] Buffer format your library expects: bit order (MSB = leftmost pixel?), polarity (1 = white or 1 = ink?), row stride, rotation
- [ ] At the 10 % cutoff: keep the last screen on the panel, or draw a "Battery empty – please charge" screen before shutting down?
