#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Layout planner ported from FoloToy/ai-passport-default-firmware (5205b83).
 * The device identity lives at 0x356000. Apps that reach it are installed only
 * after it has been copied to the vault at 0x6b4000. */
#define PASSPORT_ID_START 0x356000u
#define PASSPORT_ID_END 0x35a000u
#define INSTALL_TABLE_SIZE 0xc00u
#define INSTALL_MAX_PARTS 30
#define INSTALL_ID_VAULT_START 0x6b4000u
#define INSTALL_ID_VAULT_SIZE 0x4000u
#define INSTALL_DATA_END INSTALL_ID_VAULT_START
#define INSTALL_JOURNAL 0x6b8000u
#define INSTALL_JOURNAL_MAGIC 0x49505234u
/* Second journal word: the vault holds a verified copy, 0x356000 may be damaged. */
#define INSTALL_VAULTED_MAGIC 0x56494434u
#define INSTALL_BACKUP 0x6b9000u
#define INSTALL_DIRECT_APP_LIMIT (PASSPORT_ID_START-0x10000u)
#define INSTALL_APP_LIMIT (INSTALL_DATA_END-0x10000u)

typedef struct {
    uint32_t source, target, size, flags;
    uint8_t type, subtype;
    char label[17];
    bool preserve;
    bool copy; /* OTA selection records and 100%-empty partitions are erased, not copied. */
    bool empty; /* true when source partition has zero non-0xFF bytes in the package. */
} install_part_t;
typedef struct {
    install_part_t parts[INSTALL_MAX_PARTS];
    unsigned count;
    uint32_t app_size;
    bool vault_identity; /* true when app/data spans 0x356000 after vaulting cardid to 0x6b4000 */
    uint8_t table[INSTALL_TABLE_SIZE];
} install_layout_t;
/* Input MD5 must be checked by the caller. Output MD5 is filled by the caller. */
bool install_layout_build(const uint8_t *table, install_layout_t *plan);
bool install_layout_build_for_app(const uint8_t *table, uint32_t app_offset, uint32_t app_bytes, uint32_t total_size, install_layout_t *plan);
bool install_layout_build_for_app_ex(const uint8_t *table, uint32_t app_offset, uint32_t app_bytes, uint32_t total_size, uint32_t non_ff_mask, bool has_non_ff_mask, install_layout_t *plan);

bool install_writable(uint32_t at,uint32_t size);
bool install_writable_vaulted(uint32_t at,uint32_t size);
