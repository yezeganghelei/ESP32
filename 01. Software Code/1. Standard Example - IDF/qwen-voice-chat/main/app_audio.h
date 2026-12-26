#pragma once

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

/** Create I2C bus, full-duplex I2S, ES8311/ES7210 codec devices; probe AXP2101. */
esp_err_t audio_init(void);

/** Shared I2C bus handle (valid after audio_init), for the touch panel. */
i2c_master_bus_handle_t audio_get_i2c_bus(void);

/** Open the microphone path at MIC_SAMPLE_RATE (16 kHz, mono, 16-bit). */
esp_err_t audio_mic_open(void);
/** Read up to max_bytes of PCM; returns bytes read (== max_bytes) or -1. */
int audio_mic_read(void *buf, size_t max_bytes);
/** Close the microphone path. */
void audio_mic_close(void);

/** Open the speaker path at SPK_SAMPLE_RATE (24 kHz, mono, 16-bit). */
esp_err_t audio_spk_open(void);
/** Play a PCM buffer (24 kHz, mono, 16-bit little-endian). */
esp_err_t audio_spk_write(const void *buf, size_t len);
/** Close the speaker path (also disables the PA). */
void audio_spk_close(void);
