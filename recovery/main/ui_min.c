#include "ui_min.h"

#include "bsp_display.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

// A 5x7 uppercase font is enough for installation status and progress.
// No LVGL, font engine, or full-frame buffer.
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

static uint16_t s_line[240 * 24];
static SemaphoreHandle_t s_transfer_done;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static char s_status[24] = "WAIT";
static unsigned s_percent;

static bool on_color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *arg)
{
    (void)io; (void)event; (void)arg;
    BaseType_t woke = pdFALSE;
    xSemaphoreGiveFromISR(s_transfer_done, &woke);
    return woke == pdTRUE;
}

static const uint8_t *glyph(char c)
{
    if (c >= 'A' && c <= 'Z') return GLYPHS[c - 'A'];
    if (c >= '0' && c <= '9') return GLYPHS[26 + c - '0'];
    return NULL;
}

static void draw_row(int y, const char *label, uint16_t color)
{
    memset(s_line, 0, sizeof(s_line));
    size_t n = strlen(label);
    int x0 = 120 - (int)n * 6;
    if (x0 < 0) x0 = 0;
    for (size_t i = 0; i < n && x0 + (int)i * 12 + 10 < 240; ++i) {
        const uint8_t *bits = glyph(label[i]);
        if (!bits) continue;
        for (int col = 0; col < 5; ++col) for (int row = 0; row < 7; ++row) {
            if (!(bits[col] & (1u << row))) continue;
            int x = x0 + (int)i * 12 + col * 2;
            int yy = 5 + row * 2;
            s_line[yy * 240 + x] = color;
            s_line[yy * 240 + x + 1] = color;
            s_line[(yy + 1) * 240 + x] = color;
            s_line[(yy + 1) * 240 + x + 1] = color;
        }
    }
    esp_lcd_panel_draw_bitmap(bsp_display_panel(), 0, y, 240, y + 24, s_line);
    xSemaphoreTake(s_transfer_done, pdMS_TO_TICKS(1000));
}

static void ui_task(void *arg)
{
    (void)arg;
    char last_status[24] = "";
    unsigned last_percent = 101;
    draw_row(32, "AI PASSPORT", 0xE007);
    draw_row(64, "WIRELESS", 0xFFFF);
    draw_row(96, "INSTALLER", 0xFFFF);
    for (;;) {
        char status[24];
        unsigned percent;
        taskENTER_CRITICAL(&s_lock);
        memcpy(status, s_status, sizeof(status));
        percent = s_percent;
        taskEXIT_CRITICAL(&s_lock);
        if (strcmp(status, last_status) || percent != last_percent) {
            char line[24];
            draw_row(132, status, 0xFFFF);
            if (!strcmp(status, "DOWNLOAD")) snprintf(line, sizeof(line), "%u", percent);
            else line[0] = '\0';
            draw_row(174, line, 0xE007);
            memcpy(last_status, status, sizeof(last_status));
            last_percent = percent;
        }
        vTaskDelay(pdMS_TO_TICKS(300));
    }
}

esp_err_t ui_min_init(void)
{
    esp_err_t err = bsp_display_init();
    if (err != ESP_OK) return err;
    s_transfer_done = xSemaphoreCreateBinary();
    if (!s_transfer_done) return ESP_ERR_NO_MEM;
    esp_lcd_panel_io_callbacks_t callbacks = { .on_color_trans_done = on_color_done };
    err = esp_lcd_panel_io_register_event_callbacks(bsp_display_io(), &callbacks, NULL);
    if (err != ESP_OK) return err;
    bsp_display_backlight(75);
    // Clear the screen with the same small DMA buffer.
    memset(s_line, 0, sizeof(s_line));
    for (int y = 0; y < 320; y += 24) {
        int end = y + 24 > 320 ? 320 : y + 24;
        esp_lcd_panel_draw_bitmap(bsp_display_panel(), 0, y, 240, end, s_line);
        xSemaphoreTake(s_transfer_done, pdMS_TO_TICKS(1000));
    }
    return xTaskCreate(ui_task, "recovery_ui", 3072, NULL, 2, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void ui_min_show(const char *status, unsigned percent)
{
    taskENTER_CRITICAL(&s_lock);
    snprintf(s_status, sizeof(s_status), "%s", status);
    s_percent = percent;
    taskEXIT_CRITICAL(&s_lock);
}
