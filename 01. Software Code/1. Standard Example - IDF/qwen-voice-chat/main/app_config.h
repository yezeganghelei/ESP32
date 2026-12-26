#pragma once

/*
 * Board: Waveshare ESP32-S3-Touch-LCD-1.83 (facts/boards/waveshare-esp32-s3).
 * Pin map comes from board.json; verify against your board silkscreen/schematic.
 */

/* ---- Shared I2C control bus (ES8311 / ES7210 / AXP2101) ---- */
#define PIN_I2C_SDA        15
#define PIN_I2C_SCL        14
#define I2C_PORT_NUM       I2C_NUM_0

/* 8-bit codec addresses as used by esp_codec_dev (it shifts down to 7-bit). */
#define ES8311_CODEC_ADDR  0x30
#define ES7210_CODEC_ADDR  0x80
#define AXP2101_ADDR       0x34

/* ---- I2S full-duplex bus (shared by DAC out and ADC in) ---- */
#define PIN_I2S_MCLK       16
#define PIN_I2S_BCLK       9
#define PIN_I2S_LRCK       45
#define PIN_I2S_DOUT       8   /* ESP32-S3 -> ES8311 SDIN (playback) */
#define PIN_I2S_DIN        10  /* ES7210 SDOUT -> ESP32-S3 (record)  */
#define PIN_PA_CTRL        46  /* speaker amplifier enable          */
#define I2S_PORT_NUM       I2S_NUM_0

/* ---- LCD (ST7789P, 4-wire SPI) ---- */
#define PIN_LCD_DC         4
#define PIN_LCD_CS         5
#define PIN_LCD_SCLK       6
#define PIN_LCD_MOSI       7
#define PIN_LCD_RST        38
#define PIN_LCD_BL         40
#define LCD_H_RES          240
#define LCD_V_RES          284

/* ---- User button (push-to-talk) ---- */
#define PIN_BOOT           0

/* ---- Touch panel (CST816D, shared I2C) ---- */
#define PIN_TOUCH_RST      39
#define PIN_TOUCH_INT      13
#define CST816D_ADDR       0x15

/* ---- Audio formats ---- */
#define MIC_SAMPLE_RATE    16000   /* Whisper input */
#define SPK_SAMPLE_RATE    24000   /* TTS pcm is 24 kHz */
#define AUDIO_BITS         16
#define MAX_RECORD_SECONDS 15
#define MIC_CHUNK_BYTES    4096

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---- Local secrets (git-ignored), optional ---- */
#if defined(__has_include)
#  if __has_include("secrets.h")
#    include "secrets.h"
#  endif
#endif

#ifndef WIFI_SSID
#define WIFI_SSID          "your-2.4GHz-ssid"
#endif
#ifndef WIFI_PASS
#define WIFI_PASS          "your-password"
#endif

/* ---- Chat backend: Alibaba Qwen / DashScope (Qwen/DashScope) + web search ----
 * enable_search=true 让通义千问在服务端联网检索（实时天气/新闻等）。
 */
#ifndef QWEN_API_KEY
#define QWEN_API_KEY        "sk-REPLACE_ME_QWEN"
#endif
#ifndef QWEN_BASE_URL
#define QWEN_BASE_URL       "https://dashscope.aliyuncs.com/compatible-mode/v1"
#endif
#ifndef QWEN_MODEL
#define QWEN_MODEL          "qwen3.8-flash"
#endif
#ifndef QWEN_ENABLE_SEARCH
#define QWEN_ENABLE_SEARCH  1
#endif

/* ---- Speech backend: SiliconFlow (Qwen/DashScope audio, China-accessible) ---- */
#ifndef SILICONFLOW_API_KEY
#define SILICONFLOW_API_KEY "sk-REPLACE_ME_SILICONFLOW"
#endif
#ifndef AUDIO_BASE_URL
#define AUDIO_BASE_URL      "https://api.siliconflow.cn/v1"
#endif
#ifndef STT_MODEL
#define STT_MODEL           "FunAudioLLM/SenseVoiceSmall"
#endif
#ifndef TTS_MODEL
#define TTS_MODEL           "FunAudioLLM/CosyVoice2-0.5B"
#endif
#ifndef TTS_VOICE
#define TTS_VOICE           "FunAudioLLM/CosyVoice2-0.5B:alex"
#endif
#ifndef TTS_SAMPLE_RATE
#define TTS_SAMPLE_RATE     SPK_SAMPLE_RATE
#endif

/* Run a one-shot chat request after Wi-Fi connects to prove the chat backend.
 * Off by default so it does not pollute the multi-turn conversation memory. */
#ifndef CHAT_SELF_TEST
#define CHAT_SELF_TEST      0
#endif

/* Voice reply switch: 1 = synthesize & play TTS; 0 = show reply text only (faster).
 * Set to 1 when you want spoken answers. */
#ifndef ENABLE_TTS
#define ENABLE_TTS          0
#endif

/* Display backend: 1 = LVGL (built-in touch scrolling). */
#ifndef USE_LVGL
#define USE_LVGL            1
#endif

#ifndef SYSTEM_PROMPT
#define SYSTEM_PROMPT \
    "你是一个知识丰富、表达自然的语音助手，回答会被直接朗读出来。" \
    "请用连贯的口语作答，内容尽量充实：先给结论，再补充关键细节和必要背景；" \
    "涉及实时信息（天气、价格、新闻、出行等）时，给出具体数据、时间与地点。" \
    "避免使用 Markdown、项目符号、表格、代码块、链接或表情，因为内容是直接朗读的。" \
    "禁止使用表情符号和特殊符号（如 ℃、☀、☁、☂、😊 等），也不要使用图标；" \
    "温度请写成“X 摄氏度”或“X 度”，百分比写成数字加百分号（如 80%），只使用普通汉字和常见标点。" \
    "默认使用中文，用户使用其他语言时跟随用户语言。一般回答 3 到 6 句，简单问题可更短。" \
    "你具备联网搜索能力：遇到天气、价格、新闻等实时问题时，必须依据检索结果给出具体信息，严禁回答“无法联网”或“查不到”。"
#endif
