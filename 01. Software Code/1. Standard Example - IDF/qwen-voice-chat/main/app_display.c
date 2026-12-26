#include "app_display.h"

#include <string.h>

#include "app_config.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "touch.h"

extern const lv_font_t font_gb2312_20;

static const char *TAG = "display";

static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_lvgl_mutex;
static lv_disp_drv_t s_disp_drv;
static volatile bool s_disp_ready;

#define LV_BUF_LINES 40
static lv_disp_draw_buf_t s_draw_buf;
static lv_color_t *s_buf1;
static lv_color_t *s_buf2;

static lv_obj_t *s_icon;
static lv_obj_t *s_status;
static lv_obj_t *s_level_bar;
static lv_obj_t *s_body_cont;
static lv_obj_t *s_body;

#define LV_LOCK() xSemaphoreTakeRecursive(s_lvgl_mutex, portMAX_DELAY)
#define LV_UNLOCK() xSemaphoreGiveRecursive(s_lvgl_mutex)

static const char *icon_symbol(disp_icon_t icon)
{
    switch (icon) {
        case DISP_ICON_WIFI: return LV_SYMBOL_WIFI;
        case DISP_ICON_READY: return LV_SYMBOL_OK;
        case DISP_ICON_MIC: return LV_SYMBOL_AUDIO;
        case DISP_ICON_THINK: return LV_SYMBOL_REFRESH;
        case DISP_ICON_SPEAK: return LV_SYMBOL_VOLUME_MAX;
        case DISP_ICON_ERROR: return LV_SYMBOL_WARNING;
        case DISP_ICON_WAIT: return LV_SYMBOL_REFRESH;
        case DISP_ICON_BOOT: return LV_SYMBOL_POWER;
        default: return "";
    }
}

static bool on_color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *edata,
                          void *user_ctx)
{
    (void)io;
    (void)edata;
    (void)user_ctx;
    if (s_disp_ready) {
        lv_disp_flush_ready(&s_disp_drv);
    }
    return false;
}

static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p)
{
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_panel, area->x1, area->y1, area->x2 + 1,
                                              area->y2 + 1, color_p);
    if (err != ESP_OK) {
        lv_disp_flush_ready(drv); /* no async completion will arrive */
    }
}

