/* Installer screen ported from FoloToy/ai-passport-default-firmware
 * recovery/main/installer_screen.c (dark theme only, no back/self-update). */
#include "installer_screen.h"
#include "installer_glyphs.h"
#include "installer_wechat.h"
#include <stdio.h>
#include <string.h>

enum { BG = 0x0021, INK = 0xe71d, ACCENT = 0x07ff, SURFACE = 0x0884, LINE = 0x236a, ACTION = 0x0021 };

typedef struct { int y, h; uint16_t *px; } band_t;

static void rect(band_t *b, int x, int y, int w, int h, uint16_t color)
{
    if (x < 0 || x + w > 240 || w <= 0) return;
    int begin = y > b->y ? y : b->y, end = y + h < b->y + b->h ? y + h : b->y + b->h;
    for (int row = begin; row < end; row++)
        for (int i = 0; i < w; i++) b->px[(row - b->y) * 240 + x + i] = color;
}

static uint32_t next(const unsigned char **p)
{
    uint32_t c = *(*p)++;
    if (c < 128) return c;
    unsigned n = c < 224 ? 1 : 2;
    c &= n == 1 ? 31 : 15;
    while (n-- > 0) c = (c << 6) | (*(*p)++ & 63);
    return c;
}

static const iglyph_t *glyph(uint32_t cp)
{
    unsigned a = 0, z = sizeof(iglyphs) / sizeof(*iglyphs);
    while (a < z) { unsigned mid = (a + z) / 2; if (iglyphs[mid].cp < cp) a = mid + 1; else z = mid; }
    return a < sizeof(iglyphs) / sizeof(*iglyphs) && iglyphs[a].cp == cp ? &iglyphs[a] : 0;
}

static int label_width(const char *s)
{
    int width = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) { const iglyph_t *g = glyph(next(&p)); if (g) width += g->w; }
    return width;
}

static uint16_t ink(uint16_t bg, uint16_t fg, unsigned n)
{
    if (n == 3) return fg;
    unsigned r = ((bg >> 11) * (3 - n) + (fg >> 11) * n + 1) / 3;
    unsigned g = (((bg >> 5) & 63) * (3 - n) + ((fg >> 5) & 63) * n + 1) / 3;
    unsigned b = ((bg & 31) * (3 - n) + (fg & 31) * n + 1) / 3;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* x < 0 centres the text. Glyphs are 24 px tall, 2-bit coverage. */
static void label(band_t *b, int x, int y, const char *s, uint16_t color)
{
    if (y >= b->y + b->h || y + 24 <= b->y) return;
    if (x < 0) x = (240 - label_width(s)) / 2;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        const iglyph_t *g = glyph(next(&p));
        if (!g) continue;
        for (int row = 0; row < 24; row++) {
            if (y + row < b->y || y + row >= b->y + b->h) continue;
            for (int i = 0; i < g->w; i++) {
                unsigned point = row * g->w + i;
                unsigned coverage = (igbits[g->off + point / 4] >> (6 - 2 * (point % 4))) & 3;
                if (x + i >= 0 && x + i < 240 && coverage) {
                    uint16_t *px = &b->px[(row + y - b->y) * 240 + x + i];
                    *px = ink(*px, color, coverage);
                }
            }
        }
        x += g->w;
    }
}

static bool locked(installer_status_t status)
{
    return status == I_TRANSFER || status == I_DONE || status == I_UNAVAILABLE;
}

static bool app_code_available(const installer_screen_t *s)
{
    return s->phone_connected && s->app_code && !locked(s->status);
}

void installer_key(installer_screen_t *s, installer_key_t key)
{
    if (!s->phone_connected && !locked(s->status)) {
        s->page = (s->page + (key == INSTALL_KEY_UP ? 2u : 1u)) % 3u;
        return;
    }
    if (!app_code_available(s)) return;
    if (key == INSTALL_KEY_CONFIRM) {
        if (s->show_app_code) s->show_app_code = false;
        else if (s->focus == 1) s->show_app_code = true;
    } else if (!s->show_app_code) s->focus = 1 - s->focus;
}

static void wechat_code(band_t *band)
{
    const int x = (240 - WECHAT_SIZE) / 2, y = 64;
    for (int row = band->y; row < band->y + band->h; ++row) {
        if (row < y || row >= y + WECHAT_SIZE) continue;
        for (int col = 0; col < WECHAT_SIZE; ++col) {
            size_t offset = (size_t)(row - y) * WECHAT_SIZE + col;
            bool dark = wechat_bits[offset / 8] & (0x80 >> (offset % 8));
            band->px[(row - band->y) * 240 + x + col] = dark ? 0x0000 : 0xffff;
        }
    }
}

