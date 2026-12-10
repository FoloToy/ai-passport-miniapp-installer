#include "install_stream.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t image[256];

/* Two segments (5 and 7 bytes), checksum padded to 16 bytes, optional hash. */
static uint32_t build(bool appended)
{
    memset(image, 0, sizeof(image));
    image[0] = 0xe9; image[1] = 2; image[12] = 5; image[23] = appended;
    uint32_t at = 24;
    uint8_t checksum = 0xef;
    const unsigned lengths[2] = { 5, 7 };
    for (unsigned s = 0; s < 2; s++) {
        image[at + 4] = lengths[s];
        at += 8;
        for (unsigned i = 0; i < lengths[s]; i++) { image[at] = (uint8_t)(0x30 + s * 16 + i); checksum ^= image[at++]; }
    }
    uint32_t total = (at + 16u) & ~15u;
    image[total - 1] = checksum;
    return total + (appended ? 32u : 0u);
}

static bool feed(uint32_t bytes, size_t chunk, uint32_t limit, install_stream_t *s)
{
    memset(s, 0, sizeof(*s));
    for (uint32_t at = 0; at < bytes; at += chunk) {
        size_t n = bytes - at < chunk ? bytes - at : chunk;
        if (!install_stream_feed(s, image + at, n, limit)) return false;
    }
    return true;
}

int main(void)
{
    install_stream_t s;
    uint32_t size = build(false);
    assert(size == 64);
    for (size_t chunk = 1; chunk <= 70; chunk++) {
        assert(feed(size, chunk, 0x600000, &s) && s.complete && s.size == 64 && !s.appended);
    }
    /* Data after the application (merged packages) is ignored. */
    assert(feed(sizeof(image), 4096, 0x600000, &s) && s.complete && s.size == 64);
    assert(feed(size - 1, 4096, 0x600000, &s) && !s.complete);

    size = build(true);
    assert(feed(size, 7, 0x600000, &s) && s.complete && s.size == 96 && s.appended);

    build(false); image[63] ^= 1;
    assert(!feed(64, 4096, 0x600000, &s));          /* bad checksum */
    build(false);
    assert(!feed(64, 4096, 48, &s));                /* larger than the limit */
    build(false); image[0] = 0;
    assert(!feed(64, 4096, 0x600000, &s));          /* not an ESP image */
    build(false); image[12] = 0;
    assert(!feed(64, 4096, 0x600000, &s));          /* not ESP32-C3 */
    build(false); image[1] = 17;
    assert(!feed(64, 4096, 0x600000, &s));          /* too many segments */
    puts("Recovery image stream tests: PASS");
    return 0;
}
