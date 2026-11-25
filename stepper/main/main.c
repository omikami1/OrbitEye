/*
 * OrbitEye — ESP32 + TMC2209 pan mount controller
 *
 * Boot: report the chip, park the driver in a safe state, start the motion
 * engine (core 1) and the bench console (dev). The WiFi portal comes next.
 */

#include <inttypes.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_config.h"
#include "console.h"
#include "motion.h"
#include "tmc2209.h"
#include "web_server.h"
#include "wifi_ap.h"

static const char *TAG = "stepper";

static void log_chip_info(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);

    uint32_t flash_size = 0;
    esp_flash_get_size(NULL, &flash_size);

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);

    ESP_LOGI(TAG, "OrbitEye pan mount booting");
    ESP_LOGI(TAG, "chip: %s rev v%d.%d, %d core(s), cpu %d MHz",
             CONFIG_IDF_TARGET, chip.revision / 100, chip.revision % 100,
             chip.cores, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    ESP_LOGI(TAG, "flash: %" PRIu32 " MB, IDF %s", flash_size / (1024 * 1024), esp_get_idf_version());
    ESP_LOGI(TAG, "AP MAC: %02x:%02x:%02x:%02x:%02x:%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static void stepper_gpio_safe_init(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << PIN_STEP) | (1ULL << PIN_DIR) | (1ULL << PIN_EN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));

    /* Park the driver: disabled, direction low, step low. */
    ESP_ERROR_CHECK(gpio_set_level(PIN_EN, STEPPER_EN_DISABLED));
    ESP_ERROR_CHECK(gpio_set_level(PIN_DIR, 0));
    ESP_ERROR_CHECK(gpio_set_level(PIN_STEP, 0));

    ESP_LOGI(TAG, "TMC2209 parked: EN=%d (disabled), DIR=0, STEP=0", STEPPER_EN_DISABLED);
}

void app_main(void)
{
    log_chip_info();
    stepper_gpio_safe_init();

    /* Driver config first: it must be quiet before any STEP pulses appear. */
    ESP_ERROR_CHECK(tmc2209_init());
    ESP_ERROR_CHECK(motion_init());

    /*
     * WiFi/netif first: esp_netif_create_default_wifi_ap() brings up the TCP/IP
     * thread. Starting httpd before that makes its listening socket assert in
     * lwIP ("Invalid mbox"). The AP itself comes up asynchronously afterwards.
     */
    ESP_ERROR_CHECK(wifi_ap_start());
    ESP_ERROR_CHECK(web_server_start());

#if STEPPER_ENABLE_CONSOLE_REPL
    console_start();
#endif

    ESP_LOGI(TAG, "ready");
}
