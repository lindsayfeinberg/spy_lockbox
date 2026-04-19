#include "room_leaderboard.h"

#include "sdkconfig.h"

#if CONFIG_SPY_EMBEDDED_LEADERBOARD

#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

extern const char *puzzle1_wifi_get_ip_str(void);

static const char *TAG = "spy_lb";

#define NVS_NS           "coord"
#define NVS_KEY          "best_json"
#define NVS_PENDING_KEY  "pend_sess"
#define NVS_RUNID_KEY    "rid32"
#define NVS_LB_SCRUB_KEY "lb_scrub1"

#define MAX_ROOM_ID 32
#define MAX_PLAYER  48
#define MAX_LEADER  48

typedef struct {
    char room_id[MAX_ROOM_ID];
    char player[MAX_PLAYER];
    uint32_t best_s;
} lb_row_t;

static lb_row_t s_lb[MAX_LEADER];
static int s_lb_count;

static bool s_run_active;
static uint32_t s_run_id;
static int64_t s_run_start_us;
static bool s_run_has_completion;

static char s_sess_player[MAX_PLAYER];
static char s_sess_room[MAX_ROOM_ID];
static uint32_t s_sess_run_id;
static bool s_sess_valid;

static bool s_cli_session_ready;

static int lb_find(const char *room, const char *player)
{
    for (int i = 0; i < s_lb_count; i++) {
        if (strncmp(s_lb[i].room_id, room, MAX_ROOM_ID) == 0 &&
            strncmp(s_lb[i].player, player, MAX_PLAYER) == 0) {
            return i;
        }
    }
    return -1;
}

static void lb_upsert(const char *room, const char *player, uint32_t best_s)
{
    int i = lb_find(room, player);
    if (i >= 0) {
        if (best_s < s_lb[i].best_s) {
            s_lb[i].best_s = best_s;
        }
        return;
    }
    if (s_lb_count < MAX_LEADER) {
        snprintf(s_lb[s_lb_count].room_id, MAX_ROOM_ID, "%s", room);
        snprintf(s_lb[s_lb_count].player, MAX_PLAYER, "%s", player);
        s_lb[s_lb_count].best_s = best_s;
        s_lb_count++;
    }
}

static int lb_cmp_fastest(const void *a, const void *b)
{
    const lb_row_t *ra = (const lb_row_t *)a;
    const lb_row_t *rb = (const lb_row_t *)b;
    if (ra->best_s < rb->best_s) {
        return -1;
    }
    if (ra->best_s > rb->best_s) {
        return 1;
    }
    int c = strncmp(ra->player, rb->player, MAX_PLAYER);
    if (c != 0) {
        return c;
    }
    return strncmp(ra->room_id, rb->room_id, MAX_ROOM_ID);
}

static void lb_sort_by_fastest(void)
{
    if (s_lb_count > 1) {
        qsort(s_lb, (size_t)s_lb_count, sizeof(s_lb[0]), lb_cmp_fastest);
    }
}

static esp_err_t lb_load(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    size_t sz = 8192;
    char *buf = (char *)malloc(sz);
    if (!buf) {
        nvs_close(h);
        return ESP_ERR_NO_MEM;
    }
    err = nvs_get_str(h, NVS_KEY, buf, &sz);
    nvs_close(h);
    if (err != ESP_OK) {
        free(buf);
        return err;
    }
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        return ESP_FAIL;
    }
    s_lb_count = 0;
    const cJSON *entries = cJSON_GetObjectItem(root, "entries");
    if (cJSON_IsArray(entries)) {
        for (const cJSON *it = entries->child; it != NULL; it = it->next) {
            if (s_lb_count >= MAX_LEADER) {
                break;
            }
            const cJSON *jr = cJSON_GetObjectItem(it, "room");
            const cJSON *jp = cJSON_GetObjectItem(it, "player");
            const cJSON *js = cJSON_GetObjectItem(it, "best_s");
            const cJSON *jm = cJSON_GetObjectItem(it, "best_ms");
            uint32_t best_s = 0;
            if (cJSON_IsNumber(js)) {
                best_s = (uint32_t)js->valuedouble;
            } else if (cJSON_IsNumber(jm)) {
                double ms = jm->valuedouble;
                best_s = (uint32_t)((ms + 999.0) / 1000.0);
                if (best_s == 0U) {
                    best_s = 1U;
                }
            }
            if (cJSON_IsString(jr) && jr->valuestring && cJSON_IsString(jp) && jp->valuestring &&
                (cJSON_IsNumber(js) || cJSON_IsNumber(jm))) {
                snprintf(s_lb[s_lb_count].room_id, MAX_ROOM_ID, "%s", jr->valuestring);
                snprintf(s_lb[s_lb_count].player, MAX_PLAYER, "%s", jp->valuestring);
                s_lb[s_lb_count].best_s = best_s;
                s_lb_count++;
            }
        }
    } else if (cJSON_IsObject(cJSON_GetObjectItem(root, "best"))) {
        const cJSON *best = cJSON_GetObjectItem(root, "best");
        const cJSON *it = best->child;
        while (it && s_lb_count < MAX_LEADER) {
            if (cJSON_IsNumber(it) && it->string) {
                snprintf(s_lb[s_lb_count].room_id, MAX_ROOM_ID, "%s", it->string);
                s_lb[s_lb_count].player[0] = '\0';
                double ms = it->valuedouble;
                uint32_t best_s = (uint32_t)((ms + 999.0) / 1000.0);
                if (best_s == 0U) {
                    best_s = 1U;
                }
                s_lb[s_lb_count].best_s = best_s;
                s_lb_count++;
            }
            it = it->next;
        }
    }
    lb_sort_by_fastest();
    cJSON_Delete(root);
    return ESP_OK;
}

