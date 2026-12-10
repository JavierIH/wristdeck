// =============================================================================
//  render_host.cpp - renders the WRISTDECK shell on a PC, for docs / previews
// -----------------------------------------------------------------------------
//  The UI is hardware independent, so the very same code that runs on the
//  watch draws here into PPM files, fed with made-up telemetry.
//  Build and run it through tools/shots/make_shots.py, which also turns the
//  frames into the PNG / GIF images used by the README.
// =============================================================================
#include <stdio.h>
#include <string.h>

#include "core/gfx/canvas.h"
#include "core/gfx/palette.h"
#include "ui/ui.h"

namespace {

gfx::Canvas gCanvas;
gfx::Palette gPalette;
ui::Shell gShell;
ui::Telemetry gT;

void writePpm(const char* dir, const char* name) {
  char path[512];
  snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
  FILE* f = fopen(path, "wb");
  if (!f) return;
  fprintf(f, "P6\n%d %d\n255\n", gfx::kW, gfx::kH);
  for (int y = 0; y < gfx::kH; ++y) {
    for (int x = 0; x < gfx::kW; ++x) {
      const gfx::Rgb c = gPalette.get(gCanvas.row(y)[x]);
      const uint8_t px[3] = {c.r, c.g, c.b};
      fwrite(px, 1, 3, f);
    }
  }
  fclose(f);
}

void frame(uint32_t ms) {
  gT.ms = ms;
  gT.local.tm_sec = static_cast<int>(13 + ms / 1000) % 60;
  gShell.draw(gCanvas, gPalette, gT);
}

void advance(uint32_t& ms, uint32_t dt) {
  for (uint32_t end = ms + dt; ms < end; ms += 50) frame(ms);
}

void input(ui::InputKind k, int x, int y, uint32_t& ms) {
  gShell.input({k, x, y}, gT);
  advance(ms, 400);  // let the glitch transition settle
}

}  // namespace

int main(int argc, char** argv) {
  const char* dir = argc > 1 ? argv[1] : ".";
  // ---- a believable evening on the wrist (all values made up) ----
  gT.battMv = 3987;
  gT.battMa = 38;
  gT.battPct = 72;
  gT.dieC = 41.5f;
  gT.rails = 0x47;
  gT.timeValid = true;
  gT.local.tm_year = 2026 - 1900;
  gT.local.tm_mon = 11;
  gT.local.tm_mday = 10;
  gT.local.tm_wday = 4;
  gT.local.tm_yday = 343;
  gT.local.tm_hour = 22;
  gT.local.tm_min = 47;
  gT.gpsPresent = true;
  gT.gpsOn = true;
  gT.gpsLock = true;
  gT.satsUsed = 7;
  gT.satsView = 12;
  gT.nmea = 4812;
  gT.lat = 35.6895;  // somewhere in Shinjuku
  gT.lon = 139.6917;
  gT.heapK = 182;
  gT.cpuMhz = 80;
  gT.stepsToday = 4280;
  gT.stepGoal = 6000;
  gT.haConfigured = true;
  gT.haLinked = true;
  gT.haPhase = 3;
  gT.haLight = 1;
  gT.haRssi = -61;
  gT.haMsg = "LIGHTS ON";
  gT.haLabel = "BASEMENT";
  gT.haEntity = "light.basement";
  gT.haSsid = "NIGHT_CITY_5G";
  gT.quotaWeek = 37;
  gT.quota5h = 22;
  gT.nowEpoch = 1797000000;
  gT.quotaWeekReset = gT.nowEpoch + 3 * 86400 + 5 * 3600;
  gT.quota5hReset = gT.nowEpoch + 2 * 3600 + 14 * 60;
  gT.quotaUpdated = gT.nowEpoch - 7 * 60;

  ui::Services svc;  // no hardware: haptics / LED / radios are no-ops
  gShell.begin(svc);
  ui::AlarmConfig al;
  al.hour = 7;
  al.minute = 30;
  al.enabled = true;
  gShell.setAlarm(al);

  uint32_t ms = 1000;
  advance(ms, 9000);  // fill the log
  gT.haLastOkMs = ms - 4000;

  // 0 TTY0: an animated strip for the README GIF, then a still
  for (int i = 0; i < 48; ++i) {
    advance(ms, 100);
    char name[32];
    snprintf(name, sizeof(name), "tty0_%02d", i);
    writePpm(dir, name);
  }
  writePpm(dir, "01_tty0");

  input(ui::InputKind::SwipeLeft, 0, 0, ms);  // 1 BYTE, freshly petted
  input(ui::InputKind::Tap, 42, 58, ms);
  advance(ms, 900);
  writePpm(dir, "02_byte");

  input(ui::InputKind::SwipeLeft, 0, 0, ms);  // 2 SAT
  advance(ms, 1300);
  writePpm(dir, "03_sat");

  input(ui::InputKind::SwipeLeft, 0, 0, ms);  // 3 ORACLE, answer typed out
  input(ui::InputKind::Tap, 60, 50, ms);
  advance(ms, 2600);
  writePpm(dir, "04_oracle");

  input(ui::InputKind::SwipeLeft, 0, 0, ms);  // 4 ALARM
  advance(ms, 300);
  writePpm(dir, "05_alarm");

  input(ui::InputKind::SwipeLeft, 0, 0, ms);  // 5 HOME
  advance(ms, 600);
  writePpm(dir, "06_home");

  input(ui::InputKind::SwipeLeft, 0, 0, ms);  // 6 QUOTA
  advance(ms, 600);
  writePpm(dir, "07_quota");
  return 0;
}
