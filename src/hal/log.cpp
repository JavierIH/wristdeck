#include "hal/log.h"

#include <stdarg.h>

namespace hal {

namespace {
bool gLogOn = true;
}

void setLogEnabled(bool on) { gLogOn = on; }
bool logEnabled() { return gLogOn; }

void logLine(char level, const char* tag, const char* fmt, ...) {
  if (!gLogOn && level == 'I') return;
  char msg[192];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);
  const uint32_t ms = millis();
  Serial.printf("[%6lu.%03lu] %c %-5s %s\n", static_cast<unsigned long>(ms / 1000),
                static_cast<unsigned long>(ms % 1000), level, tag, msg);
}

}  // namespace hal
