/* Protocol 4 HTTPS install transaction (v4.2 single-pass Plan A + B).
 * Ported from FoloToy/ai-passport-default-firmware recovery/main/install_engine.c. */
#include "install_engine.h"
#include "install_layout.h"
#include "install_stream.h"
#include "esp_crt_bundle.h"
#include "esp_flash.h"
#include "esp_http_client.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_system.h"
#include "mbedtls/md5.h"
#include "mbedtls/sha256.h"
#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#define APP_OFFSET 0x10000u
#define SECTOR 4096u
#define ERASE_BLOCK 0x10000u
#define CHUNK_MAX 4096u

static const char *TAG = "install_engine";

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t clip_lo(uint32_t a, uint32_t b) { return a > b ? a : b; }
static uint32_t clip_hi(uint32_t a, uint32_t b) { return a < b ? a : b; }

static bool table_md5(uint8_t *table, bool create)
{
    for (unsigned at = 0; at < INSTALL_TABLE_SIZE; at += 32) {
        if (table[at] == 0xeb && table[at + 1] == 0xeb) {
            uint8_t digest[16];
            mbedtls_md5(table, at, digest);
            if (create) memcpy(table + at + 16, digest, 16);
            return create || !memcmp(table + at + 16, digest, 16);
        }
        if (table[at] != 0xaa || table[at + 1] != 0x50) return false;
    }
    return false;
}

esp_err_t wifi_install_repair_table(void)
{
    uint32_t marker;
    esp_err_t err = esp_flash_read(NULL, &marker, INSTALL_JOURNAL, 4);
    /* Same test as the bootloader hook: any non-erased marker is pending. */
    if (err != ESP_OK || marker == UINT32_MAX) return err;
    uint8_t *saved = malloc(INSTALL_TABLE_SIZE), *current = malloc(INSTALL_TABLE_SIZE);
    if (!saved || !current) { free(saved); free(current); return ESP_ERR_NO_MEM; }
    err = esp_flash_read(NULL, saved, INSTALL_BACKUP, INSTALL_TABLE_SIZE);
    if (err == ESP_OK && !table_md5(saved, false)) err = ESP_ERR_INVALID_CRC;
    if (err == ESP_OK) err = esp_flash_read(NULL, current, 0x8000, INSTALL_TABLE_SIZE);
    if (err == ESP_OK && memcmp(saved, current, INSTALL_TABLE_SIZE)) {
        err = esp_flash_erase_region(NULL, 0x8000, 0x1000);
        if (err == ESP_OK) err = esp_flash_write(NULL, saved, 0x8000, INSTALL_TABLE_SIZE);
        if (err == ESP_OK) esp_restart(); /* discard any SDK partition cache */
    }
    free(saved); free(current);
    return err;
}

/* Back up the current table and set the journal; both are read back. */
static esp_err_t begin_install(void)
{
    uint8_t *table = malloc(INSTALL_TABLE_SIZE);
    if (!table) return ESP_ERR_NO_MEM;
    esp_err_t err = esp_flash_read(NULL, table, 0x8000, INSTALL_TABLE_SIZE);
    if (err == ESP_OK && !table_md5(table, false)) err = ESP_ERR_INVALID_CRC;
    /* Preserve the previous backup and vaulted marker if a retry is interrupted. */
    uint32_t marker = 0;
    if (err == ESP_OK) err = esp_flash_read(NULL, &marker, INSTALL_JOURNAL, 4);
    if (err == ESP_OK && marker != INSTALL_JOURNAL_MAGIC) {
        err = esp_flash_erase_region(NULL, INSTALL_BACKUP, 0x1000);
        if (err == ESP_OK) err = esp_flash_write(NULL, table, INSTALL_BACKUP, INSTALL_TABLE_SIZE);
        if (err == ESP_OK) err = esp_flash_read(NULL, table, INSTALL_BACKUP, INSTALL_TABLE_SIZE);
        if (err == ESP_OK && !table_md5(table, false)) err = ESP_ERR_INVALID_CRC;
        if (err == ESP_OK && marker != UINT32_MAX) err = esp_flash_erase_region(NULL, INSTALL_JOURNAL, 0x1000);
        marker = INSTALL_JOURNAL_MAGIC;
        if (err == ESP_OK) err = esp_flash_write(NULL, &marker, INSTALL_JOURNAL, 4);
        if (err == ESP_OK) err = esp_flash_read(NULL, &marker, INSTALL_JOURNAL, 4);
        if (err == ESP_OK && marker != INSTALL_JOURNAL_MAGIC) err = ESP_ERR_INVALID_CRC;
    }
    free(table);
    return err;
}

