idf_component_register(
    SRCS "mpu6050.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES port_bsp esp_timer freertos log
)
