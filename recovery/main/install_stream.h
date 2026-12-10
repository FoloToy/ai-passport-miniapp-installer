#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Walks ESP image headers without buffering segments, so the installer can
 * learn the real application size and check its checksum before erasing.
 * Merged packages may carry unrelated data after the application; offsets
 * are relative to the application start. */
typedef struct {
    uint32_t offset, next_header, size;
    uint8_t header[24], have, segments, seen, checksum;
    bool valid_header, appended, complete;
} install_stream_t;

/* Returns false on a malformed image or one larger than limit. */
bool install_stream_feed(install_stream_t *s, const uint8_t *bytes, size_t count, uint32_t limit);
