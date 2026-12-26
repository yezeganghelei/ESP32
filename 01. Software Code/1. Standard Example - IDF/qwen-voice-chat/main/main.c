#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app_audio.h"
#include "app_config.h"
#include "app_display.h"
#include "app_webserver.h"
#include "app_wifi.h"
#include "applog.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "qwen_client.h"
#include "touch.h"
#include "wifi_http.h"

static const char *TAG = "voice";

#define MAX_RECORD_BYTES (MIC_SAMPLE_RATE * 2 * MAX_RECORD_SECONDS)
#define MIN_RECORD_BYTES (MIC_SAMPLE_RATE / 2) /* ~0.25 s */
#define TTS_MAX_BYTES    (4 * 1024 * 1024)
#define TEXT_MAX         6144

static uint8_t *g_pcm;
static uint8_t *g_tts;
static char *g_text;
static char *g_reply;

static volatile bool s_lcd_ok;
static volatile bool s_audio_ok;

static void heartbeat_task(void *arg)
{
    (void)arg;
    while (true) {
        ESP_LOGI(TAG, "alive lcd=%d audio=%d heap=%u psram_free=%u", s_lcd_ok, s_audio_ok,
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

static void button_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_BOOT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
}

static bool button_pressed(void)
{
    return gpio_get_level(PIN_BOOT) == 0;
}

static void wifi_log_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)data;
        applog_log("wifi disc reason=%d", ev ? ev->reason : -1);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        applog_log("wifi ip " IPSTR, IP2STR(&ev->ip_info.ip));
    }
}

