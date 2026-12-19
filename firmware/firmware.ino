// Phosphor: firmware for the Waveshare ESP32-S3-Touch-LCD-3.49 desk gadget. The core (Wi-Fi portal, HTTP API, OTA) is
// shared code; the hardware is one Board subclass (src/boards/touch349). Build with BOARD_TOUCH349 defined (build.sh does).
//
// The bar handles its own touch and back buttons (Touch349Board::pollInput): swipe left/right = page, swipe up/down =
// volume, PWR = screen off/on (hold 3 s: power off on battery), BOOT = brightness (hold 5 s: forget Wi-Fi), RESET = restart.

#include "src/core/state.h"
#include "src/core/Board.h"
#include "src/core/net.h"
#include "src/core/Watchdog.h"
#include <time.h>
#ifndef BOARD_TOUCH349
#error "Phosphor only supports the Waveshare ESP32-S3-Touch-LCD-3.49: build with -DBOARD_TOUCH349 (see build.sh)"
#endif
#include "src/boards/touch349/Touch349Board.h"

Board &board()
{
  static Touch349Board instance;
  return instance;
}

#define SENSOR_INTERVAL_MS 5000

// Seconds between compile and the sketch running on the board (USB upload).
#define UPLOAD_DELAY_S 25

DeviceState state;

static int last_second = -1;
static uint32_t last_sensor_ms = 0;
static uint32_t last_frame_ms = 0;

static const char *BUILD_MONTHS[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

// A board clock reading as seconds since 1970. mktime() and localtime_r() are each other's inverse whatever the time
// zone (at boot none is set yet), so the round trip below only carries minutes into hours, hours into days and so on.
static time_t toEpoch(const DateTime &t)
{
  struct tm tm = {};
  tm.tm_year = t.year - 1900;
  tm.tm_mon = t.month - 1;
  tm.tm_mday = t.day;
  tm.tm_hour = t.hour;
  tm.tm_min = t.minute;
  tm.tm_sec = t.second;
  tm.tm_isdst = -1;
  return mktime(&tm);
}

// Sets the board clock from the compile timestamp when it is behind it. NTP corrects it once online.
static void syncClockFromBuild()
{
  char mon[4] = { 0 };
  DateTime build = {};
  sscanf(__DATE__, "%3s %d %d", mon, &build.day, &build.year);
  sscanf(__TIME__, "%d:%d:%d", &build.hour, &build.minute, &build.second);
  build.month = 1;
  for (int i = 0; i < 12; i++) {
    if (strcmp(mon, BUILD_MONTHS[i]) == 0) {
      build.month = i + 1;
    }
  }
  time_t target = toEpoch(build) + UPLOAD_DELAY_S;

  DateTime now = board().now();
  bool valid = now.year >= 2024 && now.month >= 1 && now.month <= 12 && now.day >= 1;
  if (valid && toEpoch(now) >= target) {
    return;
  }

  struct tm t;
  localtime_r(&target, &t);  // a build at 23:59:50 lands on the next day, not on 00:00 of the same one
  board().setTime({ t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec });
}

static void readSensors()
{
  Sensors s = board().readSensors();
  if (!isnan(s.temp_c)) {
    state.temp_c = s.temp_c;
    state.humi = s.humidity;
  }
  state.batt_v = s.battery_v;
  state.batt_pct = s.battery_pct;
  state.charging = s.charging;
}

void setup()
{
  Serial.begin(115200);
  delay(300);

  board().begin();
  syncClockFromBuild();
  readSensors();

  board().showNotice("Phosphor", "Connecting to Wi-Fi...");
  Net_Begin(false);
  Serial.printf("firmware %s on %s, name %s, last reset: %s\n", FW_VERSION, board().model(), state.name.c_str(), Watchdog_ResetReason());
  Watchdog_Begin();  // after Wi-Fi setup, which may wait for someone at the portal
}

void loop()
{
  Watchdog_Feed();
  Net_Loop();
  board().pollInput();

  if (state.mode_until_ms && (int32_t)(millis() - state.mode_until_ms) > 0) {
    state.mode = state.home;
    state.mode_until_ms = 0;
    state.dirty = true;
  }

  if (millis() - last_sensor_ms > SENSOR_INTERVAL_MS) {
    readSensors();
    last_sensor_ms = millis();
  }

  DateTime now = board().now();
  board().tick(now);
  bool ticking = state.mode == Mode::Clock || state.mode == Mode::Info;
  uint32_t frame_ms = board().frameIntervalMs();
  bool animating = frame_ms && millis() - last_frame_ms >= frame_ms;
  if (state.dirty || animating || (ticking && now.second != last_second)) {
    last_second = now.second;
    last_frame_ms = millis();
    state.dirty = false;
    board().render(now);
  }
  delay(5);
}
