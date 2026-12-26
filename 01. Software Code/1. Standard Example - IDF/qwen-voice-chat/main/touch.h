#pragma once

#include <stdbool.h>

#include "esp_err.h"

/** Init the CST816D capacitive touch panel on the shared I2C bus. */
esp_err_t touch_init(void);

/** Read the current touch point. Returns true if pressed and fills x/y. */
bool touch_read_point(int *x, int *y);

/** Cached touch state updated by a background poll task (I2C-free for LVGL). */
bool touch_read_cached(int *x, int *y);

/**
 * Poll the touch panel for a completed vertical swipe.
 * Returns +1 for "scroll forward" (finger swiped up), -1 for "scroll back"
 * (finger swiped down), or 0 when there is no swipe this poll.
 */
int touch_poll_swipe(void);
