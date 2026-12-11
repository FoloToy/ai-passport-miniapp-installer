#pragma once
#include "installer_codes.h"
#include <stdbool.h>
#include <stdint.h>

/* Installer screen ported from FoloToy/ai-passport-default-firmware
 * recovery/main/installer_screen.c, without its theme, back and self-update
 * parts. Pure layout: no ESP-IDF, so it can be host tested. */
typedef enum { I_WAIT, I_CONNECTED, I_WIFI, I_ONLINE, I_TRANSFER, I_DONE,
               I_WIFI_ERROR, I_ERROR, I_INCOMPATIBLE, I_UNAVAILABLE } installer_status_t;
typedef enum { INSTALL_KEY_UP, INSTALL_KEY_MIDDLE, INSTALL_KEY_CONFIRM } installer_key_t;
typedef struct {
    installer_status_t status;
    unsigned percent;
    /* Once a phone is connected, focus 1 is the "show App code" entry. */
    unsigned focus;
    /* Before a phone connects: 0 WeChat mini program, 1 Android APK, 2 iOS TestFlight. */
    unsigned page;
    bool show_app_code, phone_connected;
    char suffix[5];
    const installer_code_t *app_code, *android_code, *ios_code;
} installer_screen_t;

void installer_key(installer_screen_t *screen, installer_key_t key);
/* Renders rows [y, y+height) of the 240x320 screen as RGB565. */
void installer_band(const installer_screen_t *screen, int y, int height, uint16_t *pixels);
