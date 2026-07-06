#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_log.h"
#include "nvs_flash.h"

/* NimBLE BLE headers */
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

/* Hardware drivers */
#include "driver/i2c_master.h"
#include "driver/temperature_sensor.h"

static const char *TAG = "main";

// Current BLE connection handle
static uint16_t current_conn_handle = BLE_HS_CONN_HANDLE_NONE;

// Characteristic value handle
static uint16_t stream_chr_val_handle;

// QMI8658 configurations
#define QMI8658_ADDR_1   0x6A
#define QMI8658_ADDR_2   0x6B

static i2c_master_dev_handle_t qmi_dev = NULL;
static temperature_sensor_handle_t temp_handle = NULL;

// Forward declarations
static void bleprph_advertise(void);
static int gatt_svr_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg);

// Custom Service Definition
static const struct ble_gatt_svc_def gatt_svr_svcs[] = {
    {
        /*** Service: Custom Data Service (0xFFE0) ***/
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(0xFFE0),
        .characteristics = (struct ble_gatt_chr_def[]) { {
            /*** Characteristic: Stream (0xFFE1) ***/
            .uuid = BLE_UUID16_DECLARE(0xFFE1),
            .access_cb = gatt_svr_access_cb,
            .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
            .val_handle = &stream_chr_val_handle,
        }, {
            0, /* No more characteristics in this service */
        } },
    },
    {
        0, /* No more services */
    }
};

// I2C Write register helper
esp_err_t qmi8658_register_write(uint8_t reg, uint8_t val)
{
    if (qmi_dev == NULL) return ESP_FAIL;
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(qmi_dev, buf, 2, -1);
}

// I2C Read register helper
esp_err_t qmi8658_register_read(uint8_t reg, uint8_t *data, size_t len)
{
    if (qmi_dev == NULL) return ESP_FAIL;
    return i2c_master_transmit_receive(qmi_dev, &reg, 1, data, len, -1);
}

// Access callback when characteristic is read by client
static int gatt_svr_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    extern float read_temperature_sensor(void);
    extern void read_accelerometer(float *x, float *y, float *z);

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        float x, y, z;
        read_accelerometer(&x, &y, &z);
        char data[48];
        snprintf(data, sizeof(data), "%.2f,%.2f,%.2f,%.2f", read_temperature_sensor(), x, y, z);
        int rc = os_mbuf_append(ctxt->om, data, strlen(data));
        return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
}

// Register service/characteristics
int gatt_svr_init(void)
{
    int rc;

    rc = ble_gatts_count_cfg(gatt_svr_svcs);
    if (rc != 0) {
        return rc;
    }

    rc = ble_gatts_add_svcs(gatt_svr_svcs);
    if (rc != 0) {
        return rc;
    }

    return 0;
}

// GAP Event Callback
static int bleprph_gap_event(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            ESP_LOGI(TAG, "Connection established; status=%d", event->connect.status);
            if (event->connect.status == 0) {
                current_conn_handle = event->connect.conn_handle;
                
                // Request connection parameter update for low latency (15ms - 30ms interval)
                struct ble_gap_upd_params params = {
                    .itvl_min = 12,  // 12 * 1.25ms = 15ms
                    .itvl_max = 24,  // 24 * 1.25ms = 30ms
                    .latency = 0,
                    .supervision_timeout = 200, // 2 seconds
                };
                int rc = ble_gap_update_params(current_conn_handle, &params);
                if (rc != 0) {
                    ESP_LOGE(TAG, "Failed to request connection params update; rc=%d", rc);
                }
            } else {
                /* Connection failed; resume advertising */
                bleprph_advertise();
            }
            return 0;

        case BLE_GAP_EVENT_DISCONNECT:
            ESP_LOGI(TAG, "Disconnect; reason=%d", event->disconnect.reason);
            current_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            bleprph_advertise();
            return 0;

        case BLE_GAP_EVENT_SUBSCRIBE:
            ESP_LOGI(TAG, "Subscribe; conn_handle=%d attr_handle=%d reason=%d",
                     event->subscribe.conn_handle, event->subscribe.attr_handle,
                     event->subscribe.reason);
            return 0;
    }
    return 0;
}

