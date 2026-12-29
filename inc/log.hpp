#pragma once

#include <syslog.h>
#include "threads.hpp"

// Send one line to syslog, as "[seconds since boot] text". The time is part
// of the text because the board may not know the real time.
// On the target, syslogd writes to /var/log/messages, which is in RAM.
#define log_event(format, ...) \
    syslog(LOG_INFO, "[%.3f] " format, monotonic_ms() / 1000.0, __VA_ARGS__)