/* How much an identity region looks like one: 0 no NVS page, 1 an NVS page,
 * 2 an NVS page naming the device key. Every page is checked because NVS
 * garbage collection can move the key out of the first one. */
static esp_err_t identity_level(uint32_t addr, uint8_t *buf, unsigned *level)
{
    static const char *const keys[] = { "folotoy-key", "DeviceKey" };
    *level = 0;
    for (uint32_t off = 0; off < INSTALL_ID_VAULT_SIZE; off += SECTOR) {
        esp_err_t err = esp_flash_read(NULL, buf, addr + off, SECTOR);
        if (err != ESP_OK) return err;
        bool state = buf[0] == 0xfe || buf[0] == 0xfc || buf[0] == 0xf8; /* active, full, freeing */
        if (!state || buf[1] != 0xff || buf[2] != 0xff || buf[3] != 0xff ||
            (buf[8] != 0xfe && buf[8] != 0xff)) continue;
        if (!*level) *level = 1;
        for (unsigned k = 0; k < 2; k++) {
            size_t n = strlen(keys[k]);
            for (size_t i = 0; i + n <= SECTOR; i++) {
                if (!memcmp(buf + i, keys[k], n)) { *level = 2; return ESP_OK; }
            }
        }
    }
    return ESP_OK;
}

static esp_err_t hash_region(uint32_t addr, uint8_t *buf, uint8_t out[32])
{
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    esp_err_t err = mbedtls_sha256_starts(&sha, 0) ? ESP_FAIL : ESP_OK;
    for (uint32_t off = 0; err == ESP_OK && off < INSTALL_ID_VAULT_SIZE; off += SECTOR) {
        err = esp_flash_read(NULL, buf, addr + off, SECTOR);
        if (err == ESP_OK && mbedtls_sha256_update(&sha, buf, SECTOR)) err = ESP_FAIL;
    }
    if (err == ESP_OK && mbedtls_sha256_finish(&sha, out)) err = ESP_FAIL;
    mbedtls_sha256_free(&sha);
    return err;
}

static esp_err_t copy_identity(uint32_t from, uint32_t to, uint8_t *buf)
{
    uint8_t want[32], got[32];
    esp_err_t err = hash_region(from, buf, want);
    if (err == ESP_OK) err = hash_region(to, buf, got);
    if (err != ESP_OK || !memcmp(want, got, sizeof(want))) return err;
    err = esp_flash_erase_region(NULL, to, INSTALL_ID_VAULT_SIZE);
    for (uint32_t off = 0; err == ESP_OK && off < INSTALL_ID_VAULT_SIZE; off += SECTOR) {
        err = esp_flash_read(NULL, buf, from + off, SECTOR);
        if (err == ESP_OK) err = esp_flash_write(NULL, buf, to + off, SECTOR);
    }
    if (err == ESP_OK) err = hash_region(to, buf, got);
    return err == ESP_OK && memcmp(want, got, sizeof(want)) ? ESP_ERR_INVALID_CRC : err;
}

/* Runs after the journal is set and before 0x356000 is erased. The second
 * journal word is written only once the copy is verified, so a retry after a
 * power loss never replaces a good vault with a half-erased original. */
static esp_err_t vault_identity(uint8_t *buf)
{
    uint32_t mark;
    esp_err_t err = esp_flash_read(NULL, &mark, INSTALL_JOURNAL + 4, 4);
    if (err != ESP_OK || mark == INSTALL_VAULTED_MAGIC) return err;
    unsigned original, vault;
    err = identity_level(PASSPORT_ID_START, buf, &original);
    if (err == ESP_OK) err = identity_level(INSTALL_ID_VAULT_START, buf, &vault);
    bool in_place = false;
    if (err == ESP_OK) err = esp_flash_read(NULL, buf, 0x8000, INSTALL_TABLE_SIZE);
    for (unsigned i = 0; err == ESP_OK && i < INSTALL_MAX_PARTS && buf[i * 32] == 0xaa; i++) {
        if (buf[i * 32 + 2] == 1 && le32(buf + i * 32 + 4) == PASSPORT_ID_START &&
            le32(buf + i * 32 + 8) == INSTALL_ID_VAULT_SIZE) in_place = true;
    }
    if (err == ESP_OK && original && (vault < 2 || (in_place && original == 2))) {
        err = copy_identity(PASSPORT_ID_START, INSTALL_ID_VAULT_START, buf);
    }
    mark = INSTALL_VAULTED_MAGIC;
    if (err == ESP_OK) err = esp_flash_write(NULL, &mark, INSTALL_JOURNAL + 4, 4);
    if (err == ESP_OK) err = esp_flash_read(NULL, &mark, INSTALL_JOURNAL + 4, 4);
    return err == ESP_OK && mark != INSTALL_VAULTED_MAGIC ? ESP_ERR_INVALID_CRC : err;
}