static esp_err_t lb_save(void)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = cJSON_CreateArray();
    if (!root || !arr) {
        if (root) {
            cJSON_Delete(root);
        }
        if (arr) {
            cJSON_Delete(arr);
        }
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddNumberToObject(root, "v", 3);
    lb_sort_by_fastest();
    for (int i = 0; i < s_lb_count; i++) {
        cJSON *row = cJSON_CreateObject();
        cJSON_AddStringToObject(row, "room", s_lb[i].room_id);
        cJSON_AddStringToObject(row, "player", s_lb[i].player);
        cJSON_AddNumberToObject(row, "best_s", (double)s_lb[i].best_s);
        cJSON_AddItemToArray(arr, row);
    }
    cJSON_AddItemToObject(root, "entries", arr);
    char *js = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!js) {
        return ESP_ERR_NO_MEM;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        free(js);
        return err;
    }
    err = nvs_set_str(h, NVS_KEY, js);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    free(js);
    return err;
}

/** Case-insensitive match: rows to drop from leaderboard (test / scratch names). */
static bool lb_player_is_scrub_list(const char *player)
{
    static const char *const scrub[] = {
        "lindsay",
        "test2",
        "test run campus",
        "test",
    };
    for (size_t i = 0; i < sizeof(scrub) / sizeof(scrub[0]); i++) {
        if (strcasecmp(player, scrub[i]) == 0) {
            return true;
        }
    }
    return false;
}

/** @return true if NVS is consistent (nothing removed, or save OK). */
static bool lb_scrub_test_players(void)
{
    int w = 0;
    for (int r = 0; r < s_lb_count; r++) {
        if (lb_player_is_scrub_list(s_lb[r].player)) {
            ESP_LOGI(TAG, "leaderboard scrub: drop player='%s' room='%s'", s_lb[r].player, s_lb[r].room_id);
            continue;
        }
        if (w != r) {
            s_lb[w] = s_lb[r];
        }
        w++;
    }
    if (w == s_lb_count) {
        return true;
    }
    s_lb_count = w;
    if (lb_save() != ESP_OK) {
        ESP_LOGW(TAG, "leaderboard scrub: save failed");
        return false;
    }
    return true;
}

static void lb_scrub_once_if_needed(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    uint8_t done = 0;
    esp_err_t ge = nvs_get_u8(h, NVS_LB_SCRUB_KEY, &done);
    if (ge == ESP_OK && done != 0) {
        nvs_close(h);
        return;
    }
    nvs_close(h);
    if (!lb_scrub_test_players()) {
        return;
    }
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    if (nvs_set_u8(h, NVS_LB_SCRUB_KEY, 1) == ESP_OK) {
        (void)nvs_commit(h);
    }
    nvs_close(h);
}

static void sanitize_player(char *out, size_t out_sz, const char *in)
{
    size_t j = 0;
    if (!in) {
        out[0] = '\0';
        return;
    }
    for (size_t i = 0; in[i] && j + 1 < out_sz; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\' || c < 32) {
            continue;
        }
        out[j++] = (char)c;
    }
    out[j] = '\0';
}