/* Draws a QR code centred in a box x 0..240, y top..top+box. */
static void qr_code(band_t *band, const installer_code_t *qr, int top, int box)
{
    if (!qr || !qr->modules[0]) return;
    const int quiet = 2, size = qrcodegen_getSize(qr->modules);
    const int scale = box / (size + quiet * 2);
    const int width = (size + quiet * 2) * scale;
    const int x = (240 - width) / 2, y = top + (box - width) / 2;
    rect(band, x, y, width, width, 0xffff);
    for (int row = 0; row < size; ++row) {
        int top = y + (row + quiet) * scale;
        if (top >= band->y + band->h || top + scale <= band->y) continue;
        for (int col = 0; col < size; ++col)
            if (qrcodegen_getModule(qr->modules, col, row))
                rect(band, x + (col + quiet) * scale, top, scale, scale, 0);
    }
}

static void entry(band_t *b, int y, const char *title, bool selected)
{
    rect(b, 16, y, 208, 46, selected ? ACCENT : LINE);
    if (!selected) rect(b, 17, y + 1, 206, 44, SURFACE);
    label(b, -1, y + 11, title, selected ? ACTION : INK);
}

void installer_band(const installer_screen_t *s, int y, int height, uint16_t *pixels)
{
    band_t b = { y, height, pixels };
    for (int i = 0; i < 240 * height; i++) pixels[i] = BG;
    label(&b, 12, 6, "无线安装器", ACCENT);
    char id[28];
    snprintf(id, sizeof id, "设备 %s", s->suffix);
    label(&b, 132, 6, id, INK);
    rect(&b, 12, 32, 216, 1, LINE);
    if (s->status == I_UNAVAILABLE) {
        label(&b, -1, 118, "安装器未就绪", ACCENT);
        label(&b, -1, 166, "请重新刷入完整固件", INK);
        return;
    }
    if (!locked(s->status)) {
        if (!s->phone_connected) {
            /* Mini program and App share this one screen: same code, same pairing. */
            /* Three codes, switched with the keys: mini program, Android, iOS. */
            static const char *const titles[] = { "微信扫码打开小程序", "安卓手机扫码下载 App",
                                                  "iPhone 扫码用 TestFlight" };
            unsigned page = s->page < 3 ? s->page : 0;
            label(&b, -1, 38, titles[page], ACCENT);
            if (page == 0) wechat_code(&b);
            else qr_code(&b, page == 1 ? s->android_code : s->ios_code, 64, 176);
            char connect[64];
            snprintf(connect, sizeof connect, "在「设备」选尾号 %s", s->suffix);
            label(&b, -1, 246, connect, INK);
            label(&b, -1, 270, "安装玩法会覆盖当前玩法", INK);
            char hint[40];
            snprintf(hint, sizeof hint, "上下键切换  %u/3", page + 1);
            label(&b, -1, 296, hint, ACCENT);
            return;
        }
        if (s->show_app_code && app_code_available(s)) {
            label(&b, -1, 38, "App 安装码", ACCENT);
            qr_code(&b, s->app_code, 66, 184);
            label(&b, -1, 255, "在已连接的 App 中", INK);
            label(&b, -1, 279, "点「扫一扫安装」", ACCENT);
            return;
        }
    }

    static const char *const states[] = { "扫码安装", "手机已连接", "正在连接 Wi-Fi", "设备已联网",
                                          "正在安装", "安装完成", "Wi-Fi 未连接", "安装未完成", "玩法不兼容" };
    bool writing = s->status == I_TRANSFER || s->status == I_DONE;
    rect(&b, 14, 64, 212, 36, SURFACE);
    label(&b, -1, 70, s->status == I_TRANSFER && s->percent < 40 ? "正在校验玩法" : states[s->status], ACCENT);
    if (writing) {
        char value[10];
        snprintf(value, sizeof value, "%u%%", s->percent);
        label(&b, -1, 145, value, INK);
        rect(&b, 22, 184, 196, 9, LINE);
        if (s->percent) rect(&b, 22, 184, 196 * (int)s->percent / 100, 9, ACCENT);
        label(&b, -1, 227, s->status == I_DONE ? "即将重启" : "请保持设备开机", INK);
        return;
    }
    if (s->status == I_ONLINE) {
        label(&b, -1, 141, "在手机上打开玩法社区", INK);
        label(&b, -1, 180, "选玩法，点「安装」", ACCENT);
    } else if (s->status == I_WIFI) {
        label(&b, -1, 151, "请等设备连上 Wi-Fi", INK);
    } else if (s->status == I_INCOMPATIBLE || s->status == I_ERROR) {
        label(&b, -1, 141, s->status == I_INCOMPATIBLE ? "请在手机上换个玩法" : "请在手机上重新选玩法", INK);
        label(&b, -1, 180, "再点「安装」", ACCENT);
    } else {
        label(&b, -1, 141, "手机选 2.4 GHz Wi-Fi", INK);
        label(&b, -1, 180, "输入密码，点连接", ACCENT);
    }
    if (app_code_available(s)) {
        entry(&b, 223, "显示 App 安装码", s->focus == 1);
        label(&b, -1, 290, "上中切换 · 下键确认", INK);
    }
}
