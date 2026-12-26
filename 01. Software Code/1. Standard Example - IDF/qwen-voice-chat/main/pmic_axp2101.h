#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

/**
 * Probe the on-board AXP2101 PMIC over I2C and log its chip id.
 *
 * The audio codecs (ES8311/ES7210) and speaker PA are powered from PMIC rails
 * on this board. This function is read-only on purpose: guessing rail voltages
 * can damage peripherals. If audio is silent after bring-up, configure the
 * rails according to the board schematic.
 */
esp_err_t pmic_axp2101_probe(i2c_master_bus_handle_t bus);
