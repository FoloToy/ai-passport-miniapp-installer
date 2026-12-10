/* Ported from FoloToy/ai-passport-default-firmware recovery/main/install_stream.c. */
#include "install_stream.h"
#include <string.h>

bool install_stream_feed(install_stream_t *s, const uint8_t *bytes, size_t count, uint32_t limit)
{
    while (count && !s->complete) {
        if (s->offset < s->next_header) {
            size_t skip = s->next_header - s->offset;
            if (skip > count) skip = count;
            for (size_t i = 0; i < skip; i++) s->checksum ^= bytes[i];
            s->offset += skip; bytes += skip; count -= skip;
            continue;
        }
        if (s->size) {
            /* Padding up to the checksum byte, then the optional SHA-256 trailer. */
            size_t n = s->size - s->offset;
            if (n > count) n = count;
            uint32_t check = s->size - (s->appended ? 32u : 0u) - 1u;
            if (check >= s->offset && check < s->offset + n && bytes[check - s->offset] != s->checksum) return false;
            s->offset += n; bytes += n; count -= n;
            s->complete = s->offset == s->size;
            continue;
        }
        unsigned need = s->valid_header ? 8u : 24u;
        size_t n = need - s->have;
        if (n > count) n = count;
        memcpy(s->header + s->have, bytes, n);
        s->offset += n; s->have += n; bytes += n; count -= n;
        if (s->have < need) continue;
        s->have = 0;
        if (!s->valid_header) {
            /* ESP32-C3 (chip id 5) image with 1..16 segments. */
            if (s->header[0] != 0xe9 || !s->header[1] || s->header[1] > 16 ||
                s->header[12] != 5 || s->header[13] || s->header[23] > 1) return false;
            s->valid_header = true; s->checksum = 0xef;
            s->segments = s->header[1]; s->appended = s->header[23];
        } else {
            uint32_t len = (uint32_t)s->header[4] | (uint32_t)s->header[5] << 8 |
                           (uint32_t)s->header[6] << 16 | (uint32_t)s->header[7] << 24;
            if (s->offset > limit || len > limit - s->offset) return false;
            s->next_header = s->offset + len;
            if (++s->seen == s->segments) {
                uint32_t total = (s->next_header + 16u) & ~15u;
                s->size = total + (s->appended ? 32u : 0u);
                if (s->size > limit) return false;
            }
        }
    }
    return true;
}
