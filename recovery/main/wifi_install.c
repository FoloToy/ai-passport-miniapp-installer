#include "wifi_install.h"
#include "install_layout.h"
#include "mbedtls/md5.h"
#include "esp_system.h"

#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_flash.h"
#include "esp_http_client.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define NETCFG_PARTITION "netcfg"
#define APP_OFFSET 0x10000u
#define APP_PARTITION_SIZE 0x650000u
#define MAX_PUBLIC_APP_SIZE 0x600000u
#define GOT_IP_BIT BIT0

static const char *TAG = "wifi_install";

typedef enum { WORK_SCAN, WORK_CONNECT, WORK_DOWNLOAD } work_kind_t;
typedef struct {
    work_kind_t kind;
    char ssid[33];
    char password[65];
    char url[INSTALL_URL_MAX + 1];
    uint8_t sha256[32];
    uint32_t total_size;
    uint32_t app_offset;
} work_t;

static QueueHandle_t s_work_queue;
static EventGroupHandle_t s_wifi_events;
static install_event_cb_t s_callback;
static bool s_wifi_ready;
static bool s_install_busy;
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
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_wifi_events, GOT_IP_BIT);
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

static bool table_md5(uint8_t *table, bool create)
{
    for (unsigned at=0; at<INSTALL_TABLE_SIZE; at+=32) {
        if (table[at]==0xeb && table[at+1]==0xeb) {
            uint8_t digest[16];
            mbedtls_md5(table,at,digest);
            if (create) memcpy(table+at+16,digest,16);
            return create || !memcmp(table+at+16,digest,16);
        }
        if (table[at]!=0xaa || table[at+1]!=0x50) return false;
    }
    return false;
}

/* Called before any partition lookup. Interrupted writes always boot Recovery. */
esp_err_t wifi_install_repair_table(void)
{
    uint32_t marker;
    esp_err_t err=esp_flash_read(NULL,&marker,INSTALL_JOURNAL,4);
    if (err!=ESP_OK || marker==UINT32_MAX) return err;
    uint8_t *saved=malloc(INSTALL_TABLE_SIZE), *current=malloc(INSTALL_TABLE_SIZE);
    if (!saved || !current) { free(saved); free(current); return ESP_ERR_NO_MEM; }
    err=esp_flash_read(NULL,saved,INSTALL_BACKUP,INSTALL_TABLE_SIZE);
    if (err==ESP_OK && !table_md5(saved,false)) err=ESP_ERR_INVALID_CRC;
    if (err==ESP_OK) err=esp_flash_read(NULL,current,0x8000,INSTALL_TABLE_SIZE);
    if (err==ESP_OK && memcmp(saved,current,INSTALL_TABLE_SIZE)) {
        err=esp_flash_erase_region(NULL,0x8000,0x1000);
        if (err==ESP_OK) err=esp_flash_write(NULL,saved,0x8000,INSTALL_TABLE_SIZE);
        if (err==ESP_OK) esp_restart(); /* discard any SDK partition cache */
    }
    free(saved); free(current);
    return err;
}

static esp_err_t begin_install(void)
{
    uint8_t *table=malloc(INSTALL_TABLE_SIZE);
    if (!table) return ESP_ERR_NO_MEM;
    esp_err_t err=esp_flash_read(NULL,table,0x8000,INSTALL_TABLE_SIZE);
    if (err==ESP_OK && !table_md5(table,false)) err=ESP_ERR_INVALID_CRC;
    /* Preserve the previous backup if a retry is interrupted during setup. */
    uint32_t marker=0;
    if (err==ESP_OK) err=esp_flash_read(NULL,&marker,INSTALL_JOURNAL,4);
    if (err==ESP_OK && marker==UINT32_MAX) {
        err=esp_flash_erase_region(NULL,INSTALL_BACKUP,0x1000);
        if (err==ESP_OK) err=esp_flash_write(NULL,table,INSTALL_BACKUP,INSTALL_TABLE_SIZE);
        marker=0x49505234;
        if (err==ESP_OK) err=esp_flash_write(NULL,&marker,INSTALL_JOURNAL,4);
    }
    free(table);
    return err;
}

