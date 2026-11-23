/*
 * SoftAP bring-up. The portal is served on http://192.168.4.1/ once the AP is
 * running; there is no STA fallback in this milestone.
 */

#include "wifi_ap.h"

#include <string.h>

#include "app_config.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include <inttypes.h>

static const char *TAG = "wifi_ap";

static char s_ssid[33];

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) {
        ESP_LOGI(TAG, "SoftAP started: SSID \"%s\", channel %d, up to %d clients",
                 s_ssid, STEPPER_AP_CHANNEL, STEPPER_AP_MAX_CONN);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *e = (wifi_event_ap_staconnected_t *)data;
        ESP_LOGI(TAG, "station joined %02x:%02x:%02x:%02x:%02x:%02x (aid %u, heap %" PRIu32 ")",
                 e->mac[0], e->mac[1], e->mac[2], e->mac[3], e->mac[4], e->mac[5],
                 e->aid, esp_get_free_heap_size());
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        wifi_event_ap_stadisconnected_t *e = (wifi_event_ap_stadisconnected_t *)data;
        ESP_LOGW(TAG, "station left %02x:%02x:%02x:%02x:%02x:%02x (reason %u, heap %" PRIu32 ")",
                 e->mac[0], e->mac[1], e->mac[2], e->mac[3], e->mac[4], e->mac[5],
                 e->reason, esp_get_free_heap_size());
    }
}

static void ip_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_ASSIGNED_IP_TO_CLIENT) {
        ip_event_assigned_ip_to_client_t *e = (ip_event_assigned_ip_to_client_t *)data;
        ESP_LOGI(TAG, "client got IP " IPSTR, IP2STR(&e->ip));
    }
}

const char *wifi_ap_ssid(void)
{
    return s_ssid;
}

int wifi_ap_sta_count(void)
{
    wifi_sta_list_t list;
    if (esp_wifi_ap_get_sta_list(&list) != ESP_OK) {
        return -1;
    }
    return list.num;
}

esp_err_t wifi_ap_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(err, TAG, "nvs flash init");

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    if (esp_netif_create_default_wifi_ap() == NULL) {
        return ESP_FAIL;
    }

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "wifi init");
    /* Keep the config in RAM; nothing here should wear out flash on every boot. */
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "wifi storage");

    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                        wifi_event_handler, NULL, NULL), TAG, "wifi event");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_ASSIGNED_IP_TO_CLIENT,
                        ip_event_handler, NULL, NULL), TAG, "ip event");

    uint8_t mac[6];
    ESP_RETURN_ON_ERROR(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP), TAG, "read mac");
    snprintf(s_ssid, sizeof(s_ssid), "%s%02X%02X%02X",
             STEPPER_AP_SSID_PREFIX, mac[3], mac[4], mac[5]);

    wifi_config_t wifi_cfg = {0};
    memcpy(wifi_cfg.ap.ssid, s_ssid, strlen(s_ssid));
    wifi_cfg.ap.ssid_len = (uint8_t)strlen(s_ssid);
    wifi_cfg.ap.channel = STEPPER_AP_CHANNEL;
    wifi_cfg.ap.max_connection = STEPPER_AP_MAX_CONN;
    wifi_cfg.ap.beacon_interval = 100;
    /* Deliver buffered unicast on every beacon so a sleeping phone answers
     * within ~100 ms instead of waiting for the next DTIM window. */
    wifi_cfg.ap.dtim_period = 1;

    if (strlen(STEPPER_AP_PASSWORD) >= 8) {
        memcpy(wifi_cfg.ap.password, STEPPER_AP_PASSWORD, strlen(STEPPER_AP_PASSWORD));
        wifi_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        wifi_cfg.ap.authmode = WIFI_AUTH_OPEN;
    }

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "wifi mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &wifi_cfg), TAG, "wifi config");
    ESP_RETURN_ON_ERROR(esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW20), TAG, "bandwidth");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi start");

    esp_err_t inact = esp_wifi_set_inactive_time(WIFI_IF_AP, STEPPER_AP_INACTIVE_S);
    if (inact != ESP_OK) {
        ESP_LOGW(TAG, "inactive time not set: %s", esp_err_to_name(inact));
    }

    ESP_LOGI(TAG, "portal: http://192.168.4.1/  SSID \"%s\"  password \"%s\"",
             s_ssid, wifi_cfg.ap.authmode == WIFI_AUTH_OPEN ? "(open)" : STEPPER_AP_PASSWORD);
    return ESP_OK;
}
