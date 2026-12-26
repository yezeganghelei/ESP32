#pragma once

#include "esp_err.h"

/** Start a tiny HTTP server: GET /log (current) and /prev (previous session). */
esp_err_t webserver_start(void);
