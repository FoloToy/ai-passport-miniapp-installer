#include "ui_render.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t full[UI_WIDTH * UI_HEIGHT];
static uint16_t stripes[UI_WIDTH * UI_HEIGHT];

int main(int argc, char **argv)
{
    const char *states[] = {"WAIT", "WIFI", "WIFI READY", "DOWNLOAD", "VERIFY", "DONE", "ERROR", NULL, "UNKNOWN"};
    const unsigned percentages[] = {0, 1, 42, 99, 100, 101, UINT_MAX};
    for (size_t s = 0; s < sizeof(states) / sizeof(states[0]); ++s) {
        for (size_t p = 0; p < sizeof(percentages) / sizeof(percentages[0]); ++p) {
            memset(full, 0xa5, sizeof(full));
            memset(stripes, 0x5a, sizeof(stripes));
            ui_render_strip(full, 0, UI_HEIGHT, states[s], percentages[p]);
            for (int y = 0; y < UI_HEIGHT; y += UI_STRIPE_ROWS)
                ui_render_strip(stripes + y * UI_WIDTH, y, UI_STRIPE_ROWS, states[s], percentages[p]);
            assert(memcmp(full, stripes, sizeof(full)) == 0);
        }
    }
    // The last partial strip must not write beyond the remaining screen rows.
    uint16_t tail[UI_WIDTH * UI_STRIPE_ROWS + 2];
    for (size_t i = 0; i < sizeof(tail) / sizeof(tail[0]); ++i) tail[i] = 0x1234;
    ui_render_strip(tail + 1, 312, UI_STRIPE_ROWS, "DOWNLOAD", UINT_MAX);
    assert(tail[0] == 0x1234);
    for (size_t i = 8 * UI_WIDTH + 1; i < sizeof(tail) / sizeof(tail[0]); ++i)
        assert(tail[i] == 0x1234);
    ui_render_strip(full, 0, UI_HEIGHT, "DOWNLOAD", 100);
    ui_render_strip(stripes, 0, UI_HEIGHT, "DOWNLOAD", UINT_MAX);
    assert(memcmp(full, stripes, sizeof(full)) == 0);
    ui_render_strip(NULL, 0, UI_HEIGHT, "WAIT", 0);
    puts("UI raster tests: PASS (63 state/percentage cases, strip equivalence, bounds, clamping)");
    if (argc == 2) {
        for (size_t s = 0; s < 7; ++s) {
            char path[1024];
            snprintf(path, sizeof(path), "%s/state-%zu.ppm", argv[1], s);
            FILE *f = fopen(path, "wb");
            assert(f);
            ui_render_strip(full, 0, UI_HEIGHT, states[s], 42);
            fprintf(f, "P6\n%d %d\n255\n", UI_WIDTH, UI_HEIGHT);
            for (size_t i = 0; i < UI_WIDTH * UI_HEIGHT; ++i) {
                unsigned value = (uint16_t)((full[i] << 8) | (full[i] >> 8));
                fputc(((value >> 11) & 31) * 255 / 31, f);
                fputc(((value >> 5) & 63) * 255 / 63, f);
                fputc((value & 31) * 255 / 31, f);
            }
            assert(fclose(f) == 0);
        }
    }
    return 0;
}
