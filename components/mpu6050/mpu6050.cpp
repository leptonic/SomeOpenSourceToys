#include "mpu6050.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "MPU6050";

// --- Private helpers ---

int Mpu6050::write_reg(uint8_t reg, uint8_t val) {
    int ret = i2cbus_.i2c_write_buff(dev_handle_, (int)reg, &val, 1);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "write_reg(0x%02X, 0x%02X) failed: %d", reg, val, ret);
    }
    return ret;
}

int Mpu6050::read_regs(uint8_t reg, uint8_t *buf, uint8_t len) {
    int ret = i2cbus_.i2c_read_buff(dev_handle_, (int)reg, buf, len);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "read_regs(0x%02X, %d) failed: %d", reg, len, ret);
    }
    return ret;
}

int Mpu6050::read_word(uint8_t reg, int16_t *val) {
    uint8_t buf[2];
    int ret = read_regs(reg, buf, 2);
    if (ret != 0) return ret;
    *val = (int16_t)((buf[0] << 8) | buf[1]);
    return 0;
}

float Mpu6050::accel_fs_to_scale(mpu6050_accel_fs_t fs) {
    switch (fs) {
        case MPU6050_ACCEL_FS_2G:  return 16384.0f; // LSB/g
        case MPU6050_ACCEL_FS_4G:  return 8192.0f;
        case MPU6050_ACCEL_FS_8G:  return 4096.0f;
        case MPU6050_ACCEL_FS_16G: return 2048.0f;
    }
    return 16384.0f;
}

float Mpu6050::gyro_fs_to_scale(mpu6050_gyro_fs_t fs) {
    switch (fs) {
        case MPU6050_GYRO_FS_250:  return 131.0f;  // LSB/deg/s
        case MPU6050_GYRO_FS_500:  return 65.5f;
        case MPU6050_GYRO_FS_1000: return 32.8f;
        case MPU6050_GYRO_FS_2000: return 16.4f;
    }
    return 131.0f;
}

// --- Constructor / Destructor ---

Mpu6050::Mpu6050(I2cMasterBus& i2cbus, uint8_t addr)
    : i2cbus_(i2cbus), dev_handle_(nullptr), dev_addr_(addr),
      gyro_fs_(MPU6050_GYRO_FS_250), accel_fs_(MPU6050_ACCEL_FS_2G),
      accel_scale_(16384.0f), gyro_scale_(131.0f) {

    // Create I2C device handle
    i2c_device_config_t dev_cfg = {};
    dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_cfg.device_address  = dev_addr_;
    dev_cfg.scl_speed_hz    = 400000;

    i2c_master_bus_handle_t bus_handle = i2cbus_.Get_I2cBusHandle();
    
    // Try to add device, but also probe first
    esp_err_t err = i2c_master_bus_add_device(bus_handle, &dev_cfg, &dev_handle_);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to add I2C device 0x%02X: %s", dev_addr_, esp_err_to_name(err));
        dev_handle_ = nullptr;
    } else {
        ESP_LOGI(TAG, "I2C device 0x%02X added successfully", dev_addr_);
    }
}

// Static method to probe for MPU6050 at a given address
bool Mpu6050::probe(I2cMasterBus& i2cbus, uint8_t addr) {
    i2c_master_bus_handle_t bus_handle = i2cbus.Get_I2cBusHandle();
    
    // Use i2c_master_probe to check if device is present
    esp_err_t ret = i2c_master_probe(bus_handle, addr, 100);
    if (ret == ESP_OK) {
        ESP_LOGI("MPU6050", "Device found at address 0x%02X", addr);
        return true;
    } else {
        ESP_LOGW("MPU6050", "No device found at address 0x%02X (err=%d)", addr, ret);
        return false;
    }
}

Mpu6050::~Mpu6050() {
    if (dev_handle_) {
        i2c_master_bus_rm_device(dev_handle_);
    }
}

// --- Public API ---