static void sanitize_room_id(char *out, size_t out_sz, const char *in)
{
    if (!in) {
        out[0] = '\0';
        return;
    }
    while (in[0] == ' ' || in[0] == '\t') {
        in++;
    }
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < out_sz; i++) {
        unsigned char c = (unsigned char)in[i];
        if (isalnum(c) || c == '-' || c == '_') {
            out[j++] = (char)c;
        }
    }
    while (j > 0 && (out[j - 1] == ' ' || out[j - 1] == '\t')) {
        j--;
    }
    out[j] = '\0';
}

static esp_err_t nvs_bump_run_id(uint32_t *out_rid)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    uint32_t rid = 0;
    (void)nvs_get_u32(h, NVS_RUNID_KEY, &rid);
    rid++;
    err = nvs_set_u32(h, NVS_RUNID_KEY, rid);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err == ESP_OK && out_rid) {
        *out_rid = rid;
    }
    return err;
}

static esp_err_t nvs_load_run_id(uint32_t *out_rid)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        if (out_rid) {
            *out_rid = 0;
        }
        return err;
    }
    uint32_t rid = 0;
    err = nvs_get_u32(h, NVS_RUNID_KEY, &rid);
    nvs_close(h);
    if (out_rid) {
        *out_rid = (err == ESP_OK) ? rid : 0;
    }
    return (err == ESP_ERR_NVS_NOT_FOUND) ? ESP_OK : err;
}

