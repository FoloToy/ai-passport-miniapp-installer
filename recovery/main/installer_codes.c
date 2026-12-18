#include "installer_codes.h"
#include <stdio.h>
#include <string.h>

bool installer_make_app_code(const char *serial, installer_code_t *code)
{
    if (!code) return false;
    memset(code, 0, sizeof(*code));
    if (!serial || strlen(serial) != 12) return false;
    char normalized[13];
    for (size_t i = 0; i < 12; ++i) {
        char c = serial[i];
        if (c >= 'A' && c <= 'F') c += 'a' - 'A';
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return false;
        normalized[i] = c;
    }
    normalized[12] = 0;
    /* Universal HTTPS install link: WeChat / App scans directly to connect this
     * device using the 12-hex serial. ECC_QUARTILE (25% recovery) supports the
     * centered minimalist Passport emblem while keeping instant scannability. */
#ifdef PASSPORT_INTL
    static const char prefix[] = "https://ai-passport.folotoy.com/install/";
#else
    static const char prefix[] = "https://ai-passport.folotoy.cn/install/";
#endif
    char url[sizeof(prefix) + 12];
    snprintf(url, sizeof(url), "%s%s", prefix, normalized);
    uint8_t scratch[sizeof(code->modules)];
    return qrcodegen_encodeText(url, scratch, code->modules, qrcodegen_Ecc_QUARTILE,
                               1, INSTALLER_QR_VERSION, qrcodegen_Mask_AUTO, true);
}
