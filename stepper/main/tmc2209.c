/*
 * Minimal TMC2209 UART driver.
 *
 * Protocol: 8-byte datagrams
 *   [0] 0x05 sync
 *   [1] slave address (0..3, set by MS1/MS2)
 *   [2] register | 0x80 for write
 *   [3..6] 32-bit big-endian payload
 *   [7] CRC-8 (poly 0x07, init 0x00) over bytes 0..6
 *
 * The MCU TX pin goes through 1k to PDN_UART and RX taps the same line, so
 * every transaction also echoes our own request back into the RX buffer. The
 * newest valid frame is therefore the chip's reply; if no chip answers, the
 * echo (payload 0) is returned instead, which the presence check catches.
 */

#include "tmc2209.h"

#include <string.h>

#include "app_config.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "tmc2209";

#define REG_GCONF       0x00
#define REG_GSTAT       0x01
#define REG_IFCNT       0x02
#define REG_IOIN        0x06
#define REG_IHOLD_IRUN  0x10
#define REG_TPOWERDOWN  0x11
#define REG_TPWMTHRS    0x13
#define REG_TCOOLTHRS   0x14
#define REG_SGTHRS      0x40
#define REG_SG_RESULT   0x41
#define REG_CHOPCONF    0x6C
#define REG_DRV_STATUS  0x6F

#define GCONF_I_SCALE_ANALOG  (1u << 0)
#define GCONF_INTERNAL_RSENSE (1u << 1)
#define GCONF_EN_SPREADCYCLE  (1u << 2)
#define GCONF_PDN_DISABLE     (1u << 6)
#define GCONF_MSTEP_REG_SEL   (1u << 7)
#define GCONF_MULTISTEP_FILT  (1u << 8)

#define TMC_UART_TIMEOUT_US   30000   /* per transaction */

static tmc2209_info_t s_info;
static bool s_ready;

/* ------------------------------------------------------------------ protocol */

static uint8_t crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static void build_frame(uint8_t frame[8], uint8_t reg, bool write, uint32_t value)
{
    frame[0] = 0x05;
    frame[1] = TMC_UART_ADDR & 0x03;
    frame[2] = (uint8_t)(reg | (write ? 0x80 : 0x00));
    frame[3] = (uint8_t)(value >> 24);
    frame[4] = (uint8_t)(value >> 16);
    frame[5] = (uint8_t)(value >> 8);
    frame[6] = (uint8_t)(value);
    frame[7] = crc8(frame, 7);
}

static bool exchange(const uint8_t tx[8], uint8_t rx[8])
{
    uart_flush_input(TMC_UART_PORT);
    uart_write_bytes(TMC_UART_PORT, tx, 8);

    uint8_t buf[40];
    size_t n = 0;
    int64_t deadline = esp_timer_get_time() + TMC_UART_TIMEOUT_US;

    while (esp_timer_get_time() < deadline && n < sizeof(buf)) {
        int r = uart_read_bytes(TMC_UART_PORT, buf + n, sizeof(buf) - n,
                                pdMS_TO_TICKS(5));
        if (r > 0) {
            n += (size_t)r;
            continue;
        }
        if (n > 0) {
            break;      /* line idle after data: transaction finished */
        }
    }

    /* Newest valid frame wins -- the chip's reply comes after our own echo. */
    for (int off = (int)n - 8; off >= 0; off--) {
        if (buf[off] == 0x05 && crc8(&buf[off], 7) == buf[off + 7]) {
            memcpy(rx, &buf[off], 8);
            return true;
        }
    }
    return false;
}

bool tmc2209_write_reg(uint8_t reg, uint32_t value)
{
    if (!s_ready) {
        return false;
    }
    uint8_t tx[8], rx[8];
    build_frame(tx, reg, true, value);
    return exchange(tx, rx);
}

bool tmc2209_read_reg(uint8_t reg, uint32_t *value)
{
    if (!s_ready) {
        return false;
    }
    uint8_t tx[8], rx[8];
    build_frame(tx, reg, false, 0);
    if (!exchange(tx, rx)) {
        return false;
    }
    if (rx[1] != (TMC_UART_ADDR & 0x03) || (rx[2] & 0x7F) != reg) {
        return false;
    }
    *value = ((uint32_t)rx[3] << 24) | ((uint32_t)rx[4] << 16) |
             ((uint32_t)rx[5] << 8) | (uint32_t)rx[6];
    return true;
}

