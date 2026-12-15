#include "wifi_install.h"
#include "install_engine.h"

#include "esp_coexist.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define NETCFG_PARTITION "netcfg"
#define GOT_IP_BIT BIT0

typedef enum { WORK_SCAN, WORK_CONNECT, WORK_DOWNLOAD } work_kind_t;
typedef struct {
    work_kind_t kind;
    char ssid[33];
    char password[65];
    char url[INSTALL_URL_MAX + 1];
    uint8_t sha256[32];
    uint32_t total_size;
    uint32_t app_offset;
    uint32_t hint_app_bytes;
    uint32_t hint_non_ff_mask;
    uint32_t hint_flags;
} work_t;

static QueueHandle_t s_work_queue;
static EventGroupHandle_t s_wifi_events;
static install_event_cb_t s_callback;
static bool s_wifi_ready;
static atomic_bool s_install_busy;
static bool s_has_credentials;
static char s_saved_ssid[33];
static char s_saved_password[65];

static void emit(install_event_t event, uint32_t value, const char *text, int8_t rssi)
{
    if (s_callback) s_callback(event, value, text, rssi);
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)data;
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_wifi_events, GOT_IP_BIT);
        emit(INSTALL_EVENT_WIFI_CONNECTED, 0, NULL, 0);
    } else if ((base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) ||
               (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP)) {
        bool had_ip = xEventGroupClearBits(s_wifi_events, GOT_IP_BIT) & GOT_IP_BIT;
        if (had_ip) emit(INSTALL_EVENT_WIFI_LOST, 0, NULL, 0);
    }
}

