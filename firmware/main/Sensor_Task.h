#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Task parameters
#define SENSOR_TASK_STACK_SIZE        8192
#define SENSOR_TASK_PRIORITY          3


// One BSEC result
typedef struct {
    int64_t timestamp_us;   // start of the measurement, same clock as esp_timer_get_time()

    // Climate, compensated for the heat of the sensor
    float temp_c;
    float hum_pct;
    float press_pa;

    // Air quality. Accuracy: 0 = unreliable, 1 = low, 2 = medium, 3 = high
    float iaq;
    float static_iaq;
    float co2_eq_ppm;
    float tvoc_eq_ppb;
    float gas_pct;
    uint8_t iaq_accuracy;
    uint8_t tvoc_accuracy;
    bool stabilized;        // BSEC stabilization status
    bool run_in_done;       // BSEC run-in status

    // Raw
    float raw_temp_c;
    float raw_hum_pct;
    float raw_gas_ohm;
} sensor_data_t;

void Sensor_Task(void *arg);

// Copies the latest result, without waiting. Can be called from any task.
// Returns false if there is none yet.
bool Sensor_GetLatest(sensor_data_t *data);
