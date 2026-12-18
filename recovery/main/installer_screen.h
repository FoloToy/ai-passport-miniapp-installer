#pragma once
#include "installer_codes.h"
#include <stdbool.h>
#include <stdint.h>

/* Installer screen ported from FoloToy/ai-passport-default-firmware
 * recovery/main/installer_screen.c, with runtime ZH/EN language toggle.
 * Pure layout: no ESP-IDF, so it can be host tested. */
typedef enum { I_WAIT, I_CONNECTED, I_WIFI, I_ONLINE, I_TRANSFER, I_DONE,
               I_WIFI_ERROR, I_ERROR, I_INCOMPATIBLE, I_UNAVAILABLE } installer_status_t;
typedef enum { INSTALL_KEY_UP, INSTALL_KEY_MIDDLE, INSTALL_KEY_CONFIRM } installer_key_t;
typedef enum { INSTALL_LANG_ZH = 0, INSTALL_LANG_EN = 1 } installer_lang_t;
typedef struct {
    installer_status_t status;
    installer_lang_t lang;
    unsigned percent;
    /* Once a phone is connected, focus 1 is the "show App code" entry. */
    unsigned focus;
    bool show_app_code, phone_connected;
    char suffix[5];
    const installer_code_t *app_code;
} installer_screen_t;

/* Returns true when the key press toggled screen->lang so callers can persist it. */
bool installer_key(installer_screen_t *screen, installer_key_t key);
/* Renders rows [y, y+height) of the 240x320 screen as RGB565. */
void installer_band(const installer_screen_t *screen, int y, int height, uint16_t *pixels);
