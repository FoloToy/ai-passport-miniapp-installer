/* Runs the whole install transaction against an 8 MiB Flash model, including a
 * power cut at many points of a large install. The device identity must
 * survive every sequence, either in place or in the vault. */
#include "install_engine.h"
#include "install_layout.h"
#include "install_stream.h"
#include "hal.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

#undef assert
#define assert(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

#define ID 0x356000u
#define VAULT 0x6b4000u
#define ID_SIZE 0x4000u

static uint8_t flash[0x800000], source[0x800000], identity[ID_SIZE];
static uint32_t length;
static unsigned opens, erases, restarts;
static long cut; /* sectors erased / writes left before power is lost; <0 never */
static jmp_buf power_lost;
struct fake_stream { uint32_t pos; } stream;

esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{ assert(c->disable_auto_redirect); opens++; stream.pos = 0; return &stream; }
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int n) { (void)c; (void)n; return ESP_OK; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { (void)c; return length; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { (void)c; return 200; }
int esp_http_client_read(esp_http_client_handle_t c, char *p, int size)
{
    uint32_t n = (uint32_t)size;
    if (n > length - c->pos) n = length - c->pos;
    if (n > 9001) n = 9001; /* never sector aligned */
    memcpy(p, source + c->pos, n); c->pos += n;
    return (int)n;
}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { (void)c; return ESP_OK; }

static void power(void) { if (cut >= 0 && cut-- == 0) longjmp(power_lost, 1); }
static void check_range(uint32_t at, uint32_t n)
{ assert(n && at >= 0x8000 && at < 0x6ba000 && n <= 0x6ba000 - at); }
esp_err_t esp_flash_read(void *chip, void *p, uint32_t at, uint32_t n)
{ (void)chip; assert(at + n <= sizeof(flash)); memcpy(p, flash + at, n); return ESP_OK; }
esp_err_t esp_flash_erase_region(void *chip, uint32_t at, uint32_t n)
{
    (void)chip; check_range(at, n); assert(at % 0x1000 == 0 && n % 0x1000 == 0); erases++;
    for (; n; n -= 0x1000, at += 0x1000) { power(); memset(flash + at, 0xff, 0x1000); }
    return ESP_OK;
}
esp_err_t esp_flash_write(void *chip, const void *data, uint32_t at, uint32_t n)
{
    (void)chip; check_range(at, n); power();
    const uint8_t *p = data;
    for (uint32_t i = 0; i < n; i++) { assert((flash[at + i] & p[i]) == p[i]); flash[at + i] = p[i]; }
    return ESP_OK;
}
esp_err_t esp_image_verify(int mode, const esp_partition_pos_t *part, esp_image_metadata_t *m)
{
    (void)mode; (void)m;
    install_stream_t s = { 0 };
    return install_stream_feed(&s, flash + part->offset, part->size, part->size) && s.complete ? ESP_OK : ESP_FAIL;
}
void esp_restart(void) { restarts++; }

typedef struct { uint8_t type, subtype; uint32_t offset, size; const char *label; } row_t;
static void put_table(uint8_t *t, const row_t *rows, unsigned n)
{
    memset(t, 0xff, INSTALL_TABLE_SIZE);
    for (unsigned i = 0; i < n; i++) {
        uint8_t *e = t + i * 32;
        memset(e, 0, 32); e[0] = 0xaa; e[1] = 0x50; e[2] = rows[i].type; e[3] = rows[i].subtype;
        memcpy(e + 4, &rows[i].offset, 4); memcpy(e + 8, &rows[i].size, 4); strcpy((char *)e + 12, rows[i].label);
    }
    t[n * 32] = t[n * 32 + 1] = 0xeb;
    mbedtls_md5(t, n * 32, t + n * 32 + 16);
}
static const row_t SHIPPED[] = {
    { 1, 2, 0x9000, 0x6000, "nvs" }, { 1, 1, 0xf000, 0x1000, "phy_init" }, { 0, 0, 0x10000, 0x300000, "factory" },
    { 1, 2, ID, ID_SIZE, "legacy_cardid" }, { 1, 0x40, 0x360000, 0x354000, "reserved" },
    { 1, 2, 0x6bc000, 0x4000, "netcfg" }, { 0, 0x20, 0x6c0000, 0x140000, "recovery" },
};
static const row_t BIG[] = {
    { 1, 2, 0x9000, 0x6000, "nvs" }, { 1, 1, 0xf000, 0x1000, "phy_init" }, { 0, 0, 0x10000, 0x7f0000, "factory" },
};

/* key_page: which NVS page of the identity names the key. */
static void shipped_device(unsigned key_page)
{
    memset(flash, 0xff, sizeof(flash));
    put_table(flash + 0x8000, SHIPPED, 7);
    for (unsigned i = 0; i < ID_SIZE; i++) identity[i] = (uint8_t)(i * 7 + 1);
    for (unsigned page = 0; page < 4; page++) {
        memset(identity + page * 0x1000, 0xff, 9);
        if (page <= key_page) { identity[page * 0x1000] = page == key_page ? 0xfe : 0xfc; identity[page * 0x1000 + 8] = 0xfe; }
    }
    strcpy((char *)identity + key_page * 0x1000 + 100, "folotoy-key");
    memcpy(flash + ID, identity, ID_SIZE);
    memset(flash + 0x6bc000, 0x3a, 0x4000); memset(flash + 0x6c0000, 0xa9, 0x140000);
}
static uint32_t put_app(uint8_t *at, uint32_t payload)
{
    memset(at, 0, 32); at[0] = 0xe9; at[1] = 1; at[12] = 5; memcpy(at + 28, &payload, 4);
    uint8_t sum = 0xef;
    for (uint32_t i = 0; i < payload; i++) sum ^= at[32 + i] = (uint8_t)(i * 13 + (i >> 11));
    uint32_t size = (32 + payload + 16) & ~15u;
    memset(at + 32 + payload, 0, size - 32 - payload); at[size - 1] = sum;
    return size;
}
static uint32_t merged(const row_t *rows, unsigned n, uint32_t app_offset, uint32_t payload)
{
    memset(source, 0xff, sizeof(source)); put_table(source + 0x8000, rows, n);
    uint32_t size = put_app(source + app_offset, payload);
    length = app_offset + size;
    return size;
}
static unsigned last_percent;
static void progress(unsigned p) { assert(p >= last_percent && p <= 99); last_percent = p; }
static esp_err_t install_ex(uint32_t app_offset, uint32_t hint_app, uint32_t hint_mask, uint32_t hint_flags)
{
    uint8_t hash[32]; mbedtls_sha256_context c;
    mbedtls_sha256_starts(&c, 0); mbedtls_sha256_update(&c, source, length); mbedtls_sha256_finish(&c, hash);
    install_source_t job = {
        .url = "https://fixture.local/play",
        .sha256 = hash,
        .total_size = length,
        .app_offset = app_offset,
        .hint_app_bytes = hint_app,
        .hint_non_ff_mask = hint_mask,
        .hint_flags = hint_flags,
    };
    opens = last_percent = erases = 0;
    return installer_apply(&job, progress);
}
static esp_err_t install(uint32_t app_offset)
{
    return install_ex(app_offset, 0, 0, 0);
}
static void check_installed(uint32_t app_offset, uint32_t size, bool vaulted)
{
    assert(!memcmp(flash + 0x10000, source + app_offset, size));
    assert(!memcmp(flash + (vaulted ? VAULT : ID), identity, ID_SIZE));
    for (uint32_t i = 0; i < 8; i++) assert(flash[INSTALL_JOURNAL + i] == 0xff);
    for (uint32_t i = 0x6bc000; i < 0x6c0000; i++) assert(flash[i] == 0x3a);
    for (uint32_t i = 0x6c0000; i < sizeof(flash); i++) assert(flash[i] == 0xa9);
    /* The bootloader must find a factory partition that holds the app. */
    bool found = false;
    for (unsigned i = 0; flash[0x8000 + i * 32] == 0xaa; i++) {
        const uint8_t *e = flash + 0x8000 + i * 32; uint32_t at, n;
        memcpy(&at, e + 4, 4); memcpy(&n, e + 8, 4);
        if (e[2] == 0 && e[3] == 0) { assert(at == 0x10000 && n >= size); found = true; }
        else if (!vaulted && at == ID) assert(n == ID_SIZE);
        else if (vaulted) assert(at + n <= VAULT || at >= 0x6bc000);
    }
    assert(found);
}

int main(void)
{
    cut = -1;
    /* A 6.2 MiB play on a shipped 3 MiB layout, then back to a small one (all single-pass). */
    for (unsigned page = 0; page < 4; page++) {
        shipped_device(page);
        uint32_t size = merged(BIG, 3, 0x10000, 0x630000);
        assert(install(0x10000) == ESP_OK && opens == 1); check_installed(0x10000, size, true);
        size = merged(BIG, 3, 0x10000, 0x400000); /* large over large keeps the vault */
        assert(install(0x10000) == ESP_OK && opens == 1); check_installed(0x10000, size, true);
        size = merged(SHIPPED, 7, 0x10000, 0x20000);
        assert(install(0x10000) == ESP_OK && opens == 1); check_installed(0x10000, size, false);
    }
    /* A large app's own bytes that look like an identity never replace the vault. */
    shipped_device(0); merged(BIG, 3, 0x10000, 0x400000); assert(install(0x10000) == ESP_OK && opens == 1);
    memcpy(flash + ID, identity, ID_SIZE); flash[ID + 2000] ^= 1;
    uint32_t size = merged(BIG, 3, 0x10000, 0x410000);
    assert(install(0x10000) == ESP_OK && opens == 1); check_installed(0x10000, size, true);

    /* The exact limit fits in 1 pass; one sector more is refused before any erase. */
    shipped_device(0); size = merged(BIG, 3, 0x10000, INSTALL_APP_LIMIT - 48);
    assert(size == INSTALL_APP_LIMIT && install(0x10000) == ESP_OK && opens == 1); check_installed(0x10000, size, true);
    shipped_device(0); merged(BIG, 3, 0x10000, INSTALL_APP_LIMIT);
    assert(install(0x10000) != ESP_OK && !erases);

    /* Apps outside 0x10000 are moved in 1 pass. */
    static const row_t OTA[] = {
        { 1, 2, 0x9000, 0x4000, "nvs" }, { 1, 0, 0xd000, 0x2000, "otadata" }, { 1, 1, 0xf000, 0x1000, "phy_init" },
        { 0, 0x10, 0x20000, 0x3f0000, "ota_0" }, { 0, 0x11, 0x410000, 0x3f0000, "ota_1" },
    };
    shipped_device(0); size = merged(OTA, 5, 0x20000, 0x3ea000);
    assert(install(0x20000) == ESP_OK && opens == 1); check_installed(0x20000, size, true);

    /* Raw apps: small keeps the table, large gets a plain one — all 1 pass. */
    uint8_t before[INSTALL_TABLE_SIZE];
    shipped_device(0); memcpy(before, flash + 0x8000, sizeof(before));
    memset(source, 0xff, sizeof(source)); size = length = put_app(source, 0x20000);
    assert(install(0) == ESP_OK && opens == 1); check_installed(0, size, false); assert(!memcmp(before, flash + 0x8000, sizeof(before)));
    size = length = put_app(source, 0x330000); /* above 3 MiB, below the identity */
    assert(install(0) == ESP_OK && opens == 1); check_installed(0, size, false);
    shipped_device(0); size = length = put_app(source, 0x500000);
    assert(install(0) == ESP_OK && opens == 1); check_installed(0, size, true);

    /* 8 MiB padded dump with empty 5.94 MiB FAT partition:
     * Plan A falls back cleanly to 2 passes; Plan B hints complete in 1 pass; forged hints are rejected. */
    static const row_t PADDED_FAT[] = {
        { 1, 2, 0x9000, 0x6000, "nvs" }, { 1, 1, 0xf000, 0x1000, "phy_init" },
        { 0, 0, 0x10000, 0x200000, "factory" }, { 1, 0x81, 0x210000, 0x5f0000, "music" },
    };
    memset(source, 0xff, sizeof(source)); put_table(source + 0x8000, PADDED_FAT, 4);
    size = put_app(source + 0x10000, 0x20000); length = 0x800000;
    shipped_device(0);
    assert(install(0x10000) == ESP_OK && opens == 2); check_installed(0x10000, size, false);
    shipped_device(0);
    assert(install_ex(0x10000, size, 1u << 2, INSTALL_HINT_APP_BYTES | INSTALL_HINT_NON_FF_MASK) == ESP_OK && opens == 1);
    check_installed(0x10000, size, false);
    source[0x210000] = 0x55;
    shipped_device(0); memcpy(before, flash + 0x8000, sizeof(before));
    assert(install_ex(0x10000, size, 1u << 2, INSTALL_HINT_APP_BYTES | INSTALL_HINT_NON_FF_MASK) == ESP_ERR_INVALID_ARG && opens == 1);
    assert(!memcmp(before, flash + 0x8000, sizeof(before)) && flash[INSTALL_JOURNAL] != 0xff);

    /* Cut power at every step around the vault and the identity, and at samples
     * elsewhere; then retry with a large or a small play. */
    unsigned cuts = 0;
    for (long at = 0; at < 2600; at += at < 40 || (at > 830 && at < 890) ? 1 : 37) {
        for (int small = 0; small < 2; small++) {
            shipped_device(1); merged(BIG, 3, 0x10000, 0x400000);
            cut = at;
            if (setjmp(power_lost) == 0) { assert(install(0x10000) == ESP_OK); cut = -1; }
            else {
                cut = -1; cuts++;
                bool pending = false;
                for (int i = 0; i < 4; i++) pending |= flash[INSTALL_JOURNAL + i] != 0xff;
                if (!pending) assert(flash[0x10000] == 0xff || !memcmp(flash + ID, identity, ID_SIZE) || !memcmp(flash + VAULT, identity, ID_SIZE));
                assert(wifi_install_repair_table() == ESP_OK);
            }
            size = small ? merged(SHIPPED, 7, 0x10000, 0x20000) : merged(BIG, 3, 0x10000, 0x400000);
            assert(install(0x10000) == ESP_OK); check_installed(0x10000, size, !small);
        }
    }
    assert(cuts > 200);
    printf("Recovery install engine tests: PASS (%u power cuts)\n", cuts);
    return 0;
}
