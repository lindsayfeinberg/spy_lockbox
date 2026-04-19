#include "puzzle1_wifi.h"

#include "room_leaderboard.h"
#include "sdkconfig.h"

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lwip/ip4_addr.h"

#include "codeword.h"
#include "coordinator_client.h"
#include "puzzle4_http.h"

static const char *TAG = "puzzle1_wifi";

// ---- WiFi STA (lab-style pattern) -----------------------------------------

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

static EventGroupHandle_t s_wifi_event_group;
static int s_retry_num;

static esp_netif_t *s_netif_sta;
static char s_ip_str[16]; // xxx.xxx.xxx.xxx

#ifndef CONFIG_SPY_WIFI_MAXIMUM_RETRY
#define CONFIG_SPY_WIFI_MAXIMUM_RETRY 5
#endif

// ---- Puzzle completion state ----------------------------------------------

#define PUZZLE1_COMPLETE_BIT BIT0
static EventGroupHandle_t s_puzzle_event_group;

static httpd_handle_t s_httpd;

static char s_last_transcript[256];

static void transcript_set(const char *t)
{
    if (!t) {
        s_last_transcript[0] = '\0';
        return;
    }
    snprintf(s_last_transcript, sizeof(s_last_transcript), "%s", t);
}

static bool transcript_matches(const char *transcript)
{
    return codeword_transcript_matches(transcript);
}

#ifdef CONFIG_SPY_WIFI_USE_STATIC_IP
static esp_err_t spy_parse_ipv4_dotted(const char *s, esp_ip4_addr_t *out)
{
    if (!s || !out) {
        return ESP_ERR_INVALID_ARG;
    }
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (sscanf(s, "%3u.%3u.%3u.%3u", &a, &b, &c, &d) != 4) {
        return ESP_ERR_INVALID_ARG;
    }
    if (a > 255U || b > 255U || c > 255U || d > 255U) {
        return ESP_ERR_INVALID_ARG;
    }
    IP4_ADDR(out, a, b, c, d);
    return ESP_OK;
}

static esp_err_t spy_wifi_apply_static_sta_ip(esp_netif_t *netif)
{
    esp_netif_ip_info_t ip_info;
    memset(&ip_info, 0, sizeof(ip_info));

    esp_err_t err = spy_parse_ipv4_dotted(CONFIG_SPY_WIFI_STATIC_IP, &ip_info.ip);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "bad static ip");
        return err;
    }
    err = spy_parse_ipv4_dotted(CONFIG_SPY_WIFI_STATIC_GW, &ip_info.gw);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "bad gateway");
        return err;
    }
    err = spy_parse_ipv4_dotted(CONFIG_SPY_WIFI_STATIC_NETMASK, &ip_info.netmask);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "bad netmask");
        return err;
    }

    ESP_ERROR_CHECK(esp_netif_dhcpc_stop(netif));
    ESP_ERROR_CHECK(esp_netif_set_ip_info(netif, &ip_info));
    ESP_LOGI(TAG, "Static STA IPv4 %s / %s gw %s",
             CONFIG_SPY_WIFI_STATIC_IP, CONFIG_SPY_WIFI_STATIC_NETMASK, CONFIG_SPY_WIFI_STATIC_GW);
    return ESP_OK;
}
#endif

static void event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
        return;
    }

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_wifi_event_group) {
            if (s_retry_num < CONFIG_SPY_WIFI_MAXIMUM_RETRY) {
                esp_wifi_connect();
                s_retry_num++;
                ESP_LOGW(TAG, "STA disconnected (initial connect), retry %d/%d", s_retry_num,
                         CONFIG_SPY_WIFI_MAXIMUM_RETRY);
            } else {
                xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
                ESP_LOGE(TAG, "STA failed to connect after %d tries", CONFIG_SPY_WIFI_MAXIMUM_RETRY);
            }
        } else {
            /* After first IP: keep reconnecting (e.g. long wait for coordinator Start). */
            ESP_LOGW(TAG, "STA disconnected at runtime; reconnecting");
            esp_wifi_connect();
        }
        return;
    }

    if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
#ifdef CONFIG_SPY_WIFI_USE_STATIC_IP
        (void)event;
        snprintf(s_ip_str, sizeof(s_ip_str), "%s", CONFIG_SPY_WIFI_STATIC_IP);
        ESP_LOGI(TAG, "got ip (static):%s", s_ip_str);
#else
        snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGI(TAG, "got ip:%s", s_ip_str);
#endif
        s_retry_num = 0;
        if (s_wifi_event_group) {
            xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
        }
        return;
    }
}