static esp_err_t pending_session_save_to_nvs(void)
{
    cJSON *p = cJSON_CreateObject();
    if (!p) {
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddStringToObject(p, "playerName", s_sess_player);
    cJSON_AddStringToObject(p, "roomId", s_sess_room);
    cJSON_AddNumberToObject(p, "runId", (double)s_sess_run_id);
    char *js = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    if (!js) {
        return ESP_ERR_NO_MEM;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        free(js);
        return err;
    }
    err = nvs_set_str(h, NVS_PENDING_KEY, js);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    free(js);
    return err;
}

static void pending_session_erase(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    (void)nvs_erase_key(h, NVS_PENDING_KEY);
    (void)nvs_commit(h);
    nvs_close(h);
}

static esp_err_t run_reset_internal(void)
{
    s_run_active = false;
    s_run_has_completion = false;
    s_sess_valid = false;
    s_sess_player[0] = '\0';
    s_sess_room[0] = '\0';
    s_cli_session_ready = false;
    pending_session_erase();
    ESP_LOGI(TAG, "Run reset (session cleared)");
    return ESP_OK;
}

static esp_err_t run_session_start(const char *player, const char *room)
{
    if (s_run_active && !s_run_has_completion) {
        return ESP_ERR_INVALID_STATE;
    }

    sanitize_player(s_sess_player, sizeof(s_sess_player), player);
    if (s_sess_player[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    sanitize_room_id(s_sess_room, sizeof(s_sess_room), room);
    if (s_sess_room[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t new_rid = 0;
    if (nvs_bump_run_id(&new_rid) != ESP_OK) {
        return ESP_ERR_NO_MEM;
    }

    s_run_id = new_rid;
    s_sess_run_id = new_rid;
    s_sess_valid = true;
    s_run_active = true;
    s_run_has_completion = false;
    s_run_start_us = esp_timer_get_time();

    if (pending_session_save_to_nvs() != ESP_OK) {
        s_run_active = false;
        s_sess_valid = false;
        s_sess_player[0] = '\0';
        s_sess_room[0] = '\0';
        return ESP_ERR_NO_MEM;
    }

    /* Same signal main uses after a cold boot + NVS restore — no reboot; WiFi stays up. */
    s_cli_session_ready = true;

    ESP_LOGI(TAG, "Session start run=%" PRIu32 " room=%s player=%s (puzzle flow unblocked)", s_sess_run_id, s_sess_room,
             s_sess_player);
    return ESP_OK;
}

static void cors(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
    httpd_resp_set_hdr(req, "Access-Control-Max-Age", "600");
}

static esp_err_t http_opt_any(httpd_req_t *req)
{
    cors(req);
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t http_post_run_start(httpd_req_t *req)
{
    cors(req);
    int len = req->content_len;
    if (len <= 0 || len > 1024) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_sendstr(req, "bad length");
        return ESP_OK;
    }
    char *buf = (char *)calloc(1, (size_t)len + 1);
    if (!buf) {
        httpd_resp_set_status(req, "500");
        return ESP_OK;
    }
    if (httpd_req_recv(req, buf, len) <= 0) {
        free(buf);
        httpd_resp_set_status(req, "400");
        return ESP_OK;
    }
    cJSON *j = cJSON_Parse(buf);
    free(buf);
    if (!j) {
        httpd_resp_set_status(req, "400");
        httpd_resp_sendstr(req, "invalid json");
        return ESP_OK;
    }
    const cJSON *jp = cJSON_GetObjectItem(j, "playerName");
    const cJSON *jr = cJSON_GetObjectItem(j, "roomId");
    const char *p_src = (cJSON_IsString(jp) && jp->valuestring) ? jp->valuestring : "";
    const char *r_src = (cJSON_IsString(jr) && jr->valuestring) ? jr->valuestring : "";
    char pname_buf[MAX_PLAYER];
    char room_buf[MAX_ROOM_ID];
    snprintf(pname_buf, sizeof(pname_buf), "%s", p_src);
    snprintf(room_buf, sizeof(room_buf), "%s", r_src);
    cJSON_Delete(j);

    esp_err_t st = run_session_start(pname_buf, room_buf);
    if (st == ESP_ERR_INVALID_STATE) {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"error\":\"run already active\"}\n");
        return ESP_OK;
    }
    if (st != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"error\":\"bad player or room\"}\n");
        return ESP_OK;
    }

    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddNumberToObject(o, "run_id", (double)s_sess_run_id);
    cJSON_AddStringToObject(o, "roomId", s_sess_room);
    cJSON_AddStringToObject(o, "playerName", s_sess_player);
    char *js = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, js ? js : "{}");
    free(js);
    return ESP_OK;
}

static esp_err_t http_post_run_reset(httpd_req_t *req)
{
    cors(req);
    (void)run_reset_internal();
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", true);
    char *js = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, js ? js : "{}");
    free(js);
    return ESP_OK;
}

static esp_err_t http_get_session(httpd_req_t *req)
{
    cors(req);
    char room_q[MAX_ROOM_ID] = {0};
    if (httpd_req_get_url_query_str(req, room_q, sizeof(room_q)) != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_sendstr(req, "missing query");
        return ESP_OK;
    }
    char room_val[MAX_ROOM_ID] = {0};
    if (httpd_query_key_value(room_q, "room", room_val, sizeof(room_val)) != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_sendstr(req, "need room=");
        return ESP_OK;
    }
    if (!s_sess_valid || !s_run_active || s_run_has_completion ||
        strncmp(room_val, s_sess_room, MAX_ROOM_ID) != 0) {
        httpd_resp_set_status(req, "404 Not Found");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false}\n");
        return ESP_OK;
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddStringToObject(o, "playerName", s_sess_player);
    cJSON_AddStringToObject(o, "roomId", s_sess_room);
    cJSON_AddNumberToObject(o, "runId", (double)s_sess_run_id);
    char *js = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, js ? js : "{}");
    free(js);
    return ESP_OK;
}