static esp_err_t connect_wifi(const char *ssid, const char *password)
{
    if (!ssid || !*ssid || strlen(ssid) > 32 || !password || strlen(password) > 64) {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_config_t config = { 0 };
    memcpy(config.sta.ssid, ssid, strlen(ssid));
    memcpy(config.sta.password, password, strlen(password));
    config.sta.threshold.authmode = WIFI_AUTH_OPEN;
    xEventGroupClearBits(s_wifi_events, GOT_IP_BIT);
    esp_wifi_disconnect();
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (err == ESP_OK) err = esp_wifi_connect();
    if (err != ESP_OK) return err;
    EventBits_t bits = xEventGroupWaitBits(s_wifi_events, GOT_IP_BIT, pdFALSE,
                                           pdTRUE, pdMS_TO_TICKS(20000));
    return (bits & GOT_IP_BIT) ? ESP_OK : ESP_ERR_TIMEOUT;
}

static void save_credentials(const char *ssid, const char *password)
{
    nvs_handle_t handle;
    if (nvs_open_from_partition(NETCFG_PARTITION, "wifi", NVS_READWRITE, &handle) != ESP_OK) return;
    if (nvs_set_str(handle, "ssid", ssid) == ESP_OK &&
        nvs_set_str(handle, "password", password) == ESP_OK) {
        nvs_commit(handle);
    }
    nvs_close(handle);
}

static void load_credentials(void)
{
    nvs_handle_t handle;
    if (nvs_open_from_partition(NETCFG_PARTITION, "wifi", NVS_READONLY, &handle) != ESP_OK) return;
    size_t ssid_len = sizeof(s_saved_ssid), password_len = sizeof(s_saved_password);
    if (nvs_get_str(handle, "ssid", s_saved_ssid, &ssid_len) == ESP_OK &&
        nvs_get_str(handle, "password", s_saved_password, &password_len) == ESP_OK &&
        s_saved_ssid[0]) s_has_credentials = true;
    nvs_close(handle);
}

static void scan_networks(void)
{
    if (esp_wifi_scan_start(NULL, true) != ESP_OK) {
        emit(INSTALL_EVENT_WIFI_FAILED, 0, "SCAN", 0);
        return;
    }
    uint16_t count = 0;
    esp_wifi_scan_get_ap_num(&count);
    if (count > 16) count = 16;
    wifi_ap_record_t records[16] = { 0 };
    if (esp_wifi_scan_get_ap_records(&count, records) != ESP_OK) {
        emit(INSTALL_EVENT_WIFI_FAILED, 0, "SCAN", 0);
        return;
    }
    for (uint16_t i = 0; i < count; ++i) {
        records[i].ssid[sizeof(records[i].ssid) - 1] = 0;
        if (records[i].ssid[0]) emit(INSTALL_EVENT_AP, records[i].authmode,
                                   (const char *)records[i].ssid, records[i].rssi);
    }
    emit(INSTALL_EVENT_AP, 0xffffffffu, "", 0); // end of list
}

static void report_progress(unsigned percent)
{
    emit(INSTALL_EVENT_PROGRESS, percent, NULL, 0);
}

static esp_err_t download_application(const work_t *work)
{
    if (!wifi_install_connected()) return ESP_ERR_INVALID_STATE;
    const install_source_t source = {
        .url = work->url,
        .sha256 = work->sha256,
        .total_size = work->total_size,
        .app_offset = work->app_offset,
        .hint_app_bytes = work->hint_app_bytes,
        .hint_non_ff_mask = work->hint_non_ff_mask,
        .hint_flags = work->hint_flags,
    };
    /* The phone waits 10 minutes: favour Wi-Fi over BLE while downloading. */
    (void)esp_coex_preference_set(ESP_COEX_PREFER_WIFI);
    (void)esp_wifi_set_ps(WIFI_PS_NONE);
    esp_err_t err = installer_apply(&source, report_progress);
    (void)esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    (void)esp_coex_preference_set(ESP_COEX_PREFER_BALANCE);
    return err;
}

bool wifi_install_reserve(void)
{
    bool idle = false;
    return atomic_compare_exchange_strong(&s_install_busy, &idle, true);
}

static void worker(void *arg)
{
    (void)arg;
    if (s_has_credentials) {
        emit(INSTALL_EVENT_WIFI_CONNECTING, 0, NULL, 0);
        if (connect_wifi(s_saved_ssid, s_saved_password) != ESP_OK)
            emit(INSTALL_EVENT_WIFI_FAILED, 0, "SAVED", 0);
    }
    work_t *work = calloc(1, sizeof(*work));
    if (!work) vTaskDelete(NULL);
    for (;;) {
        if (xQueueReceive(s_work_queue, work, portMAX_DELAY) != pdTRUE) continue;
        if (work->kind == WORK_SCAN) {
            scan_networks();
        } else if (work->kind == WORK_CONNECT) {
            esp_err_t err = connect_wifi(work->ssid, work->password);
            if (err == ESP_OK) save_credentials(work->ssid, work->password);
            else emit(INSTALL_EVENT_WIFI_FAILED, err, "CONNECT", 0);
        } else if (work->kind == WORK_DOWNLOAD) {
            esp_err_t err = download_application(work);
            if (err != ESP_OK) atomic_store(&s_install_busy, false);
            emit(err == ESP_OK ? INSTALL_EVENT_DONE : INSTALL_EVENT_FAILED, err, NULL, 0);
        }
    }
}

esp_err_t wifi_install_init(install_event_cb_t callback)
{
    s_callback = callback;
    esp_err_t err = nvs_flash_init_partition(NETCFG_PARTITION);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase_partition(NETCFG_PARTITION));
        err = nvs_flash_init_partition(NETCFG_PARTITION);
    }
    if (err != ESP_OK) return err;
    load_credentials();
    s_wifi_events = xEventGroupCreate();
    s_work_queue = xQueueCreate(3, sizeof(work_t));
    if (!s_wifi_events || !s_work_queue) return ESP_ERR_NO_MEM;
    err = esp_netif_init();
    if (err != ESP_OK) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK) return err;
    if (!esp_netif_create_default_wifi_sta()) return ESP_ERR_NO_MEM;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable = 0; // Recovery owns netcfg; app NVS may be absent or being replaced.
    err = esp_wifi_init(&init);
    if (err != ESP_OK) return err;
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    err = esp_wifi_start();
    if (err != ESP_OK) return err;
    s_wifi_ready = true;
    return xTaskCreate(worker, "wifi_install", 10240, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_err_t enqueue(const work_t *work)
{
    if (!s_wifi_ready || atomic_load(&s_install_busy)) return ESP_ERR_INVALID_STATE;
    return xQueueSend(s_work_queue, work, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

bool wifi_install_connected(void)
{
    return s_wifi_events && (xEventGroupGetBits(s_wifi_events) & GOT_IP_BIT);
}

esp_err_t wifi_install_scan(void)
{
    work_t work = { .kind = WORK_SCAN };
    return enqueue(&work);
}

esp_err_t wifi_install_connect(const char *ssid, const char *password)
{
    if (!ssid || !password || strlen(ssid) > 32 || strlen(password) > 64) return ESP_ERR_INVALID_ARG;
    work_t work = { .kind = WORK_CONNECT };
    strcpy(work.ssid, ssid);
    strcpy(work.password, password);
    return enqueue(&work);
}

esp_err_t wifi_install_download_ex(const char *url, uint32_t total_size,
                                   const uint8_t sha256[32], uint32_t app_offset,
                                   uint32_t hint_app_bytes, uint32_t hint_non_ff_mask,
                                   uint32_t hint_flags)
{
    if (!url || strlen(url) > INSTALL_URL_MAX || !sha256) return ESP_ERR_INVALID_ARG;
    work_t work = {
        .kind = WORK_DOWNLOAD,
        .total_size = total_size,
        .app_offset = app_offset,
        .hint_app_bytes = hint_app_bytes,
        .hint_non_ff_mask = hint_non_ff_mask,
        .hint_flags = hint_flags,
    };
    strcpy(work.url, url);
    memcpy(work.sha256, sha256, 32);
    if (!s_wifi_ready || !wifi_install_reserve()) return ESP_ERR_INVALID_STATE;
    if (xQueueSend(s_work_queue, &work, 0) == pdTRUE) return ESP_OK;
    atomic_store(&s_install_busy, false);
    return ESP_ERR_TIMEOUT;
}

esp_err_t wifi_install_download(const char *url, uint32_t total_size,
                                const uint8_t sha256[32], uint32_t app_offset)
{
    return wifi_install_download_ex(url, total_size, sha256, app_offset, 0, 0, 0);
}
