idf_component_register(
    SRCS "main.c" "app_display.c" "app_audio.c" "pmic_axp2101.c" "qwen_client.c" "touch.c" "applog.c" "app_webserver.c" "app_wifi.c" "font_gb2312_20.c"
    INCLUDE_DIRS "."
    REQUIRES driver esp_lcd spi_flash esp_http_client esp_http_server esp_wifi esp_netif esp_event
             nvs_flash mbedtls json wifi_http esp_timer esp_codec_dev lvgl
)
