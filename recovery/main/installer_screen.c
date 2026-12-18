/* Installer screen ported from FoloToy/ai-passport-default-firmware
 * recovery/main/installer_screen.c (dark theme, runtime ZH/EN toggle). */
#include "installer_screen.h"
#include "installer_glyphs.h"
#include "installer_wechat.h"
#include <stdio.h>
#include <string.h>

enum { BG = 0x0021, INK = 0xe71d, ACCENT = 0x07ff, SURFACE = 0x0884, LINE = 0x236a, ACTION = 0x0021 };

#define TR(s, zh, en) ((s)->lang == INSTALL_LANG_EN ? (en) : (zh))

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

bool installer_key(installer_screen_t *s, installer_key_t key)
{
    if (!s->phone_connected && !locked(s->status)) {
        s->lang = (s->lang == INSTALL_LANG_EN) ? INSTALL_LANG_ZH : INSTALL_LANG_EN;
        return true;
    }
    if (!app_code_available(s)) return false;
    if (key == INSTALL_KEY_CONFIRM) {
        if (s->show_app_code) s->show_app_code = false;
        else if (s->focus == 1) s->show_app_code = true;
    } else if (!s->show_app_code) s->focus = 1 - s->focus;
    return false;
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

static bool in_round_rect(int px, int py, int x, int y, int w, int h, int r)
{
    if (px < x || px >= x + w || py < y || py >= y + h) return false;
    int dx = 0, dy = 0;
    if (px < x + r) dx = (x + r) - px;
    else if (px >= x + w - r) dx = px - (x + w - r - 1);
    if (py < y + r) dy = (y + r) - py;
    else if (py >= y + h - r) dy = py - (y + h - r - 1);
    return dx * dx + dy * dy <= r * r;
}

static void round_rect(band_t *b, int x, int y, int w, int h, int r, uint16_t color)
{
    int begin = y > b->y ? y : b->y;
    int end = y + h < b->y + b->h ? y + h : b->y + b->h;
    if (begin >= end) return;
    int x0 = x < 0 ? 0 : x, x1 = x + w > 240 ? 240 : x + w;
    for (int row = begin; row < end; ++row) {
        for (int col = x0; col < x1; ++col) {
            if (in_round_rect(col, row, x, y, w, h, r))
                b->px[(row - b->y) * 240 + col] = color;
        }
    }
}

static bool is_finder_cell(int col, int row, int size)
{
    return (col < 7 && row < 7) || (col >= size - 7 && row < 7) || (col < 7 && row >= size - 7);
}

static void draw_finder(band_t *b, int x, int y, int s, uint16_t dark, uint16_t light)
{
    int outer = 7 * s, mid = 5 * s, inner = 3 * s;
    round_rect(b, x, y, outer, outer, s + 2, dark);
    round_rect(b, x + s, y + s, mid, mid, s, light);
    round_rect(b, x + 2 * s, y + 2 * s, inner, inner, s / 2 + 1, dark);
}

static void app_qr_code(band_t *band, const installer_code_t *qr)
{
    if (!qr || !qr->modules[0]) { wechat_code(band); return; }
    const int size = qrcodegen_getSize(qr->modules);
    const int scale = size <= 37 ? 4 : (148 / size);
    const int qr_px = size * scale;
    const int card_w = 168, card_h = 168;
    const int card_x = (240 - card_w) / 2, card_y = 67;
    const int qr_x = card_x + (card_w - qr_px) / 2;
    const int qr_y = card_y + (card_h - qr_px) / 2;

    /* Subtle viewfinder corner brackets in accent outside the card. */
    const int fx = card_x - 4, fy = card_y - 4, fw = card_w + 8, fh = card_h + 8;
    const int arm = 14, th = 2;
    rect(band, fx, fy, arm, th, ACCENT);
    rect(band, fx, fy, th, arm, ACCENT);
    rect(band, fx + fw - arm, fy, arm, th, ACCENT);
    rect(band, fx + fw - th, fy, th, arm, ACCENT);
    rect(band, fx, fy + fh - th, arm, th, ACCENT);
    rect(band, fx, fy + fh - arm, th, arm, ACCENT);
    rect(band, fx + fw - arm, fy + fh - th, arm, th, ACCENT);
    rect(band, fx + fw - th, fy + fh - arm, th, arm, ACCENT);

    /* Soft crisp off-white rounded card with 1px subtle border. */
    const uint16_t paper = 0xf7be;
    const uint16_t module_ink = 0x08a3;
    round_rect(band, card_x - 1, card_y - 1, card_w + 2, card_h + 2, 15, LINE);
    round_rect(band, card_x, card_y, card_w, card_h, 14, paper);

    /* Crisp QR data modules (finder corners rendered separately with smooth rounded geometry). */
    for (int row = 0; row < size; ++row) {
        int top = qr_y + row * scale;
        if (top >= band->y + band->h || top + scale <= band->y) continue;
        for (int col = 0; col < size; ++col) {
            if (is_finder_cell(col, row, size)) continue;
            if (qrcodegen_getModule(qr->modules, col, row))
                rect(band, qr_x + col * scale, top, scale, scale, module_ink);
        }
    }

    /* Smooth rounded finder patterns at the three QR corners. */
    draw_finder(band, qr_x, qr_y, scale, module_ink, paper);
    draw_finder(band, qr_x + (size - 7) * scale, qr_y, scale, module_ink, paper);
    draw_finder(band, qr_x, qr_y + (size - 7) * scale, scale, module_ink, paper);

    /* Minimalist centered Passport emblem (~2% of QR area, well inside 25% ECC_Q). */
    const int cx = card_x + card_w / 2, cy = card_y + card_h / 2;
    round_rect(band, cx - 14, cy - 14, 28, 28, 7, paper);
    round_rect(band, cx - 11, cy - 11, 22, 22, 5, BG);
    round_rect(band, cx - 7, cy - 7, 14, 14, 4, ACCENT);
    round_rect(band, cx - 5, cy - 5, 10, 10, 3, BG);
    round_rect(band, cx - 2, cy - 2, 4, 4, 1, ACCENT);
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
    label(&b, 12, 6, TR(s, "无线安装器", "Installer"), ACCENT);
    char id[28];
    snprintf(id, sizeof id, TR(s, "设备 %s", "ID %s"), s->suffix);
    label(&b, s->lang == INSTALL_LANG_EN ? 146 : 132, 6, id, INK);
    rect(&b, 12, 32, 216, 1, LINE);
    if (s->status == I_UNAVAILABLE) {
        label(&b, -1, 118, TR(s, "安装器未就绪", "Installer missing"), ACCENT);
        label(&b, -1, 166, TR(s, "请重新刷入完整固件", "Flash full firmware"), INK);
        return;
    }
    if (!locked(s->status)) {
        if (!s->phone_connected) {
            /* Mini program and App share this one screen: same code, same pairing. */
            label(&b, -1, 38, TR(s, "扫码连接", "Scan to Connect"), ACCENT);
            app_qr_code(&b, s->app_code);
            char connect[64];
            snprintf(connect, sizeof connect, TR(s, "在「通行证」选尾号 %s", "Pick ID %s in App"), s->suffix);
            label(&b, -1, 244, connect, INK);
            label(&b, -1, 268, TR(s, "安装玩法会覆盖当前玩法", "Overwrites current play"), INK);
            label(&b, -1, 294, TR(s, "按键切换 English", "Press key · 中文"), ACCENT);
            return;
        }
        if (s->show_app_code && app_code_available(s)) {
            label(&b, -1, 38, TR(s, "App 安装码", "App Install QR"), ACCENT);
            app_qr_code(&b, s->app_code);
            label(&b, -1, 255, TR(s, "在已连接的 App 中", "In connected App"), INK);
            label(&b, -1, 279, TR(s, "点「扫一扫安装」", "Tap Scan to Install"), ACCENT);
            return;
        }
    }

    const char *states[] = {
        TR(s, "扫码安装", "Scan to Install"),
        TR(s, "手机已连接", "App Linked"),
        TR(s, "正在连接 Wi-Fi", "Connecting Wi-Fi"),
        TR(s, "设备已联网", "Device Online"),
        TR(s, "正在安装", "Installing"),
        TR(s, "安装完成", "Complete"),
        TR(s, "Wi-Fi 未连接", "Wi-Fi Failed"),
        TR(s, "安装未完成", "Install Failed"),
        TR(s, "玩法不兼容", "Incompatible"),
    };
    bool writing = s->status == I_TRANSFER || s->status == I_DONE;
    rect(&b, 14, 64, 212, 36, SURFACE);
    label(&b, -1, 70, states[s->status], ACCENT);
    if (writing) {
        char value[10];
        snprintf(value, sizeof value, "%u%%", s->percent);
        label(&b, -1, 145, value, INK);
        rect(&b, 22, 184, 196, 9, LINE);
        if (s->percent) rect(&b, 22, 184, 196 * (int)s->percent / 100, 9, ACCENT);
        label(&b, -1, 227,
              s->status == I_DONE ? TR(s, "即将重启", "Rebooting soon")
                                  : TR(s, "请保持设备开机", "Keep device powered"),
              INK);
        return;
    }
    if (s->status == I_ONLINE) {
        label(&b, -1, 141, TR(s, "在手机上打开玩法社区", "Pick a play in App"), INK);
        label(&b, -1, 180, TR(s, "选玩法，点「安装」", "Tap Install"), ACCENT);
    } else if (s->status == I_WIFI) {
        label(&b, -1, 151, TR(s, "请等设备连上 Wi-Fi", "Waiting for Wi-Fi"), INK);
    } else if (s->status == I_INCOMPATIBLE || s->status == I_ERROR) {
        label(&b, -1, 141,
              s->status == I_INCOMPATIBLE ? TR(s, "请在手机上换个玩法", "Pick another play")
                                          : TR(s, "请在手机上重新选玩法", "Retry in App"),
              INK);
        label(&b, -1, 180, TR(s, "再点「安装」", "Tap Install"), ACCENT);
    } else {
        label(&b, -1, 141, TR(s, "手机选 2.4 GHz Wi-Fi", "Select 2.4 GHz Wi-Fi"), INK);
        label(&b, -1, 180, TR(s, "输入密码，点连接", "Enter password & join"), ACCENT);
    }
    if (app_code_available(s)) {
        entry(&b, 223, TR(s, "显示 App 安装码", "Show App Install QR"), s->focus == 1);
        label(&b, -1, 290, TR(s, "上中切换 · 下键确认", "UP/MID · BOT Confirm"), INK);
    }
}
