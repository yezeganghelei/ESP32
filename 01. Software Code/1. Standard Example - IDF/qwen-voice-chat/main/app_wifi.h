#pragma once

#include "esp_err.h"

/**
 * Bring up Wi-Fi:
 * - If NVS has saved credentials, connect as STA (returns ESP_OK on success).
 * - Otherwise (or on failure), start a SoftAP + web config portal
 *   (SSID "QwenVoice-XXXX", open http://192.168.4.1) and block; saving
 *   credentials restarts the device.
 */
esp_err_t app_wifi_start(void);

/** Erase saved Wi-Fi credentials (next boot enters the config portal). */
esp_err_t app_wifi_forget(void);
