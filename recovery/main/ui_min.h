#pragma once

#include "esp_err.h"
#include "installer_screen.h"
#include <stdbool.h>

/* name is the 12-hex BLE serial; it feeds the App install code and the suffix. */
esp_err_t ui_min_init(const char *name);
void ui_min_show(installer_status_t status, unsigned percent, bool phone_connected);