static esp_err_t wifi_init_sta_wait_ip(void)
{
    s_wifi_event_group = xEventGroupCreate();
    if (!s_wifi_event_group) {
        return ESP_ERR_NO_MEM;
    }
    s_retry_num = 0;
    s_ip_str[0] = '\0';

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_netif_sta = esp_netif_create_default_wifi_sta();
    if (!s_netif_sta) {
        return ESP_FAIL;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
#ifdef CONFIG_SPY_WIFI_USE_STATIC_IP
    ESP_ERROR_CHECK(spy_wifi_apply_static_sta_ip(s_netif_sta));
#endif
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL));

    wifi_config_t wifi_config = {0};
    snprintf((char *)wifi_config.sta.ssid, sizeof(wifi_config.sta.ssid), "%s", CONFIG_SPY_WIFI_SSID);
    snprintf((char *)wifi_config.sta.password, sizeof(wifi_config.sta.password), "%s", CONFIG_SPY_WIFI_PASSWORD);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(ESP_IF_WIFI_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
                                          WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                                          pdFALSE,  // xClearOnExit
                                          pdFALSE,  // xWaitForAllBits
                                          portMAX_DELAY);

    esp_err_t ret = ESP_OK;
    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "connected to ap SSID:%s", CONFIG_SPY_WIFI_SSID);
        ret = ESP_OK;
    } else if (bits & WIFI_FAIL_BIT) {
        ESP_LOGE(TAG, "Failed to connect to SSID:%s", CONFIG_SPY_WIFI_SSID);
        ret = ESP_FAIL;
    } else {
        ESP_LOGE(TAG, "UNEXPECTED EVENT");
        ret = ESP_ERR_INVALID_STATE;
    }

    vEventGroupDelete(s_wifi_event_group);
    s_wifi_event_group = NULL;
    return ret;
}

// ---- HTTP server -----------------------------------------------------------

/** Browser CORS preflight + cross-origin fetch from phone/laptop page. */
static void puzzle1_http_send_cors_headers(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
    httpd_resp_set_hdr(req, "Access-Control-Max-Age", "600");
}

static esp_err_t http_puzzle1_options_submit(httpd_req_t *req)
{
    puzzle1_http_send_cors_headers(req);
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t http_puzzle1_options_status(httpd_req_t *req)
{
    puzzle1_http_send_cors_headers(req);
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t http_puzzle1_submit_handler(httpd_req_t *req)
{
    puzzle1_http_send_cors_headers(req);

    // Expect JSON: { "transcript": "..." }
    const int total_len = req->content_len;
    if (total_len <= 0 || total_len > 2048) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_sendstr(req, "bad content length");
        return ESP_OK;
    }

    char *buf = (char *)calloc(1, (size_t)total_len + 1);
    if (!buf) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_sendstr(req, "oom");
        return ESP_OK;
    }

    int received = 0;
    while (received < total_len) {
        int r = httpd_req_recv(req, buf + received, total_len - received);
        if (r <= 0) {
            free(buf);
            httpd_resp_set_status(req, "400 Bad Request");
            httpd_resp_sendstr(req, "recv failed");
            return ESP_OK;
        }
        received += r;
    }
    buf[total_len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    free(buf);
    if (!json) {
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_sendstr(req, "invalid json");
        return ESP_OK;
    }

    const cJSON *t = cJSON_GetObjectItem(json, "transcript");
    const char *transcript = (cJSON_IsString(t) && t->valuestring) ? t->valuestring : "";
    transcript_set(transcript);
    ESP_LOGI(TAG, "puzzle1 submit transcript: \"%s\"", s_last_transcript);

    const bool ok = transcript_matches(transcript);
    if (ok && s_puzzle_event_group) {
        xEventGroupSetBits(s_puzzle_event_group, PUZZLE1_COMPLETE_BIT);
    }

    cJSON_Delete(json);

    cJSON *resp = cJSON_CreateObject();
    if (!resp) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_sendstr(req, "oom");
        return ESP_OK;
    }
    cJSON_AddBoolToObject(resp, "ok", ok);
    if (ok) {
        cJSON_AddStringToObject(resp, "codeword", codeword_current());
    }
    char *resp_json = cJSON_PrintUnformatted(resp);
    cJSON_Delete(resp);
    if (!resp_json) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_sendstr(req, "oom");
        return ESP_OK;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, resp_json);
    free(resp_json);
    return ESP_OK;
}

static void delayed_restart_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
}

static esp_err_t http_reset_options(httpd_req_t *req)
{
    puzzle1_http_send_cors_headers(req);
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t http_reset_post(httpd_req_t *req)
{
    puzzle1_http_send_cors_headers(req);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true,\"restarting\":true}\n");
    if (xTaskCreate(delayed_restart_task, "rst_delay", 2048, NULL, 10, NULL) != pdPASS) {
        esp_restart();
    }
    return ESP_OK;
}

