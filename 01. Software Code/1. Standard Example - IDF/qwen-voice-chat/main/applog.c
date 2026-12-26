#include "applog.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#define APP_LOG_CAP 3000

static const char *TAG = "applog";

static char s_buf[APP_LOG_CAP];
static char s_prev[APP_LOG_CAP];
static size_t s_len;
static size_t s_prev_len;
static volatile bool s_dirty;
static volatile bool s_prev_pending;
static nvs_handle_t s_nvs;

static void applog_dump(const char *text, size_t len);

void applog_commit(void)
{
    if (!s_dirty || s_nvs == 0) {
        return;
    }
    nvs_set_blob(s_nvs, "last", s_buf, s_len);
    nvs_commit(s_nvs);
    s_dirty = false;
}

const char *applog_current(size_t *len)
{
    if (len) {
        *len = s_len;
    }
    return s_buf;
}

const char *applog_previous(size_t *len)
{
    if (len) {
        *len = s_prev_len;
    }
    return s_prev;
}

static void app_log_trim(void)
{
    if (s_len < APP_LOG_CAP - 1) {
        return;
    }
    size_t over = s_len - (APP_LOG_CAP - 1);
    size_t i = over;
    while (i < s_len && s_buf[i] != '\n') {
        i++;
    }
    i = (i < s_len) ? i + 1 : over;
    memmove(s_buf, s_buf + i, s_len - i);
    s_len -= i;
}

void applog_log(const char *fmt, ...)
{
    char line[256];
    int64_t ms = esp_timer_get_time() / 1000;
    int n = snprintf(line, sizeof(line), "[%lldms] ", (long long)ms);
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof(line) - n, fmt, ap);
    va_end(ap);
    if (m < 0) {
        return;
    }
    if ((size_t)(n + m) >= sizeof(line)) {
        m = (int)sizeof(line) - n - 1;
    }
    size_t L = (size_t)(n + m);
    if (L >= APP_LOG_CAP) {
        L = APP_LOG_CAP - 1;
    }
    if (s_len + L + 1 > APP_LOG_CAP) {
        app_log_trim();
        if (s_len + L + 1 > APP_LOG_CAP) {
            s_len = 0;
        }
    }
    memcpy(s_buf + s_len, line, L);
    s_len += L;
    s_buf[s_len++] = '\n';
    s_dirty = true;
    ESP_LOGI(TAG, "%s", line);
}

static void applog_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(6000)); /* let the USB serial host attach first */
    if (s_prev_pending) {
        applog_dump(s_prev, s_prev_len);
        s_prev_pending = false;
    }
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        applog_commit();
    }
}

static void applog_dump(const char *text, size_t len)
{
    ESP_LOGW(TAG, "==== previous session log (%u bytes) ====", (unsigned)len);
    size_t start = 0;
    for (size_t i = 0; i <= len; i++) {
        if (i == len || text[i] == '\n') {
            if (i > start) {
                char tmp[200];
                size_t n = i - start;
                if (n >= sizeof(tmp)) {
                    n = sizeof(tmp) - 1;
                }
                memcpy(tmp, text + start, n);
                tmp[n] = '\0';
                ESP_LOGW(TAG, "%s", tmp);
            }
            start = i + 1;
        }
    }
    ESP_LOGW(TAG, "==== end previous log ====");
}

void applog_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    if (nvs_open("applog", NVS_READWRITE, &s_nvs) != ESP_OK) {
        s_nvs = 0;
        return;
    }
    size_t sz = 0;
    if (nvs_get_blob(s_nvs, "last", NULL, &sz) == ESP_OK && sz > 0) {
        if (sz >= APP_LOG_CAP) {
            sz = APP_LOG_CAP - 1;
        }
        if (nvs_get_blob(s_nvs, "last", s_prev, &sz) == ESP_OK) {
            s_prev_len = sz;
            s_prev_pending = true;
        }
    }
    s_len = 0;
    s_dirty = false;
    xTaskCreate(applog_task, "applog", 3072, NULL, 2, NULL);
}
