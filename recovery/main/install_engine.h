#pragma once
#include "esp_err.h"
#include <stdint.h>

typedef struct {
    const char *url;
    const uint8_t *sha256;
    uint32_t total_size, app_offset; /* app_offset 0: raw app; 0x10000: merged image */
} install_source_t;

typedef void (*install_progress_t)(unsigned percent);

/* Downloads twice: the first pass only verifies, the second writes. Nothing
 * is erased unless the package SHA-256, image checksum and layout all pass. */
esp_err_t installer_apply(const install_source_t *source, install_progress_t progress);

/* Called before any partition lookup. Interrupted writes always boot Recovery. */
esp_err_t wifi_install_repair_table(void);
