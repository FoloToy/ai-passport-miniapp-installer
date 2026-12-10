/* Protocol 4 HTTPS install transaction. Verify-before-erase flow ported from
 * FoloToy/ai-passport-default-firmware recovery/main/install_engine.c. */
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
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define APP_OFFSET 0x10000u
#define MAX_PUBLIC_APP_SIZE 0x600000u
#define CHUNK 4096u

static const char *TAG = "install_engine";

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
    /* Preserve the previous backup if a retry is interrupted during setup. */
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

static esp_err_t open_package(const install_source_t *work, esp_http_client_handle_t *out)
{
    esp_http_client_config_t config = { .url = work->url, .crt_bundle_attach = esp_crt_bundle_attach,
                                         .timeout_ms = 15000, .buffer_size = CHUNK };
    *out = esp_http_client_init(&config);
    if (!*out) return ESP_ERR_NO_MEM;
    esp_err_t err = esp_http_client_open(*out, 0);
    if (err != ESP_OK) return err;
    int64_t length = esp_http_client_fetch_headers(*out);
    return esp_http_client_get_status_code(*out) == 200 && length == work->total_size
               ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

static uint32_t clip_lo(uint32_t a, uint32_t b) { return a > b ? a : b; }
static uint32_t clip_hi(uint32_t a, uint32_t b) { return a < b ? a : b; }

/* Verify pass (writing=false): package SHA-256, the merged partition table,
 * the ESP image segments/checksum/appended hash, and the real app size.
 * Write pass (writing=true): the same stream, copied into erased regions. */
static esp_err_t transfer_pass(const install_source_t *work, const install_layout_t *plan, uint8_t *table,
                               uint32_t *app_bytes, bool writing, uint8_t *buf, install_progress_t progress)
{
    esp_http_client_handle_t client = NULL;
    esp_err_t err = open_package(work, &client);
    mbedtls_sha256_context sha, app_hash;
    uint8_t trailer[32] = { 0 };
    mbedtls_sha256_init(&sha); mbedtls_sha256_init(&app_hash);
    if (err == ESP_OK && (mbedtls_sha256_starts(&sha, 0) || mbedtls_sha256_starts(&app_hash, 0))) err = ESP_FAIL;
    uint32_t at = 0, last_percent = UINT32_MAX;
    install_stream_t image = { 0 };
    while (err == ESP_OK && at < work->total_size) {
        uint32_t want = clip_hi(work->total_size - at, CHUNK);
        int got = esp_http_client_read(client, (char *)buf, want);
        if (got <= 0 || (unsigned)got > want) { err = ESP_ERR_INVALID_RESPONSE; break; }
        uint32_t end = at + (unsigned)got;
        if (mbedtls_sha256_update(&sha, buf, got)) { err = ESP_FAIL; break; }
        if (!writing) {
            if (work->app_offset && at < 0x8000 + INSTALL_TABLE_SIZE && end > 0x8000) {
                uint32_t lo = clip_lo(at, 0x8000), hi = clip_hi(end, 0x8000 + INSTALL_TABLE_SIZE);
                memcpy(table + (lo - 0x8000), buf + (lo - at), hi - lo);
            }
            if (end > work->app_offset && !image.complete) {
                uint32_t from = clip_lo(at, work->app_offset);
                uint32_t pos = from - work->app_offset, last = end - work->app_offset;
                if (!install_stream_feed(&image, buf + (from - at), end - from, INSTALL_APP_LIMIT)) {
                    err = ESP_ERR_NOT_SUPPORTED; break;
                }
                uint32_t signed_end = image.size ? image.size - (image.appended ? 32u : 0u) : UINT32_MAX;
                uint32_t hi = clip_hi(last, signed_end);
                if (hi > pos && mbedtls_sha256_update(&app_hash, buf + (from - at), hi - pos)) { err = ESP_FAIL; break; }
                if (image.appended && image.size && last > signed_end) {
                    uint32_t lo = clip_lo(pos, signed_end);
                    hi = clip_hi(last, image.size);
                    if (hi > lo) memcpy(trailer + (lo - signed_end), buf + (from - at) + (lo - pos), hi - lo);
                }
            }
        } else {
            for (unsigned i = 0; err == ESP_OK && i < plan->count; i++) {
                const install_part_t *part = &plan->parts[i];
                if (!part->copy) continue;
                uint32_t size = part->target == APP_OFFSET ? *app_bytes : part->size;
                uint32_t lo = clip_lo(at, part->source), hi = clip_hi(end, part->source + size);
                if (lo >= hi) continue;
                uint32_t dest = part->target + (lo - part->source);
                err = install_writable(dest, hi - lo) ? esp_flash_write(NULL, buf + (lo - at), dest, hi - lo)
                                                      : ESP_ERR_INVALID_SIZE;
            }
        }
        at = end;
        /* Verify pass reports 0-39 %, write pass 40-99 %. */
        uint32_t percent = (writing ? 40u : 0u) + (uint64_t)at * (writing ? 59u : 39u) / work->total_size;
        if (percent != last_percent) { if (progress) progress(percent); last_percent = percent; }
    }
    uint8_t digest[32];
    if (err == ESP_OK && (mbedtls_sha256_finish(&sha, digest) || memcmp(digest, work->sha256, 32))) err = ESP_ERR_INVALID_CRC;
    if (err == ESP_OK && !writing) {
        if (!image.complete || image.size > work->total_size - work->app_offset) err = ESP_ERR_INVALID_SIZE;
        else if (image.appended && (mbedtls_sha256_finish(&app_hash, digest) || memcmp(digest, trailer, 32))) err = ESP_ERR_INVALID_CRC;
        else *app_bytes = image.size;
    }
    mbedtls_sha256_free(&sha); mbedtls_sha256_free(&app_hash);
    if (client) esp_http_client_cleanup(client);
    return err;
}

esp_err_t installer_apply(const install_source_t *work, install_progress_t progress)
{
    bool merged = work->app_offset == APP_OFFSET;
    if (strncmp(work->url, "https://", 8) || (!merged && work->app_offset) ||
        work->total_size <= work->app_offset ||
        work->total_size > (merged ? 0x800000u : MAX_PUBLIC_APP_SIZE)) return ESP_ERR_INVALID_ARG;
    install_layout_t *plan = calloc(1, sizeof(*plan));
    uint8_t *table = malloc(INSTALL_TABLE_SIZE), *buffer = malloc(CHUNK);
    esp_err_t err = ESP_ERR_NO_MEM;
    uint32_t app_bytes = 0;
    if (!plan || !table || !buffer) goto done;

    /* 1. Verify the whole package without touching Flash. */
    err = transfer_pass(work, plan, table, &app_bytes, false, buffer, progress);
    if (err != ESP_OK) goto done;
    /* A raw app cannot describe new data partitions: retain the current table. */
    if (!merged && (err = esp_flash_read(NULL, table, 0x8000, INSTALL_TABLE_SIZE)) != ESP_OK) goto done;
    if (!table_md5(table, false) || !install_layout_build(table, plan) || app_bytes > plan->app_size) {
        err = ESP_ERR_NOT_SUPPORTED; goto done;
    }
    if (!merged) {
        install_part_t app = { 0 }, ota = { 0 };
        for (unsigned i = 0; i < plan->count; i++) {
            if (plan->parts[i].target == APP_OFFSET && plan->parts[i].type == 0) app = plan->parts[i];
            if (plan->parts[i].type == 1 && plan->parts[i].subtype == 0) ota = plan->parts[i];
        }
        app.source = 0;
        plan->parts[0] = app; plan->count = 1;
        if (ota.size) plan->parts[plan->count++] = ota;
        memcpy(plan->table, table, INSTALL_TABLE_SIZE);
    } else if (!table_md5(plan->table, true)) { err = ESP_ERR_INVALID_CRC; goto done; }

    /* 2. Journal, then erase only what is needed: the app's real size (not
     * the whole partition) and every other target partition in full. */
    err = begin_install();
    for (unsigned i = 0; err == ESP_OK && i < plan->count; i++) {
        const install_part_t *part = &plan->parts[i];
        uint32_t bytes = part->target == APP_OFFSET ? (app_bytes + 0xfffu) & ~0xfffu : part->size;
        ESP_LOGI(TAG, "erase %s at 0x%lx size 0x%lx", part->label, (unsigned long)part->target, (unsigned long)bytes);
        err = install_writable(part->target, bytes) ? esp_flash_erase_region(NULL, part->target, bytes)
                                                     : ESP_ERR_INVALID_SIZE;
    }

    /* 3. Download again and write; the SHA-256 is checked once more. */
    if (err == ESP_OK) err = transfer_pass(work, plan, table, &app_bytes, true, buffer, progress);
    if (err == ESP_OK) {
        esp_partition_pos_t pos = { .offset = APP_OFFSET, .size = plan->app_size };
        esp_image_metadata_t metadata = { 0 };
        err = esp_image_verify(ESP_IMAGE_VERIFY, &pos, &metadata);
    }
    /* 4. Commit the table only after both checks pass, then clear the journal. */
    if (err == ESP_OK) {
        err = esp_flash_erase_region(NULL, 0x8000, 0x1000);
        if (err == ESP_OK) err = esp_flash_write(NULL, plan->table, 0x8000, INSTALL_TABLE_SIZE);
        if (err == ESP_OK) err = esp_flash_read(NULL, table, 0x8000, INSTALL_TABLE_SIZE);
        if (err == ESP_OK && memcmp(table, plan->table, INSTALL_TABLE_SIZE)) err = ESP_ERR_INVALID_CRC;
    }
    if (err == ESP_OK) err = esp_flash_erase_region(NULL, INSTALL_JOURNAL, 0x1000);
done:
    if (err != ESP_OK) ESP_LOGE(TAG, "HTTPS install failed: %s", esp_err_to_name(err));
    free(plan); free(table); free(buffer);
    return err;
}