static void indev_read_cb(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    int x = 0;
    int y = 0;
    if (touch_read_cached(&x, &y)) {
        data->point.x = (lv_coord_t)x;
        data->point.y = (lv_coord_t)y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static void lvgl_task(void *arg)
{
    (void)arg;
    while (true) {
        lv_tick_inc(5);
        LV_LOCK();
        lv_timer_handler();
        LV_UNLOCK();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

static void ui_build(void)
{
    lv_obj_t *scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_text_font(scr, &font_gb2312_20, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    s_icon = lv_label_create(scr);
    lv_obj_set_style_text_font(s_icon, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_icon, lv_color_hex(0x00FFFF), 0);
    lv_label_set_text(s_icon, "");
    lv_obj_align(s_icon, LV_ALIGN_TOP_LEFT, 6, 4);

    s_status = lv_label_create(scr);
    lv_obj_set_style_text_font(s_status, &font_gb2312_20, 0);
    lv_obj_set_style_text_color(s_status, lv_color_hex(0x4FE0), 0);
    lv_label_set_text(s_status, "");
    lv_obj_align(s_status, LV_ALIGN_TOP_LEFT, 36, 2);

    s_level_bar = lv_bar_create(scr);
    lv_obj_set_size(s_level_bar, 224, 8);
    lv_obj_align(s_level_bar, LV_ALIGN_TOP_MID, 0, 26);
    lv_bar_set_range(s_level_bar, 0, 100);
    lv_bar_set_value(s_level_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_level_bar, lv_color_hex(0x303030), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_level_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_level_bar, lv_color_hex(0x00FF00), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s_level_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_add_flag(s_level_bar, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *line = lv_obj_create(scr);
    lv_obj_set_size(line, 232, 2);
    lv_obj_align(line, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_set_style_bg_color(line, lv_color_hex(0x606060), 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(line, 0, 0);
    lv_obj_set_style_radius(line, 0, 0);
    lv_obj_clear_flag(line, LV_OBJ_FLAG_SCROLLABLE);

    s_body_cont = lv_obj_create(scr);
    lv_obj_set_size(s_body_cont, 240, LCD_V_RES - 42);
    lv_obj_align(s_body_cont, LV_ALIGN_TOP_MID, 0, 42);
    lv_obj_set_style_bg_opa(s_body_cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_body_cont, 0, 0);
    lv_obj_set_style_radius(s_body_cont, 0, 0);
    lv_obj_set_style_pad_all(s_body_cont, 4, 0);
    lv_obj_set_scroll_dir(s_body_cont, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_body_cont, LV_SCROLLBAR_MODE_AUTO);

    s_body = lv_label_create(s_body_cont);
    lv_obj_set_width(s_body, 228);
    lv_label_set_long_mode(s_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(s_body, &font_gb2312_20, 0);
    lv_obj_set_style_text_line_space(s_body, 8, 0);
    lv_obj_set_style_text_color(s_body, lv_color_hex(0xC5AE8C), 0);
    lv_label_set_text(s_body, "");
    lv_obj_align(s_body, LV_ALIGN_TOP_LEFT, 0, 0);
}

esp_err_t display_init(void)
{
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_LCD_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_H_RES * LCD_V_RES * 2 + 64,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO), TAG,
                        "spi_bus_initialize");

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_LCD_DC,
        .cs_gpio_num = PIN_LCD_CS,
        .pclk_hz = 80 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
    };
    ESP_RETURN_ON_ERROR(
        esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &s_io), TAG,
        "panel_io");

    esp_lcd_panel_io_callbacks_t cbs = {.on_color_trans_done = on_color_done};
    esp_lcd_panel_io_register_event_callbacks(s_io, &cbs, NULL);

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 16,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(s_io, &panel_cfg, &s_panel), TAG, "st7789");
    esp_lcd_panel_reset(s_panel);
    esp_lcd_panel_init(s_panel);
    esp_lcd_panel_invert_color(s_panel, true);
    esp_lcd_panel_disp_on_off(s_panel, true);

    gpio_config_t bl = {
        .pin_bit_mask = 1ULL << PIN_LCD_BL,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&bl), TAG, "backlight");
    gpio_set_level(PIN_LCD_BL, 1);

    s_lvgl_mutex = xSemaphoreCreateRecursiveMutex();
    ESP_RETURN_ON_FALSE(s_lvgl_mutex != NULL, ESP_ERR_NO_MEM, TAG, "mutex");

    size_t buf_bytes = (size_t)LCD_H_RES * LV_BUF_LINES * sizeof(lv_color_t);
    s_buf1 = heap_caps_malloc(buf_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    s_buf2 = heap_caps_malloc(buf_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    bool internal = (s_buf1 != NULL && s_buf2 != NULL);
    if (!internal) {
        if (s_buf1) {
            heap_caps_free(s_buf1);
            s_buf1 = NULL;
        }
        if (s_buf2) {
            heap_caps_free(s_buf2);
            s_buf2 = NULL;
        }
        s_buf1 = heap_caps_malloc(buf_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s_buf2 = heap_caps_malloc(buf_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    ESP_RETURN_ON_FALSE(s_buf1 != NULL && s_buf2 != NULL, ESP_ERR_NO_MEM, TAG, "draw buffer");

    lv_init();
    lv_disp_draw_buf_init(&s_draw_buf, s_buf1, s_buf2, LCD_H_RES * LV_BUF_LINES);
    ESP_LOGI(TAG, "drawbuf %s %d lines x2 (%uKB), spi 80MHz",
             internal ? "internal-DMA" : "PSRAM", LV_BUF_LINES,
             (unsigned)(buf_bytes * 2 / 1024));

    lv_disp_drv_init(&s_disp_drv);
    s_disp_drv.hor_res = LCD_H_RES;
    s_disp_drv.ver_res = LCD_V_RES;
    s_disp_drv.flush_cb = flush_cb;
    s_disp_drv.draw_buf = &s_draw_buf;
    s_disp_drv.full_refresh = 0;
    lv_disp_drv_register(&s_disp_drv);
    s_disp_ready = true;

    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = indev_read_cb;
    lv_indev_drv_register(&indev_drv);

    LV_LOCK();
    ui_build();
    LV_UNLOCK();

    xTaskCreate(lvgl_task, "lvgl", 6144, NULL, 4, NULL);

    ESP_LOGI(TAG, "LVGL %dx%d ready", LCD_H_RES, LCD_V_RES);
    return ESP_OK;
}

void display_show(disp_icon_t icon, const char *status, const char *text)
{
    if (s_lvgl_mutex == NULL) {
        return;
    }
    LV_LOCK();
    lv_obj_add_flag(s_level_bar, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_icon, icon_symbol(icon));
    lv_label_set_text(s_status, status ? status : "");
    lv_label_set_text(s_body, text ? text : "");
    lv_obj_scroll_to_y(s_body_cont, 0, LV_ANIM_OFF);
    LV_UNLOCK();
}

void display_record_level(int level, int secs)
{
    if (s_lvgl_mutex == NULL) {
        return;
    }
    if (level < 0) {
        level = 0;
    }
    if (level > 10) {
        level = 10;
    }
    LV_LOCK();
    lv_label_set_text(s_icon, (level >= 2) ? LV_SYMBOL_AUDIO : "");
    lv_label_set_text(s_status, "请说话");
    char buf[24];
    snprintf(buf, sizeof(buf), "%d 秒", secs);
    lv_label_set_text(s_body, buf);
    lv_obj_scroll_to_y(s_body_cont, 0, LV_ANIM_OFF);
    lv_obj_clear_flag(s_level_bar, LV_OBJ_FLAG_HIDDEN);
    lv_bar_set_value(s_level_bar, level * 10, LV_ANIM_OFF);
    LV_UNLOCK();
}

void display_scroll(int delta_lines)
{
    (void)delta_lines; /* LVGL scrolls the body container via touch (indev). */
}