// Start GAP Advertising
static void bleprph_advertise(void)
{
    struct ble_gap_adv_params adv_params;
    struct ble_hs_adv_fields fields;
    int rc;

    memset(&fields, 0, sizeof(fields));

    // Set flags: general discoverable, no BR/EDR
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;

    // Set TX Power Level
    fields.tx_pwr_lvl_is_present = 1;
    fields.tx_pwr_lvl = 0;

    // Set complete device name
    fields.name = (uint8_t *)"ESP32-C6-BLE";
    fields.name_len = strlen("ESP32-C6-BLE");
    fields.name_is_complete = 1;

    // Set Service UUIDs
    fields.uuids16 = (ble_uuid16_t[]){
        BLE_UUID16_INIT(0xFFE0)
    };
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "error setting advertisement data; rc=%d", rc);
        return;
    }

    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    uint8_t own_addr_type;
    rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "error determining address type; rc=%d", rc);
        return;
    }

    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, bleprph_gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "error enabling advertisement; rc=%d", rc);
    } else {
        ESP_LOGI(TAG, "Advertising started successfully as 'ESP32-C6-BLE'");
    }
}

static void bleprph_on_sync(void)
{
    // Start advertising once host is synced
    bleprph_advertise();
}

static void bleprph_on_reset(int reason)
{
    ESP_LOGI(TAG, "Resetting state; reason=%d", reason);
}

// Initialize internal temperature sensor
void init_temp_sensor(void)
{
    temperature_sensor_config_t temp_sensor_cfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    esp_err_t err = temperature_sensor_install(&temp_sensor_cfg, &temp_handle);
    if (err == ESP_OK) {
        ESP_ERROR_CHECK(temperature_sensor_enable(temp_handle));
        ESP_LOGI(TAG, "Internal chip temperature sensor enabled successfully");
    } else {
        ESP_LOGE(TAG, "Failed to install temperature sensor: %d", err);
    }
}

// Read real internal temperature
float read_temperature_sensor(void)
{
    if (temp_handle == NULL) {
        return 25.0f;
    }
    float temp_celsius;
    if (temperature_sensor_get_celsius(temp_handle, &temp_celsius) == ESP_OK) {
        return temp_celsius;
    }
    return 25.0f;
}

// Initialize QMI8658
bool init_qmi8658(void)
{
    // Configure I2C master bus
    i2c_master_bus_config_t i2c_mst_config = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = GPIO_NUM_19, // SCL: GPIO19
        .sda_io_num = GPIO_NUM_18, // SDA: GPIO18
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus_handle;
    esp_err_t err = i2c_new_master_bus(&i2c_mst_config, &bus_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize I2C master bus");
        return false;
    }

    // Try I2C Address 0x6B first (AD0 connected High)
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = QMI8658_ADDR_2,
        .scl_speed_hz = 100000, // 100kHz standard mode for high stability
    };
    
    err = i2c_master_bus_add_device(bus_handle, &dev_cfg, &qmi_dev);
    if (err == ESP_OK) {
        // Soft reset before check
        uint8_t buf[2] = {0x60, 0xB0}; // RESET (0x60) = 0xB0
        i2c_master_transmit(qmi_dev, buf, 2, -1);
        vTaskDelay(pdMS_TO_TICKS(30)); // Wait for reset stabilization

        uint8_t who_am_i = 0;
        err = qmi8658_register_read(0x00, &who_am_i, 1);
        if (err == ESP_OK && who_am_i == 0x05) {
            ESP_LOGI(TAG, "QMI8658 found at address 0x6B (WHO_AM_I = 0x%02X)", who_am_i);
        } else {
            i2c_master_bus_rm_device(qmi_dev);
            qmi_dev = NULL;
        }
    }

    // Try I2C Address 0x6A if not found yet (AD0 connected Low)
    if (qmi_dev == NULL) {
        dev_cfg.device_address = QMI8658_ADDR_1;
        err = i2c_master_bus_add_device(bus_handle, &dev_cfg, &qmi_dev);
        if (err == ESP_OK) {
            // Soft reset before check
            uint8_t buf[2] = {0x60, 0xB0};
            i2c_master_transmit(qmi_dev, buf, 2, -1);
            vTaskDelay(pdMS_TO_TICKS(30));

            uint8_t who_am_i = 0;
            err = qmi8658_register_read(0x00, &who_am_i, 1);
            if (err == ESP_OK && who_am_i == 0x05) {
                ESP_LOGI(TAG, "QMI8658 found at address 0x6A (WHO_AM_I = 0x%02X)", who_am_i);
            } else {
                i2c_master_bus_rm_device(qmi_dev);
                qmi_dev = NULL;
            }
        }
    }

    if (qmi_dev == NULL) {
        ESP_LOGE(TAG, "QMI8658 IMU sensor NOT found! Please check I2C connections (GPIO18 SDA, GPIO19 SCL).");
        return false;
    }

    // Initialize QMI8658 registers
    // Write CTRL1 (0x02) = 0x60 (enable I2C interface, address auto-increment)
    qmi8658_register_write(0x02, 0x60);
    
    // Write CTRL2 (0x03) = 0x03 (Accelerometer Range: +-2g, ODR: 250Hz)
    qmi8658_register_write(0x03, 0x03);

    // Write CTRL3 (0x04) = 0x03 (Gyroscope Range: +-256dps, ODR: 250Hz)
    qmi8658_register_write(0x04, 0x03);

    // Write CTRL7 (0x08) = 0x03 (Enable Accelerometer and Gyroscope in CTRL7)
    qmi8658_register_write(0x08, 0x03);

    vTaskDelay(pdMS_TO_TICKS(20)); // Small delay to let chip stabilize in active mode

    ESP_LOGI(TAG, "QMI8658 configured successfully in active real-time mode.");
    return true;
}

