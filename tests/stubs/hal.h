#pragma once
/* Just enough ESP-IDF to run install_engine.c on the host. The digests are a
 * simple deterministic mix, not real SHA-256/MD5: tests only compare them. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef int esp_err_t;
enum { ESP_OK, ESP_FAIL, ESP_ERR_NO_MEM, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_SIZE,
       ESP_ERR_INVALID_CRC, ESP_ERR_INVALID_RESPONSE, ESP_ERR_NOT_SUPPORTED };
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))

typedef struct { uint64_t a, b; } mbedtls_sha256_context;
static inline void mbedtls_sha256_init(mbedtls_sha256_context *c) { memset(c, 0, sizeof(*c)); }
static inline void mbedtls_sha256_free(mbedtls_sha256_context *c) { (void)c; }
static inline int mbedtls_sha256_starts(mbedtls_sha256_context *c, int is224)
{ (void)is224; c->a = 14695981039346656037u; c->b = 5381; return 0; }
static inline int mbedtls_sha256_update(mbedtls_sha256_context *c, const void *data, size_t n)
{
    const uint8_t *p = data;
    while (n--) { c->a = (c->a ^ *p) * 1099511628211u; c->b = c->b * 33 + *p++; }
    return 0;
}
static inline int mbedtls_sha256_finish(mbedtls_sha256_context *c, uint8_t *out)
{ memcpy(out, &c->a, 8); memcpy(out + 8, &c->b, 8); memcpy(out + 16, out, 16); return 0; }
static inline int mbedtls_md5(const void *data, size_t n, uint8_t *out)
{
    mbedtls_sha256_context c; uint8_t full[32];
    mbedtls_sha256_starts(&c, 0); mbedtls_sha256_update(&c, data, n); mbedtls_sha256_finish(&c, full);
    memcpy(out, full, 16); return 0;
}

typedef struct fake_stream *esp_http_client_handle_t;
typedef struct { const char *url; void *crt_bundle_attach; int timeout_ms, buffer_size; bool disable_auto_redirect; } esp_http_client_config_t;
#define esp_crt_bundle_attach NULL
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config);
esp_err_t esp_http_client_open(esp_http_client_handle_t client, int write_len);
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t client);
int esp_http_client_get_status_code(esp_http_client_handle_t client);
int esp_http_client_read(esp_http_client_handle_t client, char *buffer, int len);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t client);

typedef struct { uint32_t offset, size; } esp_partition_pos_t;
typedef struct { uint32_t image_len; } esp_image_metadata_t;
#define ESP_IMAGE_VERIFY 1
esp_err_t esp_image_verify(int mode, const esp_partition_pos_t *part, esp_image_metadata_t *data);

esp_err_t esp_flash_read(void *chip, void *buffer, uint32_t address, uint32_t length);
esp_err_t esp_flash_write(void *chip, const void *buffer, uint32_t address, uint32_t length);
esp_err_t esp_flash_erase_region(void *chip, uint32_t start, uint32_t length);
void esp_restart(void);
