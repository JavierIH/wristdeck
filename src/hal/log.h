// =============================================================================
//  log.h - tiny serial logger
// -----------------------------------------------------------------------------
//  Lines look like:   [   12.345] PMU   battery 4.12 V
//  Log lines always start with '[' so host tools (tools/cwctl.py) can tell
//  them apart from console replies.
// =============================================================================
#pragma once

#include <Arduino.h>

namespace hal {
void logLine(char level, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
void setLogEnabled(bool on);
bool logEnabled();
}  // namespace hal

#define LOGI(tag, ...) ::hal::logLine('I', tag, __VA_ARGS__)
#define LOGW(tag, ...) ::hal::logLine('W', tag, __VA_ARGS__)
#define LOGE(tag, ...) ::hal::logLine('E', tag, __VA_ARGS__)
