#pragma once

#include <stdint.h>

#include "esp_err.h"

/* RGB565 colors */
#define LCD_BLACK  0x0000
#define LCD_WHITE  0xFFFF
#define LCD_GREEN  0x07E0
#define LCD_RED    0xF800
#define LCD_YELLOW 0xFFE0
#define LCD_CYAN   0x07FF
#define LCD_GRAY   0x8410
#define LCD_BLUE   0x001F

/* Icon indices (bitmaps generated in icons.h). */
typedef enum {
    DISP_ICON_NONE = 0,
    DISP_ICON_WIFI = 1,
    DISP_ICON_READY = 2,
    DISP_ICON_MIC = 3,
    DISP_ICON_THINK = 4,
    DISP_ICON_SPEAK = 5,
    DISP_ICON_ERROR = 6,
    DISP_ICON_WAIT = 7,
    DISP_ICON_BOOT = 8,
} disp_icon_t;

/** Init SPI bus, ST7789P panel, backlight and the PSRAM framebuffer. */
esp_err_t display_init(void);

/** Render an icon + Chinese status line + wrapped body text (UTF-8), then flush. */
void display_show(disp_icon_t icon, const char *status, const char *text);

/** Scroll the current body text by delta_lines (positive = show later lines). */
void display_scroll(int delta_lines);

/** Recording UI: animated level bar (level 0..10), icon flashes, shows seconds. */
void display_record_level(int level, int secs);