static esp_err_t http_status_handler(httpd_req_t *req)
{
    puzzle1_http_send_cors_headers(req);

    const bool done = puzzle1_wifi_is_complete();
    char tbuf[256];
    puzzle1_wifi_get_last_transcript(tbuf, sizeof(tbuf));

    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_sendstr(req, "oom");
        return ESP_OK;
    }
    cJSON_AddBoolToObject(root, "complete", done);
    cJSON_AddStringToObject(root, "ip", s_ip_str[0] ? s_ip_str : "");
    cJSON_AddStringToObject(root, "last_transcript", tbuf);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json_str) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_sendstr(req, "oom");
        return ESP_OK;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json_str);
    free(json_str);
    return ESP_OK;
}

static esp_err_t http_server_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable = true;
    config.uri_match_fn = httpd_uri_match_wildcard;
#if CONFIG_SPY_EMBEDDED_LEADERBOARD
    config.max_uri_handlers = 40;
#endif

    esp_err_t err = httpd_start(&s_httpd, &config);
    if (err != ESP_OK) {
        return err;
    }

    httpd_uri_t options_submit_uri = {
        .uri      = "/puzzle1/submit",
        .method   = HTTP_OPTIONS,
        .handler  = http_puzzle1_options_submit,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_httpd, &options_submit_uri));

    httpd_uri_t submit_uri = {
        .uri      = "/puzzle1/submit",
        .method   = HTTP_POST,
        .handler  = http_puzzle1_submit_handler,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_httpd, &submit_uri));

    httpd_uri_t options_status_uri = {
        .uri      = "/puzzle1/status",
        .method   = HTTP_OPTIONS,
        .handler  = http_puzzle1_options_status,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_httpd, &options_status_uri));

    httpd_uri_t status_uri = {
        .uri      = "/puzzle1/status",
        .method   = HTTP_GET,
        .handler  = http_status_handler,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_httpd, &status_uri));

    httpd_uri_t reset_opt = {
        .uri      = "/reset",
        .method   = HTTP_OPTIONS,
        .handler  = http_reset_options,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_httpd, &reset_opt));

    httpd_uri_t reset_post = {
        .uri      = "/reset",
        .method   = HTTP_POST,
        .handler  = http_reset_post,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(s_httpd, &reset_post));

    ESP_ERROR_CHECK(puzzle4_register_http_handlers(s_httpd));

#if CONFIG_SPY_EMBEDDED_LEADERBOARD
    ESP_ERROR_CHECK(room_leaderboard_register_handlers(s_httpd));
#endif

    return ESP_OK;
}

// ---- Public API ------------------------------------------------------------

bool puzzle1_wifi_start(void)
{
    // Ensure NVS is initialized (call is idempotent)
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    if (!s_puzzle_event_group) {
        s_puzzle_event_group = xEventGroupCreate();
        if (!s_puzzle_event_group) {
            return false;
        }
    }
    transcript_set("");

    if (wifi_init_sta_wait_ip() != ESP_OK) {
        return false;
    }

#if CONFIG_SPY_EMBEDDED_LEADERBOARD
    (void)room_leaderboard_init();
#endif
    coordinator_pull_session_after_wifi();

    if (http_server_start() != ESP_OK) {
        return false;
    }

    ESP_LOGI(TAG, "Puzzle1 HTTP ready: POST http://%s/puzzle1/submit", s_ip_str);
#if CONFIG_SPY_EMBEDDED_LEADERBOARD
    ESP_LOGI(TAG, "Leaderboard / Start UI: http://%s/", s_ip_str);
#endif
    return true;
}

void puzzle1_wifi_wait_complete(void)
{
    if (!s_puzzle_event_group) return;
    (void)xEventGroupWaitBits(s_puzzle_event_group,
                             PUZZLE1_COMPLETE_BIT,
                             pdFALSE,
                             pdFALSE,
                             portMAX_DELAY);
}

bool puzzle1_wifi_is_complete(void)
{
    if (!s_puzzle_event_group) return false;
    EventBits_t bits = xEventGroupGetBits(s_puzzle_event_group);
    return (bits & PUZZLE1_COMPLETE_BIT) != 0;
}

void puzzle1_wifi_reset_for_next_agency_run(void)
{
    transcript_set("");
    if (s_puzzle_event_group) {
        (void)xEventGroupClearBits(s_puzzle_event_group, PUZZLE1_COMPLETE_BIT);
    }
}

const char *puzzle1_wifi_get_ip_str(void)
{
    return s_ip_str;
}

void puzzle1_wifi_get_last_transcript(char *out, size_t out_len)
{
    if (!out || out_len == 0) return;
    snprintf(out, out_len, "%s", s_last_transcript);
}