static esp_err_t http_post_agency_complete(httpd_req_t *req)
{
    cors(req);
    if (!s_run_active) {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"error\":\"no active run\"}\n");
        return ESP_OK;
    }
    if (s_run_has_completion) {
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":true,\"duplicate\":true}\n");
        return ESP_OK;
    }
    int len = req->content_len;
    if (len <= 0 || len > 512) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_sendstr(req, "bad length");
        return ESP_OK;
    }
    char *buf = (char *)calloc(1, (size_t)len + 1);
    if (!buf) {
        httpd_resp_set_status(req, "500");
        return ESP_OK;
    }
    if (httpd_req_recv(req, buf, len) <= 0) {
        free(buf);
        httpd_resp_set_status(req, "400");
        return ESP_OK;
    }
    cJSON *j = cJSON_Parse(buf);
    free(buf);
    if (!j) {
        httpd_resp_set_status(req, "400");
        httpd_resp_sendstr(req, "invalid json");
        return ESP_OK;
    }
    const cJSON *room = cJSON_GetObjectItem(j, "room");
    const cJSON *player = cJSON_GetObjectItem(j, "player");
    const cJSON *rid = cJSON_GetObjectItem(j, "runId");
    const char *room_id = (cJSON_IsString(room) && room->valuestring) ? room->valuestring : "";
    const char *player_id = (cJSON_IsString(player) && player->valuestring) ? player->valuestring : "";
    uint32_t rid_v = cJSON_IsNumber(rid) ? (uint32_t)rid->valuedouble : 0;
    if (room_id[0] == '\0' || strlen(room_id) >= MAX_ROOM_ID) {
        cJSON_Delete(j);
        httpd_resp_set_status(req, "400");
        httpd_resp_sendstr(req, "missing room");
        return ESP_OK;
    }
    if (!s_sess_valid || rid_v != s_sess_run_id || strncmp(room_id, s_sess_room, MAX_ROOM_ID) != 0 ||
        strncmp(player_id, s_sess_player, MAX_PLAYER) != 0) {
        cJSON_Delete(j);
        httpd_resp_set_status(req, "403 Forbidden");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"error\":\"session mismatch\"}\n");
        return ESP_OK;
    }
    char room_copy[MAX_ROOM_ID];
    char player_copy[MAX_PLAYER];
    snprintf(room_copy, sizeof(room_copy), "%s", room_id);
    snprintf(player_copy, sizeof(player_copy), "%s", player_id);
    cJSON_Delete(j);

    int64_t now = esp_timer_get_time();
    uint32_t elapsed_s = (uint32_t)((now - s_run_start_us + 500000) / 1000000);
    if (elapsed_s == 0U) {
        elapsed_s = 1U;
    }
    lb_upsert(room_copy, player_copy, elapsed_s);
    (void)lb_save();
    s_run_has_completion = true;
    s_run_active = false;
    s_sess_valid = false;
    s_cli_session_ready = false;
    pending_session_erase();

    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddNumberToObject(o, "elapsed_s", (double)elapsed_s);
    cJSON_AddStringToObject(o, "room", room_copy);
    cJSON_AddStringToObject(o, "player", player_copy);
    char *js = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, js ? js : "{}");
    free(js);
    ESP_LOGI(TAG, "Agency complete room=%s player=%s elapsed_s=%" PRIu32, room_copy, player_copy, elapsed_s);
    return ESP_OK;
}

static esp_err_t http_get_state(httpd_req_t *req)
{
    cors(req);
    const char *ip = puzzle1_wifi_get_ip_str();
    if (!ip) {
        ip = "";
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "run_active", s_run_active);
    cJSON_AddNumberToObject(o, "run_id", (double)s_run_id);
    cJSON_AddStringToObject(o, "ip", ip);
    if (s_sess_valid) {
        cJSON_AddStringToObject(o, "session_player", s_sess_player);
        cJSON_AddStringToObject(o, "session_room", s_sess_room);
        cJSON_AddNumberToObject(o, "session_run_id", (double)s_sess_run_id);
    }
    if (s_run_active) {
        int64_t now = esp_timer_get_time();
        uint32_t elapsed_s = (uint32_t)((now - s_run_start_us + 500000) / 1000000);
        if (elapsed_s == 0U) {
            elapsed_s = 1U;
        }
        cJSON_AddNumberToObject(o, "elapsed_s", (double)elapsed_s);
    }
    char *js = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, js ? js : "{}");
    free(js);
    return ESP_OK;
}

static esp_err_t http_get_leaderboard(httpd_req_t *req)
{
    cors(req);
    lb_sort_by_fastest();
    cJSON *o = cJSON_CreateObject();
    cJSON *arr = cJSON_CreateArray();
    for (int i = 0; i < s_lb_count; i++) {
        cJSON *row = cJSON_CreateObject();
        cJSON_AddNumberToObject(row, "rank", (double)(i + 1));
        cJSON_AddStringToObject(row, "room", s_lb[i].room_id);
        cJSON_AddStringToObject(row, "player", s_lb[i].player);
        cJSON_AddNumberToObject(row, "best_full_run_s", (double)s_lb[i].best_s);
        cJSON_AddItemToArray(arr, row);
    }
    cJSON_AddItemToObject(o, "leaderboard", arr);
    char *js = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, js ? js : "{}");
    free(js);
    return ESP_OK;
}

