<div align="center">

<img src="docs/img/tty0.gif" width="320" alt="WRISTDECK OS main dashboard, animated">

# WRISTDECK OS

**A cyberpunk, 8-bit, neon-soaked firmware for the LilyGO T-Watch 2020.**

*A cyberdeck that straps to your wrist: there's a pet daemon in RAM, a satellite radar,
an oracle that answers in riddles, a switch for the basement lights and a gauge for your
weekly Claude quota.*

`ESP32` · `PlatformIO` · `Arduino` · `120×120 indexed canvas @ 2×` · `no LVGL, no TFT_eSPI`

</div>

---

![All seven screens](docs/img/gallery.png)

## The screens

Swipe **left / right** to move between screens, **tap** to interact and **long-press** to toggle the CRT scanlines.

| | |
|---|---|
| <img src="docs/img/01_tty0.png" width="240"> | **TTY0 · Night City.** The main dashboard. It has a chromatic segment clock with a scan bar sweeping through it, plus a seconds rail and the date. Three ring gauges show **battery**, **steps** and **Claude quota left**. Status chips show GPS, NET link, the next alarm and USB. Underneath is a synthwave skyline with a striped sun, rain, flickering windows and a neon sign, and a tiny BYTE commutes across the rooftops. A ticker scrolls the latest system log line. Tap anywhere to send a **PING** ripple. |
| <img src="docs/img/02_byte.png" width="240"> | **BYTE.DAEMON.** A terracotta pixel critter that lives in RAM. It **eats your steps** (the BMA423 counts them in hardware) and chews when you walk. It **gets nervous** below 20 % battery, sweats and trembles, **sleeps** with floating Zzz from 23:00 to 07:00, goes hyper on USB and gets round when you hit your step goal. **Pet it** and it purrs through the vibration motor, with hearts and levels. |
| <img src="docs/img/03_sat.png" width="240"> | **SAT.LINK.** A GNSS radar with a sweeping beam. It shows the real counts of satellites used and in view, and your fix. Tap to wake or sleep the GPS radio. The GPS also sets the clock (RTC in UTC, local time via POSIX TZ). |
| <img src="docs/img/04_oracle.png" width="240"> | **ORACLE.** A blinking eye inside a rotating sigil. Ask the net a question, tap the eye, and it answers with a cyber-fortune typed out letter by letter, with glitches. |
| <img src="docs/img/05_alarm.png" width="240"> | **ALARM.** Tap the hour or the minutes to set the alarm, and tap the switch to arm it. It is checked every second even with the screen off. When it rings it wakes the display, strobes the LED and vibrates hard. **Tap to snooze 5 min** and **press the button to stop**. It survives reboots (NVS). |
| <img src="docs/img/06_home.png" width="240"> | **HOME.LINK.** One big button for the **basement lights** through Home Assistant. **LINK** brings Wi-Fi up and keeps it up, so toggles are instant and the state is polled quietly every 30 s. **UNLINK** (or 5 idle minutes) switches the radio off. Tapping **CANCEL** while linking aborts the attempt. A fallback network is used if the main one fails. |
| <img src="docs/img/07_quota.png" width="240"> | **CLAUDE.QUOTA.** Shows how much of your weekly Claude plan is left, the 5-hour window, the countdowns to both resets and how fresh the data is. |

## Hardware

Made for the **T-Watch 2020 V2**. The board revision is detected at boot (V1 and V3 are partly supported).

| Part | Used for |
|---|---|
| ESP32 @ 80 MHz | everything (the UI does not need more, and the battery is grateful) |
| ST7789 240×240 | 120×120 8-bit indexed canvas, scaled 2× over 40 MHz half-duplex SPI with DMA double buffering; optional CRT scanlines |
| AXP202 PMU | rails, fuel gauge, charge current, power key IRQs, **CHGLED as a notification light** |
| FT6336 touch | tap, long-press and four swipe gestures |
| DRV2605 + ERM | haptics: clicks, purrs, alarm patterns |
| BMA423 | hardware step counter (counts while the ESP32 sleeps) |
| PCF8563 RTC | time across reboots (UTC) |
| L76K GNSS | time sync and the SAT radar |

## Layout

```
src/
  main.cpp          boot, power, LED, screen dimming, sensors -> telemetry -> shell
  hal/              register-level drivers: AXP202, ST7789, FT6336, DRV2605, BMA423, PCF8563, GPS
  core/gfx/         indexed canvas, NEON-32 palette with ramps and cycling, bitmap fonts
  core/util/        NMEA parser
  net/              Wi-Fi link and HTTP client (own FreeRTOS task), pinned CA roots
  ui/               the shell and its seven screens, hardware-free
assets/fonts/       ASCII-art fonts, compiled by tools/assetc.py
tools/              asset compiler, screenshot renderer
include/            secrets template
```

## License

GPL-3.0-or-later (see [LICENSE](LICENSE)). You can use, change and share it, but derived versions you distribute must stay under the GPL with their source. Have fun, solder responsibly, and feed your daemon.
