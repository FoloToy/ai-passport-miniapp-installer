// Local visual derivative of SHLcy's installer; original FoloToy MIT license retained.
#include "ui_render.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static const uint8_t GLYPHS[36][5] = {
    {0x7e,0x11,0x11,0x11,0x7e}, {0x7f,0x49,0x49,0x49,0x36},
    {0x3e,0x41,0x41,0x41,0x22}, {0x7f,0x41,0x41,0x22,0x1c},
    {0x7f,0x49,0x49,0x49,0x41}, {0x7f,0x09,0x09,0x09,0x01},
    {0x3e,0x41,0x49,0x49,0x7a}, {0x7f,0x08,0x08,0x08,0x7f},
    {0x41,0x41,0x7f,0x41,0x41}, {0x20,0x40,0x41,0x3f,0x01},
    {0x7f,0x08,0x14,0x22,0x41}, {0x7f,0x40,0x40,0x40,0x40},
    {0x7f,0x02,0x0c,0x02,0x7f}, {0x7f,0x04,0x08,0x10,0x7f},
    {0x3e,0x41,0x41,0x41,0x3e}, {0x7f,0x09,0x09,0x09,0x06},
    {0x3e,0x41,0x51,0x21,0x5e}, {0x7f,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7f,0x01,0x01},
    {0x3f,0x40,0x40,0x40,0x3f}, {0x1f,0x20,0x40,0x20,0x1f},
    {0x7f,0x20,0x18,0x20,0x7f}, {0x63,0x14,0x08,0x14,0x63},
    {0x03,0x04,0x78,0x04,0x03}, {0x61,0x51,0x49,0x45,0x43},
    {0x3e,0x51,0x49,0x45,0x3e}, {0x00,0x42,0x7f,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4b,0x31},
    {0x18,0x14,0x12,0x7f,0x10}, {0x27,0x45,0x45,0x45,0x39},
    {0x3c,0x4a,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1e},
};

typedef struct {
    uint16_t *pixels;
    int y;
    int rows;
} canvas_t;

typedef enum { WAIT, WIFI, READY, DOWNLOAD, VERIFY, DONE, ERROR } state_t;

// RGB888 constants keep the palette readable. The ST7789 consumes high byte first.
static uint16_t color(unsigned rgb)
{
    uint16_t v = (uint16_t)(((rgb >> 8) & 0xf800) |
                            ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f));
    return (uint16_t)((v << 8) | (v >> 8));
}

#define PAPER 0xF4F3E9
#define INK 0x183F38
#define MUTED 0x526A61
#define MINT 0xDAE9DD
#define ACCENT 0x246858
#define LINE 0xCCD7CC
#define WHITE 0xFFFFFF
#define ROSE 0xF4DED3
#define RED 0xA84332

static void rect(canvas_t *c, int x, int y, int w, int h, unsigned rgb)
{
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < c->y) y = c->y;
    if (x1 > UI_WIDTH) x1 = UI_WIDTH;
    if (y1 > c->y + c->rows) y1 = c->y + c->rows;
    uint16_t value = color(rgb);
    for (int yy = y; yy < y1; ++yy)
        for (int xx = x; xx < x1; ++xx)
            c->pixels[(yy - c->y) * UI_WIDTH + xx] = value;
}

static void round_rect(canvas_t *c, int x, int y, int w, int h, int r, unsigned rgb)
{
    // Integer circular corners, clipped before rasterization to avoid redrawing
    // the entire card for every DMA strip.
    int start = y > c->y ? y : c->y;
    int end = y + h < c->y + c->rows ? y + h : c->y + c->rows;
    for (int yy = start; yy < end; ++yy) {
        int dy = yy - y < r ? r - 1 - (yy - y) :
                 (yy >= y + h - r ? yy - (y + h - r) : 0);
        int inset = 0;
        while (inset < r && (r - inset - 1) * (r - inset - 1) + dy * dy > r * r)
            ++inset;
        rect(c, x + inset, yy, w - 2 * inset, 1, rgb);
    }
}

