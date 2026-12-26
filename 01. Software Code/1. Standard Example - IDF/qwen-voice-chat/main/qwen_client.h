#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/** Speech-to-text via /v1/audio/transcriptions (multipart WAV upload). */
esp_err_t qwen_transcribe(const uint8_t *wav, size_t wav_len, char *out_text, size_t out_len);

/** Chat completion via /v1/chat/completions. */
esp_err_t qwen_chat(const char *user_text, char *out_text, size_t out_len);

/** Text-to-speech via /v1/audio/speech with response_format=pcm (24 kHz, mono, s16le). */
esp_err_t qwen_tts(const char *text, uint8_t *out_pcm, size_t out_max, size_t *out_len);

/** HTTP status of the most recent request (-1 for a connection/setup error). */
int qwen_last_http_status(void);
