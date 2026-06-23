idf_component_register(
    SRCS "user_app.cpp" "chinese_16.c"
    PRIV_REQUIRES port_bsp app_bsp lvgl__lvgl freertos log esp_timer mpu6050 es8311 voice_player driver
    INCLUDE_DIRS "./")
