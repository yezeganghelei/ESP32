#include "app_wifi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_display.h"
#include "applog.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "wifi";
#define NVS_NS "wificfg"
#define WIFI_GOT_IP_BIT BIT0
#define MAX_APS 20

typedef struct {
    char ssid[33];
    int8_t rssi;
    uint8_t auth;
} ap_rec_t;

static EventGroupHandle_t s_ev;
static bool s_wifi_inited;
static bool s_sta_netif;
static bool s_ap_netif;
static volatile bool s_allow_connect;
static httpd_handle_t s_portal;

static ap_rec_t s_aps[MAX_APS];
static int s_nap;

static void evt_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_allow_connect) {
            esp_wifi_connect();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *e = (wifi_event_sta_disconnected_t *)data;
        applog_log("wifi disc reason=%d", e ? e->reason : -1);
        if (s_ev) {
            xEventGroupClearBits(s_ev, WIFI_GOT_IP_BIT);
        }
        if (s_allow_connect) {
            esp_wifi_connect();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        if (s_ev) {
            xEventGroupSetBits(s_ev, WIFI_GOT_IP_BIT);
        }
    }
}

static bool load_creds(char *ssid, size_t sl, char *pass, size_t pl)
{
    nvs_handle_t h;
    ssid[0] = '\0';
    pass[0] = '\0';
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    size_t l = sl;
    esp_err_t e = nvs_get_str(h, "ssid", ssid, &l);
    if (e == ESP_OK) {
        l = pl;
        if (nvs_get_str(h, "pass", pass, &l) != ESP_OK) {
            pass[0] = '\0';
        }
    }
    nvs_close(h);
    return ssid[0] != '\0';
}

static void save_creds(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_str(h, "ssid", ssid);
    nvs_set_str(h, "pass", pass);
    nvs_commit(h);
    nvs_close(h);
    applog_log("wifi creds saved ssid=%s", ssid);
}

esp_err_t app_wifi_forget(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return ESP_FAIL;
    }
    nvs_erase_all(h);
    nvs_commit(h);
    nvs_close(h);
    return ESP_OK;
}

static void url_decode(char *s)
{
    char *o = s;
    for (char *p = s; *p; p++) {
        if (*p == '+') {
            *o++ = ' ';
        } else if (*p == '%' && p[1] && p[2]) {
            int hi = p[1] >= 'a' ? p[1] - 'a' + 10 : (p[1] >= 'A' ? p[1] - 'A' + 10 : p[1] - '0');
            int lo = p[2] >= 'a' ? p[2] - 'a' + 10 : (p[2] >= 'A' ? p[2] - 'A' + 10 : p[2] - '0');
            *o++ = (char)((hi << 4) | lo);
            p += 2;
        } else {
            *o++ = *p;
        }
    }
    *o = '\0';
}

static void html_escape(const char *in, char *out, size_t out_len)
{
    size_t o = 0;
    for (const char *p = in; *p && o + 7 < out_len; p++) {
        switch (*p) {
            case '&': memcpy(out + o, "&amp;", 5); o += 5; break;
            case '<': memcpy(out + o, "&lt;", 4); o += 4; break;
            case '>': memcpy(out + o, "&gt;", 4); o += 4; break;
            case '"': memcpy(out + o, "&quot;", 6); o += 6; break;
            case '\'': memcpy(out + o, "&#39;", 5); o += 5; break;
            default: out[o++] = *p; break;
        }
    }
    out[o] = '\0';
}

static int rssi_to_bars(int8_t rssi)
{
    if (rssi >= -55) return 4;
    if (rssi >= -67) return 3;
    if (rssi >= -78) return 2;
    return 1;
}

static int cmp_rssi(const void *a, const void *b)
{
    return ((const ap_rec_t *)b)->rssi - ((const ap_rec_t *)a)->rssi;
}

