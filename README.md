# UNIT-371 E-Ink Calendar

A low‑power ESP32 e‑ink display that wakes once per day, fetches calendar events from a Google Sheet (via Apps Script), and shows a monthly calendar with today’s and next upcoming events.

## Features
- 3.71" black/white e‑paper (GxEPD2)
- Deep sleep until midnight – lasts months on a battery
- Fetches JSON from Google Apps Script (holidays, events)
- Ukraine‑language support (custom 8‑pixel font)
- Rounded corners, dithered elements, clean UI
- Auto‑retry on WiFi/NTP/HTTP failures

## Hardware
- **ESP32 DevKit V1** (or any compatible ESP32 board)
- **Waveshare 3.71" e‑Paper HAT** (GDEW0371W7 or similar)
- Wiring:

| ESP32 | E-Paper |
|-------|---------|
| 5     | CS      |
| 17    | DC      |
| 16    | RST     |
| 4     | BUSY    |
| 18    | SCK     |
| 23    | MOSI    |
| 3.3V  | VCC     |
| GND   | GND     |

## Software Setup

### 1. PlatformIO (recommended)
Create a `platformio.ini` file:

```ini
[env:esp32dev]
platform = espressif32
board = esp32dev
framework = arduino
monitor_speed = 115200
lib_deps =
    olikraus/U8g2_for_Adafruit_GFX   ; needed for custom font utilities
    olikraus/Fonts                    ; FreeMonoBold9pt7b etc.
    zinggjm/GxEPD2@^1.4.9
    bblanchon/ArduinoJson@^6.21.4