static esp_err_t http_get_index(httpd_req_t *req)
{
    const char *cfg_room = CONFIG_SPY_COORDINATOR_ROOM_ID;
    const char *field_esp_default = CONFIG_SPY_FIELD_TERMINAL_DEFAULT_ESP_URL;
    /* Avoid a multi-KiB stack frame: the HTTP server task stack is often only 4–8 KiB. */
    enum { PAGE_CAP = 6144 };
    char *page = (char *)malloc(PAGE_CAP);
    if (!page) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, "oom");
    }
    int n = snprintf(
        page, PAGE_CAP,
        "<!DOCTYPE html><html lang='en'><head><meta charset='utf-8'/>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'/>"
        "<title>Spy Agency Lockbox — Room leaderboard</title>"
        "<style>"
        ":root{--bg:#0a1628;--panel:#0d1f35;--gold:#e8c547;--teal:#00d4aa;--muted:#5a7a8a;--text:#c8d0d8;--dim:#6a5a4a;"
        "--border:#2a4a62;--input:#061018;--good:#5ee4a3}"
        "*{box-sizing:border-box}"
        "body{font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;margin:0;min-height:100vh;"
        "background:var(--bg);color:var(--text);padding:1.25rem;line-height:1.45}"
        ".masthead{text-align:center;margin-bottom:1.25rem;padding-bottom:1rem;border-bottom:1px solid var(--border)}"
        ".masthead .l1{color:var(--gold);font-size:0.85rem;letter-spacing:0.35em;text-transform:uppercase;margin:0}"
        ".masthead .l2{color:var(--teal);font-size:1.35rem;font-weight:600;letter-spacing:0.12em;text-transform:uppercase;margin:0.25rem 0 0}"
        ".masthead .ban{color:var(--muted);font-size:0.7rem;margin:0.75rem 0 0;letter-spacing:0.15em}"
        ".panel{background:var(--panel);border:1px solid var(--border);border-radius:4px;padding:1rem 1.1rem;max-width:32rem;margin:0 auto 1rem}"
        "label{display:block;color:var(--muted);font-size:0.7rem;letter-spacing:0.08em;text-transform:uppercase;margin-bottom:0.35rem}"
        "input,select{width:100%%;padding:0.65rem 0.75rem;font-size:0.9rem;font-family:inherit;background:var(--input);"
        "border:1px solid var(--border);border-radius:3px;color:var(--text)}"
        "input:focus,select:focus{outline:none;border-color:var(--teal);box-shadow:0 0 0 1px var(--teal)}"
        ".row{margin-bottom:1rem}"
        ".hint{color:var(--dim);font-size:0.65rem;margin-top:0.35rem}"
        "button{width:100%%;margin-top:0.5rem;padding:0.85rem 1rem;font-family:inherit;font-size:0.85rem;font-weight:600;"
        "letter-spacing:0.08em;text-transform:uppercase;background:var(--teal);color:var(--bg);border:none;border-radius:3px;cursor:pointer}"
        "button:hover{filter:brightness(1.08)}"
        "h2{font-size:0.75rem;color:var(--muted);letter-spacing:0.12em;text-transform:uppercase;margin:1.25rem 0 0.5rem;"
        "padding-bottom:0.35rem;border-bottom:1px solid var(--border)}"
        ".tb{width:100%%;border-collapse:collapse;font-size:0.8rem}"
        ".tb th,.tb td{border:1px solid var(--border);padding:0.5rem 0.6rem;text-align:left}"
        ".tb th{background:#0a1a2a;color:var(--gold);font-weight:600}"
        "</style></head><body>"
        "<header class='masthead'><p class='l1'>Spy Agency</p><p class='l2'>Lockbox</p>"
        "<p class='ban'>Room leaderboard / field ops</p></header>"
        "<div class='panel'>"
        "<p class='hint' style='margin-top:0'>This install uses room id <strong>%s</strong> (menuconfig). "
        "It must match the field below. Best full-run times are in seconds, ranked fastest first.</p>"
        "<div class='row'><label for='name'>Call sign</label>"
        "<input id='name' maxlength='40' placeholder='Your call sign'/></div>"
        "<div class='row'><label for='room'>Room id</label>"
        "<input id='room' maxlength='31' value=\"%s\" placeholder=\"%s\"/></div>"
        "<div class='row'><label for='fieldEspUrl'>Field terminal ESP base URL</label>"
        "<input id='fieldEspUrl' type='text' maxlength='200' autocomplete='off' value=\"%s\" "
        "placeholder='http://192.168.x.x' title='Edit for local testing; default is from menuconfig at build time'/>"
        "<p class='hint'>Same field as on <strong>phone</strong> and <strong>puzzle4</strong> pages (ESP node / lockbox). "
        "Edit here when your LAN IP changes; your browser remembers this page’s value. Rebuild + menuconfig only sets the initial default.</p></div>"
        "<button type='button' id='go'>Start timer</button>"
        "<p id='msg' class='hint'></p></div>"
        "<h2>Live status</h2><p id='state' class='hint'></p>"
        "<h2>Leaderboard</h2><div id='lb'></div>"
        "<script>"
        "const ESP_URL_LS='spy_lockbox_field_esp_base';"
        "(function(){const el=document.getElementById('fieldEspUrl');if(!el)return;"
        "try{const s=localStorage.getItem(ESP_URL_LS);if(s)el.value=s;}catch(e){}"
        "el.addEventListener('change',function(){try{localStorage.setItem(ESP_URL_LS,el.value.trim());}catch(e){}});})();"
        "document.getElementById('go').onclick=async()=>{"
        "const playerName=document.getElementById('name').value.trim();"
        "const roomId=document.getElementById('room').value.trim();"
        "if(!playerName){document.getElementById('msg').textContent='Enter a call sign.';return;}"
        "document.getElementById('msg').textContent='Starting…';"
        "const r=await fetch('/api/run/start',{method:'POST',headers:{'Content-Type':'application/json'},"
        "body:JSON.stringify({playerName,roomId})});"
        "const j=await r.json().catch(()=>({}));"
        "document.getElementById('msg').textContent=r.ok?('Run '+j.run_id+' started for '+j.playerName):"
        "(j.error||('HTTP '+r.status));};"
        "async function poll(){"
        "const s=await(await fetch('/api/state')).json();"
        "let t=s.run_active?('Run '+s.run_id+' — '+s.elapsed_s+' s'):('Idle (last run '+s.run_id+')');"
        "if(s.session_player)t+=' | Pending: '+s.session_player+' @ '+s.session_room;"
        "document.getElementById('state').textContent=t+' | IP '+s.ip;"
        "const L=await(await fetch('/api/leaderboard')).json();"
        "let h='<table class=tb><tr><th>#</th><th>Room</th><th>Player</th><th>Best full run (s)</th></tr>';"
        "(L.leaderboard||[]).forEach((r,i)=>{h+='<tr><td>'+(r.rank||i+1)+'</td><td>'+r.room+'</td><td>'+r.player+'</td><td>'+r.best_full_run_s+'</td></tr>';});"
        "h+='</table>';document.getElementById('lb').innerHTML=h;}"
        "setInterval(poll,800);poll();"
        "</script></body></html>",
        cfg_room, cfg_room, cfg_room, field_esp_default);
    if (n <= 0 || (size_t)n >= PAGE_CAP) {
        free(page);
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, "index page overflow");
    }
    httpd_resp_set_type(req, "text/html");
    esp_err_t err = httpd_resp_send(req, page, (size_t)n);
    free(page);
    return err;
}