static const uint8_t *glyph(char ch)
{
    static const uint8_t percent[5] = {0x63, 0x13, 0x08, 0x64, 0x63};
    static const uint8_t dot[5] = {0, 0x60, 0x60, 0, 0};
    static const uint8_t dash[5] = {0x08, 0x08, 0x08, 0x08, 0x08};
    if (ch >= 'A' && ch <= 'Z') return GLYPHS[ch - 'A'];
    if (ch >= '0' && ch <= '9') return GLYPHS[26 + ch - '0'];
    if (ch == '%') return percent;
    if (ch == '.') return dot;
    if (ch == '-') return dash;
    return NULL;
}

static void text(canvas_t *c, int x, int y, const char *s, int scale, unsigned rgb)
{
    for (; *s; ++s, x += 6 * scale) {
        const uint8_t *bits = glyph(*s);
        if (!bits) continue;
        for (int col = 0; col < 5; ++col)
            for (int row = 0; row < 7; ++row)
                if (bits[col] & (1u << row))
                    rect(c, x + col * scale, y + row * scale, scale, scale, rgb);
    }
}

static void centered(canvas_t *c, int y, const char *s, int scale, unsigned rgb)
{
    int width = (int)strlen(s) * 6 * scale - scale;
    text(c, (UI_WIDTH - width) / 2, y, s, scale, rgb);
}

static state_t parse_state(const char *s)
{
    if (!s) return WAIT;
    if (!strcmp(s, "WIFI")) return WIFI;
    if (!strcmp(s, "WIFI READY")) return READY;
    if (!strcmp(s, "DOWNLOAD")) return DOWNLOAD;
    if (!strcmp(s, "VERIFY")) return VERIFY;
    if (!strcmp(s, "DONE")) return DONE;
    if (!strcmp(s, "ERROR")) return ERROR;
    return WAIT;
}

static void stroke(canvas_t *c, int x0, int y0, int x1, int y1, unsigned rgb)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int error = dx + dy;
    for (;;) {
        rect(c, x0, y0, 3, 3, rgb);
        if (x0 == x1 && y0 == y1) break;
        int twice = 2 * error;
        if (twice >= dy) { error += dy; x0 += sx; }
        if (twice <= dx) { error += dx; y0 += sy; }
    }
}

static void icon(canvas_t *c, state_t state, unsigned accent)
{
    round_rect(c, 32, 151, 48, 48, 12, accent);
    if (state == WAIT) {
        round_rect(c, 46, 158, 20, 33, 3, WHITE);
        rect(c, 49, 163, 14, 20, accent);
        rect(c, 53, 186, 6, 2, accent);
    } else if (state == WIFI || state == READY) {
        stroke(c, 41, 169, 55, 161, WHITE);
        stroke(c, 55, 161, 69, 169, WHITE);
        stroke(c, 47, 177, 55, 172, WHITE);
        stroke(c, 55, 172, 63, 177, WHITE);
        round_rect(c, 54, 184, 5, 5, 2, WHITE);
    } else if (state == DOWNLOAD) {
        rect(c, 54, 160, 4, 20, WHITE);
        stroke(c, 47, 173, 55, 181, WHITE);
        stroke(c, 55, 181, 63, 173, WHITE);
        rect(c, 43, 187, 26, 3, WHITE);
    } else if (state == ERROR) {
        round_rect(c, 54, 161, 4, 18, 2, WHITE);
        rect(c, 54, 185, 4, 4, WHITE);
    } else if (state == DONE) {
        stroke(c, 43, 174, 52, 183, WHITE);
        stroke(c, 52, 183, 67, 166, WHITE);
    } else {
        // A shield denotes validation, without implying that it has succeeded.
        stroke(c, 43, 164, 55, 160, WHITE);
        stroke(c, 55, 160, 67, 164, WHITE);
        stroke(c, 43, 164, 45, 181, WHITE);
        stroke(c, 67, 164, 65, 181, WHITE);
        stroke(c, 45, 181, 55, 190, WHITE);
        stroke(c, 65, 181, 55, 190, WHITE);
    }
}

