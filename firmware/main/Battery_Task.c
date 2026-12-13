#include "Battery_Task.h"

#include "esp_check.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"

#include "board.h"
#include "max17048.h"
#include "power.h"

static const char *TAG = "Battery";

static TaskHandle_t s_task;
static volatile float s_soc_pct = -1;

// TODO timer to cut battery charge in case of problems. Should be armed depending of current state of charge (because it's possible to unplug/replug charger)
// 3000 mAh, charger is capping 1A
// TODO: configure fully the MAX (depending on max application current possible)

static void Battery_SocPollingTimerCb(void *arg)
{
    xTaskNotify(s_task, BATT_DO_SOC_MEAS, eSetBits);
}

static void Battery_Signal_FromISR(uint32_t signal)
{
    BaseType_t woken = pdFALSE;
    xTaskNotifyFromISR(s_task, signal, eSetBits, &woken);
    portYIELD_FROM_ISR(woken);
}

static void Battery_PowerEventCb(void)
{
    Battery_Signal_FromISR(BATT_POWER_EVT);
}

// Only level interrupts can wake the chip from light sleep. They keep firing while the
// level is present, so mask the pin here; the task re-arms it with Battery_RearmAlrtPin().
static void Battery_AlrtIsr(void *arg)
{
    gpio_intr_disable(PIN_BATT_ALRT);
    Battery_Signal_FromISR(BATT_ALRT_IND);
}

// Waits for the opposite of the current level, so that a pin that stays low neither
// floods us with interrupts nor prevents light sleep.
static void Battery_RearmAlrtPin(void)
{
    bool asserted = gpio_get_level(PIN_BATT_ALRT) == 0;
    ESP_ERROR_CHECK(gpio_wakeup_enable(PIN_BATT_ALRT, asserted ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL));
    ESP_ERROR_CHECK(gpio_intr_enable(PIN_BATT_ALRT));
}

static esp_err_t Battery_InitAlrtInterrupt(void)
{
    // Open-drain, external pull-up
    gpio_config_t in = {
        .pin_bit_mask = 1ULL << PIN_BATT_ALRT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&in), TAG, "ALRT config");

    // ESP_ERR_INVALID_STATE: already installed by another module
    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    // Armed on low level: an alert that is already asserted at boot is reported too.
    ESP_RETURN_ON_ERROR(gpio_wakeup_enable(PIN_BATT_ALRT, GPIO_INTR_LOW_LEVEL), TAG, "ALRT wakeup");
    ESP_RETURN_ON_ERROR(esp_sleep_enable_gpio_wakeup(), TAG, "GPIO wakeup");

    // Also enables the interrupt of the pin
    return gpio_isr_handler_add(PIN_BATT_ALRT, Battery_AlrtIsr, NULL);
}

static esp_err_t Battery_InitSocPollingTimer(void)
{
    const esp_timer_create_args_t args = {
        .callback = Battery_SocPollingTimerCb,
        .name = "soc_polling_tim",
        .skip_unhandled_events = BATT_SOC_POLLING_SKIP_UNHANDLED_EVENTS,
    };
    esp_timer_handle_t soc_polling_tim;
    ESP_RETURN_ON_ERROR(esp_timer_create(&args, &soc_polling_tim), TAG, "create timer");
    return esp_timer_start_periodic(soc_polling_tim, BATT_SOC_POLLING_PERIOD_MS * 1000ULL);
}

static void Battery_ConfigureGauge(void)
{
    const max17048_config_t cfg = {
        .valrt_min_mv = BATT_VALRT_MIN_MV,
        .valrt_max_mv = BATT_VALRT_MAX_MV,
        .vreset_mv = BATT_VRESET_MV,
        .soc_low_pct = BATT_SOC_LOW_PCT,
    };
    bool was_reset;
    esp_err_t err = max17048_configure(&cfg, &was_reset);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "MAX17048 configuration failed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "MAX17048 configured%s", was_reset ? " (was reset)" : "");
    }
}


static void Battery_Shutdown(const char *reason)
{
    if (power_usb_connected()) return;
    ESP_LOGW(TAG, "%s: shutting down", reason);
    // An asserted ALRT would sink current through its pull-up during the whole sleep
    esp_err_t err = max17048_disarm_alerts();
    if (err != ESP_OK) ESP_LOGE(TAG, "disarming alerts failed: %s, sleeping anyway", esp_err_to_name(err));
    power_deep_sleep();
}

