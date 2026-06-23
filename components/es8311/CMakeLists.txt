idf_component_register(
    SRCS "es8311.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES driver freertos log esp_timer esp_codec_dev esp_driver_i2s
)
