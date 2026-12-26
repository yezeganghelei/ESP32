#include "pmic_axp2101.h"

#include "app_config.h"
#include "esp_log.h"

static const char *TAG = "axp2101";

esp_err_t pmic_axp2101_probe(i2c_master_bus_handle_t bus)
{
    if (bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXP2101_ADDR,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "add device failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t reg = 0x03; /* chip id */
    uint8_t id = 0;
    err = i2c_master_transmit_receive(dev, &reg, 1, &id, 1, 100);
    i2c_master_bus_rm_device(dev);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "chip id read failed: %s (PMIC may be absent)", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "AXP2101 chip id = 0x%02X (expected 0x4A)", id);

    /*
     * NOTE: audio rails (ALDO/BLDO/DLDO) are intentionally left untouched here.
     * On Waveshare boards they are usually enabled by the vendor boot/demo code
     * or by PMIC defaults. If you hear no sound, enable the rails that feed the
     * ES8311/ES7210/PA after checking the schematic. Do NOT set a 1.8V rail to
     * 3.3V - it can damage the codec.
     */
    return ESP_OK;
}
