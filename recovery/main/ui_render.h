#pragma once

#include <stddef.h>
#include <stdint.h>

#define UI_WIDTH 240
#define UI_HEIGHT 320
#define UI_STRIPE_ROWS 24

// Renders panel-ready (big-endian RGB565) pixels into a bounded row strip.
// No allocation, platform calls or full-screen buffer required.
void ui_render_strip(uint16_t *pixels, int y, int rows,
                     const char *status, unsigned percent);
