#include "i2c_bus.h"
#include "board.h"
#include "esp_log.h"

static const char *TAG = "i2c";

esp_err_t i2c_bus_init(i2c_master_bus_handle_t *bus)
{
    i2c_master_bus_config_t cfg = {
        .i2c_port = -1,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = false,  // external 5.1k
        .flags.allow_pd = true,
    };
    return i2c_new_master_bus(&cfg, bus);
}

int i2c_bus_scan(i2c_master_bus_handle_t bus)
{
    int found = 0;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        if (i2c_master_probe(bus, addr, 20) == ESP_OK) {
            ESP_LOGI(TAG, "  found device at 0x%02X", addr);
            found++;
        }
    }
    ESP_LOGI(TAG, "scan done, %d device(s)", found);
    return found;
}

bool i2c_bus_present(i2c_master_bus_handle_t bus, uint8_t addr)
{
    return i2c_master_probe(bus, addr, 20) == ESP_OK;
}
