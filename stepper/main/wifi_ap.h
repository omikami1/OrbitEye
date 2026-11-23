#pragma once

#include "esp_err.h"

/* Start a WPA2 SoftAP named "Stepper-XXXXXX". Non-blocking. */
esp_err_t wifi_ap_start(void);

/* SSID actually in use (valid after wifi_ap_start). */
const char *wifi_ap_ssid(void);

/* Number of stations currently associated with the SoftAP, or -1 on error. */
int wifi_ap_sta_count(void);
