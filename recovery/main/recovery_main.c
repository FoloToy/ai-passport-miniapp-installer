#include "ui_min.h"
#include "wifi_install.h"
#include "install_engine.h"

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_flash.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs_flash.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "ble_recovery";
static char s_device_name[13];

#define RECOVERY_PROTOCOL_VERSION 4
#define RECOVERY_VERSION          0x0402
#define INFO_FLAG_IDENTITY_OK      0x01
#define INFO_FLAG_LAYOUT_OK        0x02
#define INFO_FLAG_PROTECTED        0x04
#define INFO_FLAG_VERIFIED         0x08
#define INFO_FLAG_ID_VAULT         0x10 /* apps up to 6.64 MiB, identity moved to 0x6B4000 */
#define INFO_FLAG_RELOCATOR_V2     0x20 /* moves apps and resources from any community layout */
#define INFO_FLAG_SINGLE_PASS      0x40 /* single-pass streaming install (Plan A + optional type 3 hints) */

#define APP_OFFSET             0x10000
#define NETCFG_OFFSET          0x6BC000
#define NETCFG_SIZE            0x4000
#define RECOVERY_OFFSET        0x6C0000
#define RECOVERY_SIZE          0x140000
#define APP_SIZE               0x650000
#define FLASH_SIZE             0x800000

enum {
    CMD_ABORT = 0x03,
    CMD_REBOOT = 0x04,
    CMD_STATUS = 0x05,
    CMD_SCAN_WIFI = 0x09,
    CMD_TRANSFER_BEGIN = 0x0A,
    CMD_TRANSFER_CHUNK = 0x0B,
    CMD_TRANSFER_COMMIT = 0x0C,
};

enum {
    OTA_IDLE = 0,
    OTA_RECEIVING = 1,
    OTA_VERIFYING = 2,
    OTA_READY = 3,
    OTA_ERROR = 4,
    OTA_WIFI_CONNECTING = 5,
    OTA_WIFI_READY = 6,
    OTA_DOWNLOADING = 7,
};

enum {
    ERR_NONE = 0,
    ERR_COMMAND = 1,
    ERR_SIZE = 2,
    ERR_OFFSET = 3,
    ERR_FLASH = 4,
    ERR_HASH = 5,
    ERR_IMAGE = 6,
};

typedef struct {
    uint8_t state;
    uint8_t error;
    uint16_t reserved;
    uint32_t received;
    uint32_t total;
} __attribute__((packed)) ota_status_packet_t;

typedef struct {
    char magic[4];
    uint8_t protocol_version;
    uint8_t flags;
    uint16_t recovery_version;
    uint32_t flash_size;
    uint32_t netcfg_offset;
    uint32_t recovery_offset;
    uint32_t nonce;
    char sn[13];
    uint8_t reserved[3];
} __attribute__((packed)) recovery_info_packet_t;

static uint8_t s_addr_type;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static bool s_wifi_error, s_incompatible, s_unavailable;
static uint16_t s_status_handle;
static uint16_t s_wifi_list_handle;
static volatile uint8_t s_state = OTA_IDLE;
static volatile uint8_t s_error = ERR_NONE;
static volatile uint32_t s_received;
static volatile uint32_t s_total;
static uint32_t s_last_progress_sent = UINT32_MAX;
static int64_t s_last_progress_us;
static bool s_layout_valid;

/* Relax BLE connection interval during HTTPS download so ESP32-C3's shared
 * 2.4 GHz radio gives Wi-Fi >95% airtime instead of sleeping ~50% of the time. */
static void relax_ble_for_download(void)
{
    if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE) return;
    struct ble_gap_upd_params params = {
        .itvl_min = 160,            /* 200 ms */
        .itvl_max = 320,            /* 400 ms */
        .latency = 4,               /* skip up to 4 idle events (~1–1.6s wakeup) */
        .supervision_timeout = 600, /* 6000 ms */
    };
    int rc = ble_gap_update_params(s_conn_handle, &params);
    if (rc != 0) ESP_LOGW(TAG, "BLE conn param update rc=%d", rc);
}
static uint32_t s_flash_size = FLASH_SIZE;
static uint8_t s_transfer[INSTALL_URL_MAX + 52];
static uint16_t s_transfer_len;
static uint16_t s_transfer_received;
static uint8_t s_transfer_type;

