#include "hal/usb_serial_jtag_ll.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_sleep.h"

#include "power.h"
#include "board.h"

static const char *TAG = "Power";

static power_event_cb_t s_cb;
static bool s_forced_end;  // set by power_force_charge_end(), cleared on USB unplug
static SemaphoreHandle_t s_critical;  // one token per critical section user

static void usb_phy_pulls_off(void)
{
    // ROM enables USB pulls on boot.
    // Unwanted because it supplies Vbus through the USB ESD diodes.
    usb_serial_jtag_ll_enable_bus_clock(true);
    usb_serial_jtag_ll_phy_enable_pad(false);
    const usb_serial_jtag_pull_override_vals_t off = {
        .dp_pu = false, .dp_pd = false, .dm_pu = false, .dm_pd = false,
    };
    usb_serial_jtag_ll_phy_enable_pull_override(&off);
    gpio_pullup_dis(GPIO_NUM_13);
}

// When CHRG_END_REQ is low, CHRG_END_IND_N is floating/high and allows current
// to flow from Vbat to Vbus: keep it high unless USB is plugged.
static void set_chrg_end_req(bool usb_connected)
{
    gpio_set_level(PIN_CHRG_END_REQ, !usb_connected || s_forced_end);
}

void power_init(void)
{
    // usb_phy_pulls_off();

    // All inputs have external pull-ups / dividers.
    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_USB_CONN) | (1ULL << PIN_CHRG_END_IND_N),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&in);

    gpio_config_t out = {
        .pin_bit_mask = 1ULL << PIN_CHRG_END_REQ,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&out);
    set_chrg_end_req(gpio_get_level(PIN_USB_CONN));
    // Held by power_deep_sleep(). After the level is set, so that the pin does not glitch.
    gpio_hold_dis(PIN_CHRG_END_REQ);

    s_critical = xSemaphoreCreateCounting(POWER_CRITICAL_USERS, POWER_CRITICAL_USERS);
    configASSERT(s_critical);
}

// Only level interrupts can wake the chip from light sleep. They keep firing while the
// level is present, so mask the pin here; power_handle_event() re-arms it.
static void power_isr(void *arg)
{
    gpio_intr_disable((gpio_num_t)(uintptr_t)arg);
    s_cb();
}

// Waits for the opposite of the current level, so that a pin that keeps its level neither
// floods us with interrupts nor prevents light sleep. Returns the current level.
static int rearm_pin(gpio_num_t pin)
{
    int level = gpio_get_level(pin);
    ESP_ERROR_CHECK(gpio_wakeup_enable(pin, level ? GPIO_INTR_LOW_LEVEL : GPIO_INTR_HIGH_LEVEL));
    ESP_ERROR_CHECK(gpio_intr_enable(pin));
    return level;
}

esp_err_t power_enable_events(power_event_cb_t cb)
{
    s_cb = cb;

    // ESP_ERR_INVALID_STATE: already installed by another module
    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    // Placeholder levels: the caller's first power_handle_event() sets the right ones.
    ESP_RETURN_ON_ERROR(gpio_wakeup_enable(PIN_CHRG_END_IND_N, GPIO_INTR_LOW_LEVEL), TAG, "CHRG_END wakeup");
    ESP_RETURN_ON_ERROR(gpio_wakeup_enable(PIN_USB_CONN, GPIO_INTR_LOW_LEVEL), TAG, "USB_CONN wakeup");
    ESP_RETURN_ON_ERROR(esp_sleep_enable_gpio_wakeup(), TAG, "GPIO wakeup");

    // Also enables the interrupt of the pin
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(PIN_USB_CONN, power_isr, (void *)PIN_USB_CONN), TAG, "USB_CONN ISR");
    return gpio_isr_handler_add(PIN_CHRG_END_IND_N, power_isr, (void *)PIN_CHRG_END_IND_N);
}


void power_handle_event(void)
{
    bool usb_now = gpio_get_level(PIN_USB_CONN);
    if (!usb_now) s_forced_end = false;
    set_chrg_end_req(usb_now);
    bool usb = rearm_pin(PIN_USB_CONN);
    bool chrg_end = rearm_pin(PIN_CHRG_END_IND_N) == 0;

    ESP_LOGI(TAG, "%s", !usb ? "on battery (USB unplugged)" : chrg_end ? "charge done" : "charging");
}

void power_force_charge_end(void)
{
    s_forced_end = true;
    set_chrg_end_req(gpio_get_level(PIN_USB_CONN));
    ESP_LOGW(TAG, "charge end forced, until USB is unplugged");
}

bool power_usb_connected(void)
{
    return gpio_get_level(PIN_USB_CONN);
}

bool power_is_charging(void)
{
    return gpio_get_level(PIN_USB_CONN) && gpio_get_level(PIN_CHRG_END_IND_N);
}

void power_critical_enter(void)
{
    xSemaphoreTake(s_critical, portMAX_DELAY);
}

void power_critical_exit(void)
{
    xSemaphoreGive(s_critical);
}

void power_deep_sleep(void)
{
    // Takes every token: running critical sections end, new ones block until the sleep.
    const TickType_t start = xTaskGetTickCount();
    const TickType_t timeout = pdMS_TO_TICKS(POWER_SLEEP_WAIT_MS);
    for (int i = 0; i < POWER_CRITICAL_USERS; i++) {
        TickType_t elapsed = xTaskGetTickCount() - start;
        if (elapsed >= timeout || xSemaphoreTake(s_critical, timeout - elapsed) != pdTRUE) {
            ESP_LOGW(TAG, "critical sections still running, sleeping anyway");
            break;
        }
    }
    ESP_LOGW(TAG, "deep sleep until USB is plugged");

    // High on battery (no back-feed to VBUS), and kept so through the sleep
    set_chrg_end_req(false);
    gpio_hold_en(PIN_CHRG_END_REQ);

    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup_io(1ULL << PIN_USB_CONN, ESP_EXT1_WAKEUP_ANY_HIGH));
    esp_deep_sleep_start();
}