/* An app that leaves 0x356000 alone gets the identity back in its usual place. */
static esp_err_t restore_identity(uint8_t *buf)
{
    uint32_t mark;
    unsigned original, vault;
    esp_err_t err = esp_flash_read(NULL, &mark, INSTALL_JOURNAL + 4, 4);
    if (err == ESP_OK) err = identity_level(PASSPORT_ID_START, buf, &original);
    if (err == ESP_OK) err = identity_level(INSTALL_ID_VAULT_START, buf, &vault);
    if (err != ESP_OK || vault < 2 || (original == 2 && mark != INSTALL_VAULTED_MAGIC)) return err;
    return copy_identity(INSTALL_ID_VAULT_START, PASSPORT_ID_START, buf);
}

static bool writable(const install_layout_t *plan, uint32_t at, uint32_t size)
{
    return plan->vault_identity ? install_writable_vaulted(at, size) : install_writable(at, size);
}

static bool all_ff(const uint8_t *buf, uint32_t size)
{
    while (size--) if (*buf++ != 0xff) return false;
    return true;
}

/* Marks partitions with any data in the package; the others may be shrunk. */
static void note_used_partitions(const uint8_t *table, uint32_t at, uint32_t end, const uint8_t *buf, uint32_t *used)
{
    for (unsigned i = 0; i < INSTALL_MAX_PARTS; i++) {
        const uint8_t *e = table + i * 32;
        if (e[0] != 0xaa || e[1] != 0x50) break;
        uint32_t offset = le32(e + 4), size = le32(e + 8);
        if ((*used & (1u << i)) || offset >= 0x1000000u || size > 0x1000000u - offset) continue;
        uint32_t lo = clip_lo(at, offset), hi = clip_hi(end, offset + size);
        if (lo < hi && !all_ff(buf + (lo - at), hi - lo)) *used |= 1u << i;
    }
}

static uint32_t find_declared_app_size(const uint8_t *table, uint32_t app_offset)
{
    for (unsigned i = 0; i < INSTALL_MAX_PARTS; i++) {
        const uint8_t *e = table + i * 32;
        if (e[0] == 0xeb && e[1] == 0xeb) break;
        if (e[0] != 0xaa || e[1] != 0x50) break;
        if (e[2] == 0 && (e[3] == 0 || (e[3] >= 0x10 && e[3] <= 0x1f)) && le32(e + 4) == app_offset) {
            return le32(e + 8);
        }
    }
    return 0;
}

static bool verify_non_ff_hints(const uint8_t *table, const install_layout_t *plan,
                                uint32_t hint_mask, uint32_t actual_mask)
{
    uint32_t missed = actual_mask & ~hint_mask;
    if (!missed) return true;
    for (unsigned i = 0; i < INSTALL_MAX_PARTS; i++) {
        const uint8_t *e = table + i * 32;
        if (e[0] == 0xeb && e[1] == 0xeb) break;
        if (e[0] != 0xaa || e[1] != 0x50) break;
        if ((missed & (1u << i)) == 0) continue;
        uint32_t offset = le32(e + 4);
        for (unsigned j = 0; j < plan->count; j++) {
            const install_part_t *p = &plan->parts[j];
            if (!p->preserve && p->empty && p->source == offset && p->type == e[2] && p->subtype == e[3]) {
                return false;
            }
        }
    }
    return true;
}

/* A raw app has no table. Keep the current one when the app fits its main
 * partition, otherwise use a plain single-app table. */
