#pragma once

#include <stdbool.h>
#include "driver/i2c_master.h"

typedef struct {
    float vcell_v;
    float soc_pct;
    float crate_pct_per_h;
    uint16_t status;
    uint16_t version;
} max17048_data_t;

// STATUS register bits
#define MAX17048_STATUS_RI  0x0100  // reset indicator: IC not configured since power-up
#define MAX17048_STATUS_VH  0x0200  // VCELL above VALRT.MAX
#define MAX17048_STATUS_VL  0x0400  // VCELL below VALRT.MIN
#define MAX17048_STATUS_VR  0x0800  // voltage reset (only if EnVr is set)
#define MAX17048_STATUS_HD  0x1000  // SOC dropped below CONFIG.ATHD
#define MAX17048_STATUS_SC  0x2000  // SOC changed by 1 % (only if CONFIG.ALSC is set)
#define MAX17048_STATUS_ALERTS  (MAX17048_STATUS_VH | MAX17048_STATUS_VL | MAX17048_STATUS_VR | \
                                 MAX17048_STATUS_HD | MAX17048_STATUS_SC)

typedef struct {
    uint16_t valrt_min_mv;  // 20 mV steps, rounded down
    uint16_t valrt_max_mv;  // 20 mV steps, rounded down
    uint16_t vreset_mv;     // 40 mV steps, rounded down
    uint8_t soc_low_pct;    // 1 to 32 %
} max17048_config_t;

esp_err_t max17048_init(i2c_master_bus_handle_t bus, uint16_t *version);
esp_err_t max17048_read(max17048_data_t *d);

// Writes the thresholds, then clears RI. *was_reset tells if RI was set.
esp_err_t max17048_configure(const max17048_config_t *cfg, bool *was_reset);

esp_err_t max17048_disarm_alerts(void);

esp_err_t max17048_set_voltage_alerts(uint16_t min_mv, uint16_t max_mv);
// Sets VALRT.MAX only, VALRT.MIN is kept.
esp_err_t max17048_set_high_voltage_alert(uint16_t max_mv);

// Disables the voltage alerts given as STATUS bits (VL and/or VH), other bits are ignored.
esp_err_t max17048_disable_voltage_alerts(uint16_t alerts);

// Clears the given STATUS alert bits, then CONFIG.ALRT, which releases the ALRT pin.
esp_err_t max17048_clear_alerts(uint16_t alerts);
