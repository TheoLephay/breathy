#pragma once

#include <stdbool.h>
#include "driver/i2c_master.h"

esp_err_t i2c_bus_init(i2c_master_bus_handle_t *bus);

// Probes every 7-bit address, logs the ones that ACK. Returns the number found.
int i2c_bus_scan(i2c_master_bus_handle_t bus);

bool i2c_bus_present(i2c_master_bus_handle_t bus, uint8_t addr);
