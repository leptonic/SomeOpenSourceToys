idf_component_register(
    SRCS "main.cpp"
    PRIV_REQUIRES port_bsp app_bsp user_app wifi_station web_server mpu6050 esp_timer
    INCLUDE_DIRS "./")
