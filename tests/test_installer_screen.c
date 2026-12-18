#include <assert.h>
#include <stdint.h>
#include "installer_codes.h"
#include "installer_screen.h"

int main(void)
{
    installer_code_t code;
    assert(installer_make_app_code("aabbccdd90bc", &code));
    assert(!installer_make_app_code("short", &code));
    assert(!installer_make_app_code("zzzzzzzzzzzz", &code));

    installer_screen_t s = {
        .status = I_WAIT,
        .lang = INSTALL_LANG_ZH,
        .phone_connected = false,
        .suffix = "90BC",
        .app_code = &code,
    };

    /* Idle QR screen: any key toggles ZH <-> EN and requests NVS persistence. */
    assert(installer_key(&s, INSTALL_KEY_UP) == true);
    assert(s.lang == INSTALL_LANG_EN);
    assert(installer_key(&s, INSTALL_KEY_MIDDLE) == true);
    assert(s.lang == INSTALL_LANG_ZH);
    assert(installer_key(&s, INSTALL_KEY_CONFIRM) == true);
    assert(s.lang == INSTALL_LANG_EN);

    /* Locked states ignore keys. */
    s.status = I_TRANSFER;
    assert(installer_key(&s, INSTALL_KEY_UP) == false);
    assert(s.lang == INSTALL_LANG_EN);
    s.status = I_DONE;
    assert(installer_key(&s, INSTALL_KEY_CONFIRM) == false);

    /* Connected state switches focus / App QR without changing language. */
    s.status = I_ONLINE;
    s.phone_connected = true;
    assert(installer_key(&s, INSTALL_KEY_UP) == false);
    assert(s.focus == 1 && !s.show_app_code && s.lang == INSTALL_LANG_EN);
    assert(installer_key(&s, INSTALL_KEY_CONFIRM) == false);
    assert(s.show_app_code);
    assert(installer_key(&s, INSTALL_KEY_CONFIRM) == false);
    assert(!s.show_app_code);

    /* Render full 320 px height in 12-row bands (last band = 8 rows) for both languages. */
    uint16_t band[240 * 12];
    s.phone_connected = false;
    s.status = I_WAIT;
    for (int lang = INSTALL_LANG_ZH; lang <= INSTALL_LANG_EN; ++lang) {
        s.lang = (installer_lang_t)lang;
        for (int y = 0; y < 320; y += 12) {
            int rows = y + 12 > 320 ? 320 - y : 12;
            installer_band(&s, y, rows, band);
        }
    }
    return 0;
}
