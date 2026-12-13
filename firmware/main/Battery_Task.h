#pragma once

#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Task parameters
#define BATT_TASK_STACK_SIZE        4096
#define BATT_TASK_PRIORITY          1

// SoC polling timer
#define BATT_SOC_POLLING_PERIOD_MS  (1000u * 60u)
#define BATT_SOC_POLLING_SKIP_UNHANDLED_EVENTS  false

#define BATT_SHUTDOWN_SOC_PCT       10

// MAX17048 thresholds, written on each boot
#define BATT_VALRT_MIN_MV           3300  // undervoltage alert, 20 mV steps
#define BATT_VALRT_MAX_MV           4250  // overvoltage alert, 20 mV steps: rounded down to 4240
#define BATT_VRESET_MV              3000  // battery removal detection, 40 mV steps
#define BATT_SOC_LOW_PCT            1     // low SoC alert, 1 to 32 %

// Signals (task notification bits)
#define BATT_DO_SOC_MEAS            (1UL << 0)
#define BATT_ALRT_IND               (1UL << 1)  // ALRT pin changed
#define BATT_POWER_EVT              (1UL << 2)  // USB_CONN or CHRG_END_IND_N changed (from power.c)
#define BATT_REARM_ALERTS           (1UL << 3)  // re-enable the voltage alerts, not sent by anything yet

typedef struct {
    float soc_pct;
    bool charging;
} battery_data_t;

// Copies the latest state, without waiting. Can be called from any task.
// Returns false if the battery gauge has not been read yet.
bool Battery_GetLatest(battery_data_t *data);

// arg: i2c_master_bus_handle_t of the initialized bus.
// power_init() must have run before the task starts. The task also runs the charge
// path events of power.c, even if the gauge does not answer.
void Battery_Task(void *arg);
