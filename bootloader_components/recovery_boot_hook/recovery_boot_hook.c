// Bootloader hook shared by every AI Passport community firmware derivative.
// A blank application boots the factory-installed permanent Recovery image.
// Powering on with UP held enters Recovery after a short debounce.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bootloader_common.h"
#include "bootloader_config.h"
#include "bootloader_utility.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "hal/adc_ll.h"
#include "hal/gpio_ll.h"
#include "hal/regi2c_ctrl_ll.h"
#include "hal/sar_ctrl_ll.h"
#include "recovery_hold.h"
#include "soc/reset_reasons.h"

// ESP-IDF 5.5.3 declares this in bootloader_flash_priv.h, which pulls in
// application-only SPI flash headers unavailable in the bootloader build.
extern esp_err_t bootloader_flash_read(size_t src_addr, void *dest, size_t size,
                                        bool allow_decrypt);

#define RECOVERY_BUTTON_GPIO  0
#define RECOVERY_OFFSET       0x6C0000
#define RECOVERY_SIZE         0x140000
#define APPLICATION_OFFSET    0x10000
#define ESP_IMAGE_MAGIC       0xE9

static void boot_permanent_recovery(void)
{
    bootloader_state_t state = { 0 };
    state.factory.offset = RECOVERY_OFFSET;
    state.factory.size = RECOVERY_SIZE;
    bootloader_utility_load_boot_image(&state, FACTORY_INDEX);
}

void bootloader_hooks_include(void)
{
}

static uint32_t adc1_read_raw_once(void)
{
    adc_oneshot_ll_clear_event(ADC_LL_EVENT_ADC1_ONESHOT_DONE);
    adc_oneshot_ll_disable_all_unit();
    adc_oneshot_ll_enable(ADC_UNIT_1);
    adc_oneshot_ll_start(false);
    esp_rom_delay_us(10);
    adc_oneshot_ll_start(true);
    for (int spin = 0; spin < 1000 && !adc_oneshot_ll_get_event(ADC_LL_EVENT_ADC1_ONESHOT_DONE); spin++) {
        esp_rom_delay_us(5);
    }
    esp_rom_delay_us(20);
    uint32_t raw = adc_oneshot_ll_get_raw_result(ADC_UNIT_1);
    adc_oneshot_ll_disable_all_unit();
    return raw;
}

static uint32_t adc1_self_calibrate_gnd(void)
{
    adc_ll_calibration_init(ADC_UNIT_1);
    adc_ll_pwdet_set_cct(ADC_LL_PWDET_CCT_DEFAULT);
    adc_oneshot_ll_disable_all_unit();
    adc_oneshot_ll_disable_channel(ADC_UNIT_1);
    adc_oneshot_ll_set_atten(ADC_UNIT_1, 0, ADC_ATTEN_DB_12);
    adc_ll_calibration_prepare(ADC_UNIT_1, true);

    uint32_t sum = 0;
    for (int rpt = 0; rpt < 4; rpt++) {
        uint32_t lo = 0, hi = 4096;
        uint32_t mid = (lo + hi) / 2;
        adc_ll_set_calibration_param(ADC_UNIT_1, mid);
        uint32_t val = adc1_read_raw_once();
        while (hi - lo > 1) {
            if (val == 0) hi = mid;
            else lo = mid;
            mid = (lo + hi) / 2;
            adc_ll_set_calibration_param(ADC_UNIT_1, mid);
            val = adc1_read_raw_once();
            if (hi - lo == 1) {
                mid += 1;
                adc_ll_set_calibration_param(ADC_UNIT_1, mid);
                val = adc1_read_raw_once();
            }
        }
        sum += mid;
    }
    adc_ll_calibration_finish(ADC_UNIT_1);
    uint32_t code = (sum + 2) / 4;
    adc_ll_set_calibration_param(ADC_UNIT_1, code);
    return code;
}