static int scan_aps(void)
{
    wifi_scan_config_t sc = {0};
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) {
        return 0;
    }
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    if (n == 0) {
        return 0;
    }
    wifi_ap_record_t *recs = calloc(n, sizeof(wifi_ap_record_t));
    if (recs == NULL) {
        return 0;
    }
    esp_wifi_scan_get_ap_records(&n, recs);
    int k = 0;
    for (int i = 0; i < n && k < MAX_APS; i++) {
        if (recs[i].ssid[0] == '\0') {
            continue;
        }
        bool dup = false;
        for (int j = 0; j < k; j++) {
            if (strcmp(s_aps[j].ssid, (char *)recs[i].ssid) == 0) {
                if (recs[i].rssi > s_aps[j].rssi) {
                    s_aps[j].rssi = recs[i].rssi;
                }
                dup = true;
                break;
            }
        }
        if (dup) {
            continue;
        }
        strncpy(s_aps[k].ssid, (char *)recs[i].ssid, sizeof(s_aps[k].ssid) - 1);
        s_aps[k].ssid[sizeof(s_aps[k].ssid) - 1] = '\0';
        s_aps[k].rssi = recs[i].rssi;
        s_aps[k].auth = recs[i].authmode;
        k++;
    }
    free(recs);
    qsort(s_aps, k, sizeof(ap_rec_t), cmp_rssi);
    return k;
}

static const char *DONE_HTML =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content=\"width=device-width,initial-scale=1\"></head>"
    "<body style=\"font-family:sans-serif;max-width:420px;margin:24px auto;padding:0 16px\">"
    "<h2>已保存</h2><p>正在重启并连接该 Wi-Fi，请稍候…</p></body></html>";

static esp_err_t root_get(httpd_req_t *req)
{
    static char html[6144];
    int off = 0;
    off += snprintf(html + off, sizeof(html) - off,
                    "<!doctype html><html><head><meta charset=utf-8>"
                    "<meta name=viewport content=\"width=device-width,initial-scale=1\">"
                    "<title>连接 Wi-Fi</title></head>"
                    "<body style=\"font-family:sans-serif;max-width:440px;margin:20px auto;padding:0 16px;color:#222\">"
                    "<h2>连接 Wi-Fi</h2><p>选择扫描到的 <b>2.4GHz</b> Wi-Fi，或手动输入</p>"
                    "<form method=POST action=/save>"
                    "<label>扫描到的 Wi-Fi（%d 个）</label><br>"
                    "<select name=ssid style=\"width:100%%;padding:10px;margin:6px 0;box-sizing:border-box\">",
                    s_nap);
    if (s_nap == 0) {
        off += snprintf(html + off, sizeof(html) - off,
                        "<option value=\"\">（未扫描到，请手动输入）</option>");
    }
    for (int i = 0; i < s_nap; i++) {
        char esc[96];
        html_escape(s_aps[i].ssid, esc, sizeof(esc));
        off += snprintf(html + off, sizeof(html) - off,
                        "<option value=\"%s\">%s  (%d dBm%s)</option>", esc, esc, s_aps[i].rssi,
                        s_aps[i].auth == WIFI_AUTH_OPEN ? " ·开放" : "");
        if (off >= (int)sizeof(html) - 1) {
            break;
        }
    }
    off += snprintf(html + off, sizeof(html) - off,
                    "</select><br>"
                    "<label>或手动输入名称</label><br>"
                    "<input name=ssid_manual placeholder=\"留空则用上面的选择\" "
                    "style=\"width:100%%;padding:10px;margin:6px 0;box-sizing:border-box\"><br>"
                    "<label>密码</label><br>"
                    "<input name=pass type=password style=\"width:100%%;padding:10px;margin:6px 0;box-sizing:border-box\"><br><br>"
                    "<button style=\"padding:12px 20px;font-size:16px\">保存并连接</button>"
                    "</form></body></html>");
    if (off > (int)sizeof(html) - 1) {
        off = sizeof(html) - 1;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, html, off);
}

static esp_err_t save_post(httpd_req_t *req)
{
    char buf[768];
    int total = req->content_len;
    if (total > (int)sizeof(buf) - 1) {
        total = sizeof(buf) - 1;
    }
    int got = 0;
    while (got < total) {
        int r = httpd_req_recv(req, buf + got, total - got);
        if (r <= 0) {
            break;
        }
        got += r;
    }
    buf[got] = '\0';

    char ssid[33] = {0};
    char manual[33] = {0};
    char pass[65] = {0};
    char *save = NULL;
    for (char *t = strtok_r(buf, "&", &save); t; t = strtok_r(NULL, "&", &save)) {
        char *eq = strchr(t, '=');
        if (!eq) {
            continue;
        }
        *eq = '\0';
        char *v = eq + 1;
        url_decode(v);
        if (strcmp(t, "ssid") == 0) {
            strncpy(ssid, v, sizeof(ssid) - 1);
        } else if (strcmp(t, "ssid_manual") == 0) {
            strncpy(manual, v, sizeof(manual) - 1);
        } else if (strcmp(t, "pass") == 0) {
            strncpy(pass, v, sizeof(pass) - 1);
        }
    }
    if (manual[0]) {
        strncpy(ssid, manual, sizeof(ssid) - 1);
    }

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_send(req, DONE_HTML, strlen(DONE_HTML));

    if (ssid[0]) {
        save_creds(ssid, pass);
    }
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
    return ESP_OK;
}

