#include "core/util/nmea.h"

#include <stdlib.h>
#include <string.h>

namespace util {

namespace {
int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// Splits in place on ','; returns field count.
int split(char* s, char** f, int max) {
  int n = 0;
  f[n++] = s;
  for (char* p = s; *p && n < max; ++p) {
    if (*p == ',') {
      *p = '\0';
      f[n++] = p + 1;
    }
  }
  return n;
}

double coord(const char* v, const char* hemi) {
  if (!*v) return 0;
  const double raw = atof(v);
  const int deg = static_cast<int>(raw / 100);
  double d = deg + (raw - deg * 100) / 60.0;
  if (*hemi == 'S' || *hemi == 'W') d = -d;
  return d;
}

int two(const char* p) { return (p[0] - '0') * 10 + (p[1] - '0'); }
}  // namespace

bool NmeaParser::feed(char c) {
  if (c == '$') {
    len_ = 0;
    buf_[len_++] = c;
    return false;
  }
  if (!len_) return false;
  if (c == '\r' || c == '\n') {
    buf_[len_] = '\0';
    const bool ok = process();
    len_ = 0;
    return ok;
  }
  if (len_ < static_cast<int>(sizeof(buf_)) - 1) {
    buf_[len_++] = c;
  } else {
    len_ = 0;
  }
  return false;
}

bool NmeaParser::process() {
  char* star = strchr(buf_, '*');
  if (!star || star[1] == '\0' || star[2] == '\0') return false;
  uint8_t sum = 0;
  for (char* p = buf_ + 1; p < star; ++p) sum ^= static_cast<uint8_t>(*p);
  const int want = hexval(star[1]) * 16 + hexval(star[2]);
  if (want != sum) {
    ++fix_.badChecksums;
    return false;
  }
  strncpy(last_, buf_, sizeof(last_) - 1);
  *star = '\0';
  ++fix_.sentences;

  char* f[24];
  const int n = split(buf_ + 1, f, 24);
  const char* type = f[0] + (strlen(f[0]) >= 5 ? 2 : 0);  // skip talker (GP, GN, BD...)

  if (!strcmp(type, "RMC") && n >= 10) {
    // $xxRMC,hhmmss.ss,A,llll.ll,a,yyyyy.yy,a,speed,course,ddmmyy,...
    const bool active = f[2][0] == 'A';
    if (active && strlen(f[1]) >= 6 && strlen(f[9]) == 6) {
      fix_.hour = two(f[1]);
      fix_.minute = two(f[1] + 2);
      fix_.second = two(f[1] + 4);
      fix_.day = two(f[9]);
      fix_.month = two(f[9] + 2);
      fix_.year = 2000 + two(f[9] + 4);
      fix_.timeValid = true;
    }
    fix_.posValid = active;
    if (active) {
      fix_.lat = coord(f[3], f[4]);
      fix_.lon = coord(f[5], f[6]);
      fix_.speedKmh = static_cast<float>(atof(f[7]) * 1.852);
    }
  } else if (!strcmp(type, "GGA") && n >= 10) {
    fix_.satsUsed = atoi(f[7]);
    fix_.altitude = static_cast<float>(atof(f[9]));
  } else if (!strcmp(type, "GSV") && n >= 4) {
    fix_.satsInView = atoi(f[3]);
  }
  return true;
}

}  // namespace util
