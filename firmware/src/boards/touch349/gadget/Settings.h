#pragma once

// User settings of the desk gadget, kept in a small text file on the board's flash (LittleFS on the "ffat"
// partition) and edited from a phone at http://<name>.local/settings. Nothing here needs a rebuild: city, language,
// clock style, pomodoro lengths and the whole radio list.
//
// File format, one setting per line (the same text is what GET /api/settings returns and POST /api/settings takes):
//   city=Lisbon
//   lat=38.7167
//   lon=-9.1333
//   lang=tr                 tr | en
//   h24=1                   24-hour clock
//   unit=c                  c | f, temperatures (and wind in mph with f)
//   focus=25  short=5  long=15   pomodoro minutes
//   sleep=1|23:00|07:00     screen off (1|0) from | to; a touch wakes it for a minute
//   flip=1                  face down: alarm and radio stop, screen off
//   alarm_sound=radio       the alarm plays radio (the last station) | card (the music page's track; the radio
//                           when the card is missing or has no tracks)
//   hide=radio,snow        pages left out of the swipe ring (clock and settings cannot be hidden)
//   auto=clock,radio,weather  pages the auto page setting turns through (radio only while it plays)
//   fx=roll                 how auto page changes pages: roll | fade | slide | off (a swipe always slides)
//   face=theme              the clock page: theme (the look's own) | font (the font face, FontFace.h, if built in)
//   group=80S|80s           radio button label (up to 6 letters) | full genre name; order = button order
//   station=0|Heart 80s|http://...   group index | name | stream URL (MP3 or AAC over HTTP/HTTPS)
//   alarm=1|07:30|12345     on (1|0) | time | days: ISO weekdays 1 = Monday .. 7 = Sunday, or "once" (rings the next
//                           time, then switches itself off). Up to 8 lines; one empty "alarm=" line means no alarms.
//                           Also "daily", "weekdays", "weekend". A body without any alarm line leaves them as they are.

#include <Arduino.h>
#include "../../../core/Board.h"

struct RadioGroup {
  String key;   // on the preset button
  String name;  // above the station name
};

struct RadioStation {
  uint8_t group;
  String name;
  String url;
};

struct Alarm {
  bool on = false;
  uint8_t hour = 7, minute = 30;
  uint8_t days = 0;  // bit 0 = Monday .. bit 6 = Sunday; 0 = once
};

namespace settings {

constexpr int MAX_GROUPS = 7;
constexpr int MAX_STATIONS = 60;
constexpr int MAX_ALARMS = 8;
constexpr uint8_t DAYS_ALL = 0x7f, DAYS_WEEKDAYS = 0x1f, DAYS_WEEKEND = 0x60;

void begin();                                // mount the file system, load the file or the defaults
String text();                               // all settings in the file format
bool apply(const String &body, String &err); // parse, check, save, take effect
uint32_t version();                          // goes up on every apply (weather refetches, radio reloads)

bool tr();  // Turkish texts on screen, else English
bool h24();
bool fahrenheit();
// Night dim: 0 = off, 1 = 22:00-07:00, 2 = 23:00-07:00, 3 = 00:00-08:00. The screen goes down to NIGHT_DIM_PCT.
constexpr int NIGHT_MODES = 4;
constexpr int NIGHT_DIM_PCT = 15;
int nightMode();
bool nightWindow(int mode, int &start_min, int &end_min);  // false for "off"
// Screen off at night: from_min..to_min (minutes of the day, wrapping past midnight when from > to); false when off.
// The hours are kept while it is off. A touch wakes the screen for SLEEP_WAKE_S.
constexpr int SLEEP_WAKE_S = 60;
bool sleepWindow(int &from_min, int &to_min);
bool inWindow(int minute, int from_min, int to_min);  // from inclusive, to exclusive
// Laid face down: the ringing alarm and the radio stop and the screen goes dark until it is turned up again.
bool flipSilence();
bool alarmCard();  // alarms play the music card instead of the radio (alarm_sound=card)
String city();
// Pages hidden from the ring, by page key ("radio", "snow", ...), as the comma list of the file.
bool pageHidden(const char *key);
String hiddenPages();
// Pages the auto page setting turns through, by page key, as the comma list of the file.
bool pageAuto(const char *key);
// The auto page transition, and its name in the file.
PageFx autoFx();
const char *autoFxKey();
// The clock page in the font face: set to "font" and the build has the font (FontFace_Available).
bool fontFace();
float lat();
float lon();
int focusMin();
int shortMin();
int longMin();

int groupCount();
const RadioGroup &group(int i);
int stationCount();
const RadioStation &station(int i);

// Alarms. Changes made on the device (setAlarm, setAlarms) take effect at once and are written to the file; a write
// that fails leaves them in effect until the next restart and returns false. They do not count as a new version.
int alarmCount();
const Alarm &alarm(int i);
bool setAlarm(int i, const Alarm &a);  // i == alarmCount() appends one (up to MAX_ALARMS)
bool setAlarms(const Alarm *list, int n);
String daysText(uint8_t days);                 // the file format: "12345", "once"
bool parseDays(String s, uint8_t &days);       // "12345", "once", "daily", "weekdays", "weekend"

// UTC offset reported by the weather service for the chosen city; sets the clock's time zone.
void setUtcOffset(int seconds);
void tick();  // main loop: applies a new time zone

}  // namespace settings

// The /settings page (SettingsPage.cpp).
extern const char SETTINGS_PAGE[];

// Pick the text for the current language.
inline const char *L(const char *en, const char *tr) { return settings::tr() ? tr : en; }