esp_err_t room_leaderboard_init(void)
{
    s_lb_count = 0;
    s_run_active = false;
    s_run_has_completion = false;
    s_sess_valid = false;
    s_cli_session_ready = false;
    s_sess_player[0] = '\0';
    s_sess_room[0] = '\0';
    (void)lb_load();
    lb_scrub_once_if_needed();
    (void)nvs_load_run_id(&s_run_id);
    return ESP_OK;
}

void room_leaderboard_consume_pending_after_wifi(void)
{
    s_cli_session_ready = false;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t sz = 512;
    char *buf = (char *)malloc(sz);
    if (!buf) {
        nvs_close(h);
        return;
    }
    esp_err_t err = nvs_get_str(h, NVS_PENDING_KEY, buf, &sz);
    nvs_close(h);
    if (err != ESP_OK) {
        free(buf);
        return;
    }
    cJSON *j = cJSON_Parse(buf);
    free(buf);
    if (!j) {
        return;
    }
    const cJSON *jp = cJSON_GetObjectItem(j, "playerName");
    const cJSON *jr = cJSON_GetObjectItem(j, "roomId");
    const cJSON *jr2 = cJSON_GetObjectItem(j, "runId");
    if (!cJSON_IsString(jp) || !jp->valuestring || !cJSON_IsString(jr) || !jr->valuestring || !cJSON_IsNumber(jr2)) {
        cJSON_Delete(j);
        pending_session_erase();
        return;
    }
    if (strncmp(jr->valuestring, CONFIG_SPY_COORDINATOR_ROOM_ID, MAX_ROOM_ID) != 0) {
        char *dbg = cJSON_PrintUnformatted(j);
        if (dbg) {
            size_t dl = strlen(dbg);
            if (dl > 200) {
                dbg[200] = '\0';
            }
            ESP_LOGW(TAG, "Pending session JSON (trunc): %s", dbg);
            free(dbg);
        }
        ESP_LOGW(TAG, "Pending session room '%s' != this device '%s' — ignoring", jr->valuestring,
                 CONFIG_SPY_COORDINATOR_ROOM_ID);
        cJSON_Delete(j);
        pending_session_erase();
        return;
    }
    snprintf(s_sess_player, sizeof(s_sess_player), "%s", jp->valuestring);
    snprintf(s_sess_room, sizeof(s_sess_room), "%s", jr->valuestring);
    s_sess_run_id = (uint32_t)jr2->valuedouble;
    s_run_id = s_sess_run_id;
    cJSON_Delete(j);

    pending_session_erase();

    s_sess_valid = true;
    s_run_active = true;
    s_run_has_completion = false;
    s_run_start_us = esp_timer_get_time();
    s_cli_session_ready = true;
    ESP_LOGI(TAG, "Session restored from NVS: player=%s run=%" PRIu32, s_sess_player, s_sess_run_id);
}