static bool Battery_MeasureSoc(void)
{
    max17048_data_t d;
    esp_err_t err = max17048_read(&d);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "MAX17048 read failed: %s", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(TAG, "%.3f V, SoC %.1f %%, rate %+.1f %%/h", d.vcell_v, d.soc_pct, d.crate_pct_per_h);
    s_soc_pct = d.soc_pct;
    return true;
}

static void Battery_CheckSoc(void)
{
    if (s_soc_pct < BATT_SHUTDOWN_SOC_PCT) Battery_Shutdown("low SoC");
}

// Prints the cause and releases the ALRT pin.
// The gauge alerts for as long as VCELL is out of range, so a voltage alert is disabled
// before clearing it, until BATT_REARM_ALERTS. The low SoC alert only triggers when
// crossing the threshold downwards, so it stays enabled.
static void Battery_HandleAlert(void)
{
    max17048_data_t d;
    esp_err_t err = max17048_read(&d);
    bool low_voltage = err == ESP_OK && (d.status & MAX17048_STATUS_VL);
    if (err == ESP_OK) {
        if (low_voltage) ESP_LOGW(TAG, "alert: low voltage (%.3f V)", d.vcell_v);
        if (d.status & MAX17048_STATUS_VH) {
            ESP_LOGW(TAG, "alert: high voltage (%.3f V)", d.vcell_v);
            power_force_charge_end();
        }
        if (d.status & MAX17048_STATUS_HD) ESP_LOGW(TAG, "alert: low SoC (%.1f %%)", d.soc_pct);
        err = max17048_disable_voltage_alerts(d.status);
    }
    if (err == ESP_OK) err = max17048_clear_alerts(d.status);
    if (err != ESP_OK) ESP_LOGE(TAG, "alert handling failed: %s", esp_err_to_name(err));
    if (low_voltage) Battery_Shutdown("low voltage");
}

static void Battery_RearmAlerts(void)
{
    esp_err_t err = max17048_set_voltage_alerts(BATT_VALRT_MIN_MV, BATT_VALRT_MAX_MV);
    if (err != ESP_OK) ESP_LOGE(TAG, "re-arming alerts failed: %s", esp_err_to_name(err));
}

bool Battery_GetLatest(battery_data_t *data)
{
    data->soc_pct = s_soc_pct;
    data->charging = power_is_charging();
    return data->soc_pct >= 0;
}

void Battery_Task(void *arg)
{
    i2c_master_bus_handle_t bus = arg;
    s_task = xTaskGetCurrentTaskHandle();

    ESP_ERROR_CHECK(power_enable_events(Battery_PowerEventCb));
    power_handle_event();

    uint16_t version;
    esp_err_t err = max17048_init(bus, &version);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "MAX17048 init failed: %s", esp_err_to_name(err));
    } else {
        Battery_ConfigureGauge();
        ESP_ERROR_CHECK(Battery_InitAlrtInterrupt());
        ESP_ERROR_CHECK(Battery_InitSocPollingTimer());
        Battery_MeasureSoc();
    }

    while (true) {
        uint32_t signals;
        xTaskNotifyWait(0, UINT32_MAX, &signals, portMAX_DELAY);

        if (signals & BATT_POWER_EVT) {
            power_handle_event();
            // A high voltage alert disabled itself and forced the charge end until unplug:
            // re-arm it for the next charge. Not charging, so VCELL is back below the threshold.
            if (err == ESP_OK && !power_usb_connected()) {
                esp_err_t e = max17048_set_high_voltage_alert(BATT_VALRT_MAX_MV);
                if (e != ESP_OK) ESP_LOGE(TAG, "re-arming high voltage alert failed: %s", esp_err_to_name(e));
            }
        }
        if (signals & BATT_DO_SOC_MEAS) {
            if (Battery_MeasureSoc()) Battery_CheckSoc();
        }
        if (signals & BATT_REARM_ALERTS) {
            Battery_RearmAlerts();
        }
        if (signals & BATT_ALRT_IND) {
            Battery_RearmAlrtPin();
        }
        // Checks the pin, not the signal: if I2C failed, this retries at the next wake-up
        if (err == ESP_OK && gpio_get_level(PIN_BATT_ALRT) == 0) {
            Battery_HandleAlert();
        }
    }
}