// Read real accelerometer readings from QMI8658
void read_accelerometer(float *x, float *y, float *z)
{
    if (qmi_dev == NULL) {
        // Fallback to static values if sensor not found
        *x = 0.0f;
        *y = 0.0f;
        *z = 1.0f;
        return;
    }

    uint8_t data[6];
    // AX_L starts at 0x35
    esp_err_t err = qmi8658_register_read(0x35, data, 6);
    if (err == ESP_OK) {
        int16_t raw_x = (int16_t)((data[1] << 8) | data[0]);
        int16_t raw_y = (int16_t)((data[3] << 8) | data[2]);
        int16_t raw_z = (int16_t)((data[5] << 8) | data[4]);
        
        // Print raw values periodically to help debug (e.g. once every 2 seconds = 80 cycles at 40Hz)
        static int print_counter = 0;
        if (++print_counter >= 80) {
            ESP_LOGI(TAG, "Raw Accel: %02X%02X %02X%02X %02X%02X -> X: %d, Y: %d, Z: %d",
                     data[1], data[0], data[3], data[2], data[5], data[4], raw_x, raw_y, raw_z);
            print_counter = 0;
        }

        // For +-2g range, sensitivity is 16384 LSB/g
        *x = (float)raw_x / 16384.0f;
        *y = (float)raw_y / 16384.0f;
        *z = (float)raw_z / 16384.0f;
    } else {
        ESP_LOGE(TAG, "Failed to read accelerometer data from QMI8658");
        *x = 0.0f;
        *y = 0.0f;
        *z = 1.0f;
    }
}

// Task that broadcasts sensor data at 40 Hz over BLE notifications
static void sensor_stream_task(void *pvParameters)
{
    char data_buffer[48];
    
    while (1) {
        // Read real hardware values
        float current_temp = read_temperature_sensor();
        float ax, ay, az;
        read_accelerometer(&ax, &ay, &az);
        
        // Format to compact CSV: "temp,x,y,z"
        snprintf(data_buffer, sizeof(data_buffer), "%.2f,%.2f,%.2f,%.2f", current_temp, ax, ay, az);
                 
        // If a client is connected, notify them
        if (current_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
            struct os_mbuf *om = ble_hs_mbuf_from_flat(data_buffer, strlen(data_buffer));
            if (om != NULL) {
                // Send notification
                int rc = ble_gatts_notify_custom(current_conn_handle, stream_chr_val_handle, om);
                if (rc != 0) {
                    ESP_LOGE(TAG, "Failed to send notification; rc=%d", rc);
                }
            }
        }
        
        // Delay for 25 milliseconds (40 Hz)
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}

static void nimble_host_task(void *param)
{
    ESP_LOGI(TAG, "BLE Host Task Started");
    /* This function will return only when nimble_port_stop() is executed */
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void app_main(void)
{
    // Initialize NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // Initialize I2C and QMI8658
    init_qmi8658();

    // Initialize Temperature Sensor
    init_temp_sensor();

    // Initialize NimBLE port
    ret = nimble_port_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init nimble %d", ret);
        return;
    }

    // Configure BLE Host callbacks
    ble_hs_cfg.sync_cb = bleprph_on_sync;
    ble_hs_cfg.reset_cb = bleprph_on_reset;
    
    // Initialize standard GAP and GATT services
    ble_svc_gap_init();
    ble_svc_gatt_init();
    
    // Register custom service/characteristics database
    int rc = gatt_svr_init();
    assert(rc == 0);

    // Set device name
    rc = ble_svc_gap_device_name_set("ESP32-C6-BLE");
    assert(rc == 0);

    // Start Host Task
    nimble_port_freertos_init(nimble_host_task);

    // Start sensor stream task
    xTaskCreate(sensor_stream_task, "sensor_stream_task", 4096, NULL, 5, NULL);
}
