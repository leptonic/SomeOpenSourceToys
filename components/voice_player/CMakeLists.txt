idf_component_register(
    SRCS "voice_player.c"
    INCLUDE_DIRS "."
    REQUIRES esp_codec_dev
    PRIV_REQUIRES driver freertos log spi_flash esp_partition
)
