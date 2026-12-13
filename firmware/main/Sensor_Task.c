
#include <stdlib.h>
#include <string.h>
#include "Sensor_Task.h"
#include "bsec_iaq.h"
#include "bme69x.h"
#include "bme69x_defs.h"
#include "bsec_interface.h"
#include "bsec_datatypes.h"
#include "driver/i2c_master.h"
#include "board.h"
#include "power.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"

// TODO add DS18B20 measurements
// decrease DS resolution
// TODO config 28d 300s bsec and erase flash

#define TRANS_TO_MS 2u
#define NUM_USED_OUTPUTS 	UINT8_C(14)

#if BSEC_RATE_LP
#define BSEC_SAMPLE_RATE    BSEC_SAMPLE_RATE_LP    /* 3 s config */
#else
#define BSEC_SAMPLE_RATE    BSEC_SAMPLE_RATE_ULP   /* 300 s config */
#endif

/* From Bosch's bsec_integration.h: tests a bit of bsec_bme_settings_t.process_data */
#define BSEC_CHECK_INPUT(x, shift)  ((x) & (1 << ((shift) - 1)))

/* BSEC_INPUT_HEATSOURCE: extra self-heating of the board [°C], subtracted from compensated temperature.
 * TODO calibrate against the DS18B20. */
#define HEAT_SOURCE_OFFSET_C  0.0f

/* BSEC_INPUT_DISABLE_BASELINE_TRACKER: 0 = IAQ baseline adaptation enabled (normal operation) */
#define BASELINE_TRACKER      0.0f

/* BSEC config and state saved in NVS */
#define BSEC_NVS_NAMESPACE    "bsec"
#define BSEC_NVS_KEY_CONFIG   "config"
#define BSEC_NVS_KEY_STATE    "state"
#define BSEC_SAVE_PERIOD_US   (1000000ll * 300ll)// (INT64_C(3600) * 1000000)  // 1 h

static const char TAG[] = "Sensor";
static TaskHandle_t s_task;

/* Latest result. The lock prevents other tasks from reading it half-written. */
static portMUX_TYPE s_latest_lock = portMUX_INITIALIZER_UNLOCKED;
static sensor_data_t s_latest;
static bool s_latest_valid;

static struct bme69x_dev bme690;
static struct bme69x_conf bme_conf;
static struct bme69x_heatr_conf heatr_conf;
static void *bsec;
static i2c_master_dev_handle_t i2c_device;

/* ~6 KB, kept off the task stack. Shared by the BSEC init and save, both in the sensor task. */
static uint8_t s_work_buffer[BSEC_MAX_WORKBUFFER_SIZE];
static uint8_t s_blob[BSEC_MAX_PROPERTY_BLOB_SIZE];  // config or state (the config is the larger one)

static void log_bsec_status(const char *where, bsec_library_return_t status)
{
    if (status < BSEC_OK)
    {
        ESP_LOGE(TAG, "%s error %d", where, status);
    }
    else if (status > BSEC_OK)
    {
        ESP_LOGW(TAG, "%s warning %d", where, status);
    }
}

void delay_us(uint32_t period, void *intf_ptr)
{
    if (period <= 1000)
    {
        esp_rom_delay_us(period);
    }
    else
    {
        /* Round up and add one tick: vTaskDelay(n) can return up to one tick early,
         * and the driver relies on these being minimum delays. */
        vTaskDelay(pdMS_TO_TICKS((period + 999) / 1000) + 1);
    }
}


BME69X_INTF_RET_TYPE i2c_write(uint8_t reg_addr, const uint8_t *reg_data, uint32_t length, void *intf_ptr)
{
    const size_t meta_sz = 2;
    i2c_master_transmit_multi_buffer_info_t meta_buf[2] = {[0] = {.buffer_size = 1,      .write_buffer = &reg_addr},
                                                           [1] = {.buffer_size = length, .write_buffer = reg_data}};

    esp_err_t ret = i2c_master_multi_buffer_transmit(i2c_device, meta_buf, meta_sz, TRANS_TO_MS);
    return (ret == ESP_OK) ? BME69X_INTF_RET_SUCCESS : BME69X_E_COM_FAIL;
}

BME69X_INTF_RET_TYPE i2c_read(uint8_t reg_addr, uint8_t *reg_data, uint32_t length, void *intf_ptr)
{
    esp_err_t ret = i2c_master_transmit_receive(i2c_device, &reg_addr, 1, reg_data, length, TRANS_TO_MS);
    return (ret == ESP_OK) ? BME69X_INTF_RET_SUCCESS : BME69X_E_COM_FAIL;
}

