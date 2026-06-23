idf_component_register(
    SRCS "es8311.c"
    INCLUDE_DIRS "."
    REQUIRES esp_codec_dev
    PRIV_REQUIRES driver freertos log esp_timer esp_driver_i2s
)
