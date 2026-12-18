#include "ui_min.h"

#include "bsp_button.h"
#include "bsp_display.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <stdio.h>
#include <string.h>

#define NETCFG_PARTITION "netcfg"

/* The screen is drawn in 12-row bands from installer_band(): no LVGL and
 * no full-frame buffer. */
static uint16_t s_pixels[240 * 12];
static SemaphoreHandle_t s_sent;
static QueueHandle_t s_keys;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static installer_screen_t s_screen;
static installer_code_t s_app_code;
static unsigned s_rev = 1;
static volatile bool s_armed;

static installer_lang_t default_lang(void)
{
#ifdef PASSPORT_INTL
    return INSTALL_LANG_EN;
#else
    return INSTALL_LANG_ZH;
#endif
}

static installer_lang_t load_saved_lang(void)
{
    esp_err_t err = nvs_flash_init_partition(NETCFG_PARTITION);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        if (nvs_flash_erase_partition(NETCFG_PARTITION) == ESP_OK) {
            err = nvs_flash_init_partition(NETCFG_PARTITION);
        }
    }
    if (err != ESP_OK) return default_lang();
    nvs_handle_t handle;
    if (nvs_open_from_partition(NETCFG_PARTITION, "ui", NVS_READONLY, &handle) != ESP_OK) {
        return default_lang();
    }
    uint8_t value = 0xff;
    installer_lang_t lang = default_lang();
    if (nvs_get_u8(handle, "lang", &value) == ESP_OK) {
        if (value == INSTALL_LANG_ZH) lang = INSTALL_LANG_ZH;
        else if (value == INSTALL_LANG_EN) lang = INSTALL_LANG_EN;
    }
    nvs_close(handle);
    return lang;
}

static void save_lang(installer_lang_t lang)
{
    nvs_handle_t handle;
    if (nvs_open_from_partition(NETCFG_PARTITION, "ui", NVS_READWRITE, &handle) != ESP_OK) return;
    if (nvs_set_u8(handle, "lang", (uint8_t)lang) == ESP_OK) {
        nvs_commit(handle);
    }
    nvs_close(handle);
}

static bool on_color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *arg)
{
    (void)io; (void)event; (void)arg;
    BaseType_t woke = pdFALSE;
    xSemaphoreGiveFromISR(s_sent, &woke);
    return woke == pdTRUE;
}

static void on_key(bsp_btn_t key, bsp_btn_ev_t event, void *arg)
{
    (void)arg;
    if (!s_armed) return;
    if (event == BSP_BTN_CLICK) (void)xQueueSend(s_keys, &key, 0);
}

static void ui_task(void *arg)
{
    (void)arg;
    unsigned drawn = 0, neutral = 0;
    for (;;) {
        if (!s_armed && drawn > 0) {
            int mv = bsp_button_read_mv();
            neutral = mv >= 1900 ? neutral + 1 : 0;
            if (neutral >= 8) {
                xQueueReset(s_keys);
                s_armed = true;
            }
        }
        bsp_btn_t key;
        bool lang_changed = false;
        installer_lang_t new_lang = default_lang();
        while (s_armed && xQueueReceive(s_keys, &key, 0) == pdTRUE) {
            taskENTER_CRITICAL(&s_lock);
            if (installer_key(&s_screen, key == BSP_BTN_UP ? INSTALL_KEY_UP
                                         : key == BSP_BTN_DOWN ? INSTALL_KEY_MIDDLE : INSTALL_KEY_CONFIRM)) {
                lang_changed = true;
                new_lang = s_screen.lang;
            }
            s_rev++;
            taskEXIT_CRITICAL(&s_lock);
        }
        if (lang_changed) save_lang(new_lang);
        taskENTER_CRITICAL(&s_lock);
        installer_screen_t frame = s_screen;
        unsigned version = s_rev;
        taskEXIT_CRITICAL(&s_lock);
        if (version != drawn) {
            for (int y = 0; y < 320; y += 12) {
                int rows = y + 12 > 320 ? 320 - y : 12;
                installer_band(&frame, y, rows, s_pixels);
                for (int i = 0; i < 240 * rows; i++) s_pixels[i] = __builtin_bswap16(s_pixels[i]);
                if (esp_lcd_panel_draw_bitmap(bsp_display_panel(), 0, y, 240, y + rows, s_pixels) != ESP_OK) break;
                if (xSemaphoreTake(s_sent, pdMS_TO_TICKS(1000)) != pdTRUE) break;
                if (y + rows == 320) {
                    drawn = version;
                    bsp_display_backlight(75);
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}

esp_err_t ui_min_init(const char *name)
{
    s_screen = (installer_screen_t){ .status = I_WAIT, .lang = load_saved_lang() };
    if (installer_make_app_code(name, &s_app_code)) s_screen.app_code = &s_app_code;
    if (name && strlen(name) >= 4) {
        const char *tail = name + strlen(name) - 4;
        for (int i = 0; i < 4; i++) {
            char c = tail[i];
            s_screen.suffix[i] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
        s_screen.suffix[4] = '\0';
    }
    esp_err_t err = bsp_display_init();
    if (err != ESP_OK) return err;
    s_sent = xSemaphoreCreateBinary();
    s_keys = xQueueCreate(6, sizeof(bsp_btn_t));
    if (!s_sent || !s_keys) return ESP_ERR_NO_MEM;
    esp_lcd_panel_io_callbacks_t callbacks = { .on_color_trans_done = on_color_done };
    err = esp_lcd_panel_io_register_event_callbacks(bsp_display_io(), &callbacks, NULL);
    if (err != ESP_OK) return err;
    /* Buttons are optional: without them the screen still guides the phone. */
    (void)bsp_button_init(on_key, NULL);
    return xTaskCreate(ui_task, "recovery_ui", 4096, NULL, 2, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void ui_min_show(installer_status_t status, unsigned percent, bool phone_connected)
{
    if (percent > 100) percent = 100;
    taskENTER_CRITICAL(&s_lock);
    if (s_screen.status != status || s_screen.percent != percent || s_screen.phone_connected != phone_connected) {
        if (s_screen.phone_connected != phone_connected || status == I_TRANSFER || status == I_DONE) {
            s_screen.show_app_code = false;
            s_screen.focus = 0;
        }
        s_screen.status = status;
        s_screen.percent = percent;
        s_screen.phone_connected = phone_connected;
        s_rev++;
    }
    taskEXIT_CRITICAL(&s_lock);
}