static bool plan_raw_app(uint8_t *table, uint32_t app_bytes, install_layout_t *plan)
{
    static const struct { uint8_t type, subtype; uint32_t offset, size; const char *label; } plain[] = {
        { 1, 2, 0x9000, 0x6000, "nvs" }, { 1, 1, 0xf000, 0x1000, "phy_init" },
        { 0, 0, APP_OFFSET, INSTALL_APP_LIMIT, "factory" },
    };
    uint8_t working[INSTALL_TABLE_SIZE];
    memcpy(working, table, INSTALL_TABLE_SIZE);
    bool keep = install_layout_build_for_app(working, APP_OFFSET, app_bytes, 0, plan);
    if (!keep) {
        memset(working, 0xff, INSTALL_TABLE_SIZE);
        for (unsigned i = 0; i < 3; i++) {
            uint8_t *e = working + i * 32;
            memset(e, 0, 32);
            e[0] = 0xaa; e[1] = 0x50; e[2] = plain[i].type; e[3] = plain[i].subtype;
            for (unsigned b = 0; b < 4; b++) {
                e[4 + b] = (uint8_t)(plain[i].offset >> (8 * b));
                e[8 + b] = (uint8_t)(plain[i].size >> (8 * b));
            }
            memcpy(e + 12, plain[i].label, strlen(plain[i].label));
        }
        working[3 * 32] = working[3 * 32 + 1] = 0xeb;
        if (!install_layout_build_for_app(working, APP_OFFSET, app_bytes, 0, plan)) return false;
    }
    install_part_t app = { 0 }, ota = { 0 };
    for (unsigned i = 0; i < plan->count; i++) {
        if (plan->parts[i].target == APP_OFFSET && plan->parts[i].type == 0) app = plan->parts[i];
        if (plan->parts[i].type == 1 && plan->parts[i].subtype == 0) ota = plan->parts[i];
    }
    if (keep && ota.size) ota.target = ota.source;
    app.source = 0;
    plan->parts[0] = app; plan->count = 1;
    if (ota.size) plan->parts[plan->count++] = ota;
    if (keep) memcpy(plan->table, table, INSTALL_TABLE_SIZE);
    return keep || table_md5(plan->table, true);
}

