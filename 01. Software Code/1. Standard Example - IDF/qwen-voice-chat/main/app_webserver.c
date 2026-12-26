#include "app_webserver.h"

#include <string.h>

#include "app_wifi.h"
#include "applog.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "web";
static httpd_handle_t s_server;

static esp_err_t send_log(httpd_req_t *req, const char *data, size_t len)
{
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    if (data == NULL || len == 0) {
        const char *m = "(empty)\n";
        return httpd_resp_send(req, m, strlen(m));
    }
    return httpd_resp_send(req, data, len);
}

static esp_err_t log_get(httpd_req_t *req)
{
    size_t len = 0;
    const char *data = applog_current(&len);
    return send_log(req, data, len);
}

static esp_err_t prev_get(httpd_req_t *req)
{
    size_t len = 0;
    const char *data = applog_previous(&len);
    return send_log(req, data, len);
}

static esp_err_t reset_get(httpd_req_t *req)
{
    app_wifi_forget();
    const char *m = "forget wifi, restarting...\n";
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_send(req, m, strlen(m));
    vTaskDelay(pdMS_TO_TICKS(600));
    esp_restart();
    return ESP_OK;
}

esp_err_t webserver_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return ESP_FAIL;
    }
    httpd_uri_t u_log = {.uri = "/", .method = HTTP_GET, .handler = log_get, .user_ctx = NULL};
    httpd_uri_t u_log2 = {.uri = "/log", .method = HTTP_GET, .handler = log_get, .user_ctx = NULL};
    httpd_uri_t u_prev = {.uri = "/prev", .method = HTTP_GET, .handler = prev_get, .user_ctx = NULL};
    httpd_uri_t u_reset = {.uri = "/reset", .method = HTTP_GET, .handler = reset_get, .user_ctx = NULL};
    httpd_register_uri_handler(s_server, &u_log);
    httpd_register_uri_handler(s_server, &u_log2);
    httpd_register_uri_handler(s_server, &u_prev);
    httpd_register_uri_handler(s_server, &u_reset);
    ESP_LOGI(TAG, "log server on :80 (/log /prev)");
    return ESP_OK;
}
