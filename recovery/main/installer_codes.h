#pragma once
#include "qrcodegen.h"

#define INSTALLER_QR_VERSION 5
typedef struct {
    uint8_t modules[qrcodegen_BUFFER_LEN_FOR_VERSION(INSTALLER_QR_VERSION)];
} installer_code_t;

/* The public BLE serial locates the installer. It is never a binding credential. */
bool installer_make_app_code(const char *serial, installer_code_t *code);
