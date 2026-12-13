#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Task parameters
#define DISPLAY_TASK_STACK_SIZE     4096
#define DISPLAY_TASK_PRIORITY       2

// Time between two looks at the measurements, so the display never refreshes more often.
// What counts as a change is set in ui_model.h.
#define DISPLAY_PERIOD_S            60

// 1: refresh in 10 s, darker red
// 0: refresh in 20 s, best red
#define DISPLAY_FAST_REFRESH        1

// Wait before the first screen, for each sensor to have a first measurement
#define DISPLAY_START_DELAY_MS      8000

// The air sensor is in error without a new result for this long.
// Longer than two BSEC periods, also at its slowest rate (one result every 300 s).
#define DISPLAY_SENSOR_TIMEOUT_S    660

// Measurements -> ui_model (what to show, and is it worth a refresh) -> ui_layout (draws it) -> display
void Display_Task(void *arg);