void bootloader_after_init(void)
{
    uint32_t pending = 0xffffffff;
    if (bootloader_flash_read(0x6b8000, &pending, sizeof(pending), true) == ESP_OK &&
        pending != 0xffffffff) {
        ESP_LOGI("recovery_boot", "Interrupted install: booting permanent recovery");
        boot_permanent_recovery();
    }
    uint32_t image_header = 0;
    if (bootloader_flash_read(APPLICATION_OFFSET, &image_header,
                              sizeof(image_header), true) == ESP_OK &&
        (image_header & 0xff) != ESP_IMAGE_MAGIC) {
        ESP_LOGI("recovery_boot", "No application: booting permanent recovery at 0x%x",
                 RECOVERY_OFFSET);
        boot_permanent_recovery();
    }

    // An ordinary wake with UP from deep sleep, or a software restart, must
    // resume the application. Allow power-on and USB/brownout/power-glitch
    // resets so holding UP while plugged into USB reliably enters Recovery.
    soc_reset_reason_t reason = esp_rom_get_reset_reason(0);
    if (reason != RESET_REASON_CHIP_POWER_ON &&
        reason != RESET_REASON_CORE_USB_UART &&
        reason != RESET_REASON_CORE_USB_JTAG &&
        reason != RESET_REASON_SYS_BROWN_OUT &&
        reason != RESET_REASON_CORE_PWR_GLITCH) {
        return;
    }

    // GPIO0 has an external pull-up in the board's resistor ladder:
    //   UP = 0 mV, DOWN ≈ 300 mV, OK ≈ 595 mV, released = 3300 mV.
    // All three keys pull digital GPIO0 low (< V_IL ≈ 825 mV), so distinguish
    // UP from DOWN/OK via ADC1_CH0.
    esp_rom_gpio_pad_select_gpio(RECOVERY_BUTTON_GPIO);
    gpio_ll_input_enable(&GPIO, RECOVERY_BUTTON_GPIO);
    gpio_ll_pullup_dis(&GPIO, RECOVERY_BUTTON_GPIO);
    gpio_ll_pulldown_dis(&GPIO, RECOVERY_BUTTON_GPIO);

    (adc_ll_enable_bus_clock)(true);
    (adc_ll_reset_register)();
    regi2c_ctrl_ll_i2c_sar_periph_enable();
    sar_ctrl_ll_set_power_mode(SAR_CTRL_LL_POWER_FSM);
    adc_ll_digi_set_power_manage(ADC_LL_POWER_SW_ON);
    adc_ll_digi_clk_sel(ADC_DIGI_CLK_SRC_DEFAULT);
    adc_ll_digi_controller_clk_div(ADC_LL_CLKM_DIV_NUM_DEFAULT,
                                   ADC_LL_CLKM_DIV_A_DEFAULT,
                                   ADC_LL_CLKM_DIV_B_DEFAULT);
    adc_ll_digi_set_clk_div(ADC_LL_DIGI_SAR_CLK_DIV_DEFAULT);
    uint32_t cal = adc1_self_calibrate_gnd();
    adc_oneshot_ll_set_atten(ADC_UNIT_1, ADC_CHANNEL_0, ADC_ATTEN_DB_12);
    adc_oneshot_ll_set_channel(ADC_UNIT_1, ADC_CHANNEL_0);

    recovery_hold_t hold = { .started = esp_log_early_timestamp() };
    ESP_LOGI("recovery_boot", "Power on with UP held to enter Recovery (adc_cal=%u)", (unsigned)cal);
    int result = 0;
    int other_key_hits = 0;
    do {
        bool up_pressed = false;
        if (gpio_ll_get_level(&GPIO, RECOVERY_BUTTON_GPIO) == 0) {
            uint32_t raw = adc1_read_raw_once();
            if (raw < 180) {
                up_pressed = true;
                other_key_hits = 0;
            } else if (raw < 2600) {
                if (++other_key_hits >= 5) {
                    ESP_LOGI("recovery_boot", "Non-UP key held (adc_raw=%u): booting application", (unsigned)raw);
                    result = -1;
                    break;
                }
            }
        } else {
            other_key_hits = 0;
        }
        result = recovery_hold_sample(&hold, esp_log_early_timestamp(), up_pressed);
        esp_rom_delay_us(10000);
    } while (result == 0);

    adc_oneshot_ll_disable_all_unit();
    adc_ll_digi_set_power_manage(ADC_LL_POWER_BY_FSM);
    sar_ctrl_ll_set_power_mode(SAR_CTRL_LL_POWER_OFF);
    regi2c_ctrl_ll_i2c_sar_periph_disable();
    (adc_ll_enable_bus_clock)(false);

    if (result == 1) {
        ESP_LOGI("recovery_boot", "UP held: booting permanent recovery at 0x%x",
                 RECOVERY_OFFSET);
        boot_permanent_recovery();
    }
}
