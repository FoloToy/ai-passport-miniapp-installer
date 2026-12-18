idf_component_register(
    SRCS "recovery_main.c" "ui_min.c" "wifi_install.c" "install_layout.c" "install_engine.c" "install_stream.c" "installer_screen.c" "installer_codes.c"
    INCLUDE_DIRS "."
    REQUIRES display_min installer_qr bt mbedtls nvs_flash spi_flash esp_wifi esp_coex esp_netif esp_http_client bootloader_support
)
if(PASSPORT_REGION STREQUAL "intl")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PASSPORT_INTL=1)
endif()