esp_err_t Sensor_LibInit(i2c_master_bus_handle_t bus)
{

    bme690.delay_us = delay_us;
    bme690.intf = BME69X_I2C_INTF;
    bme690.amb_temp = 21; // TODO ultimately from DS sensor

    bme690.intf_ptr = &i2c_device;
    bme690.write = i2c_write;
    bme690.read = i2c_read;


    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_BME690,
        .scl_speed_hz = 400000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &i2c_device);
    if (err != ESP_OK) return err;


    int8_t ret = bme69x_init(&bme690);
    if (ret != BME69X_OK)
    {
        ESP_LOGE(TAG, "bme69x_init failed: %d", ret);
        return ESP_FAIL;
    }

    /* BSEC does not allocate its own state: the caller owns the instance buffer. */
    size_t inst_size = bsec_get_instance_size();
    bsec = calloc(1, inst_size);
    if (bsec == NULL)
    {
        ESP_LOGE(TAG, "no memory for BSEC instance (%u bytes)", (unsigned)inst_size);
        return ESP_ERR_NO_MEM;
    }

    bsec_library_return_t bret = bsec_init(bsec);
    if (bret != BSEC_OK)
    {
        ESP_LOGE(TAG, "bsec_init failed: %d", bret);
        return ESP_FAIL;
    }

    bsec_version_t version;
    bsec_get_version(bsec, &version);

    ESP_LOGI(TAG, "BSEC Version : %u.%u.%u.%u\r\n",version.major,version.minor,version.major_bugfix,version.minor_bugfix);

    return ESP_OK;
}


/* Loads a blob from NVS into buf. Returns its length, or 0 if there is none. */
static uint32_t nvs_load(const char *key, uint8_t *buf, size_t n_buf)
{
    nvs_handle_t nvs;
    size_t len = n_buf;

    esp_err_t err = nvs_open(BSEC_NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err == ESP_OK)
    {
        err = nvs_get_blob(nvs, key, buf, &len);
        nvs_close(nvs);
    }
    ESP_LOGI(TAG, "load BSEC %s from NVS: %s", key, esp_err_to_name(err));
    return (err == ESP_OK) ? len : 0;
}

/* Saves the current BSEC config and state to NVS */
static void bsec_save(void)
{
    nvs_handle_t nvs;
    uint32_t len = 0;

    esp_err_t err = nvs_open(BSEC_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return;
    }

    bsec_library_return_t ret = bsec_get_configuration(bsec, 0, s_blob, sizeof(s_blob), s_work_buffer, sizeof(s_work_buffer), &len);
    if (ret == BSEC_OK)
    {
        err = nvs_set_blob(nvs, BSEC_NVS_KEY_CONFIG, s_blob, len);
    }
    ESP_LOGI(TAG, "save BSEC config: bsec %d, nvs %s", ret, esp_err_to_name(err));

    ret = bsec_get_state(bsec, 0, s_blob, sizeof(s_blob), s_work_buffer, sizeof(s_work_buffer), &len);
    if (ret == BSEC_OK)
    {
        err = nvs_set_blob(nvs, BSEC_NVS_KEY_STATE, s_blob, len);
    }
    ESP_LOGI(TAG, "save BSEC state: bsec %d, nvs %s", ret, esp_err_to_name(err));

    err = nvs_commit(nvs);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "nvs_commit failed: %s", esp_err_to_name(err));
    }
    nvs_close(nvs);
}

