#include "qwen_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_config.h"
#include "applog.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "qwen";

static volatile int s_last_status = -1;

int qwen_last_http_status(void)
{
    return s_last_status;
}

/* In-session conversation memory (lost on power cycle). Keeps last few turns. */
#define CHAT_HIST_MSGS 6
#define CHAT_HIST_LEN  400
static char s_hist_role[CHAT_HIST_MSGS];
static char s_hist_text[CHAT_HIST_MSGS][CHAT_HIST_LEN];
static int s_hist_n;

static void utf8_copy(char *dst, size_t dst_len, const char *src);

static void hist_make_room(void)
{
    while (s_hist_n > 0 && s_hist_n + 2 > CHAT_HIST_MSGS) {
        int drop = (s_hist_n >= 2) ? 2 : s_hist_n;
        for (int i = drop; i < s_hist_n; i++) {
            s_hist_role[i - drop] = s_hist_role[i];
            memcpy(s_hist_text[i - drop], s_hist_text[i], CHAT_HIST_LEN);
        }
        s_hist_n -= drop;
    }
}

static void hist_push(char role, const char *text)
{
    if (s_hist_n >= CHAT_HIST_MSGS) {
        return;
    }
    /* Do not let "I can't access the internet" replies poison the context. */
    if (role == 'a' && text != NULL &&
        (strstr(text, "无法联网") || strstr(text, "没法联网") || strstr(text, "查不到") ||
         strstr(text, "无法实时") || strstr(text, "无法查询"))) {
        return;
    }
    s_hist_role[s_hist_n] = role;
    utf8_copy(s_hist_text[s_hist_n], CHAT_HIST_LEN, text ? text : "");
    s_hist_n++;
}

#define BOUNDARY "esp32voiceboundary7c3f"
#define HTTP_TIMEOUT_MS 60000

static int http_post(const char *url, const char *api_key, const char *content_type,
                     const uint8_t *body, size_t body_len, uint8_t *resp, size_t resp_max,
                     size_t *resp_len, int timeout_ms)
{
    static char auth[512];
    snprintf(auth, sizeof(auth), "Bearer %s", api_key);

    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = timeout_ms,
        .buffer_size = 8192,
    };

    for (int attempt = 0; attempt < 2; attempt++) {
        s_last_status = -1;
        esp_http_client_handle_t client = esp_http_client_init(&cfg);
        if (client == NULL) {
            if (attempt == 0) {
                vTaskDelay(pdMS_TO_TICKS(300));
                continue;
            }
            return -1;
        }
        esp_http_client_set_method(client, HTTP_METHOD_POST);
        esp_http_client_set_header(client, "Authorization", auth);
        esp_http_client_set_header(client, "Content-Type", content_type);

        if (esp_http_client_open(client, (int)body_len) != ESP_OK) {
            esp_http_client_cleanup(client);
            if (attempt == 0) {
                vTaskDelay(pdMS_TO_TICKS(300));
                continue;
            }
            return -1;
        }

        size_t sent = 0;
        while (sent < body_len) {
            int w = esp_http_client_write(client, (const char *)body + sent, (int)(body_len - sent));
            if (w <= 0) {
                break;
            }
            sent += (size_t)w;
        }

        esp_http_client_fetch_headers(client);

        size_t total = 0;
        if (resp != NULL && resp_max > 1) {
            while (total < resp_max - 1) {
                int r = esp_http_client_read(client, (char *)resp + total, (int)(resp_max - 1 - total));
                if (r <= 0) {
                    break;
                }
                total += (size_t)r;
            }
            resp[total] = 0;
        }
        int status = esp_http_client_get_status_code(client);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);

        if (status <= 0 && attempt == 0) {
            vTaskDelay(pdMS_TO_TICKS(300));
            continue;
        }
        s_last_status = status;
        if (resp_len) {
            *resp_len = total;
        }
        return status;
    }
    return -1;
}