static void load_device_name(void)
{
    static const char hex[] = "0123456789abcdef";
    uint8_t mac[6] = { 0 };
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
    for (size_t i = 0; i < sizeof(mac); ++i) {
        s_device_name[i * 2] = hex[(mac[i] >> 4) & 0x0f];
        s_device_name[i * 2 + 1] = hex[mac[i] & 0x0f];
    }
    s_device_name[12] = '\0';

    ESP_LOGI(TAG, "BLE name: %s", s_device_name);
}

static uint32_t read_le32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

static uint16_t read_le16(const uint8_t *data)
{
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

static bool validate_partition_table(void)
{
    const esp_partition_t *app = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
    const esp_partition_t *netcfg = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, "netcfg");
    const esp_partition_t *recovery = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_TEST, "recovery");
    bool valid = s_flash_size == FLASH_SIZE && app && netcfg && recovery &&
                 app->address == APP_OFFSET && app->size <= NETCFG_OFFSET - APP_OFFSET &&
                 netcfg->address == NETCFG_OFFSET && netcfg->size == NETCFG_SIZE &&
                 recovery->address == RECOVERY_OFFSET && recovery->size == RECOVERY_SIZE;
    if (!valid) ESP_LOGE(TAG, "unexpected flash partition layout");
    return valid;
}

static ota_status_packet_t current_status(void)
{
    if (s_state == OTA_WIFI_READY && !wifi_install_connected()) s_state = OTA_IDLE;
    return (ota_status_packet_t) {
        .state = s_state,
        .error = s_error,
        .received = s_received,
        .total = s_total,
    };
}

static void notify_status(void)
{
    bool phone = s_conn_handle != BLE_HS_CONN_HANDLE_NONE;
    installer_status_t screen = phone ? I_CONNECTED : I_WAIT;
    if (s_unavailable) screen = I_UNAVAILABLE;
    else if (s_state == OTA_WIFI_CONNECTING) screen = I_WIFI;
    else if (s_state == OTA_WIFI_READY) screen = I_ONLINE;
    else if (s_state == OTA_DOWNLOADING || s_state == OTA_RECEIVING || s_state == OTA_VERIFYING) screen = I_TRANSFER;
    else if (s_state == OTA_READY) screen = I_DONE;
    else if (s_state == OTA_ERROR) screen = s_wifi_error ? I_WIFI_ERROR : s_incompatible ? I_INCOMPATIBLE : I_ERROR;
    unsigned percent = s_total ? (unsigned)((uint64_t)s_received * 100 / s_total) : 0;
    ui_min_show(screen, percent, phone);
    if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE || !s_status_handle) return;
    ota_status_packet_t status = current_status();
    struct os_mbuf *om = ble_hs_mbuf_from_flat(&status, sizeof(status));
    if (om) ble_gatts_notify_custom(s_conn_handle, s_status_handle, om);
}

static void set_error(uint8_t error);

