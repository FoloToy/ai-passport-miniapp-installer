#pragma once
#include "qrcodegen.h"

/* Built at runtime, so each code costs only its text in flash. ECC starts at
 * L and is boosted when it fits, which keeps the modules large. */
#define INSTALLER_QR_VERSION 6
/* One page on our own site for Android and iPhone. Store links change (new APK
 * versions, TestFlight to App Store) and this screen can't, so don't put them here. */
#define INSTALLER_APP_URL "https://ai-passport.folotoy.cn/get-app/"
typedef struct {
    uint8_t modules[qrcodegen_BUFFER_LEN_FOR_VERSION(INSTALLER_QR_VERSION)];
} installer_code_t;

bool installer_make_url_code(const char *url, installer_code_t *code);
/* The public BLE serial locates the installer. It is never a binding credential. */
bool installer_make_app_code(const char *serial, installer_code_t *code);
