#pragma once

#include "esp_err.h"
#include "esp_http_server.h"

esp_err_t room_leaderboard_init(void);
void room_leaderboard_consume_pending_after_wifi(void);
esp_err_t room_leaderboard_register_handlers(httpd_handle_t server);
bool room_leaderboard_has_session(void);
void room_leaderboard_report_agency_complete(void);