static esp_err_t prepare_layout(install_layout_t *plan, uint8_t *table, bool merged)
{
    if (!table_md5(table,false) || !install_layout_build(table,plan)) return ESP_ERR_NOT_SUPPORTED;
    if (!merged) {
        /* A raw app cannot describe new data partitions: retain the current table. */
        install_part_t app={0}, ota={0};
        for (unsigned i=0;i<plan->count;i++) {
            if (plan->parts[i].target==APP_OFFSET && plan->parts[i].type==0) app=plan->parts[i];
            if (plan->parts[i].type==1 && plan->parts[i].subtype==0) ota=plan->parts[i];
        }
        app.source=0;
        plan->parts[0]=app; plan->count=1;
        if (ota.size) { ota.copy=false; plan->parts[plan->count++]=ota; }
        memcpy(plan->table,table,INSTALL_TABLE_SIZE);
    } else table_md5(plan->table,true);
    esp_err_t err=begin_install();
    for (unsigned i=0;err==ESP_OK && i<plan->count;i++) {
        install_part_t *p=&plan->parts[i];
        ESP_LOGI(TAG,"install partition %s at 0x%lx size 0x%lx",p->label,
                 (unsigned long)p->target,(unsigned long)p->size);
        err=esp_flash_erase_region(NULL,p->target,p->size);
    }
    return err;
}

