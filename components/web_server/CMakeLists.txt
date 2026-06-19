idf_component_register(
    SRCS "web_server.c"
    PRIV_REQUIRES esp_http_server user_app nvs_flash esp_netif log freertos
    INCLUDE_DIRS "./")