/* --------------------------------------------------------------- configuration */

static uint8_t microsteps_to_mres(uint16_t microsteps)
{
    for (uint8_t m = 0; m <= 8; m++) {
        if ((uint16_t)(256u >> m) == microsteps) {
            return m;
        }
    }
    return 4;   /* fall back to 1/16 */
}

static uint16_t cs_to_milliamp(uint8_t cs)
{
    /* I_rms = (CS+1)/32 * Vfs/(Rsense+20mOhm) / sqrt(2), Vfs = 0.325 V */
    const float irms_max_ma = (0.325f / (TMC_RSENSE_OHM + 0.02f)) * 1000.0f / 1.41421356f;
    return (uint16_t)((float)(cs + 1) / 32.0f * irms_max_ma);
}

static uint8_t milliamp_to_cs(uint16_t ma)
{
    const float irms_max_ma = (0.325f / (TMC_RSENSE_OHM + 0.02f)) * 1000.0f / 1.41421356f;
    float cs = ((float)ma / irms_max_ma) * 32.0f - 1.0f;
    if (cs < 0.0f)  cs = 0.0f;
    if (cs > 31.0f) cs = 31.0f;
    return (uint8_t)(cs + 0.5f);
}

static uint32_t build_chopconf(uint8_t mres)
{
    uint32_t v = 0;
    v |= (4u << 0);               /* TOFF = 4 (driver enabled) */
    v |= (4u << 4);               /* HSTRT */
    v |= (0u << 7);               /* HEND */
    v |= (2u << 15);              /* TBL = 24 clocks */
    v |= ((uint32_t)(mres & 0x0F) << 24);
    v |= (1u << 28);              /* INTPOL: interpolate to 256 microsteps */
    return v;
}

static bool apply_current(uint16_t ma)
{
    uint8_t cs = milliamp_to_cs(ma);
    uint8_t ihold = (uint8_t)((cs * TMC_IHOLD_PERCENT) / 100);
    if (ihold == 0 && cs > 0) {
        ihold = 1;
    }
    uint32_t v = ((uint32_t)cs << 8) | ((uint32_t)ihold << 0) | (5u << 16);
    if (!tmc2209_write_reg(REG_IHOLD_IRUN, v)) {
        return false;
    }
    s_info.current_ma = cs_to_milliamp(cs);
    return true;
}

static bool apply_microsteps(uint16_t microsteps)
{
    uint8_t mres = microsteps_to_mres(microsteps);
    if (!tmc2209_write_reg(REG_CHOPCONF, build_chopconf(mres))) {
        return false;
    }
    s_info.microsteps = (uint16_t)(256u >> mres);
    return true;
}

static bool apply_stealthchop(bool on)
{
    uint32_t gconf = GCONF_PDN_DISABLE | GCONF_MSTEP_REG_SEL | GCONF_MULTISTEP_FILT;
    if (!on) {
        gconf |= GCONF_EN_SPREADCYCLE;
    }
    if (!tmc2209_write_reg(REG_GCONF, gconf)) {
        return false;
    }
    /* 0 = never switch to SpreadCycle; only matters in StealthChop mode. */
    tmc2209_write_reg(REG_TPWMTHRS, 0);
    s_info.stealthchop = on;
    return true;
}

/* ------------------------------------------------------------------- public */

bool tmc2209_set_current_ma(uint16_t ma)
{
    return apply_current(ma);
}

bool tmc2209_set_microsteps(uint16_t microsteps)
{
    return apply_microsteps(microsteps);
}

bool tmc2209_set_stealthchop(bool on)
{
    return apply_stealthchop(on);
}

bool tmc2209_present(void)
{
    return s_info.present;
}

void tmc2209_get_info(tmc2209_info_t *out)
{
    *out = s_info;
}

uint16_t tmc2209_stallguard(void)
{
    uint32_t v = 0;
    if (!tmc2209_read_reg(REG_SG_RESULT, &v)) {
        return 0;
    }
    return (uint16_t)(v & 0x3FF);
}

