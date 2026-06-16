idf_component_register(
    SRCS "wifi_station.c"
    INCLUDE_DIRS "./"
    PRIV_REQUIRES
        user_app
        esp_wifi
        esp_netif
        esp_event
        nvs_flash
        log
        freertos)
