#include "ui_model.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define NO_VALUE  "—"

#define N_BANDS   7

// IAQ bands of Bosch. Band i goes from s_band_edges[i] (excluded) to s_band_edges[i + 1].
static const int s_band_edges[N_BANDS + 1] = {0, 50, 100, 150, 200, 250, 350, 500};
static const char *const s_band_names[N_BANDS] = {
    "Excellent", "Good", "Lightly polluted", "Moderately polluted",
    "Heavily polluted", "Severely polluted", "Extremely polluted",
};

static ui_input_t s_shown;      // measurements on the screen. Starts at 0, which is far from any real one.
static ui_view_t s_view;

static ui_sample_t s_history[UI_HISTORY_LEN];  // ring buffer
static uint16_t s_history_count;               // How many samples accumulated (caps to UI_HISTORY_LEN)
static uint16_t s_history_next;                // index of the next write, so of the oldest sample once full
static uint32_t s_history_due_s;

static void history_update(const ui_input_t *in, uint32_t now_s)
{
    if (now_s < s_history_due_s) return;
    s_history_due_s += UI_HISTORY_PERIOD_S;

    s_history[s_history_next] = (ui_sample_t){
        .iaq = in->air_ok ? lroundf(in->iaq) : UI_NO_IAQ,
        .temp_c10 = in->temp_ok ? lroundf(in->temp_c * 10) : UI_NO_TEMP,
        .hum_pct = in->air_ok ? lroundf(in->hum_pct) : UI_NO_HUM,
    };
    s_history_next = (s_history_next + 1) % UI_HISTORY_LEN;
    if (s_history_count < UI_HISTORY_LEN) s_history_count++;
}

static bool moved(float value, float shown, float step)
{
    return fabsf(value - shown) >= step;
}

static bool needs_redraw(const ui_input_t *in)
{
    if (in->air_ok != s_shown.air_ok || in->temp_ok != s_shown.temp_ok || in->battery_ok != s_shown.battery_ok) return true;

    if (in->air_ok && (in->accuracy != s_shown.accuracy
                       || moved(in->iaq, s_shown.iaq, UI_IAQ_STEP)
                       || moved(in->co2_ppm, s_shown.co2_ppm, UI_CO2_STEP_PPM)
                       || moved(in->hum_pct, s_shown.hum_pct, UI_HUM_STEP_PCT))) return true;

    if (in->temp_ok && moved(in->temp_c, s_shown.temp_c, UI_TEMP_STEP_C)) return true;

    const float battery_step = in->battery_pct <= UI_BATTERY_LOW_PCT ? UI_BATTERY_LOW_STEP_PCT : UI_BATTERY_STEP_PCT;
    if (in->battery_ok && moved(in->battery_pct, s_shown.battery_pct, battery_step)) return true;

    return in->charging != s_shown.charging;
}

static void set_text(ui_text_t *t, const char *str, bool red)
{
    snprintf(t->str, sizeof(t->str), "%s", str);
    t->red = red;
}

static void set_number(ui_text_t *t, int value, const char *unit, bool red)
{
    snprintf(t->str, sizeof(t->str), "%d%s", value, unit);
    t->red = red;
}

// Colours and names come from the rounded values, so that they always match the numbers on the screen
static void build_view(const ui_input_t *in, ui_view_t *v)
{
    *v = (ui_view_t){0};

    if (in->air_ok) {
        static const char *const accuracy_names[] = {"Run-in", "Low", "Medium", "High"};
        const int iaq = lroundf(in->iaq);
        const int co2 = lroundf(in->co2_ppm);
        const int accuracy = in->accuracy <= 3 ? in->accuracy : 3;
        const bool iaq_red = iaq > UI_IAQ_RED;

        int band = 0;
        while (band < N_BANDS - 1 && iaq > s_band_edges[band + 1]) band++;
        const int low = s_band_edges[band], high = s_band_edges[band + 1];

        set_number(&v->iaq, iaq, "", false);
        // Each band takes the same length of the gauge
        v->gauge = fminf((band + (float)(iaq - low) / (high - low)) / N_BANDS, 1);
        v->gauge_red = iaq_red;
        if (accuracy == 0) set_text(&v->rating, "Calibrating…", true);
        else               set_text(&v->rating, s_band_names[band], iaq_red);

        set_number(&v->co2, co2, "", co2 > UI_CO2_RED_PPM);
        set_number(&v->hum, lroundf(in->hum_pct), "", false);

        set_text(&v->accuracy, accuracy_names[accuracy], accuracy <= 1);
        v->accuracy_dots = accuracy;
    } else {
        set_text(&v->iaq, NO_VALUE, false);
        set_text(&v->rating, "Sensor error", true);
        set_text(&v->co2, NO_VALUE, false);
        set_text(&v->hum, NO_VALUE, false);
        set_text(&v->accuracy, NO_VALUE, false);
    }

    if (in->temp_ok) {
        const int t = lroundf(in->temp_c * 10);
        snprintf(v->temp.str, sizeof(v->temp.str), "%s%d.%d", t < 0 ? "−" : "", abs(t) / 10, abs(t) % 10);
    } else {
        set_text(&v->temp, NO_VALUE, false);
    }

    if (in->battery_ok) {
        int pct = lroundf(in->battery_pct);
        pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;  // the gauge can read a bit more than 100 %
        set_number(&v->battery, pct, "%", pct <= UI_BATTERY_LOW_PCT);
        v->battery_pct = pct;
    } else {
        set_text(&v->battery, NO_VALUE, false);
    }
    v->charging = in->charging;
}

bool ui_model_update(const ui_input_t *in, uint32_t now_s)
{
    history_update(in, now_s);

    if (!needs_redraw(in)) return false;

    // A redraw costs the same for one value or for all of them: show the latest of each
    s_shown = *in;
    build_view(&s_shown, &s_view);
    return true;
}

const ui_view_t *ui_model_view(void)
{
    return &s_view;
}

uint16_t ui_model_history_count(void)
{
    return s_history_count;
}

ui_sample_t ui_model_history(uint16_t i)
{
    const uint16_t oldest = s_history_count < UI_HISTORY_LEN ? 0 : s_history_next;
    return s_history[(oldest + i) % UI_HISTORY_LEN];
}
