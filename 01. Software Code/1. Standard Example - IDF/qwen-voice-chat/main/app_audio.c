#include "app_audio.h"

#include "app_config.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "es7210_adc.h"
#include "es8311_codec.h"
#include "pmic_axp2101.h"

static const char *TAG = "audio";

static i2c_master_bus_handle_t s_i2c_bus;
static i2s_chan_handle_t s_tx;
static i2s_chan_handle_t s_rx;
static const audio_codec_data_if_t *s_data_if;
static esp_codec_dev_handle_t s_spk;
static esp_codec_dev_handle_t s_mic;

static esp_err_t i2c_bus_init(void)
{
    i2c_master_bus_config_t cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_PORT_NUM,
        .scl_io_num = PIN_I2C_SCL,
        .sda_io_num = PIN_I2C_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    return i2c_new_master_bus(&cfg, &s_i2c_bus);
}

static esp_err_t i2s_bus_init(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_PORT_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx, &s_rx), TAG, "i2s_new_channel");

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MIC_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                        I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = PIN_I2S_MCLK,
            .bclk = PIN_I2S_BCLK,
            .ws = PIN_I2S_LRCK,
            .dout = PIN_I2S_DOUT,
            .din = PIN_I2S_DIN,
            .invert_flags = {0},
        },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std_cfg), TAG, "tx std mode");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &std_cfg), TAG, "rx std mode");
    return ESP_OK;
}

static esp_err_t codec_init(void)
{
    audio_codec_i2s_cfg_t i2s_data_cfg = {
        .port = I2S_PORT_NUM,
        .rx_handle = s_rx,
        .tx_handle = s_tx,
    };
    s_data_if = audio_codec_new_i2s_data(&i2s_data_cfg);
    ESP_RETURN_ON_FALSE(s_data_if != NULL, ESP_FAIL, TAG, "i2s data if");

    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();

    /* ES8311 = speaker DAC (+ PA enable on GPIO46). */
    audio_codec_i2c_cfg_t out_i2c = {
        .port = I2C_PORT_NUM,
        .addr = ES8311_CODEC_ADDR,
        .bus_handle = s_i2c_bus,
        .clock_speed_hz = 100000,
    };
    const audio_codec_ctrl_if_t *out_ctrl = audio_codec_new_i2c_ctrl(&out_i2c);
    ESP_RETURN_ON_FALSE(out_ctrl != NULL, ESP_FAIL, TAG, "es8311 ctrl");

    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = out_ctrl,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .pa_pin = PIN_PA_CTRL,
        .pa_reverted = false,
        .master_mode = false,
        .use_mclk = true,
    };
    const audio_codec_if_t *es8311 = es8311_codec_new(&es8311_cfg);
    ESP_RETURN_ON_FALSE(es8311 != NULL, ESP_FAIL, TAG, "es8311 new");

    esp_codec_dev_cfg_t spk_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = es8311,
        .data_if = s_data_if,
    };
    s_spk = esp_codec_dev_new(&spk_cfg);
    ESP_RETURN_ON_FALSE(s_spk != NULL, ESP_FAIL, TAG, "spk dev");
    esp_codec_dev_set_out_vol(s_spk, 100);

    /* ES7210 = dual-mic ADC. */
    audio_codec_i2c_cfg_t in_i2c = {
        .port = I2C_PORT_NUM,
        .addr = ES7210_CODEC_ADDR,
        .bus_handle = s_i2c_bus,
        .clock_speed_hz = 100000,
    };
    const audio_codec_ctrl_if_t *in_ctrl = audio_codec_new_i2c_ctrl(&in_i2c);
    ESP_RETURN_ON_FALSE(in_ctrl != NULL, ESP_FAIL, TAG, "es7210 ctrl");

    es7210_codec_cfg_t es7210_cfg = {
        .ctrl_if = in_ctrl,
        .master_mode = false,
        .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2,
        .mclk_src = ES7210_MCLK_FROM_PAD,
    };
    const audio_codec_if_t *es7210 = es7210_codec_new(&es7210_cfg);
    ESP_RETURN_ON_FALSE(es7210 != NULL, ESP_FAIL, TAG, "es7210 new");

    esp_codec_dev_cfg_t mic_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = es7210,
        .data_if = s_data_if,
    };
    s_mic = esp_codec_dev_new(&mic_cfg);
    ESP_RETURN_ON_FALSE(s_mic != NULL, ESP_FAIL, TAG, "mic dev");
    esp_codec_dev_set_in_gain(s_mic, 30.0f);
    return ESP_OK;
}

esp_err_t audio_init(void)
{
    ESP_RETURN_ON_ERROR(i2c_bus_init(), TAG, "i2c bus");
    pmic_axp2101_probe(s_i2c_bus);
    ESP_RETURN_ON_ERROR(i2s_bus_init(), TAG, "i2s bus");
    ESP_RETURN_ON_ERROR(codec_init(), TAG, "codec init");
    ESP_LOGI(TAG, "audio ready (ES8311 out / ES7210 in)");
    return ESP_OK;
}

esp_err_t audio_mic_open(void)
{
    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = AUDIO_BITS,
        .channel = 1,
        .sample_rate = MIC_SAMPLE_RATE,
    };
    int ret = esp_codec_dev_open(s_mic, &fs);
    return ret == 0 ? ESP_OK : ESP_FAIL;
}

int audio_mic_read(void *buf, size_t max_bytes)
{
    int ret = esp_codec_dev_read(s_mic, buf, (int)max_bytes);
    return ret == 0 ? (int)max_bytes : -1;
}

void audio_mic_close(void)
{
    esp_codec_dev_close(s_mic);
}

esp_err_t audio_spk_open(void)
{
    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = AUDIO_BITS,
        .channel = 1,
        .sample_rate = SPK_SAMPLE_RATE,
    };
    int ret = esp_codec_dev_open(s_spk, &fs);
    return ret == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t audio_spk_write(const void *buf, size_t len)
{
    int ret = esp_codec_dev_write(s_spk, (void *)buf, (int)len);
    return ret == 0 ? ESP_OK : ESP_FAIL;
}

void audio_spk_close(void)
{
    esp_codec_dev_close(s_spk);
}

i2c_master_bus_handle_t audio_get_i2c_bus(void)
{
    return s_i2c_bus;
}