static void wait_for_time(int timeout_s)
{
    for (int i = 0; i < timeout_s * 10; i++) {
        if (time(NULL) > 1700000000) {
            ESP_LOGI(TAG, "system time synced");
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    ESP_LOGW(TAG, "SNTP time not available; TLS may fail");
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void write_wav_header(uint8_t *buf, uint32_t data_len)
{
    memcpy(buf, "RIFF", 4);
    put32(buf + 4, 36 + data_len);
    memcpy(buf + 8, "WAVE", 4);
    memcpy(buf + 12, "fmt ", 4);
    put32(buf + 16, 16);
    put16(buf + 20, 1);              /* PCM */
    put16(buf + 22, 1);              /* mono */
    put32(buf + 24, MIC_SAMPLE_RATE);
    put32(buf + 28, MIC_SAMPLE_RATE * 2);
    put16(buf + 32, 2);              /* block align */
    put16(buf + 34, 16);             /* bits per sample */
    memcpy(buf + 36, "data", 4);
    put32(buf + 40, data_len);
}

static size_t record_until_release(uint8_t *pcm, size_t max_bytes)
{
    size_t off = 0;
    if (audio_mic_open() != ESP_OK) {
        ESP_LOGE(TAG, "mic open failed");
        return 0;
    }
    int64_t start = esp_timer_get_time();
    int max_peak = 0;
    while (button_pressed() && off + MIC_CHUNK_BYTES <= max_bytes) {
        int n = audio_mic_read(pcm + off, MIC_CHUNK_BYTES);
        if (n <= 0) {
            continue;
        }
        const int16_t *s = (const int16_t *)(pcm + off);
        int peak = 0;
        for (int i = 0; i < n / 2; i++) {
            int v = s[i];
            if (v < 0) {
                v = -v;
            }
            if (v > peak) {
                peak = v;
            }
        }
        off += (size_t)n;
        if (peak > max_peak) {
            max_peak = peak;
        }
        static const int th[10] = {100, 300, 700, 1200, 2000, 3200, 5000, 8000, 12000, 18000};
        int level = 0;
        for (int i = 0; i < 10; i++) {
            if (peak >= th[i]) {
                level = i + 1;
            }
        }
        int secs = (int)((esp_timer_get_time() - start) / 1000000);
        display_record_level(level, secs);
    }
    audio_mic_close();
    applog_log("record %u bytes peak=%d", (unsigned)off, max_peak);
    return off;
}

void app_main(void)
{
    applog_init();
    bool lcd_ok = display_init() == ESP_OK;
    s_lcd_ok = lcd_ok;
    display_show(DISP_ICON_BOOT, "启动中", lcd_ok ? "屏幕正常" : "屏幕初始化失败");

    s_audio_ok = audio_init() == ESP_OK;
    if (!s_audio_ok) {
        ESP_LOGE(TAG, "audio init failed");
        display_show(DISP_ICON_ERROR, "音频错误", "检查 I2S/I2C 与电源");
    }

    touch_init(); /* touch swipe to scroll long replies */

    button_init();

    g_pcm = heap_caps_malloc(MAX_RECORD_BYTES + 44, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    g_tts = heap_caps_malloc(TTS_MAX_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    g_text = malloc(TEXT_MAX);
    g_reply = malloc(TEXT_MAX);
    if (g_pcm == NULL || g_tts == NULL || g_text == NULL || g_reply == NULL) {
        ESP_LOGE(TAG, "out of memory (need PSRAM)");
        display_show(DISP_ICON_ERROR, "内存不足", "PSRAM 分配失败");
        return;
    }

    xTaskCreate(heartbeat_task, "hb", 3072, NULL, 3, NULL);

    display_show(DISP_ICON_WIFI, "联网中", "正在连接 Wi-Fi…");
    esp_err_t wifi = app_wifi_start();
    applog_log("wifi %s", wifi == ESP_OK ? "ok" : "fail");
    esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &wifi_log_handler, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_log_handler, NULL);
    if (wifi != ESP_OK) {
        ESP_LOGE(TAG, "wifi connect failed (reason logged above); scanning nearby APs");
        display_show(DISP_ICON_ERROR, "联网失败", "扫描附近热点，详见串口");
        wifi_scan_log();
        display_show(DISP_ICON_ERROR, "联网失败", "检查 2.4G 名称与密码");
    } else {
        webserver_start();
        time_sync("UTC0");
        wait_for_time(10);
#if CHAT_SELF_TEST
        {
            char probe[256] = {0};
            display_show(DISP_ICON_WAIT, "自检中", "检查对话接口…");
            if (qwen_chat("用一句话回答：深圳宝安区现在的天气怎么样？", probe, sizeof(probe)) == ESP_OK) {
                ESP_LOGI(TAG, "search self-test OK: %s", probe);
            } else {
                ESP_LOGE(TAG, "search self-test FAILED (HTTP %d)", qwen_last_http_status());
            }
        }
#endif
        display_show(DISP_ICON_READY, "就绪", "按住 BOOT 说话");
    }

    while (true) {
        if (wifi != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        if (!button_pressed()) {
#if !USE_LVGL
            int swipe = touch_poll_swipe();
            if (swipe != 0) {
                ESP_LOGI(TAG, "touch swipe %+d", swipe);
                display_scroll(swipe * 3);
            }
#endif
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(30)); /* debounce */
        if (!button_pressed()) {
            continue;
        }

        int64_t t_turn = esp_timer_get_time();
        size_t pcm_len = record_until_release(g_pcm + 44, MAX_RECORD_BYTES);
        applog_log("turn record %lldms bytes=%u",
                   (long long)((esp_timer_get_time() - t_turn) / 1000), (unsigned)pcm_len);
        if (pcm_len < MIN_RECORD_BYTES) {
            display_show(DISP_ICON_ERROR, "录音太短", "按住久一点再说");
        } else {
            write_wav_header(g_pcm, (uint32_t)pcm_len);
            display_show(DISP_ICON_WAIT, "识别中", "上传语音…");
            int64_t t_stt0 = esp_timer_get_time();
            esp_err_t stt_err = qwen_transcribe(g_pcm, pcm_len + 44, g_text, TEXT_MAX);
            applog_log("turn stt %lldms http=%d",
                       (long long)((esp_timer_get_time() - t_stt0) / 1000), qwen_last_http_status());
            if (stt_err != ESP_OK) {
                char err[24];
                snprintf(err, sizeof(err), "HTTP %d", qwen_last_http_status());
                ESP_LOGE(TAG, "STT failed: %s", err);
                display_show(DISP_ICON_ERROR, "识别失败", err);
            } else if (g_text[0] == '\0') {
                display_show(DISP_ICON_ERROR, "没听清", "靠近麦克风再说");
            } else {
                ESP_LOGI(TAG, "user: %s", g_text);
                applog_log("stt: %.80s", g_text);
                display_show(DISP_ICON_MIC, "你说", g_text);

                display_show(DISP_ICON_THINK, "思考中", "等待回复…");
                int64_t t_chat0 = esp_timer_get_time();
                esp_err_t chat_err = qwen_chat(g_text, g_reply, TEXT_MAX);
                applog_log("turn chat %lldms http=%d",
                           (long long)((esp_timer_get_time() - t_chat0) / 1000),
                           qwen_last_http_status());
                if (chat_err != ESP_OK) {
                    char err[24];
                    snprintf(err, sizeof(err), "HTTP %d", qwen_last_http_status());
                    ESP_LOGE(TAG, "chat failed: %s", err);
                    display_show(DISP_ICON_ERROR, "对话失败", err);
                } else {
                    ESP_LOGI(TAG, "assistant: %s", g_reply);
                    applog_log("chat: %.80s", g_reply);
                    display_show(DISP_ICON_SPEAK, "回答", g_reply);
#if ENABLE_TTS
                    display_show(DISP_ICON_SPEAK, "播放中", "合成语音…");
                    size_t tts_len = 0;
                    if (qwen_tts(g_reply, g_tts, TTS_MAX_BYTES, &tts_len) == ESP_OK &&
                        tts_len > 0 && audio_spk_open() == ESP_OK) {
                        size_t off = 0;
                        while (off < tts_len) {
                            size_t chunk = tts_len - off;
                            if (chunk > 4096) {
                                chunk = 4096;
                            }
                            if (audio_spk_write(g_tts + off, chunk) != ESP_OK) {
                                break;
                            }
                            off += chunk;
                        }
                        audio_spk_close();
                    } else {
                        char err[24];
                        snprintf(err, sizeof(err), "HTTP %d", qwen_last_http_status());
                        ESP_LOGE(TAG, "TTS failed: %s", err);
                        display_show(DISP_ICON_ERROR, "合成失败", err);
                    }
                    display_show(DISP_ICON_READY, "就绪", "按住 BOOT 说话");
#endif
                    applog_log("turn total %lldms",
                               (long long)((esp_timer_get_time() - t_turn) / 1000));
                }
            }
        }

        while (button_pressed()) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