static esp_err_t open_package(const install_source_t *work, esp_http_client_handle_t *out)
{
    esp_http_client_config_t config = {
        .url = work->url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .buffer_size = CHUNK_MAX,
        .disable_auto_redirect = true,
    };
    *out = esp_http_client_init(&config);
    if (!*out) return ESP_ERR_NO_MEM;
    esp_err_t err = esp_http_client_open(*out, 0);
    if (err != ESP_OK) return err;
    int64_t length = esp_http_client_fetch_headers(*out);
    return esp_http_client_get_status_code(*out) == 200 && length == work->total_size
               ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

static esp_err_t erase_non_app_parts(const install_layout_t *plan, uint32_t known_app_bytes,
                                     uint32_t *app_erased_end)
{
    *app_erased_end = APP_OFFSET;
    for (unsigned i = 0; i < plan->count; i++) {
        const install_part_t *part = &plan->parts[i];
        if (part->preserve) continue;
        if (part->target == APP_OFFSET) {
            if (!known_app_bytes) continue;
            uint32_t bytes = (known_app_bytes + 0xfffu) & ~0xfffu;
            if (bytes > plan->app_size || !writable(plan, APP_OFFSET, bytes)) return ESP_ERR_INVALID_SIZE;
            ESP_LOGI(TAG, "erase %s at 0x%lx size 0x%lx", part->label, (unsigned long)APP_OFFSET, (unsigned long)bytes);
            esp_err_t err = esp_flash_erase_region(NULL, APP_OFFSET, bytes);
            if (err != ESP_OK) return err;
            *app_erased_end = APP_OFFSET + bytes;
            continue;
        }
        uint32_t bytes = (part->size + 0xfffu) & ~0xfffu;
        if (!writable(plan, part->target, bytes)) return ESP_ERR_INVALID_SIZE;
        ESP_LOGI(TAG, "erase %s at 0x%lx size 0x%lx", part->label, (unsigned long)part->target, (unsigned long)bytes);
        esp_err_t err = esp_flash_erase_region(NULL, part->target, bytes);
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}

static int read_http_chunk(esp_http_client_handle_t client, uint8_t *buf, uint32_t want)
{
#ifdef ESP_PLATFORM
    for (unsigned attempt = 0; attempt < 3; attempt++) {
        errno = 0;
        int got = esp_http_client_read(client, (char *)buf, (int)want);
        if (got > 0) return got;
        if (got == -ESP_ERR_HTTP_EAGAIN || (got == 0 && (errno == EAGAIN || errno == EWOULDBLOCK))) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        return got;
    }
    return 0;
#else
    return esp_http_client_read(client, (char *)buf, (int)want);
#endif
}

static esp_err_t ensure_part_erased_to(const install_layout_t *plan, const install_part_t *part,
                                       uint32_t need_end, uint32_t *erased_end)
{
    uint32_t part_end = part->target + (part->size & ~0xfffu);
    if (need_end > part_end) return ESP_ERR_INVALID_SIZE;
    while (*erased_end < need_end) {
        uint32_t rem = part_end - *erased_end;
        uint32_t step = (rem > ERASE_BLOCK ? ERASE_BLOCK : rem) & ~0xfffu;
        if (!step || !writable(plan, *erased_end, step)) return ESP_ERR_INVALID_SIZE;
        esp_err_t err = esp_flash_erase_region(NULL, *erased_end, step);
        if (err != ESP_OK) return err;
        *erased_end += step;
    }
    return ESP_OK;
}

typedef struct {
    bool prepared;
    uint32_t erased_end[INSTALL_MAX_PARTS];
} write_state_t;

static esp_err_t ensure_prepared(const install_layout_t *plan, uint8_t *aux, write_state_t *ws)
{
    if (ws->prepared) return ESP_OK;
    esp_err_t err = begin_install();
    if (err == ESP_OK && plan->vault_identity) err = vault_identity(aux);
    if (err == ESP_OK) {
        for (unsigned i = 0; i < plan->count; i++) {
            ws->erased_end[i] = plan->parts[i].target;
        }
        ws->prepared = true;
    }
    return err;
}

static esp_err_t erase_remaining_parts(const install_layout_t *plan, uint32_t app_bytes,
                                       write_state_t *ws)
{
    for (unsigned i = 0; i < plan->count; i++) {
        const install_part_t *part = &plan->parts[i];
        if (part->preserve) continue;
        uint32_t target_end;
        if (part->target == APP_OFFSET) {
            uint32_t bytes = (app_bytes + 0xfffu) & ~0xfffu;
            if (bytes > plan->app_size) return ESP_ERR_INVALID_SIZE;
            target_end = APP_OFFSET + bytes;
        } else {
            target_end = part->target + ((part->size + 0xfffu) & ~0xfffu);
        }
        while (ws->erased_end[i] < target_end) {
            uint32_t rem = target_end - ws->erased_end[i];
            uint32_t step = (rem > ERASE_BLOCK ? ERASE_BLOCK : rem) & ~0xfffu;
            if (!step || !writable(plan, ws->erased_end[i], step)) return ESP_ERR_INVALID_SIZE;
            esp_err_t err = esp_flash_erase_region(NULL, ws->erased_end[i], step);
            if (err != ESP_OK) return err;
            ws->erased_end[i] += step;
#ifdef ESP_PLATFORM
            vTaskDelay(1);
#endif
        }
    }
    return ESP_OK;
}

static esp_err_t write_chunk_to_plan(const install_layout_t *plan, uint32_t at, uint32_t end,
                                     const uint8_t *buf, uint32_t image_size, uint32_t app_write_limit,
                                     uint8_t *aux, write_state_t *ws)
{
    for (unsigned i = 0; i < plan->count; i++) {
        const install_part_t *part = &plan->parts[i];
        if (!part->copy || part->preserve) continue;
        uint32_t limit = part->target == APP_OFFSET ? (image_size ? image_size : app_write_limit) : part->size;
        uint32_t lo = clip_lo(at, part->source);
        uint32_t hi = clip_hi(end, part->source + limit);
        if (lo >= hi) continue;
        uint32_t dest = part->target + (lo - part->source);
        uint32_t chunk_len = hi - lo;
        if (!writable(plan, dest, chunk_len)) return ESP_ERR_INVALID_SIZE;
        bool is_ff = all_ff(buf + (lo - at), chunk_len);
        if (part->target == APP_OFFSET || !is_ff) {
            esp_err_t err = ensure_prepared(plan, aux, ws);
            if (err != ESP_OK) return err;
            err = ensure_part_erased_to(plan, part, dest + chunk_len, &ws->erased_end[i]);
            if (err != ESP_OK) return err;
            if (!is_ff) {
                err = esp_flash_write(NULL, buf + (lo - at), dest, chunk_len);
                if (err != ESP_OK) return err;
            }
        }
    }
    return ESP_OK;
}

static esp_err_t write_second_pass(const install_source_t *work, const install_layout_t *plan,
                                   uint32_t app_bytes, uint8_t *buf, uint32_t buf_size,
                                   install_progress_t progress, uint32_t *last_percent)
{
    esp_http_client_handle_t client = NULL;
    esp_err_t err = open_package(work, &client);
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    if (err == ESP_OK && mbedtls_sha256_starts(&sha, 0)) err = ESP_FAIL;
    uint32_t at = 0;
    while (err == ESP_OK && at < work->total_size) {
        uint32_t want = clip_hi(work->total_size - at, buf_size);
        int got = read_http_chunk(client, buf, want);
        if (got <= 0 || (unsigned)got > want) { err = ESP_ERR_INVALID_RESPONSE; break; }
        uint32_t end = at + (unsigned)got;
        if (mbedtls_sha256_update(&sha, buf, (size_t)got)) { err = ESP_FAIL; break; }
        for (unsigned i = 0; err == ESP_OK && i < plan->count; i++) {
            const install_part_t *part = &plan->parts[i];
            if (!part->copy || part->preserve) continue;
            uint32_t size = part->target == APP_OFFSET ? app_bytes : part->size;
            uint32_t lo = clip_lo(at, part->source), hi = clip_hi(end, part->source + size);
            if (lo >= hi) continue;
            uint32_t dest = part->target + (lo - part->source);
            if (!writable(plan, dest, hi - lo)) err = ESP_ERR_INVALID_SIZE;
            else if (!all_ff(buf + (lo - at), hi - lo)) err = esp_flash_write(NULL, buf + (lo - at), dest, hi - lo);
        }
        at = end;
        uint32_t percent = 40u + (uint32_t)((uint64_t)at * 59u / work->total_size);
        if (percent != *last_percent) { if (progress) progress(percent); *last_percent = percent; }
    }
    uint8_t digest[32];
    if (err == ESP_OK && (mbedtls_sha256_finish(&sha, digest) || memcmp(digest, work->sha256, 32))) {
        err = ESP_ERR_INVALID_CRC;
    }
    mbedtls_sha256_free(&sha);
    if (client) esp_http_client_cleanup(client);
    return err;
}

esp_err_t installer_apply(const install_source_t *work, install_progress_t progress)
{
    /* Merged images may start their app at any 64 KiB slot, e.g. ota_0 at 0x20000. */
    bool merged = work->app_offset >= APP_OFFSET && work->app_offset % 0x10000u == 0;
    if (strncmp(work->url, "https://", 8) || (!merged && work->app_offset) ||
        work->total_size <= work->app_offset ||
        work->total_size > (merged ? 0x800000u : INSTALL_APP_LIMIT)) {
        return ESP_ERR_INVALID_ARG;
    }

    install_layout_t *plan = calloc(1, sizeof(*plan));
    uint8_t *table = malloc(INSTALL_TABLE_SIZE);
    uint8_t *aux = malloc(SECTOR);
    uint8_t *buffer = NULL;
    uint32_t buf_size = CHUNK_MAX;
    while (buf_size >= SECTOR && !(buffer = malloc(buf_size))) buf_size /= 2;

    esp_err_t err = ESP_ERR_NO_MEM;
    esp_http_client_handle_t client = NULL;
    mbedtls_sha256_context sha, app_hash;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_init(&app_hash);
    bool sha_active = false;
    if (!plan || !table || !aux || !buffer) goto done;

    bool has_hint_app = (work->hint_flags & INSTALL_HINT_APP_BYTES) != 0 &&
                        work->hint_app_bytes > 0 &&
                        work->hint_app_bytes <= INSTALL_APP_LIMIT &&
                        work->hint_app_bytes <= work->total_size - work->app_offset;
    bool has_hint_non_ff = merged && (work->hint_flags & INSTALL_HINT_NON_FF_MASK) != 0;

    bool single_pass = false;
    bool plan_decided = false;
    write_state_t ws = { 0 };
    uint32_t app_write_limit = 0;

    if (!merged) {
        err = esp_flash_read(NULL, table, 0x8000, INSTALL_TABLE_SIZE);
        if (err != ESP_OK) goto done;
        uint32_t planned_app = has_hint_app ? work->hint_app_bytes : work->total_size;
        if (!table_md5(table, false) || !plan_raw_app(table, planned_app, plan) || planned_app > plan->app_size) {
            err = ESP_ERR_NOT_SUPPORTED;
            goto done;
        }
        single_pass = true;
        plan_decided = true;
        app_write_limit = has_hint_app ? work->hint_app_bytes : plan->app_size;
    }

    err = open_package(work, &client);
    if (err != ESP_OK) goto done;
    if (mbedtls_sha256_starts(&sha, 0) || mbedtls_sha256_starts(&app_hash, 0)) {
        err = ESP_FAIL;
        goto done;
    }
    sha_active = true;

    uint8_t trailer[32] = { 0 };
    uint32_t at = 0, last_percent = UINT32_MAX, used = 0;
    install_stream_t image = { 0 };
    const uint32_t table_end = 0x8000u + INSTALL_TABLE_SIZE;

    while (err == ESP_OK && at < work->total_size) {
        uint32_t want = clip_hi(work->total_size - at, buf_size);
        if (merged && !plan_decided && at < table_end && want > table_end - at) {
            want = table_end - at;
        }
        int got = read_http_chunk(client, buffer, want);
        if (got <= 0 || (unsigned)got > want) { err = ESP_ERR_INVALID_RESPONSE; break; }
        uint32_t end = at + (unsigned)got;
        if (mbedtls_sha256_update(&sha, buffer, (size_t)got)) { err = ESP_FAIL; break; }

        if (merged && at < table_end && end > 0x8000u) {
            uint32_t lo = clip_lo(at, 0x8000u), hi = clip_hi(end, table_end);
            memcpy(table + (lo - 0x8000u), buffer + (lo - at), hi - lo);
        }
        if (merged && !plan_decided && end == table_end) {
            plan_decided = true;
            if (!table_md5(table, false)) { err = ESP_ERR_NOT_SUPPORTED; break; }
            uint32_t decl_app = find_declared_app_size(table, work->app_offset);
            uint32_t max_in_file = work->total_size - work->app_offset;
            uint32_t try_app = has_hint_app
                ? work->hint_app_bytes
                : (decl_app && decl_app < max_in_file ? decl_app : max_in_file);
            if (try_app > 0 && try_app <= INSTALL_APP_LIMIT &&
                install_layout_build_for_app_ex(table, work->app_offset, try_app, work->total_size,
                                                has_hint_non_ff ? work->hint_non_ff_mask : 0u,
                                                has_hint_non_ff, plan) &&
                try_app <= plan->app_size && table_md5(plan->table, true)) {
                single_pass = true;
                app_write_limit = has_hint_app ? work->hint_app_bytes : plan->app_size;
            }
        }
        if (merged && end >= table_end) {
            note_used_partitions(table, at, end, buffer, &used);
        }
        if (end > work->app_offset && !image.complete) {
            uint32_t from = clip_lo(at, work->app_offset);
            uint32_t pos = from - work->app_offset, last = end - work->app_offset;
            if (!install_stream_feed(&image, buffer + (from - at), end - from, INSTALL_APP_LIMIT)) {
                err = ESP_ERR_NOT_SUPPORTED;
                break;
            }
            uint32_t signed_end = image.size ? image.size - (image.appended ? 32u : 0u) : UINT32_MAX;
            uint32_t hi = clip_hi(last, signed_end);
            if (hi > pos && mbedtls_sha256_update(&app_hash, buffer + (from - at), hi - pos)) {
                err = ESP_FAIL;
                break;
            }
            if (image.appended && image.size && last > signed_end) {
                uint32_t lo = clip_lo(pos, signed_end);
                hi = clip_hi(last, image.size);
                if (hi > lo) memcpy(trailer + (lo - signed_end), buffer + (from - at) + (lo - pos), hi - lo);
            }
            if (single_pass && image.size && image.size > plan->app_size) {
                err = ESP_ERR_NOT_SUPPORTED;
                break;
            }
        }
        if (single_pass && (!merged || at >= table_end)) {
            err = write_chunk_to_plan(plan, at, end, buffer, image.size, app_write_limit, aux, &ws);
            if (err != ESP_OK) break;
        }

        at = end;
        uint32_t scale = single_pass ? 96u : 39u;
        uint32_t percent = (uint32_t)((uint64_t)at * scale / work->total_size);
        if (percent != last_percent) { if (progress) progress(percent); last_percent = percent; }
    }

    uint8_t digest[32];
    if (err == ESP_OK && (mbedtls_sha256_finish(&sha, digest) || memcmp(digest, work->sha256, 32))) {
        err = ESP_ERR_INVALID_CRC;
    }
    if (err == ESP_OK) {
        if (!image.complete || image.size > work->total_size - work->app_offset) {
            err = ESP_ERR_INVALID_SIZE;
        } else if (image.appended && (mbedtls_sha256_finish(&app_hash, digest) || memcmp(digest, trailer, 32))) {
            err = ESP_ERR_INVALID_CRC;
        }
    }

    esp_http_client_cleanup(client);
    client = NULL;
    if (err != ESP_OK) goto done;

    uint32_t app_bytes = image.size;
    if (single_pass) {
        if (app_bytes > plan->app_size || (has_hint_app && app_bytes > work->hint_app_bytes)) {
            err = ESP_ERR_INVALID_SIZE;
            goto done;
        }
        if (has_hint_non_ff && !verify_non_ff_hints(table, plan, work->hint_non_ff_mask, used)) {
            err = ESP_ERR_INVALID_ARG;
            goto done;
        }
        if (!ws.prepared) {
            err = ensure_prepared(plan, aux, &ws);
            if (err != ESP_OK) goto done;
        }
        err = erase_remaining_parts(plan, app_bytes, &ws);
        if (err != ESP_OK) goto done;
        if (last_percent != 99u) { if (progress) progress(99u); last_percent = 99u; }
    } else {
        if (!merged && (err = esp_flash_read(NULL, table, 0x8000, INSTALL_TABLE_SIZE)) != ESP_OK) goto done;
        bool planned = table_md5(table, false) &&
            (merged ? install_layout_build_for_app_ex(table, work->app_offset, app_bytes, work->total_size, used, true, plan) &&
                      table_md5(plan->table, true)
                    : plan_raw_app(table, app_bytes, plan));
        if (!planned || app_bytes > plan->app_size) { err = ESP_ERR_NOT_SUPPORTED; goto done; }

        err = begin_install();
        if (err == ESP_OK && plan->vault_identity) err = vault_identity(aux);
        uint32_t erased_end = APP_OFFSET;
        if (err == ESP_OK) err = erase_non_app_parts(plan, app_bytes, &erased_end);
        if (err == ESP_OK) err = write_second_pass(work, plan, app_bytes, buffer, buf_size, progress, &last_percent);
        if (err != ESP_OK) goto done;
    }

    {
        esp_partition_pos_t pos = { .offset = APP_OFFSET, .size = plan->app_size };
        esp_image_metadata_t metadata = { 0 };
        err = esp_image_verify(ESP_IMAGE_VERIFY, &pos, &metadata);
    }
    if (err == ESP_OK && !plan->vault_identity) err = restore_identity(aux);
    if (err == ESP_OK) {
        err = esp_flash_erase_region(NULL, 0x8000, 0x1000);
        if (err == ESP_OK) err = esp_flash_write(NULL, plan->table, 0x8000, INSTALL_TABLE_SIZE);
        if (err == ESP_OK) err = esp_flash_read(NULL, table, 0x8000, INSTALL_TABLE_SIZE);
        if (err == ESP_OK && memcmp(table, plan->table, INSTALL_TABLE_SIZE)) err = ESP_ERR_INVALID_CRC;
    }
    if (err == ESP_OK) err = esp_flash_erase_region(NULL, INSTALL_JOURNAL, 0x1000);

done:
    if (sha_active) {
        mbedtls_sha256_free(&sha);
        mbedtls_sha256_free(&app_hash);
    }
    if (client) esp_http_client_cleanup(client);
    if (err != ESP_OK) ESP_LOGE(TAG, "HTTPS install failed: %s", esp_err_to_name(err));
    free(plan); free(table); free(aux); free(buffer);
    return err;
}
