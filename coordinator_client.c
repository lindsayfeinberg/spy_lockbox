#include "coordinator_client.h"

#include "room_leaderboard.h"
#include "sdkconfig.h"

#if CONFIG_SPY_EMBEDDED_LEADERBOARD

bool coordinator_is_enabled(void)
{
    return true;
}

bool coordinator_has_session(void)
{
    return room_leaderboard_has_session();
}

void coordinator_pull_session_after_wifi(void)
{
    room_leaderboard_consume_pending_after_wifi();
}

void coordinator_report_agency_complete(void)
{
    room_leaderboard_report_agency_complete();
}

#else

#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_log.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "coord_cli";

#define SESS_PLAYER_MAX 48

static char s_sess_player[SESS_PLAYER_MAX];
static uint32_t s_sess_run_id;
static bool s_sess_have;

bool coordinator_is_enabled(void)
{
#if CONFIG_SPY_COORDINATOR_ENABLE
    return true;
#else
    return false;
#endif
}

bool coordinator_has_session(void)
{
    return s_sess_have;
}

void coordinator_pull_session_after_wifi(void)
{
#if !CONFIG_SPY_COORDINATOR_ENABLE
    return;
#else
    s_sess_have = false;
    s_sess_player[0] = '\0';
    s_sess_run_id = 0;

    const char *host = CONFIG_SPY_COORDINATOR_HOST;
    if (!host || host[0] == '\0') {
        ESP_LOGW(TAG, "dbg H8 session_pull_host_empty (set SPY_COORDINATOR_HOST)");
        return;
    }

    char url[192];
    snprintf(url, sizeof(url), "http://%s:%d/api/session?room=%s", host, CONFIG_SPY_COORDINATOR_PORT,
             CONFIG_SPY_COORDINATOR_ROOM_ID);

    esp_http_client_config_t cfg = {
        .url        = url,
        .method     = HTTP_METHOD_GET,
        .timeout_ms = 5000,
    };
    esp_http_client_handle_t cl = esp_http_client_init(&cfg);
    if (!cl) {
        return;
    }

    esp_err_t err = esp_http_client_open(cl, 0);
    if (err != ESP_OK) {
        esp_http_client_cleanup(cl);
        ESP_LOGW(TAG, "session GET open failed: %s", esp_err_to_name(err));
        return;
    }
    (void)esp_http_client_fetch_headers(cl);
    const int st = esp_http_client_get_status_code(cl);

    char buf[512];
    int rd = 0;
    for (;;) {
        int t = esp_http_client_read(cl, buf + rd, (int)sizeof(buf) - 1 - rd);
        if (t < 0) {
            rd = 0;
            break;
        }
        if (t == 0) {
            break;
        }
        rd += t;
        if (rd >= (int)sizeof(buf) - 1) {
            break;
        }
    }
    esp_http_client_close(cl);
    esp_http_client_cleanup(cl);

    if (st != 200 || rd <= 0) {
        ESP_LOGI(TAG, "dbg H4 session_not_available http=%d rd=%d room=%s", st, rd, CONFIG_SPY_COORDINATOR_ROOM_ID);
        ESP_LOGI(TAG, "no pending session (HTTP %d)", st);
        return;
    }
    buf[rd] = '\0';

    cJSON *j = cJSON_Parse(buf);
    if (!j) {
        return;
    }
    const cJSON *ok = cJSON_GetObjectItem(j, "ok");
    if (!cJSON_IsTrue(ok)) {
        cJSON_Delete(j);
        return;
    }
    const cJSON *jp = cJSON_GetObjectItem(j, "playerName");
    const cJSON *jr = cJSON_GetObjectItem(j, "runId");
    if (!cJSON_IsString(jp) || !jp->valuestring || !cJSON_IsNumber(jr)) {
        cJSON_Delete(j);
        return;
    }
    snprintf(s_sess_player, sizeof(s_sess_player), "%s", jp->valuestring);
    s_sess_run_id = (uint32_t)jr->valuedouble;
    s_sess_have = true;
    cJSON_Delete(j);

    ESP_LOGI(TAG, "dbg H4 session_received run=%" PRIu32 " player_len=%zu room=%s", s_sess_run_id,
             strlen(s_sess_player), CONFIG_SPY_COORDINATOR_ROOM_ID);
    ESP_LOGI(TAG, "session: player=%s run=%" PRIu32, s_sess_player, s_sess_run_id);
#endif
}

void coordinator_report_agency_complete(void)
{
#if !CONFIG_SPY_COORDINATOR_ENABLE
    return;
#else
    const char *host = CONFIG_SPY_COORDINATOR_HOST;
    if (!host || host[0] == '\0') {
        ESP_LOGW(TAG, "coordinator host empty; skip report");
        return;
    }
    if (!s_sess_have) {
        ESP_LOGI(TAG, "dbg H5 complete_skipped_no_session room=%s", CONFIG_SPY_COORDINATOR_ROOM_ID);
        ESP_LOGW(TAG, "no session from coordinator; skip report (use web Start first)");
        return;
    }

    char url[160];
    snprintf(url, sizeof(url), "http://%s:%d/api/agency/complete", host, CONFIG_SPY_COORDINATOR_PORT);

    cJSON *jb = cJSON_CreateObject();
    if (!jb) {
        ESP_LOGE(TAG, "cJSON oom");
        return;
    }
    cJSON_AddStringToObject(jb, "room", CONFIG_SPY_COORDINATOR_ROOM_ID);
    cJSON_AddStringToObject(jb, "player", s_sess_player);
    cJSON_AddNumberToObject(jb, "runId", (double)s_sess_run_id);
    char *body = cJSON_PrintUnformatted(jb);
    cJSON_Delete(jb);
    if (!body) {
        ESP_LOGE(TAG, "cJSON print oom");
        return;
    }

    esp_http_client_config_t cfg = {
        .url        = url,
        .method     = HTTP_METHOD_POST,
        .timeout_ms = 8000,
    };
    esp_http_client_handle_t cl = esp_http_client_init(&cfg);
    if (!cl) {
        free(body);
        ESP_LOGE(TAG, "http client init failed");
        return;
    }
    esp_http_client_set_header(cl, "Content-Type", "application/json");
    const int blen = (int)strlen(body);
    esp_err_t err = esp_http_client_open(cl, blen);
    if (err == ESP_OK) {
        int w = esp_http_client_write(cl, body, blen);
        if (w < 0) {
            err = ESP_FAIL;
        }
    }
    if (err == ESP_OK) {
        (void)esp_http_client_fetch_headers(cl);
        const int st = esp_http_client_get_status_code(cl);
        ESP_LOGI(TAG, "dbg H5 complete_post_status http=%d run=%" PRIu32 " room=%s", st, s_sess_run_id,
                 CONFIG_SPY_COORDINATOR_ROOM_ID);
        ESP_LOGI(TAG, "agency complete POST -> %d", st);
    } else {
        ESP_LOGW(TAG, "dbg H5 complete_post_error err=%s run=%" PRIu32 " room=%s", esp_err_to_name(err), s_sess_run_id,
                 CONFIG_SPY_COORDINATOR_ROOM_ID);
        ESP_LOGW(TAG, "agency complete POST failed: %s", esp_err_to_name(err));
    }
    esp_http_client_close(cl);
    esp_http_client_cleanup(cl);
    free(body);
#endif
}

#endif