static esp_err_t reset_get(httpd_req_t *req)
{
    app_wifi_forget();
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_send(req, DONE_HTML, strlen(DONE_HTML));
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return ESP_OK;
}

static void start_portal(void)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char ap_ssid[32];
    snprintf(ap_ssid, sizeof(ap_ssid), "QwenVoice-%02X%02X", mac[4], mac[5]);

    if (!s_ap_netif) {
        esp_netif_create_default_wifi_ap();
        s_ap_netif = true;
    }
    if (!s_sta_netif) {
        esp_netif_create_default_wifi_sta(); /* needed for scanning in APSTA */
        s_sta_netif = true;
    }
    esp_wifi_stop();
    wifi_config_t ap = {0};
    strncpy((char *)ap.ap.ssid, ap_ssid, sizeof(ap.ap.ssid) - 1);
    ap.ap.ssid_len = strlen(ap_ssid);
    ap.ap.channel = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    strncpy((char *)ap.ap.password, "12345678", sizeof(ap.ap.password) - 1);
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &ap);
    s_allow_connect = false; /* do not auto-connect the STA while in portal */
    esp_wifi_start();

    /* Scan once now (no client connected yet) and cache the AP list. */
    s_nap = scan_aps();

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    if (httpd_start(&s_portal, &cfg) == ESP_OK) {
        httpd_uri_t u_root = {.uri = "/", .method = HTTP_GET, .handler = root_get};
        httpd_uri_t u_save = {.uri = "/save", .method = HTTP_POST, .handler = save_post};
        httpd_uri_t u_reset = {.uri = "/reset", .method = HTTP_GET, .handler = reset_get};
        httpd_register_uri_handler(s_portal, &u_root);
        httpd_register_uri_handler(s_portal, &u_save);
        httpd_register_uri_handler(s_portal, &u_reset);
    }

    char body[128];
    snprintf(body, sizeof(body), "热点 %s\n密码 12345678\n打开 192.168.4.1", ap_ssid);
    display_show(DISP_ICON_WIFI, "配网模式", body);
    applog_log("portal AP=%s http://192.168.4.1 aps=%d", ap_ssid, s_nap);
    ESP_LOGW(TAG, "config portal: AP=%s http://192.168.4.1 (%d APs)", ap_ssid, s_nap);
}

esp_err_t app_wifi_start(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    esp_netif_init();
    esp_event_loop_create_default();

    if (!s_wifi_inited) {
        wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
        esp_wifi_init(&ic);
        s_wifi_inited = true;
    }
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &evt_handler, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &evt_handler, NULL);

    char ssid[33];
    char pass[65];
    if (load_creds(ssid, sizeof(ssid), pass, sizeof(pass))) {
        if (!s_sta_netif) {
            esp_netif_create_default_wifi_sta();
            s_sta_netif = true;
        }
        s_ev = xEventGroupCreate();
        wifi_config_t wc = {0};
        strncpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid) - 1);
        strncpy((char *)wc.sta.password, pass, sizeof(wc.sta.password) - 1);
        wc.sta.threshold.authmode = WIFI_AUTH_OPEN;
        esp_wifi_set_mode(WIFI_MODE_STA);
        esp_wifi_set_config(WIFI_IF_STA, &wc);
        s_allow_connect = true;
        esp_wifi_start();
        EventBits_t bits = xEventGroupWaitBits(s_ev, WIFI_GOT_IP_BIT, pdFALSE, pdFALSE,
                                               pdMS_TO_TICKS(20000));
        if (bits & WIFI_GOT_IP_BIT) {
            esp_wifi_set_ps(WIFI_PS_NONE);
            applog_log("wifi ok ssid=%s", ssid);
            return ESP_OK;
        }
        s_allow_connect = false;
        applog_log("wifi connect failed ssid=%s -> portal", ssid);
    }

    start_portal();
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    return ESP_FAIL;
}