void tmc2209_log_status(void)
{
    if (!s_info.present) {
        ESP_LOGW(TAG, "no TMC2209 response -- check VIO=3V3, UART TX via 1k to PDN_UART, RX direct, MS1/MS2 to GND");
        return;
    }

    uint32_t drv = 0, ifcnt = 0;
    tmc2209_read_reg(REG_DRV_STATUS, &drv);
    tmc2209_read_reg(REG_IFCNT, &ifcnt);
    uint16_t sg = tmc2209_stallguard();

    s_info.drv_status = drv;
    s_info.ifcnt = ifcnt;

    ESP_LOGI(TAG, "DRV_STATUS=0x%08" PRIx32 " stst=%d otpw=%d ot=%d s2ga=%d s2gb=%d ola=%d olb=%d"
             " | SG=%u IFCNT=%" PRIu32,
             drv, !!(drv & (1u << 31)), !!(drv & (1u << 0)), !!(drv & (1u << 1)),
             !!(drv & (1u << 2)), !!(drv & (1u << 3)),
             !!(drv & (1u << 6)), !!(drv & (1u << 7)), sg, ifcnt);

    if (drv & 0x00000003u) {
        ESP_LOGW(TAG, "driver reports over-temperature / overcurrent flags");
    }
    if (drv & 0x000000C0u) {
        ESP_LOGW(TAG, "driver reports open-load on a coil");
    }
}

esp_err_t tmc2209_init(void)
{
    const uart_config_t cfg = {
        .baud_rate = TMC_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    ESP_RETURN_ON_ERROR(uart_driver_install(TMC_UART_PORT, 256, 0, 0, NULL, 0),
                        TAG, "uart driver install");
    ESP_RETURN_ON_ERROR(uart_param_config(TMC_UART_PORT, &cfg), TAG, "uart param config");
    ESP_RETURN_ON_ERROR(uart_set_pin(TMC_UART_PORT, PIN_TMC_TX, PIN_TMC_RX,
                                     UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE),
                        TAG, "uart set pin");

    memset(&s_info, 0, sizeof(s_info));
    s_info.stealthchop = TMC_STEALTHCHOP;
    s_ready = true;

    /* Baseline config; also serves as the presence probe. */
    uint32_t gconf = GCONF_PDN_DISABLE | GCONF_MSTEP_REG_SEL | GCONF_MULTISTEP_FILT;
    if (!TMC_STEALTHCHOP) {
        gconf |= GCONF_EN_SPREADCYCLE;
    }
    tmc2209_write_reg(REG_GCONF, gconf);
    vTaskDelay(pdMS_TO_TICKS(2));

    uint32_t readback = 0;
    bool ok = tmc2209_read_reg(REG_GCONF, &readback) && (readback == gconf);

    if (!ok) {
        s_info.present = false;
        ESP_LOGW(TAG, "TMC2209 not responding on UART%d (addr %d). Firmware continues; motor will not run until it answers.",
                 TMC_UART_PORT, TMC_UART_ADDR);
        tmc2209_log_status();
        return ESP_OK;
    }

    uint32_t ioin = 0;
    if (tmc2209_read_reg(REG_IOIN, &ioin)) {
        s_info.version = (uint8_t)((ioin >> 24) & 0xFF);
        if (s_info.version != 0x21) {
            ESP_LOGW(TAG, "IOIN version 0x%02x (expected 0x21 for TMC2209)", s_info.version);
        }
    }

    tmc2209_read_reg(REG_GSTAT, &readback);        /* reading clears the flags */

    apply_microsteps(TMC_MICROSTEPS);
    apply_current(TMC_CURRENT_MA);
    apply_stealthchop(TMC_STEALTHCHOP);
    tmc2209_write_reg(REG_TPOWERDOWN, 20);

    s_info.present = true;
    ESP_LOGI(TAG, "TMC2209 online: version 0x%02x, %u usteps (1/%u), %u mA rms, %s",
             s_info.version, s_info.microsteps, s_info.microsteps,
             s_info.current_ma, s_info.stealthchop ? "StealthChop" : "SpreadCycle");
    tmc2209_log_status();
    return ESP_OK;
}
