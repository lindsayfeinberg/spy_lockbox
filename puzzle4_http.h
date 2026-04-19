#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

/** Register CORS + POST /puzzle4/complete on the existing HTTP server (after puzzle1 starts). */
esp_err_t puzzle4_register_http_handlers(httpd_handle_t server);

/** Block until laptop POSTs /puzzle4/complete (trusted LAN demo). */
void puzzle4_wait_complete(void);

bool puzzle4_is_complete(void);

/** Clear completion bit so the next run blocks on puzzle4_wait_complete() again. */
void puzzle4_clear_completion(void);