int Mpu6050::init(mpu6050_gyro_fs_t gyro_fs, mpu6050_accel_fs_t accel_fs) {
    if (!dev_handle_) {
        ESP_LOGE(TAG, "Device not initialized (dev_handle_ is null)");
        return -1;
    }

    gyro_fs_ = gyro_fs;
    accel_fs_ = accel_fs;
    accel_scale_ = accel_fs_to_scale(accel_fs);
    gyro_scale_  = gyro_fs_to_scale(gyro_fs);

    // Read WHO_AM_I register for verification
    uint8_t who_am_i = 0;
    int ret = read_regs(MPU6050_REG_WHO_AM_I, &who_am_i, 1);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read WHO_AM_I register");
        return -1;
    }
    ESP_LOGI(TAG, "WHO_AM_I register: 0x%02X (expected 0x68)", who_am_i);
    
    if (who_am_i != 0x68) {
        ESP_LOGW(TAG, "WHO_AM_I mismatch! Expected 0x68, got 0x%02X", who_am_i);
        // Continue anyway, some clones return different values
    }

    // Reset device
    ESP_LOGI(TAG, "Resetting MPU6050...");
    ret = write_reg(MPU6050_REG_PWR_MGMT_1, 0x80);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to reset device");
        return -1;
    }
    vTaskDelay(pdMS_TO_TICKS(150));  // Increased delay after reset

    // Wake up, use internal 8MHz clock
    ESP_LOGI(TAG, "Waking up MPU6050...");
    ret = write_reg(MPU6050_REG_PWR_MGMT_1, 0x00);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to wake up device");
        return -1;
    }
    vTaskDelay(pdMS_TO_TICKS(50));  // Increased delay after wakeup

    // Verify device is responsive after wakeup
    ret = read_regs(MPU6050_REG_WHO_AM_I, &who_am_i, 1);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Device not responsive after wakeup");
        return -1;
    }
    ESP_LOGI(TAG, "WHO_AM_I after wakeup: 0x%02X", who_am_i);

    // Sample rate divider = 7 → 1kHz / (1+7) = 125Hz
    ret = write_reg(MPU6050_REG_SMPLRT_DIV, 0x07);
    if (ret != ESP_OK) ESP_LOGE(TAG, "Failed to set SMPLRT_DIV");

    // DLPF config = 6 → 5Hz bandwidth
    ret = write_reg(MPU6050_REG_CONFIG, 0x06);
    if (ret != ESP_OK) ESP_LOGE(TAG, "Failed to set CONFIG");

    // Gyro config
    ret = write_reg(MPU6050_REG_GYRO_CONFIG, gyro_fs);
    if (ret != ESP_OK) ESP_LOGE(TAG, "Failed to set GYRO_CONFIG");

    // Accel config
    ret = write_reg(MPU6050_REG_ACCEL_CONFIG, accel_fs);
    if (ret != ESP_OK) ESP_LOGE(TAG, "Failed to set ACCEL_CONFIG");

    // Disable FIFO
    ret = write_reg(MPU6050_REG_FIFO_EN, 0x00);
    if (ret != ESP_OK) ESP_LOGE(TAG, "Failed to disable FIFO");

    // Enable data ready interrupt
    ret = write_reg(MPU6050_REG_INT_ENABLE, 0x01);
    if (ret != ESP_OK) ESP_LOGE(TAG, "Failed to enable interrupt");

    // Read raw data to verify sensor is working
    int16_t accel[3], gyro[3], temp_raw;
    ret = read_raw(accel, gyro, &temp_raw);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read raw data after init");
        return -1;
    }
    ESP_LOGI(TAG, "Raw data test: accel=[%d,%d,%d] gyro=[%d,%d,%d] temp=%d",
             accel[0], accel[1], accel[2], gyro[0], gyro[1], gyro[2], temp_raw);

    ESP_LOGI(TAG, "MPU6050 init OK (addr=0x%02X, gyro_fs=%d, accel_fs=%d)",
             dev_addr_, gyro_fs, accel_fs);
    return 0;
}

