#pragma once

#include <stddef.h>

/*
 * Persistent diagnostic log stored in NVS ("applog" namespace). On boot the
 * previous session's log is dumped to the serial console, so a failed request
 * (e.g. HTTP -1) can be inspected after a power cycle. Also echoed live.
 */
void applog_init(void);
void applog_log(const char *fmt, ...);
void applog_commit(void);

/** Current-session log buffer (not NUL-terminated; use len). */
const char *applog_current(size_t *len);
/** Previous-session log buffer (loaded at boot). */
const char *applog_previous(size_t *len);