static esp_err_t download_application(const work_t *work)
{
    if (!(xEventGroupGetBits(s_wifi_events)&GOT_IP_BIT)) return ESP_ERR_INVALID_STATE;
    bool merged=work->app_offset==APP_OFFSET;
    if (strncmp(work->url,"https://",8) || work->total_size<=work->app_offset ||
        work->total_size>(merged?0x800000u:MAX_PUBLIC_APP_SIZE) ||
        (!merged && work->app_offset!=0)) return ESP_ERR_INVALID_ARG;
    esp_http_client_config_t config={.url=work->url,.crt_bundle_attach=esp_crt_bundle_attach,
        .timeout_ms=15000,.buffer_size=4096};
    esp_http_client_handle_t client=esp_http_client_init(&config);
    install_layout_t *plan=calloc(1,sizeof(*plan));
    uint8_t *table=malloc(INSTALL_TABLE_SIZE);
    esp_err_t err=ESP_ERR_NO_MEM;
    if (!client || !plan || !table) goto done;
    err=esp_http_client_open(client,0);
    if (err!=ESP_OK) goto done;
    int content_length=esp_http_client_fetch_headers(client);
    if (esp_http_client_get_status_code(client)!=200 || content_length<0 ||
        (uint32_t)content_length!=work->total_size) { err=ESP_ERR_INVALID_RESPONSE; goto done; }
    bool prepared=false;
    if (!merged) {
        err=esp_flash_read(NULL,table,0x8000,INSTALL_TABLE_SIZE);
        if (err==ESP_OK && (!install_layout_build(table,plan) || work->total_size>plan->app_size)) err=ESP_ERR_INVALID_SIZE;
        if (err==ESP_OK) err=prepare_layout(plan,table,false);
        if (err!=ESP_OK) goto done;
        if (work->total_size>plan->app_size) { err=ESP_ERR_INVALID_SIZE; goto done; }
        prepared=true;
    }
    uint8_t buffer[4096];
    uint32_t received=0, last_percent=UINT32_MAX;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha); mbedtls_sha256_starts(&sha,0);
    while (received<work->total_size) {
        /* Stop exactly at the table boundary so no data prefix is lost. */
        uint32_t want=sizeof(buffer);
        if (merged && received<0x9000 && want>0x9000-received) want=0x9000-received;
        if (want>work->total_size-received) want=work->total_size-received;
        int got=esp_http_client_read(client,(char *)buffer,want);
        if (got<=0 || (uint32_t)got>want) { err=ESP_ERR_INVALID_RESPONSE; break; }
        mbedtls_sha256_update(&sha,buffer,got);
        uint32_t end=received+got;
        if (merged && received<0x8c00 && end>0x8000) {
            uint32_t lo=received>0x8000?received:0x8000, hi=end<0x8c00?end:0x8c00;
            memcpy(table+lo-0x8000,buffer+lo-received,hi-lo);
        }
        if (!prepared && end==0x9000) {
            err=prepare_layout(plan,table,true);
            if (err!=ESP_OK) break;
            prepared=true;
        }
        if (prepared) for (unsigned i=0;i<plan->count;i++) {
            install_part_t *p=&plan->parts[i];
            if (!p->copy) continue;
            uint32_t lo=received>p->source?received:p->source;
            uint32_t hi=end<p->source+p->size?end:p->source+p->size;
            if (lo<hi) {
                err=esp_flash_write(NULL,buffer+lo-received,p->target+lo-p->source,hi-lo);
                if (err!=ESP_OK) break;
            }
        }
        if (err!=ESP_OK) break;
        received=end;
        uint32_t percent=received*99u/work->total_size;
        if (percent!=last_percent) { emit(INSTALL_EVENT_PROGRESS,percent,NULL,0); last_percent=percent; }
    }
    if (err==ESP_OK) {
        uint8_t actual[32]; mbedtls_sha256_finish(&sha,actual);
        if (!prepared || memcmp(actual,work->sha256,32)) err=ESP_ERR_INVALID_CRC;
    }
    mbedtls_sha256_free(&sha);
    if (err==ESP_OK) {
        esp_partition_pos_t pos={.offset=APP_OFFSET,.size=plan->app_size};
        esp_image_metadata_t metadata={0};
        err=esp_image_verify(ESP_IMAGE_VERIFY,&pos,&metadata);
    }
    if (err==ESP_OK) {
        /* Commit only after download SHA and the boot image both pass. */
        err=esp_flash_erase_region(NULL,0x8000,0x1000);
        if (err==ESP_OK) err=esp_flash_write(NULL,plan->table,0x8000,INSTALL_TABLE_SIZE);
        if (err==ESP_OK) err=esp_flash_read(NULL,table,0x8000,INSTALL_TABLE_SIZE);
        if (err==ESP_OK && memcmp(table,plan->table,INSTALL_TABLE_SIZE)) err=ESP_ERR_INVALID_CRC;
        if (err==ESP_OK) err=esp_flash_erase_region(NULL,INSTALL_JOURNAL,0x1000);
    }
done:
    if (err!=ESP_OK) ESP_LOGE(TAG,"HTTPS install failed: %s",esp_err_to_name(err));
    if (client) esp_http_client_cleanup(client);
    free(plan); free(table);
    return err;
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
            if (err != ESP_OK) s_install_busy = false;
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
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    err = esp_wifi_start();
    if (err != ESP_OK) return err;
    s_wifi_ready = true;
    return xTaskCreate(worker, "wifi_install", 10240, NULL, 4, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_err_t enqueue(const work_t *work)
{
    if (!s_wifi_ready || s_install_busy) return ESP_ERR_INVALID_STATE;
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

esp_err_t wifi_install_download(const char *url, uint32_t total_size,
                                const uint8_t sha256[32], uint32_t app_offset)
{
    if (!url || strlen(url) > INSTALL_URL_MAX || !sha256) return ESP_ERR_INVALID_ARG;
    work_t work = { .kind = WORK_DOWNLOAD, .total_size = total_size, .app_offset = app_offset };
    strcpy(work.url, url);
    memcpy(work.sha256, sha256, 32);
    if (!s_wifi_ready || s_install_busy) return ESP_ERR_INVALID_STATE;
    s_install_busy = true;
    if (xQueueSend(s_work_queue, &work, 0) == pdTRUE) return ESP_OK;
    s_install_busy = false;
    return ESP_ERR_TIMEOUT;
}
