#pragma once
#include "qrcodegen.h"

/* Built at runtime from these URLs, so each code costs only its text in
 * flash. ECC starts at L (boosted when it fits) to keep modules large: the
 * 91-byte APK link fits version 5. */
#define INSTALLER_QR_VERSION 6
#define INSTALLER_ANDROID_URL "https://s.folotoy.cn/tools/ai-passport-desktop/android/v0.3.2/AI-Passport-Android-0.3.2.apk"
#define INSTALLER_IOS_URL "https://testflight.apple.com/join/STtd3dbU"
typedef struct {
    uint8_t modules[qrcodegen_BUFFER_LEN_FOR_VERSION(INSTALLER_QR_VERSION)];
} installer_code_t;

bool installer_make_url_code(const char *url, installer_code_t *code);
/* The public BLE serial locates the installer. It is never a binding credential. */
bool installer_make_app_code(const char *serial, installer_code_t *code);
