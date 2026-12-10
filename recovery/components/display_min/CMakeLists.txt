idf_component_register(
    SRCS "../../../components/bsp/src/bsp_display.c" "../../../components/bsp/src/bsp_button.c"
    INCLUDE_DIRS "../../../components/bsp/include"
    REQUIRES button esp_lcd esp_driver_spi esp_driver_ledc esp_driver_i2c esp_adc
)
