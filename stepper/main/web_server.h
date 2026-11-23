#pragma once

#include "esp_err.h"

/* Start the HTTP server and the 10 Hz WebSocket state broadcaster. */
esp_err_t web_server_start(void);

/* Local URL, e.g. "http://192.168.4.1/" (for logs / UI hello). */
const char *web_server_url(void);

/* Number of registered WebSocket clients (diagnostics). */
int web_server_client_count(void);
