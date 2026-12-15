#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#define INSTALL_URL_MAX 512

typedef enum {
    INSTALL_EVENT_AP = 1,
    INSTALL_EVENT_WIFI_CONNECTED,
    INSTALL_EVENT_WIFI_CONNECTING,
    INSTALL_EVENT_WIFI_FAILED,
    INSTALL_EVENT_PROGRESS,
    INSTALL_EVENT_DONE,
    INSTALL_EVENT_FAILED,
    INSTALL_EVENT_WIFI_LOST,
} install_event_t;

typedef void (*install_event_cb_t)(install_event_t event, uint32_t value,
                                   const char *text, int8_t rssi);

esp_err_t wifi_install_init(install_event_cb_t callback);
esp_err_t wifi_install_scan(void);
esp_err_t wifi_install_connect(const char *ssid, const char *password);
esp_err_t wifi_install_download(const char *url, uint32_t total_size,
                                const uint8_t sha256[32], uint32_t app_offset);
esp_err_t wifi_install_download_ex(const char *url, uint32_t total_size,
                                   const uint8_t sha256[32], uint32_t app_offset,
                                   uint32_t hint_app_bytes, uint32_t hint_non_ff_mask,
                                   uint32_t hint_flags);
bool wifi_install_connected(void);
/* Claims the installer for one download or a reboot; false while one is running. */
bool wifi_install_reserve(void);
