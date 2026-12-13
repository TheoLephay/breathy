#pragma once

#include <stdbool.h>
#include "esp_err.h"

// Called from an ISR when USB_CONN or CHRG_END_IND_N changes: must be ISR-safe.
// It should make a task call power_handle_event().
typedef void (*power_event_cb_t)(void);

void power_init(void);

// Enables the pin interrupts (and light sleep wake-up on them).
// Call power_handle_event() once afterwards to arm the pins for their current levels.
esp_err_t power_enable_events(power_event_cb_t cb);

// Task context, after cb fired: re-arms the pins, updates CHRG_END_REQ
// (allows charging when USB is plugged, prevents back-feed otherwise) and logs changes.
void power_handle_event(void);

// Stops charging until USB is unplugged (overvoltage protection).
// Call from the same task as power_handle_event().
void power_force_charge_end(void);

bool power_usb_connected(void);

bool power_is_charging(void);

// Critical sections: work that deep sleep must not cut (NVS write, sensor measurement,
// display refresh). At most one per task at a time, never nested.
// POWER_CRITICAL_USERS = number of tasks that use them.
#define POWER_CRITICAL_USERS        2     // sensor, display
#define POWER_SLEEP_WAIT_MS         20000 // max wait for the critical sections before deep sleep
void power_critical_enter(void);
void power_critical_exit(void);

// Waits for the running critical sections to end (blocking new ones forever), up to
// POWER_SLEEP_WAIT_MS, then deep sleeps until USB is plugged. Keeps CHRG_END_REQ high.
// The wake-up is a reset: power_init() releases the pin. Call it only on battery.
void power_deep_sleep(void) __attribute__((noreturn));
