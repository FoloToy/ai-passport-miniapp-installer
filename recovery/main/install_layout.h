#pragma once
#include <stdbool.h>
#include <stdint.h>
#define INSTALL_TABLE_SIZE 0xc00u
#define INSTALL_MAX_PARTS 30
#define INSTALL_DATA_END 0x6b8000u
#define INSTALL_JOURNAL 0x6b8000u
#define INSTALL_JOURNAL_MAGIC 0x49505234u
#define INSTALL_BACKUP 0x6b9000u
#define INSTALL_APP_LIMIT 0x600000u

typedef struct {
    uint32_t source, target, size;
    uint8_t type, subtype;
    char label[17];
    bool copy; /* OTA selection records are always reset to the factory app. */
} install_part_t;
typedef struct {
    install_part_t parts[INSTALL_MAX_PARTS];
    unsigned count;
    uint32_t app_size;
    uint8_t table[INSTALL_TABLE_SIZE];
} install_layout_t;
/* Input MD5 must be checked by the caller. Output MD5 is filled by the caller. */
bool install_layout_build(const uint8_t *table, install_layout_t *plan);
/* Every erase and write must stay between the partition table and the journal. */
bool install_writable(uint32_t at, uint32_t size);
