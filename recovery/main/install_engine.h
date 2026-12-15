#pragma once
#include "esp_err.h"
#include <stdint.h>

#define INSTALL_HINT_APP_BYTES   0x01u
#define INSTALL_HINT_NON_FF_MASK 0x02u

typedef struct {
    const char *url;
    const uint8_t *sha256;
    uint32_t total_size, app_offset; /* app_offset 0: raw app; >=0x10000: merged image */
    uint32_t hint_app_bytes;         /* optional precomputed ESP image size (INSTALL_HINT_APP_BYTES) */
    uint32_t hint_non_ff_mask;       /* optional non-0xFF partition mask (INSTALL_HINT_NON_FF_MASK) */
    uint32_t hint_flags;             /* bitmask of INSTALL_HINT_* */
} install_source_t;

typedef void (*install_progress_t)(unsigned percent);

/* Single-pass streaming install (Plan A + B): writes while verifying SHA-256
 * and ESP image structure, committing 0x8000 and clearing the journal only
 * after every check passes. Falls back to two passes only when a legacy client
 * sends a padded merged image that needs a full non-0xFF scan before planning. */
esp_err_t installer_apply(const install_source_t *source, install_progress_t progress);

/* Called before any partition lookup. Interrupted writes always boot Recovery. */
esp_err_t wifi_install_repair_table(void);
