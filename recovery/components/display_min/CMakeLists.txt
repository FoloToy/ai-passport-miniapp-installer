idf_component_register(
    SRCS "../../../components/bsp/src/bsp_display.c"
    INCLUDE_DIRS "../../../components/bsp/include"
    REQUIRES esp_lcd esp_driver_spi esp_driver_ledc esp_driver_i2c esp_adc
)