static void installation_event(install_event_t event, uint32_t value,
                               const char *text, int8_t rssi)
{
    if (event == INSTALL_EVENT_AP) {
        if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE || !s_wifi_list_handle) return;
        uint8_t packet[35] = { (uint8_t)value, (uint8_t)rssi, 0 };
        if (value == 0xffffffffu) packet[0] = 0xff;
        else if (text) {
            size_t length = strnlen(text, 32);
            packet[2] = length;
            memcpy(packet + 3, text, length);
        }
        struct os_mbuf *om = ble_hs_mbuf_from_flat(packet, 3 + packet[2]);
        if (om) ble_gatts_notify_custom(s_conn_handle, s_wifi_list_handle, om);
    } else if (event == INSTALL_EVENT_WIFI_CONNECTING) {
        s_wifi_error = s_incompatible = false;
        s_state = OTA_WIFI_CONNECTING; notify_status();
    } else if (event == INSTALL_EVENT_WIFI_CONNECTED) {
        if (s_state != OTA_DOWNLOADING && s_state != OTA_READY) {
            s_state = OTA_WIFI_READY; s_error = ERR_NONE; notify_status();
        }
    } else if (event == INSTALL_EVENT_WIFI_LOST) {
        if (s_state == OTA_WIFI_READY) { s_state = OTA_IDLE; notify_status(); }
    } else if (event == INSTALL_EVENT_WIFI_FAILED) {
        s_wifi_error = true; s_incompatible = false;
        ESP_LOGW(TAG, "Wi-Fi failed %lu %s", (unsigned long)value, text ? text : "");
        set_error(ERR_COMMAND);
    } else if (event == INSTALL_EVENT_PROGRESS) {
        s_state = OTA_DOWNLOADING;
        s_received = value;
        s_total = 100;
        int64_t now = esp_timer_get_time();
        bool should_notify = (value == 0 || value >= 99 || s_last_progress_sent == UINT32_MAX ||
                              value >= s_last_progress_sent + 4 || (now - s_last_progress_us) >= 1000000);
        if (should_notify) {
            s_last_progress_sent = value;
            s_last_progress_us = now;
            notify_status();
        }
    } else if (event == INSTALL_EVENT_DONE) {
        s_state = OTA_READY; s_error = ERR_NONE; notify_status();
        // The network worker has finished all reads and writes at this point.
        vTaskDelay(pdMS_TO_TICKS(1200));
        esp_restart();
    } else if (event == INSTALL_EVENT_FAILED) {
        s_wifi_error = false;
        s_incompatible = value == ESP_ERR_NOT_SUPPORTED || value == ESP_ERR_INVALID_SIZE;
        set_error(ERR_FLASH);
    }
}

static void set_error(uint8_t error)
{
    s_state = OTA_ERROR;
    s_error = error;
    notify_status();
}

static void restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1300));
    esp_restart();
}