static bsec_library_return_t update_subscription(float sample_rate)
{
    bsec_library_return_t status;
    bsec_sensor_configuration_t requested_virtual_sensors[NUM_USED_OUTPUTS];
    uint8_t n_requested_virtual_sensors = NUM_USED_OUTPUTS;

    bsec_sensor_configuration_t required_sensor_settings[BSEC_MAX_PHYSICAL_SENSOR];
    uint8_t n_required_sensor_settings = BSEC_MAX_PHYSICAL_SENSOR;

	requested_virtual_sensors[0].sensor_id = BSEC_OUTPUT_RAW_PRESSURE;
    requested_virtual_sensors[0].sample_rate = sample_rate;
    requested_virtual_sensors[1].sensor_id = BSEC_OUTPUT_RAW_TEMPERATURE;
    requested_virtual_sensors[1].sample_rate = sample_rate;
    requested_virtual_sensors[2].sensor_id = BSEC_OUTPUT_RAW_HUMIDITY;
    requested_virtual_sensors[2].sample_rate = sample_rate;
    requested_virtual_sensors[3].sensor_id = BSEC_OUTPUT_RAW_GAS;
    requested_virtual_sensors[3].sample_rate = sample_rate;

	requested_virtual_sensors[4].sensor_id = BSEC_OUTPUT_IAQ;
    requested_virtual_sensors[4].sample_rate = sample_rate;
    requested_virtual_sensors[5].sensor_id = BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_TEMPERATURE;
    requested_virtual_sensors[5].sample_rate = sample_rate;
    requested_virtual_sensors[6].sensor_id = BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_HUMIDITY;
    requested_virtual_sensors[6].sample_rate = sample_rate;
    requested_virtual_sensors[7].sensor_id = BSEC_OUTPUT_STATIC_IAQ;
    requested_virtual_sensors[7].sample_rate = sample_rate;
    requested_virtual_sensors[8].sensor_id = BSEC_OUTPUT_CO2_EQUIVALENT;
    requested_virtual_sensors[8].sample_rate = sample_rate;
    requested_virtual_sensors[9].sensor_id = BSEC_OUTPUT_STABILIZATION_STATUS;
    requested_virtual_sensors[9].sample_rate = sample_rate;
    requested_virtual_sensors[10].sensor_id = BSEC_OUTPUT_RUN_IN_STATUS;
    requested_virtual_sensors[10].sample_rate = sample_rate;
    requested_virtual_sensors[11].sensor_id = BSEC_OUTPUT_GAS_PERCENTAGE;
    requested_virtual_sensors[11].sample_rate = sample_rate;

    n_requested_virtual_sensors = 12;

    if (sample_rate == BSEC_SAMPLE_RATE_LP)
    {
        requested_virtual_sensors[12].sensor_id = BSEC_OUTPUT_TVOC_EQUIVALENT;
        requested_virtual_sensors[12].sample_rate = sample_rate;
        n_requested_virtual_sensors = 13;
    }


    /* To enable the requested virtual sensors */
    status = bsec_update_subscription(bsec, requested_virtual_sensors, n_requested_virtual_sensors,
                                            required_sensor_settings, &n_required_sensor_settings);

    return status;
}

bsec_library_return_t Sensor_BsecStateRestore()
{
    bsec_library_return_t ret = BSEC_OK;

    /* Config: the saved one, or the one built into the firmware if there is none (or if BSEC rejects it,
     * e.g. saved by another BSEC version) */
    uint32_t len = nvs_load(BSEC_NVS_KEY_CONFIG, s_blob, sizeof(s_blob));
    if (len != 0)
    {
        ret = bsec_set_configuration(bsec, s_blob, len, s_work_buffer, sizeof(s_work_buffer));
        log_bsec_status("saved config", ret);
    }
    if (len == 0 || ret != BSEC_OK)
    {
        ret = bsec_set_configuration(bsec, bsec_config_iaq, sizeof(bsec_config_iaq), s_work_buffer, sizeof(s_work_buffer));
        if (ret != BSEC_OK)
        {
            ESP_LOGE(TAG, "bsec_set_configuration failed: %d", ret);
            return ret;
        }
    }

    /* State: a rejected one is not fatal, BSEC just learns again */
    len = nvs_load(BSEC_NVS_KEY_STATE, s_blob, sizeof(s_blob));
    if (len != 0)
    {
        ret = bsec_set_state(bsec, s_blob, len, s_work_buffer, sizeof(s_work_buffer));
        log_bsec_status("saved state", ret);
    }

    ret = update_subscription(BSEC_SAMPLE_RATE);

    return ret;
}


bool Sensor_GetLatest(sensor_data_t *data)
{
    taskENTER_CRITICAL(&s_latest_lock);
    bool valid = s_latest_valid;
    if (valid) *data = s_latest;
    taskEXIT_CRITICAL(&s_latest_lock);
    return valid;
}