esp_err_t room_leaderboard_register_handlers(httpd_handle_t server)
{
    if (!server) {
        return ESP_ERR_INVALID_ARG;
    }
#define REG(m, u, fn)                                                                                \
    do {                                                                                           \
        httpd_uri_t uri = {.uri = u, .method = m, .handler = fn, .user_ctx = NULL};                \
        esp_err_t e = httpd_register_uri_handler(server, &uri);                                      \
        if (e != ESP_OK) {                                                                         \
            return e;                                                                              \
        }                                                                                          \
    } while (0)

    REG(HTTP_OPTIONS, "/api/run/start", http_opt_any);
    REG(HTTP_POST, "/api/run/start", http_post_run_start);
    REG(HTTP_OPTIONS, "/api/run/reset", http_opt_any);
    REG(HTTP_POST, "/api/run/reset", http_post_run_reset);
    REG(HTTP_OPTIONS, "/api/session", http_opt_any);
    REG(HTTP_GET, "/api/session", http_get_session);
    REG(HTTP_OPTIONS, "/api/agency/complete", http_opt_any);
    REG(HTTP_POST, "/api/agency/complete", http_post_agency_complete);
    REG(HTTP_OPTIONS, "/api/state", http_opt_any);
    REG(HTTP_GET, "/api/state", http_get_state);
    REG(HTTP_OPTIONS, "/api/leaderboard", http_opt_any);
    REG(HTTP_GET, "/api/leaderboard", http_get_leaderboard);
    REG(HTTP_GET, "/", http_get_index);
#undef REG
    return ESP_OK;
}

bool room_leaderboard_has_session(void)
{
    return s_cli_session_ready;
}

void room_leaderboard_report_agency_complete(void)
{
    if (!s_cli_session_ready) {
        ESP_LOGW(TAG, "agency complete: no session");
        return;
    }
    if (!s_run_active) {
        return;
    }
    if (strncmp(CONFIG_SPY_COORDINATOR_ROOM_ID, s_sess_room, MAX_ROOM_ID) != 0) {
        ESP_LOGW(TAG, "agency complete: room mismatch");
        return;
    }
    int64_t now = esp_timer_get_time();
    uint32_t elapsed_s = (uint32_t)((now - s_run_start_us + 500000) / 1000000);
    if (elapsed_s == 0U) {
        elapsed_s = 1U;
    }
    lb_upsert(s_sess_room, s_sess_player, elapsed_s);
    (void)lb_save();
    s_run_has_completion = true;
    s_run_active = false;
    s_sess_valid = false;
    s_cli_session_ready = false;
    pending_session_erase();
    ESP_LOGI(TAG, "Agency complete (local) room=%s player=%s elapsed_s=%" PRIu32, s_sess_room, s_sess_player,
             elapsed_s);
}

#else /* !CONFIG_SPY_EMBEDDED_LEADERBOARD */

esp_err_t room_leaderboard_init(void)
{
    return ESP_OK;
}

void room_leaderboard_consume_pending_after_wifi(void) {}

esp_err_t room_leaderboard_register_handlers(httpd_handle_t server)
{
    (void)server;
    return ESP_OK;
}

bool room_leaderboard_has_session(void)
{
    return false;
}

void room_leaderboard_report_agency_complete(void) {}

#endif