int Mpu6050::who_am_i(uint8_t *id) {
    return read_regs(MPU6050_REG_WHO_AM_I, id, 1);
}

int Mpu6050::read_raw(int16_t *accel, int16_t *gyro, int16_t *temp) {
    int ret;

    // Read 14 bytes: ACCEL[6] + TEMP[2] + GYRO[6]
    uint8_t buf[14];
    ret = read_regs(MPU6050_REG_ACCEL_XOUT_H, buf, 14);
    if (ret != 0) return ret;

    accel[0] = (int16_t)((buf[0] << 8) | buf[1]);  // X
    accel[1] = (int16_t)((buf[2] << 8) | buf[3]);  // Y
    accel[2] = (int16_t)((buf[4] << 8) | buf[5]);  // Z

    *temp = (int16_t)((buf[6] << 8) | buf[7]);

    gyro[0] = (int16_t)((buf[8]  << 8) | buf[9]);   // X
    gyro[1] = (int16_t)((buf[10] << 8) | buf[11]);  // Y
    gyro[2] = (int16_t)((buf[12] << 8) | buf[13]);  // Z

    return 0;
}

int Mpu6050::read_data(mpu6050_data_t *data) {
    int16_t accel[3], gyro[3], temp_raw;
    int ret = read_raw(accel, gyro, &temp_raw);
    if (ret != 0) return ret;

    // Convert to physical units
    // Accel: LSB → g → m/s^2
    data->accel_x = (float)accel[0] / accel_scale_ * 9.80665f;
    data->accel_y = (float)accel[1] / accel_scale_ * 9.80665f;
    data->accel_z = (float)accel[2] / accel_scale_ * 9.80665f;

    // Gyro: LSB → deg/s → rad/s
    data->gyro_x = (float)gyro[0] / gyro_scale_ * (M_PI / 180.0f);
    data->gyro_y = (float)gyro[1] / gyro_scale_ * (M_PI / 180.0f);
    data->gyro_z = (float)gyro[2] / gyro_scale_ * (M_PI / 180.0f);

    // Temperature: raw → Celsius
    data->temperature = (float)temp_raw / 340.0f + 36.53f;

    return 0;
}

int Mpu6050::get_accel_g(float *ax, float *ay, float *az) {
    int16_t accel[3], gyro[3], temp;
    int ret = read_raw(accel, gyro, &temp);
    if (ret != 0) return ret;
    *ax = (float)accel[0] / accel_scale_;
    *ay = (float)accel[1] / accel_scale_;
    *az = (float)accel[2] / accel_scale_;
    return 0;
}

int Mpu6050::get_gyro_dps(float *gx, float *gy, float *gz) {
    int16_t accel[3], gyro[3], temp;
    int ret = read_raw(accel, gyro, &temp);
    if (ret != 0) return ret;
    *gx = (float)gyro[0] / gyro_scale_;
    *gy = (float)gyro[1] / gyro_scale_;
    *gz = (float)gyro[2] / gyro_scale_;
    return 0;
}

int Mpu6050::get_temperature(float *temp_c) {
    int16_t accel[3], gyro[3], temp_raw;
    int ret = read_raw(accel, gyro, &temp_raw);
    if (ret != 0) return ret;
    *temp_c = (float)temp_raw / 340.0f + 36.53f;
    return 0;
}

// --- C wrapper functions ---

static Mpu6050 *g_mpu = nullptr;
static I2cMasterBus *g_i2cbus = nullptr;

int mpu6050_init(I2cMasterBus *i2cbus, uint8_t addr) {
    if (!i2cbus) return -1;
    g_i2cbus = i2cbus;
    if (g_mpu) delete g_mpu;
    g_mpu = new Mpu6050(*i2cbus, addr);
    if (!g_mpu) return -1;
    return g_mpu->init();
}

int mpu6050_read(I2cMasterBus *i2cbus, uint8_t addr, mpu6050_data_t *data) {
    (void)i2cbus; (void)addr;
    if (!g_mpu || !data) return -1;
    return g_mpu->read_data(data);
}