/* Publishes the BSEC outputs (see Sensor_GetLatest) and logs them */
static void bsec_new_data(const bsec_output_t *outputs, uint8_t n_outputs, bsec_library_return_t bsec_status)
{
    sensor_data_t data = {0};

    if (n_outputs == 0)
    {
        return;
    }

    for (uint8_t i = 0; i < n_outputs; i++)
    {
        float v = outputs[i].signal;
        switch (outputs[i].sensor_id)
        {
            case BSEC_OUTPUT_IAQ:                                  data.iaq = v; data.iaq_accuracy = outputs[i].accuracy; break;
            case BSEC_OUTPUT_STATIC_IAQ:                           data.static_iaq = v; break;
            case BSEC_OUTPUT_CO2_EQUIVALENT:                       data.co2_eq_ppm = v; break;
            case BSEC_OUTPUT_TVOC_EQUIVALENT:                      data.tvoc_eq_ppb = v; data.tvoc_accuracy = outputs[i].accuracy; break;
            case BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_TEMPERATURE:  data.temp_c = v; break;
            case BSEC_OUTPUT_SENSOR_HEAT_COMPENSATED_HUMIDITY:     data.hum_pct = v; break;
            case BSEC_OUTPUT_RAW_TEMPERATURE:                      data.raw_temp_c = v; break;
            case BSEC_OUTPUT_RAW_PRESSURE:                         data.press_pa = v; break;
            case BSEC_OUTPUT_RAW_HUMIDITY:                         data.raw_hum_pct = v; break;
            case BSEC_OUTPUT_RAW_GAS:                              data.raw_gas_ohm = v; break;
            case BSEC_OUTPUT_GAS_PERCENTAGE:                       data.gas_pct = v; break;
            case BSEC_OUTPUT_STABILIZATION_STATUS:                 data.stabilized = v >= 0.5f; break;
            case BSEC_OUTPUT_RUN_IN_STATUS:                        data.run_in_done = v >= 0.5f; break;
            default: continue;
        }
        data.timestamp_us = outputs[i].time_stamp / 1000;
    }

    taskENTER_CRITICAL(&s_latest_lock);
    s_latest = data;
    s_latest_valid = true;
    taskEXIT_CRITICAL(&s_latest_lock);

    /* BSEC accuracy 0..3; the gas outputs only become meaningful from 1 up */
    static const char *const acc_txt[] = {"unreliable", "low", "medium", "high"};
    const char *state = !data.stabilized ? "stabilizing" : !data.run_in_done ? "run-in" : "ready";

    ESP_LOGI(TAG, "---- t=%lus  sensor %s  (bsec status %d)",
             (unsigned long)(data.timestamp_us / 1000000), state, bsec_status);
    ESP_LOGI(TAG, "  air    : IAQ %5.1f (%s)  static IAQ %5.1f  CO2eq %4.0f ppm  TVOCeq %6.1f ppb (%s)",
             data.iaq, acc_txt[data.iaq_accuracy & 3], data.static_iaq, data.co2_eq_ppm, data.tvoc_eq_ppb, acc_txt[data.tvoc_accuracy & 3]);
    ESP_LOGI(TAG, "  climate: T %5.2f C (raw %5.2f)  RH %4.1f %% (raw %4.1f)  P %6.1f hPa",
             data.temp_c, data.raw_temp_c, data.hum_pct, data.raw_hum_pct, data.press_pa / 100.0f);
    ESP_LOGI(TAG, "  gas    : %7.1f kOhm  pollution: %3.0f%% ", data.raw_gas_ohm / 1000.0f, data.gas_pct);
}

