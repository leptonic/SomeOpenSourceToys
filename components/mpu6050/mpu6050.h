#ifndef MPU6050_H
#define MPU6050_H

#include "i2c_bsp.h"

#define MPU6050_I2C_ADDR  0x68

// Registers
#define MPU6050_REG_WHO_AM_I   0x75
#define MPU6050_REG_PWR_MGMT_1  0x6B
#define MPU6050_REG_PWR_MGMT_2  0x6C
#define MPU6050_REG_SMPLRT_DIV  0x19
#define MPU6050_REG_CONFIG       0x1A
#define MPU6050_REG_GYRO_CONFIG 0x1B
#define MPU6050_REG_ACCEL_CONFIG 0x1C
#define MPU6050_REG_FIFO_EN     0x23
#define MPU6050_REG_INT_ENABLE  0x38
#define MPU6050_REG_ACCEL_XOUT_H 0x3B
#define MPU6050_REG_GYRO_XOUT_H  0x43

// Gyro full scale ranges
typedef enum {
    MPU6050_GYRO_FS_250  = 0x00,
    MPU6050_GYRO_FS_500  = 0x08,
    MPU6050_GYRO_FS_1000 = 0x10,
    MPU6050_GYRO_FS_2000 = 0x18,
} mpu6050_gyro_fs_t;

// Accel full scale ranges
typedef enum {
    MPU6050_ACCEL_FS_2G  = 0x00,
    MPU6050_ACCEL_FS_4G  = 0x08,
    MPU6050_ACCEL_FS_8G  = 0x10,
    MPU6050_ACCEL_FS_16G = 0x18,
} mpu6050_accel_fs_t;

// Sensor data structure
typedef struct {
    float accel_x;  // m/s^2
    float accel_y;
    float accel_z;
    float gyro_x;   // rad/s
    float gyro_y;
    float gyro_z;
    float temperature; // Celsius
} mpu6050_data_t;

class Mpu6050 {
private:
    I2cMasterBus& i2cbus_;
    i2c_master_dev_handle_t dev_handle_;
    uint8_t dev_addr_;
    mpu6050_gyro_fs_t gyro_fs_;
    mpu6050_accel_fs_t accel_fs_;
    float accel_scale_;  // LSB per g
    float gyro_scale_;   // LSB per deg/s

    int write_reg(uint8_t reg, uint8_t val);
    int read_regs(uint8_t reg, uint8_t *buf, uint8_t len);
    int read_word(uint8_t reg, int16_t *val);
    static float accel_fs_to_scale(mpu6050_accel_fs_t fs);
    static float gyro_fs_to_scale(mpu6050_gyro_fs_t fs);

public:
    Mpu6050(I2cMasterBus& i2cbus, uint8_t addr = MPU6050_I2C_ADDR);
    ~Mpu6050();

    int init(mpu6050_gyro_fs_t gyro_fs = MPU6050_GYRO_FS_250,
              mpu6050_accel_fs_t accel_fs = MPU6050_ACCEL_FS_2G);
    int who_am_i(uint8_t *id);
    int read_raw(int16_t *accel, int16_t *gyro, int16_t *temp);
    int read_data(mpu6050_data_t *data);
    int get_accel_g(float *ax, float *ay, float *az);
    int get_gyro_dps(float *gx, float *gy, float *gz);
    int get_temperature(float *temp_c);
    
    // Static method to probe for MPU6050 at a given address
    static bool probe(I2cMasterBus& i2cbus, uint8_t addr);
};

#ifdef __cplusplus
extern "C" {
#endif

// C wrapper functions for calling from C code
int mpu6050_init(I2cMasterBus *i2cbus, uint8_t addr);
int mpu6050_read(I2cMasterBus *i2cbus, uint8_t addr, mpu6050_data_t *data);

#ifdef __cplusplus
}
#endif

#endif // MPU6050_H
