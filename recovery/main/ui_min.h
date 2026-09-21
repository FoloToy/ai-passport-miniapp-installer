#pragma once

#include "esp_err.h"

esp_err_t ui_min_init(void);
void ui_min_show(const char *status, unsigned percent);