static int begin_transfer(const uint8_t *data, uint16_t length)
{
    if (!s_layout_valid) return BLE_ATT_ERR_UNLIKELY;
    if (length != 4 || (data[1] != 1 && data[1] != 2 && data[1] != 3)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    uint16_t size = read_le16(data + 2);
    if (!size || size > sizeof(s_transfer)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    s_transfer_type = data[1];
    s_transfer_len = size;
    s_transfer_received = 0;
    return 0;
}

static int append_transfer(const uint8_t *data, uint16_t length)
{
    if (!s_layout_valid) return BLE_ATT_ERR_UNLIKELY;
    if (length < 4 || !s_transfer_len || read_le16(data + 1) != s_transfer_received ||
        length - 3 > s_transfer_len - s_transfer_received) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    memcpy(s_transfer + s_transfer_received, data + 3, length - 3);
    s_transfer_received += length - 3;
    return 0;
}

static int commit_transfer(void)
{
    if (!s_layout_valid) return BLE_ATT_ERR_UNLIKELY;
    if (!s_transfer_len || s_transfer_received != s_transfer_len) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (s_transfer_type == 1 && s_transfer_len >= 2) {
        uint8_t ssid_len = s_transfer[0], password_len = s_transfer[1];
        if (ssid_len && ssid_len <= 32 && password_len <= 64 &&
            s_transfer_len == 2 + ssid_len + password_len) {
            char ssid[33] = { 0 }, password[65] = { 0 };
            memcpy(ssid, s_transfer + 2, ssid_len);
            memcpy(password, s_transfer + 2 + ssid_len, password_len);
            err = wifi_install_connect(ssid, password);
            if (err == ESP_OK) { s_state = OTA_WIFI_CONNECTING; notify_status(); }
        }
    } else if (s_transfer_type == 2 && s_transfer_len > 40) {
        size_t url_len = s_transfer_len - 40;
        if (url_len <= INSTALL_URL_MAX) {
            char url[INSTALL_URL_MAX + 1];
            memcpy(url, s_transfer + 40, url_len);
            url[url_len] = '\0';
            err = wifi_install_download(url, read_le32(s_transfer + 4),
                                        s_transfer + 8, read_le32(s_transfer));
            if (err == ESP_OK) {
                s_state = OTA_DOWNLOADING; s_received = 0; s_total = 100;
                s_last_progress_sent = UINT32_MAX; s_last_progress_us = 0;
                notify_status();
                relax_ble_for_download();
            }
        }
    } else if (s_transfer_type == 3 && s_transfer_len > 52) {
        size_t url_len = s_transfer_len - 52;
        uint32_t hint_flags = read_le32(s_transfer + 48);
        if (url_len <= INSTALL_URL_MAX &&
            (hint_flags & ~(INSTALL_HINT_APP_BYTES | INSTALL_HINT_NON_FF_MASK)) == 0) {
            char url[INSTALL_URL_MAX + 1];
            memcpy(url, s_transfer + 52, url_len);
            url[url_len] = '\0';
            err = wifi_install_download_ex(url, read_le32(s_transfer + 4),
                                           s_transfer + 8, read_le32(s_transfer),
                                           read_le32(s_transfer + 40),
                                           read_le32(s_transfer + 44),
                                           hint_flags);
            if (err == ESP_OK) {
                s_state = OTA_DOWNLOADING; s_received = 0; s_total = 100;
                s_last_progress_sent = UINT32_MAX; s_last_progress_us = 0;
                notify_status();
                relax_ble_for_download();
            }
        }
    }
    s_transfer_len = s_transfer_received = 0;
    return err == ESP_OK ? 0 : BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
}

static int control_access(uint16_t conn_handle, uint16_t attr_handle,
                          struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    uint16_t length = OS_MBUF_PKTLEN(ctxt->om);
    uint8_t data[48];
    if (length == 0 || length > sizeof(data) || ble_hs_mbuf_to_flat(ctxt->om, data, sizeof(data), NULL) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    switch (data[0]) {
    case CMD_ABORT: s_transfer_len = s_transfer_received = 0; return 0;
    case CMD_REBOOT:
        /* Refuse while a download owns Flash; once reserved, no install can start. */
        if (!wifi_install_reserve()) return BLE_ATT_ERR_UNLIKELY;
        xTaskCreate(restart_task, "ota_restart", 2048, NULL, 5, NULL);
        return 0;
    case CMD_STATUS: notify_status(); return 0;
    default: set_error(ERR_COMMAND); return 0;
    }
}

// This characteristic is intentionally writable immediately after BLE connection.
static int secure_access(uint16_t conn_handle, uint16_t attr_handle,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    uint16_t length = OS_MBUF_PKTLEN(ctxt->om);
    uint8_t data[48];
    if (!length || length > sizeof(data) ||
        ble_hs_mbuf_to_flat(ctxt->om, data, sizeof(data), NULL) != 0)
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    switch (data[0]) {
    case CMD_SCAN_WIFI:
        if (!s_layout_valid) return BLE_ATT_ERR_UNLIKELY;
        return wifi_install_scan() == ESP_OK ? 0 : BLE_ATT_ERR_UNLIKELY;
    case CMD_TRANSFER_BEGIN: return begin_transfer(data, length);
    case CMD_TRANSFER_CHUNK: return append_transfer(data, length);
    case CMD_TRANSFER_COMMIT: return commit_transfer();
    default: return BLE_ATT_ERR_UNLIKELY;
    }
}

static int status_access(uint16_t conn_handle, uint16_t attr_handle,
                         struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    ota_status_packet_t status = current_status();
    return os_mbuf_append(ctxt->om, &status, sizeof(status)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int info_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    recovery_info_packet_t info = {
        .magic = { 'A', 'I', 'P', 'R' },
        .protocol_version = RECOVERY_PROTOCOL_VERSION,
        .flags = INFO_FLAG_PROTECTED |
                 INFO_FLAG_IDENTITY_OK |
                 (s_layout_valid ? INFO_FLAG_LAYOUT_OK : 0) |
                 INFO_FLAG_VERIFIED | INFO_FLAG_ID_VAULT | INFO_FLAG_RELOCATOR_V2 | INFO_FLAG_SINGLE_PASS,
        .recovery_version = RECOVERY_VERSION,
        .flash_size = s_flash_size,
        .netcfg_offset = NETCFG_OFFSET,
        .recovery_offset = RECOVERY_OFFSET,
        .nonce = 0,
    };
    memcpy(info.sn, s_device_name, sizeof(s_device_name));
    return os_mbuf_append(ctxt->om, &info, sizeof(info)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int wifi_list_access(uint16_t conn_handle, uint16_t attr_handle,
                            struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)ctxt; (void)arg;
    return 0;
}

static const struct ble_gatt_svc_def GATT_SERVICES[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(0xFFF0),
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = BLE_UUID16_DECLARE(0xFFF1), .access_cb = control_access, .flags = BLE_GATT_CHR_F_WRITE },
            { .uuid = BLE_UUID16_DECLARE(0xFFF3), .access_cb = status_access, .val_handle = &s_status_handle,
              .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY },
            { .uuid = BLE_UUID16_DECLARE(0xFFF4), .access_cb = info_access, .flags = BLE_GATT_CHR_F_READ },
            { .uuid = BLE_UUID16_DECLARE(0xFFF5), .access_cb = wifi_list_access,
              .val_handle = &s_wifi_list_handle, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY },
            { .uuid = BLE_UUID16_DECLARE(0xFFF6), .access_cb = secure_access,
              .flags = BLE_GATT_CHR_F_WRITE },
            { 0 },
        },
    },
    { 0 },
};

static int gap_event(struct ble_gap_event *event, void *arg);

static int advertise(void)
{
    struct ble_hs_adv_fields fields = { 0 };
    const ble_uuid16_t service_uuid = BLE_UUID16_INIT(0xFFF0);
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (const uint8_t *)s_device_name;
    fields.name_len = strlen(s_device_name);
    fields.name_is_complete = 1;
    fields.uuids16 = (ble_uuid16_t *)&service_uuid;
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) return rc;
    struct ble_gap_adv_params params = { 0 };
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    return ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn_handle = event->connect.conn_handle;
            if (s_state != OTA_DOWNLOADING && s_state != OTA_VERIFYING && s_state != OTA_READY)
                s_state = wifi_install_connected() ? OTA_WIFI_READY : OTA_IDLE;
            notify_status();
        } else {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        notify_status();
        advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU %u", event->mtu.value);
        break;
    default:
        break;
    }
    return 0;
}

static void on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) == 0 && ble_hs_id_infer_auto(0, &s_addr_type) == 0) {
        advertise();
    }
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void init_ui(void)
{
    if (ui_min_init(s_device_name) != ESP_OK) ESP_LOGE(TAG, "minimal display initialization failed");
}

void app_main(void)
{
    esp_err_t err = wifi_install_repair_table();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Partition repair failed: %s", esp_err_to_name(err));
        load_device_name();
        s_unavailable = true;
        init_ui();
        set_error(ERR_FLASH);
        return;
    }
    load_device_name();
    if (esp_flash_get_size(esp_flash_default_chip, &s_flash_size) != ESP_OK) s_flash_size = FLASH_SIZE;
    s_layout_valid = validate_partition_table();
    init_ui();
    ESP_ERROR_CHECK(wifi_install_init(installation_event));
    ESP_ERROR_CHECK(nimble_port_init());
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_svc_gap_device_name_set(s_device_name));
    ESP_ERROR_CHECK(ble_gatts_count_cfg(GATT_SERVICES));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(GATT_SERVICES));
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);
}
