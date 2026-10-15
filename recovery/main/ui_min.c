#include "ui_min.h"
#include "ui_render.h"

#include "bsp_display.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_io.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static uint16_t s_line[UI_WIDTH * UI_STRIPE_ROWS];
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

static void draw_screen(const char *status, unsigned percent)
{
    for (int y = 0; y < UI_HEIGHT; y += UI_STRIPE_ROWS) {
        int rows = UI_HEIGHT - y < UI_STRIPE_ROWS ? UI_HEIGHT - y : UI_STRIPE_ROWS;
        ui_render_strip(s_line, y, rows, status, percent);
        if (esp_lcd_panel_draw_bitmap(bsp_display_panel(), 0, y,
                                      UI_WIDTH, y + rows, s_line) != ESP_OK) return;
        // Never reuse a DMA buffer while its transfer is in flight.
        xSemaphoreTake(s_transfer_done, portMAX_DELAY);
    }
}

static void ui_task(void *arg)
{
    (void)arg;
    char last_status[24] = "";
    unsigned last_percent = 101;
    for (;;) {
        char status[24];
        unsigned percent;
        taskENTER_CRITICAL(&s_lock);
        memcpy(status, s_status, sizeof(status));
        percent = s_percent;
        taskEXIT_CRITICAL(&s_lock);
        if (strcmp(status, last_status) || percent != last_percent) {
            draw_screen(status, percent);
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
    return xTaskCreate(ui_task, "recovery_ui", 3072, NULL, 2, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void ui_min_show(const char *status, unsigned percent)
{
    taskENTER_CRITICAL(&s_lock);
    snprintf(s_status, sizeof(s_status), "%s", status);
    s_percent = percent > 100 ? 100 : percent;
    taskEXIT_CRITICAL(&s_lock);
}
