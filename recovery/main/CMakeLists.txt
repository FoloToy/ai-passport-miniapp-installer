idf_component_register(
    SRCS "recovery_main.c" "ui_min.c" "ui_render.c" "wifi_install.c" "install_layout.c"
    INCLUDE_DIRS "."
    REQUIRES display_min bt mbedtls nvs_flash spi_flash esp_wifi esp_netif esp_http_client bootloader_support
)