void ui_render_strip(uint16_t *pixels, int y, int rows, const char *status, unsigned percent)
{
    if (!pixels || y < 0 || y >= UI_HEIGHT || rows <= 0) return;
    if (rows > UI_HEIGHT - y) rows = UI_HEIGHT - y;
    canvas_t c = {pixels, y, rows};
    state_t state = parse_state(status);
    if (percent > 100) percent = 100;
    unsigned accent = state == ERROR ? RED : ACCENT;
    const char *titles[] = {"CONNECT PHONE", "JOINING WIFI", "YOU ARE ONLINE",
                            "INSTALLING", "CHECKING PLAY", "ALL SET", "LET US RETRY"};
    const char *hints[] = {"OPEN AI PASSPORT", "CONNECTING TO YOUR", "CHOOSE A PLAY IN THE",
                           "KEEP DEVICE POWERED", "VALIDATING YOUR PLAY", "YOUR PLAY WILL", "CHECK THE MINI PROGRAM"};
    const char *details[] = {"WECHAT MINI PROGRAM", "2.4 GHZ NETWORK", "MINI PROGRAM TO BEGIN",
                             "PLEASE STAY CONNECTED", "PLEASE KEEP POWER ON", "START SHORTLY", "FOR DETAILS AND RETRY"};
    const char *badges[] = {"WELCOME", "CONNECT", "READY", "TRANSFER", "VERIFY", "COMPLETE", "ATTENTION"};
    rect(&c, 0, y, UI_WIDTH, rows, PAPER);
    round_rect(&c, 16, 18, 22, 22, 6, INK);
    text(&c, 21, 25, "AI", 1, PAPER);
    text(&c, 47, 26, "PASSPORT", 1, INK);
    text(&c, 165, 26, "PLAY LAB", 1, MUTED);
    text(&c, 16, 57, "PLAY INSTALLER", 2, INK);
    text(&c, 17, 80, "A NEW PLAY STARTS HERE", 1, MUTED);

    // Steps show the current phase, never a fabricated progress percentage.
    int active = state == WAIT ? 0 : (state == WIFI ? 1 : 2);
    const char *steps[] = {"1 PHONE", "2 WIFI", "3 PLAY"};
    for (int i = 0; i < 3; ++i) {
        int x = 16 + i * 71;
        unsigned bg = state == ERROR ? LINE : (i == active ? INK : MINT);
        round_rect(&c, x, 104, 66, 23, 7, bg);
        text(&c, x + 12, 112, steps[i], 1, i == active && state != ERROR ? WHITE : MUTED);
    }

    round_rect(&c, 16, 140, 208, 137, 16, state == ERROR ? ROSE : MINT);
    icon(&c, state, accent);
    if (state == DOWNLOAD) {
        char number[8];
        snprintf(number, sizeof(number), "%u%%", percent);
        text(&c, 211 - ((int)strlen(number) * 18 - 3), 164, number, 3, INK);
    } else {
        text(&c, 94, 164, badges[state], 1, accent);
        text(&c, 94, 181, "INSTALL MODE", 1, MUTED);
    }
    centered(&c, 210, titles[state], 2, state == ERROR ? RED : INK);
    if (state == DOWNLOAD) {
        round_rect(&c, 32, 234, 176, 8, 4, LINE);
        int width = (int)(176 * percent / 100);
        if (width) round_rect(&c, 32, 234, width, 8, width < 8 ? width / 2 : 4, accent);
        centered(&c, 256, "KEEP POWER ON", 1, MUTED);
    } else {
        centered(&c, 242, hints[state], 1, MUTED);
        centered(&c, 257, details[state], 1, MUTED);
    }
    for (int x = 18; x < 224; x += 6) rect(&c, x, 290, 3, 1, LINE);
    centered(&c, 304, "AI PASSPORT  -  PLAY YOUR WAY", 1, MUTED);
}