static bsec_library_return_t process_data(int64_t ts_ns, const struct bme69x_data *data, uint32_t process_bits)
{
    bsec_input_t inputs[BSEC_MAX_PHYSICAL_SENSOR] = {0};
    uint8_t n_inputs = 0;

    if (BSEC_CHECK_INPUT(process_bits, BSEC_INPUT_HEATSOURCE))
    {
        inputs[n_inputs++] = (bsec_input_t){.sensor_id = BSEC_INPUT_HEATSOURCE, .signal = HEAT_SOURCE_OFFSET_C, .time_stamp = ts_ns, .signal_dimensions = 1};
    }
    if (BSEC_CHECK_INPUT(process_bits, BSEC_INPUT_TEMPERATURE))
    {
        inputs[n_inputs++] = (bsec_input_t){.sensor_id = BSEC_INPUT_TEMPERATURE, .signal = data->temperature, .time_stamp = ts_ns, .signal_dimensions = 1};
    }
    if (BSEC_CHECK_INPUT(process_bits, BSEC_INPUT_HUMIDITY))
    {
        inputs[n_inputs++] = (bsec_input_t){.sensor_id = BSEC_INPUT_HUMIDITY, .signal = data->humidity, .time_stamp = ts_ns, .signal_dimensions = 1};
    }
    if (BSEC_CHECK_INPUT(process_bits, BSEC_INPUT_PRESSURE))
    {
        inputs[n_inputs++] = (bsec_input_t){.sensor_id = BSEC_INPUT_PRESSURE, .signal = data->pressure, .time_stamp = ts_ns, .signal_dimensions = 1};
    }
    if (BSEC_CHECK_INPUT(process_bits, BSEC_INPUT_GASRESISTOR) && (data->status & BME69X_GASM_VALID_MSK))
    {
        inputs[n_inputs++] = (bsec_input_t){.sensor_id = BSEC_INPUT_GASRESISTOR, .signal = data->gas_resistance, .time_stamp = ts_ns, .signal_dimensions = 1};
    }
    if (BSEC_CHECK_INPUT(process_bits, BSEC_INPUT_PROFILE_PART) && (data->status & BME69X_GASM_VALID_MSK))
    {
        /* Always 0 in forced mode (gas_index is only meaningful in parallel mode) */
        inputs[n_inputs++] = (bsec_input_t){.sensor_id = BSEC_INPUT_PROFILE_PART, .signal = 0, .time_stamp = ts_ns, .signal_dimensions = 1};
    }
    if (BSEC_SAMPLE_RATE == BSEC_SAMPLE_RATE_LP)
    {
        inputs[n_inputs++] = (bsec_input_t){.sensor_id = BSEC_INPUT_DISABLE_BASELINE_TRACKER, .signal = BASELINE_TRACKER, .time_stamp = ts_ns, .signal_dimensions = 1};
    }

    if (n_inputs == 0)
    {
        return BSEC_OK;
    }

    bsec_output_t outputs[BSEC_NUMBER_OUTPUTS];
    uint8_t n_outputs = BSEC_NUMBER_OUTPUTS;
    bsec_library_return_t status = bsec_do_steps(bsec, inputs, n_inputs, outputs, &n_outputs);

    if (status < BSEC_OK)
    {
        ESP_LOGE(TAG, "bsec_do_steps %d, bme status 0x%02x (gas valid %d, heat stab %d)", status, data->status,
                 !!(data->status & BME69X_GASM_VALID_MSK), !!(data->status & BME69X_HEAT_STAB_MSK));
        for (uint8_t i = 0; i < n_inputs; i++)
        {
            ESP_LOGE(TAG, "  input id %2u = %f", inputs[i].sensor_id, inputs[i].signal);
        }
    }

    bsec_new_data(outputs, n_outputs, status);
    return status;
}

/* Applies the forced-mode settings BSEC requested and starts one measurement (from Bosch's set_bme69x_forced_mode). */
static int8_t set_bme69x_forced_mode(const bsec_bme_settings_t *settings)
{
    int8_t rslt = bme69x_set_op_mode(BME69X_SLEEP_MODE, &bme690);
    if (rslt != BME69X_OK) return rslt;

    /* Read back filter/odr so only the oversampling is changed */
    rslt = bme69x_get_conf(&bme_conf, &bme690);
    if (rslt != BME69X_OK) return rslt;

    bme_conf.os_hum  = settings->humidity_oversampling;
    bme_conf.os_temp = settings->temperature_oversampling;
    bme_conf.os_pres = settings->pressure_oversampling;
    rslt = bme69x_set_conf(&bme_conf, &bme690);
    if (rslt != BME69X_OK) return rslt;

    heatr_conf.enable     = BME69X_ENABLE;
    heatr_conf.heatr_temp = settings->heater_temperature;
    heatr_conf.heatr_dur  = settings->heater_duration;
    rslt = bme69x_set_heatr_conf(BME69X_FORCED_MODE, &heatr_conf, &bme690);
    if (rslt != BME69X_OK) return rslt;

    return bme69x_set_op_mode(BME69X_FORCED_MODE, &bme690);
}

/* BSEC main loop (from Bosch's Sensor_AcquisitionLoop, single sensor, forced mode only):
 * sensor_control -> start measurement -> wait for it -> read -> do_steps -> save if due -> sleep until next_call.
 * Never returns. */
