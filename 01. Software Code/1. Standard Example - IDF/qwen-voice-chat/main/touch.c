#include "touch.h"

#include "app_audio.h"
#include "app_config.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "touch";

static i2c_master_dev_handle_t s_dev;
static volatile int s_cx;
static volatile int s_cy;
static volatile bool s_pressed;

static void touch_poll_task(void *arg);

static esp_err_t touch_read(uint8_t reg, uint8_t *buf, int len)
{
    if (s_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, 100);
}

esp_err_t touch_init(void)
{
    gpio_config_t rst = {
        .pin_bit_mask = 1ULL << PIN_TOUCH_RST,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&rst);
    gpio_set_level(PIN_TOUCH_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_TOUCH_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(60));

    i2c_master_bus_handle_t bus = audio_get_i2c_bus();
    if (bus == NULL) {
        ESP_LOGE(TAG, "no i2c bus");
        return ESP_ERR_INVALID_STATE;
    }
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CST816D_ADDR,
        .scl_speed_hz = 100000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "add device failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "CST816D ready @0x%02X", CST816D_ADDR);
    xTaskCreate(touch_poll_task, "touch", 3072, NULL, 4, NULL);
    return ESP_OK;
}

bool touch_read_point(int *x, int *y)
{
    uint8_t fingers = 0;
    if (touch_read(0x02, &fingers, 1) != ESP_OK || fingers == 0) {
        return false;
    }
    uint8_t d[4];
    if (touch_read(0x03, d, 4) != ESP_OK) {
        return false;
    }
    int px = ((d[0] & 0x0F) << 8) | d[1];
    int py = ((d[2] & 0x0F) << 8) | d[3];
    if (x) {
        *x = px;
    }
    if (y) {
        *y = py;
    }
    return true;
}

static void touch_poll_task(void *arg)
{
    (void)arg;
    while (true) {
        int x = 0;
        int y = 0;
        bool p = touch_read_point(&x, &y);
        s_pressed = p;
        if (p) {
            s_cx = x;
            s_cy = y;
        }
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

bool touch_read_cached(int *x, int *y)
{
    if (x) {
        *x = s_cx;
    }
    if (y) {
        *y = s_cy;
    }
    return s_pressed;
}

int touch_poll_swipe(void)
{
    static int touching = 0;
    static int start_y = 0;
    static int last_y = 0;

    uint8_t fingers = 0;
    if (touch_read(0x02, &fingers, 1) != ESP_OK) {
        touching = 0;
        return 0;
    }

    if (fingers > 0) {
        uint8_t d[4];
        if (touch_read(0x03, d, 4) == ESP_OK) {
            int y = ((d[2] & 0x0F) << 8) | d[3];
            if (!touching) {
                touching = 1;
                start_y = y;
            }
            last_y = y;
        }
        return 0;
    }

    if (touching) {
        touching = 0;
        int dy = last_y - start_y;
        if (dy <= -40) {
            return 1; /* finger up -> show later lines */
        }
        if (dy >= 40) {
            return -1; /* finger down -> show earlier lines */
        }
    }
    return 0;
}
