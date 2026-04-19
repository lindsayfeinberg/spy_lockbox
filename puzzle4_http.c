#include "puzzle4_http.h"

#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

#include <stdlib.h>

static const char *TAG = "puzzle4_http";

#define PUZZLE4_COMPLETE_BIT BIT0

static EventGroupHandle_t s_puzzle4_eg;

static void puzzle4_send_cors_headers(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
    httpd_resp_set_hdr(req, "Access-Control-Max-Age", "600");
}

static esp_err_t http_puzzle4_options_complete(httpd_req_t *req)
{
    puzzle4_send_cors_headers(req);
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t http_puzzle4_post_complete(httpd_req_t *req)
{
    puzzle4_send_cors_headers(req);

    const int total_len = req->content_len;
    if (total_len > 512) {
        httpd_resp_set_status(req, "413 Payload Too Large");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"error\":\"payload too large\"}\n");
        return ESP_OK;
    }

    if (total_len < 0) {
        /* Unknown length; skip optional body read */
    } else if (total_len > 0) {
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
        free(buf);
    }

    if (s_puzzle4_eg) {
        xEventGroupSetBits(s_puzzle4_eg, PUZZLE4_COMPLETE_BIT);
    }
    ESP_LOGI(TAG, "Puzzle4 complete (HTTP unlock)");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true}\n");
    return ESP_OK;
}

esp_err_t puzzle4_register_http_handlers(httpd_handle_t server)
{
    if (!server) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_puzzle4_eg) {
        s_puzzle4_eg = xEventGroupCreate();
        if (!s_puzzle4_eg) {
            return ESP_ERR_NO_MEM;
        }
    }

    httpd_uri_t opt = {
        .uri      = "/puzzle4/complete",
        .method   = HTTP_OPTIONS,
        .handler  = http_puzzle4_options_complete,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &opt));

    httpd_uri_t post = {
        .uri      = "/puzzle4/complete",
        .method   = HTTP_POST,
        .handler  = http_puzzle4_post_complete,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &post));

    ESP_LOGI(TAG, "Puzzle4 HTTP: POST http://<device-ip>/puzzle4/complete");
    return ESP_OK;
}

void puzzle4_wait_complete(void)
{
    if (!s_puzzle4_eg) {
        ESP_LOGW(TAG, "puzzle4_wait_complete: event group not initialized");
        return;
    }
    (void)xEventGroupWaitBits(s_puzzle4_eg,
                             PUZZLE4_COMPLETE_BIT,
                             pdTRUE,
                             pdFALSE,
                             portMAX_DELAY);
}

void puzzle4_clear_completion(void)
{
    if (s_puzzle4_eg) {
        (void)xEventGroupClearBits(s_puzzle4_eg, PUZZLE4_COMPLETE_BIT);
    }
}

bool puzzle4_is_complete(void)
{
    if (!s_puzzle4_eg) {
        return false;
    }
    EventBits_t b = xEventGroupGetBits(s_puzzle4_eg);
    return (b & PUZZLE4_COMPLETE_BIT) != 0;
}