static void Sensor_AcquisitionLoop(void)
{
    bsec_bme_settings_t settings = {0};
    uint8_t op_mode = BME69X_SLEEP_MODE;
    int64_t last_save_us = esp_timer_get_time();

    while (true)
    {
        /* Measurement and NVS save: not cut by deep sleep */
        power_critical_enter();
        int64_t ts_ns = esp_timer_get_time() * INT64_C(1000);

        bsec_library_return_t status = bsec_sensor_control(bsec, ts_ns, &settings);
        log_bsec_status("bsec_sensor_control", status);

        switch (settings.op_mode)
        {
            case BME69X_FORCED_MODE:
            {
                int8_t rslt = set_bme69x_forced_mode(&settings);
                if (rslt == BME69X_OK)
                {
                    op_mode = BME69X_FORCED_MODE;
                }
                else
                {
                    ESP_LOGE(TAG, "forced mode setup failed: %d", rslt);
                }
                break;
            }
            case BME69X_SLEEP_MODE:
                if (op_mode != BME69X_SLEEP_MODE && bme69x_set_op_mode(BME69X_SLEEP_MODE, &bme690) == BME69X_OK)
                {
                    op_mode = BME69X_SLEEP_MODE;
                }
                break;
            default:
                /* Parallel mode is only requested by gas-scan configs (Sel_IAQ), not by the IAQ library */
                ESP_LOGW(TAG, "unsupported op_mode %u requested by BSEC", settings.op_mode);
                break;
        }

        if (settings.trigger_measurement && op_mode == BME69X_FORCED_MODE)
        {
            /* Debug: settings requested by BSEC vs what the sensor actually has */
            ESP_LOGD(TAG, "BSEC req: os T/P/H %u/%u/%u heater %u C %u ms, process 0x%08lx | applied os T/P/H %u/%u/%u filter %u",
                     settings.temperature_oversampling, settings.pressure_oversampling, settings.humidity_oversampling,
                     settings.heater_temperature, settings.heater_duration, (unsigned long)settings.process_data,
                     bme_conf.os_temp, bme_conf.os_pres, bme_conf.os_hum, bme_conf.filter);

            /* Wait for TPH conversion + heater phase before reading (AN011: "sleep until measurement is finished").
             * Bosch's example reads right away, which finds no new data in forced mode. */
            uint32_t meas_us = bme69x_get_meas_dur(BME69X_FORCED_MODE, &bme_conf, &bme690)
                             + (uint32_t)settings.heater_duration * 1000u;
            bme690.delay_us(meas_us, bme690.intf_ptr);

            struct bme69x_data data = {0};
            uint8_t n_fields = 0;
            int8_t rslt = bme69x_get_data(BME69X_FORCED_MODE, &data, &n_fields, &bme690);

            if (rslt == BME69X_OK && n_fields && (data.status & BME69X_GASM_VALID_MSK))
            {
                /* Timestamp is when the measurement was triggered, as in Bosch's example */
                status = process_data(ts_ns, &data, settings.process_data);
                log_bsec_status("bsec_do_steps", status);
            }
            else
            {
                ESP_LOGW(TAG, "no valid data: rslt %d, fields %u, status 0x%02x", rslt, n_fields, data.status);
            }
        }

        if (esp_timer_get_time() - last_save_us >= BSEC_SAVE_PERIOD_US)
        {
            last_save_us = esp_timer_get_time();
            bsec_save();
        }
        power_critical_exit();

        /* Sleep until BSEC wants to be called again. BSEC tolerates ~6% jitter on next_call (AN011). */
        int64_t sleep_us = settings.next_call / 1000 - esp_timer_get_time();
        if (sleep_us > 0)
        {
            vTaskDelay(pdMS_TO_TICKS(sleep_us / 1000));
        }
    }
}


void Sensor_Task(void *arg)
{
    // vTaskDelete(NULL);
    i2c_master_bus_handle_t bus = arg;
    s_task = xTaskGetCurrentTaskHandle();

    if (ESP_OK != Sensor_LibInit(bus))
    {
        ESP_LOGE(TAG, "init failure");
        vTaskDelete(NULL);
    }

    bsec_library_return_t ret = Sensor_BsecStateRestore();
    if (ret < BSEC_OK) {
		ESP_LOGE(TAG, "ERROR while initializing BSEC library: %d", ret);
        vTaskDelete(NULL);
	}
	else if (ret > BSEC_OK) {
		ESP_LOGW(TAG, "WARNING while initializing BSEC library: %d", ret);
	}

    Sensor_AcquisitionLoop();
}
