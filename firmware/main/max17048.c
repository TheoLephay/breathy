#include "max17048.h"
#include "board.h"

#define REG_VCELL   0x02  // 78.125 uV/LSB
#define REG_SOC     0x04  // 1/256 %/LSB
#define REG_VERSION 0x08
#define REG_CONFIG  0x0C
#define REG_VALRT   0x14  // MIN<15:8>, MAX<7:0>, 20 mV/LSB
#define REG_CRATE   0x16  // 0.208 %/h/LSB, signed
#define REG_VRESET  0x18  // VRESET<15:9> 40 mV/LSB, Dis<8>, ID<7:0> read-only
#define REG_STATUS  0x1A

#define CONFIG_ALRT 0x0020
#define CONFIG_ATHD 0x001F  // low SOC threshold = (32 - ATHD) %
#define VALRT_MIN   0xFF00  // all 0: never alerts
#define VALRT_MAX   0x00FF  // all 1 (5.1 V): never alerts
#define VRESET_MASK 0xFE00

static i2c_master_dev_handle_t s_dev;

static esp_err_t read16(uint8_t reg, uint16_t *val)
{
    uint8_t buf[2];
    esp_err_t err = i2c_master_transmit_receive(s_dev, &reg, 1, buf, 2, 50);
    if (err == ESP_OK) {
        *val = ((uint16_t)buf[0] << 8) | buf[1];  // big-endian
    }
    return err;
}

static esp_err_t write16(uint8_t reg, uint16_t val)
{
    uint8_t buf[3] = {reg, val >> 8, val & 0xFF};
    return i2c_master_transmit(s_dev, buf, sizeof buf, 50);
}

static esp_err_t clear_bits(uint8_t reg, uint16_t bits)
{
    uint16_t val;
    esp_err_t err = read16(reg, &val);
    if (err != ESP_OK) return err;
    return write16(reg, val & ~bits);
}

esp_err_t max17048_init(i2c_master_bus_handle_t bus, uint16_t *version)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_MAX17048,
        .scl_speed_hz = 100000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &s_dev);
    if (err != ESP_OK) {
        return err;
    }
    return read16(REG_VERSION, version);
}

esp_err_t max17048_read(max17048_data_t *d)
{
    uint16_t raw;
    esp_err_t err;

    if ((err = read16(REG_VCELL, &raw)) != ESP_OK) return err;
    d->vcell_v = raw * 78.125e-6f;
    if ((err = read16(REG_SOC, &raw)) != ESP_OK) return err;
    d->soc_pct = raw / 256.0f;
    if ((err = read16(REG_CRATE, &raw)) != ESP_OK) return err;
    d->crate_pct_per_h = (int16_t)raw * 0.208f;
    if ((err = read16(REG_STATUS, &d->status)) != ESP_OK) return err;
    return read16(REG_VERSION, &d->version);
}

esp_err_t max17048_set_voltage_alerts(uint16_t min_mv, uint16_t max_mv)
{
    return write16(REG_VALRT, ((min_mv / 20) << 8) | (max_mv / 20));
}

esp_err_t max17048_set_high_voltage_alert(uint16_t max_mv)
{
    uint16_t val;
    esp_err_t err = read16(REG_VALRT, &val);
    if (err != ESP_OK) return err;
    return write16(REG_VALRT, (val & ~VALRT_MAX) | (max_mv / 20));
}

esp_err_t max17048_disable_voltage_alerts(uint16_t alerts)
{
    uint16_t val;
    esp_err_t err = read16(REG_VALRT, &val);
    if (err != ESP_OK) return err;
    if (alerts & MAX17048_STATUS_VL) val &= ~VALRT_MIN;
    if (alerts & MAX17048_STATUS_VH) val |= VALRT_MAX;
    return write16(REG_VALRT, val);
}

static esp_err_t set_soc_low_alert(uint8_t pct)
{
    uint16_t val;
    esp_err_t err = read16(REG_CONFIG, &val);
    if (err != ESP_OK) return err;
    return write16(REG_CONFIG, (val & ~CONFIG_ATHD) | ((32 - pct) & CONFIG_ATHD));
}

esp_err_t max17048_configure(const max17048_config_t *cfg, bool *was_reset)
{
    uint16_t val;
    esp_err_t err;

    if ((err = read16(REG_STATUS, &val)) != ESP_OK) return err;
    *was_reset = val & MAX17048_STATUS_RI;

    if ((err = max17048_set_voltage_alerts(cfg->valrt_min_mv, cfg->valrt_max_mv)) != ESP_OK) return err;
    if ((err = set_soc_low_alert(cfg->soc_low_pct)) != ESP_OK) return err;

    if ((err = read16(REG_VRESET, &val)) != ESP_OK) return err;
    val = (val & ~VRESET_MASK) | ((cfg->vreset_mv / 40) << 9);
    if ((err = write16(REG_VRESET, val)) != ESP_OK) return err;

    if (!*was_reset) return ESP_OK;
    return clear_bits(REG_STATUS, MAX17048_STATUS_RI);
}

esp_err_t max17048_disarm_alerts(void)
{
    esp_err_t err = write16(REG_VALRT, VALRT_MAX);  // MIN 0 V, MAX 5.1 V
    // The SOC alert cannot be disabled: lowest threshold
    if (err == ESP_OK) err = set_soc_low_alert(1);
    if (err == ESP_OK) err = max17048_clear_alerts(MAX17048_STATUS_ALERTS);
    return err;
}

esp_err_t max17048_clear_alerts(uint16_t alerts)
{
    esp_err_t err = clear_bits(REG_STATUS, alerts & MAX17048_STATUS_ALERTS);
    if (err != ESP_OK) return err;
    return clear_bits(REG_CONFIG, CONFIG_ALRT);
}