static char *json_escape(const char *s)
{
    if (s == NULL) {
        s = "";
    }
    size_t n = strlen(s);
    char *out = malloc(n * 6 + 1);
    if (out == NULL) {
        return NULL;
    }
    char *p = out;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        switch (c) {
            case '"': *p++ = '\\'; *p++ = '"'; break;
            case '\\': *p++ = '\\'; *p++ = '\\'; break;
            case '\n': *p++ = '\\'; *p++ = 'n'; break;
            case '\r': *p++ = '\\'; *p++ = 'r'; break;
            case '\t': *p++ = '\\'; *p++ = 't'; break;
            default:
                if (c < 0x20) {
                    p += sprintf(p, "\\u%04x", c);
                } else {
                    *p++ = (char)c;
                }
        }
    }
    *p = '\0';
    return out;
}

/* Copy at most dst_len-1 bytes, but never split a multi-byte UTF-8 character. */
static void utf8_copy(char *dst, size_t dst_len, const char *src)
{
    if (dst_len == 0) {
        return;
    }
    size_t max = dst_len - 1;
    size_t n = strlen(src);
    if (n > max) {
        n = max;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) {
            n--;
        }
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

esp_err_t qwen_transcribe(const uint8_t *wav, size_t wav_len, char *out_text, size_t out_len)
{
    if (wav == NULL || out_text == NULL || out_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    char pre[512];
    int pre_len = snprintf(pre, sizeof(pre),
                           "--" BOUNDARY "\r\n"
                           "Content-Disposition: form-data; name=\"model\"\r\n\r\n"
                           "%s\r\n"
                           "--" BOUNDARY "\r\n"
                           "Content-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n"
                           "Content-Type: audio/wav\r\n\r\n",
                           STT_MODEL);
    const char *post = "\r\n--" BOUNDARY "--\r\n";
    size_t post_len = strlen(post);

    size_t total = (size_t)pre_len + wav_len + post_len;
    uint8_t *body = heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (body == NULL) {
        body = malloc(total);
    }
    if (body == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memcpy(body, pre, (size_t)pre_len);
    memcpy(body + pre_len, wav, wav_len);
    memcpy(body + pre_len + wav_len, post, post_len);

    char *resp = malloc(8192);
    if (resp == NULL) {
        free(body);
        return ESP_ERR_NO_MEM;
    }

    int64_t t0 = esp_timer_get_time();
    int status = http_post(AUDIO_BASE_URL "/audio/transcriptions", SILICONFLOW_API_KEY,
                           "multipart/form-data; boundary=" BOUNDARY, body, total,
                           (uint8_t *)resp, 8192, NULL, 25000);
    free(body);
    applog_log("stt http=%d %lldms bytes=%u", status,
               (long long)((esp_timer_get_time() - t0) / 1000), (unsigned)wav_len);
    if (status <= 0) {
        applog_commit();
    }

    if (status != 200) {
        ESP_LOGE(TAG, "transcribe HTTP %d: %s", status, resp);
        free(resp);
        return ESP_FAIL;
    }

    esp_err_t err = ESP_FAIL;
    cJSON *root = cJSON_Parse(resp);
    if (root != NULL) {
        cJSON *text = cJSON_GetObjectItemCaseSensitive(root, "text");
        if (cJSON_IsString(text) && text->valuestring != NULL) {
            utf8_copy(out_text, out_len, text->valuestring);
            err = ESP_OK;
        }
        cJSON_Delete(root);
    }
    free(resp);
    return err;
}

esp_err_t qwen_chat(const char *user_text, char *out_text, size_t out_len)
{
    if (user_text == NULL || out_text == NULL || out_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    char *user = json_escape(user_text);
    char *sys = json_escape(SYSTEM_PROMPT);
    if (user == NULL || sys == NULL) {
        free(user);
        free(sys);
        return ESP_ERR_NO_MEM;
    }

    size_t cap = strlen(user) + strlen(sys) + 1024;
    for (int i = 0; i < s_hist_n; i++) {
        cap += strlen(s_hist_text[i]) * 6 + 64;
    }
    char *body = malloc(cap);
    char *resp = malloc(32768);
    if (body == NULL || resp == NULL) {
        free(user);
        free(sys);
        free(body);
        free(resp);
        return ESP_ERR_NO_MEM;
    }
    int n = snprintf(body, cap,
                     "{\"model\":\"%s\",\"messages\":[{\"role\":\"system\",\"content\":\"%s\"}",
                     QWEN_MODEL, sys);
    free(sys);
    for (int i = 0; i < s_hist_n; i++) {
        char *h = json_escape(s_hist_text[i]);
        if (h == NULL) {
            continue;
        }
        n += snprintf(body + n, cap - (size_t)n, ",{\"role\":\"%s\",\"content\":\"%s\"}",
                      s_hist_role[i] == 'u' ? "user" : "assistant", h);
        free(h);
    }
#if QWEN_ENABLE_SEARCH
    const char *search = ",\"enable_search\":true,\"search_options\":{\"forced_search\":true}";
#else
    const char *search = "";
#endif
    n += snprintf(body + n, cap - (size_t)n,
                  ",{\"role\":\"user\",\"content\":\"%s\"}],\"max_tokens\":800%s}",
                  user, search);
    free(user);

    int64_t t0 = esp_timer_get_time();
    int status = http_post(QWEN_BASE_URL "/chat/completions", QWEN_API_KEY, "application/json",
                           (const uint8_t *)body, (size_t)n, (uint8_t *)resp, 32768, NULL, 60000);
    free(body);
    applog_log("chat http=%d %lldms", status,
               (long long)((esp_timer_get_time() - t0) / 1000));
    if (status <= 0) {
        applog_commit();
    }

    if (status != 200) {
        ESP_LOGE(TAG, "chat HTTP %d: %s", status, resp);
        free(resp);
        return ESP_FAIL;
    }

    esp_err_t err = ESP_FAIL;
    cJSON *root = cJSON_Parse(resp);
    if (root != NULL) {
        cJSON *choices = cJSON_GetObjectItemCaseSensitive(root, "choices");
        cJSON *first = cJSON_GetArrayItem(choices, 0);
        cJSON *message = cJSON_GetObjectItemCaseSensitive(first, "message");
        cJSON *content = cJSON_GetObjectItemCaseSensitive(message, "content");
        if (cJSON_IsString(content) && content->valuestring != NULL) {
            utf8_copy(out_text, out_len, content->valuestring);
            err = ESP_OK;
        }
        cJSON_Delete(root);
    }
    free(resp);

    if (err == ESP_OK) {
        hist_make_room();
        hist_push('u', user_text);
        hist_push('a', out_text);
    }
    return err;
}

esp_err_t qwen_tts(const char *text, uint8_t *out_pcm, size_t out_max, size_t *out_len)
{
    if (text == NULL || out_pcm == NULL || out_max == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    char *esc = json_escape(text);
    if (esc == NULL) {
        return ESP_ERR_NO_MEM;
    }
    size_t cap = strlen(esc) + 320;
    char *body = malloc(cap);
    if (body == NULL) {
        free(esc);
        return ESP_ERR_NO_MEM;
    }
    int n = snprintf(body, cap,
                     "{\"model\":\"%s\",\"voice\":\"%s\",\"input\":\"%s\","
                     "\"response_format\":\"pcm\",\"sample_rate\":%d}",
                     TTS_MODEL, TTS_VOICE, esc, TTS_SAMPLE_RATE);
    free(esc);

    size_t got = 0;
    int64_t t0 = esp_timer_get_time();
    int status = http_post(AUDIO_BASE_URL "/audio/speech", SILICONFLOW_API_KEY,
                           "application/json", (const uint8_t *)body, (size_t)n, out_pcm, out_max,
                           &got, 60000);
    free(body);
    applog_log("tts http=%d %lldms", status,
               (long long)((esp_timer_get_time() - t0) / 1000));
    if (status <= 0) {
        applog_commit();
    }

    if (status != 200) {
        ESP_LOGE(TAG, "tts HTTP %d", status);
        return ESP_FAIL;
    }
    if (out_len) {
        *out_len = got;
    }
    return ESP_OK;
}
