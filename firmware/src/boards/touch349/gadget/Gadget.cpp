#ifdef BOARD_TOUCH349

#include "Gadget.h"
#include "ClockFaces.h"
#include "FontFace.h"
#include "TimerFaces.h"
#include "Apps.h"
#include "RetroScene.h"
#include <Preferences.h>
#include "../../../core/Assets.h"
#include "../../../core/net.h"
#include "../../../core/state.h"
#include "../../../core/UpdateCheck.h"
#include "Fireplace.h"
#include "Fishtank.h"
#include "Forecast.h"
#include "Hourglass.h"
#include "Lava.h"
#include "Motion.h"
#include "Px.h"
#include "Snowglobe.h"
#include "Radio.h"
#include "RadioFace.h"
#include "Settings.h"
#include "SettingsUi.h"
#include "Seaside.h"
#include "Study.h"
#include "Theme.h"
#include "Vfd.h"
#include "Wave.h"
#include "Weather.h"

using namespace vfd;

// ---------------------------------------------------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------------------------------------------------

static Preferences prefs;

// The swipe ring, in order. The key is what "hide=" in the settings file and the web page use.
struct PageInfo {
  Mode mode;
  const char *key, *en, *tr;
  bool can_hide;
};
static const PageInfo PAGES[] = {
  { Mode::Clock, "clock", "CLOCK", "SAAT", false },
  { Mode::Radio, "radio", "RADIO", "RADYO", true },
  { Mode::Music, "music", "MUSIC", "MÜZİK", true },
  { Mode::Weather, "weather", "WEATHER", "HAVA DURUMU", true },
  { Mode::Timer, "timer", "TIMER", "SAYAÇ", true },
  { Mode::Study, "study", "FOCUS", "ODAK", true },
  { Mode::Hourglass, "hourglass", "HOURGLASS", "KUM SAATİ", true },
  { Mode::Aquarium, "aquarium", "FISH TANK", "AKVARYUM", true },
  { Mode::Snow, "snow", "SNOW", "KAR", true },
  { Mode::Fire, "fire", "FIREPLACE", "ŞÖMİNE", true },
  { Mode::Sea, "sea", "LIGHTHOUSE", "FENER", true },
  { Mode::Wave, "wave", "SHIP", "GEMİ", true },
  { Mode::Lava, "lava", "LAVA LAMP", "LAV LAMBASI", true },
  { Mode::Tools, "tools", "TOOLS", "ARAÇLAR", true },
  { Mode::Play, "play", "PLAY", "OYUN", true },
  { Mode::Settings, "settings", "SETTINGS", "AYARLAR", false },
};
static constexpr int PAGE_COUNT = sizeof(PAGES) / sizeof(PAGES[0]);

// Whether the ring has the page: a menu page only while it lists apps, and not one the settings hide.
static bool pageInRing(int i)
{
  const PageInfo &p = PAGES[i];
  if ((p.mode == Mode::Play || p.mode == Mode::Tools) && Apps_Count(p.mode) == 0) return false;
  return !(p.can_hide && settings::pageHidden(p.key));
}
static bool pageListed(const PageInfo &p) { return (p.mode != Mode::Play && p.mode != Mode::Tools) || Apps_Count(p.mode) > 0; }

static const char *const WEEKDAYS_TR[] = { "PAZ", "PZT", "SAL", "ÇAR", "PER", "CUM", "CMT" };
static const char *const WEEKDAYS_EN[] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
static const char *const MONTHS_TR[] = { "OCAK", "ŞUBAT", "MART", "NİSAN", "MAYIS", "HAZİRAN",
                                      "TEMMUZ", "AĞUSTOS", "EYLÜL", "EKİM", "KASIM", "ARALIK" };
static const char *const MONTHS_EN[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
static const char *const WEEKDAYS_LONG_TR[] = { "Pazar", "Pazartesi", "Salı", "Çarşamba", "Perşembe", "Cuma", "Cumartesi" };
static const char *const WEEKDAYS_LONG_EN[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static const char *weekdayName(int d, bool long_name = false)
{
  d = constrain(d, 0, 6);
  if (long_name) return (settings::tr() ? WEEKDAYS_LONG_TR : WEEKDAYS_LONG_EN)[d];
  return (settings::tr() ? WEEKDAYS_TR : WEEKDAYS_EN)[d];
}
static const char *monthName(int m) { return (settings::tr() ? MONTHS_TR : MONTHS_EN)[constrain(m, 1, 12) - 1]; }
// For the long date of the machine themes, whose fonts have lower case ("Saturday 21 Nov").
static const char *const MONTHS_TITLE_TR[] = { "Ocak", "Şubat", "Mart", "Nisan", "Mayıs", "Haziran",
                                             "Temmuz", "Ağustos", "Eylül", "Ekim", "Kasım", "Aralık" };
static const char *const MONTHS_TITLE_EN[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
static const char *monthTitle(int m) { return (settings::tr() ? MONTHS_TITLE_TR : MONTHS_TITLE_EN)[constrain(m, 1, 12) - 1]; }

// Alarms: the list is in the settings file (settings::alarm), several alarms, each on chosen weekdays or once. The
// clock page shows one: the next to ring, or for a while after a tap the one the taps change.
static bool ringing = false;
static uint32_t ring_start_ms = 0, ring_beep_ms = 0;
static bool radio_by_alarm = false;
static bool alarm_on_card = false;  // the ringing alarm plays the music card (alarm_sound=card)
static int ring_alarm = -1;                 // the alarm that is ringing, -1 for POST /cmd alarm ring
static int32_t alarm_checked = INT32_MIN;   // the minute the alarms were last checked for (checkAlarms), INT32_MIN = not yet
static int picked_alarm = 0;                // the alarm the clock taps change while picked_ms is recent
static uint32_t picked_ms = 0;
#define ALARM_PICK_MS 20000
static DateTime tick_now = { 2000, 1, 1, 0, 0, 0 };  // the time of the last Gadget_Tick, for touch handlers
#define ALARM_MAX_MS (30 * 60 * 1000UL)
#define ALARM_RADIO_GRACE_MS 12000
#define ALARM_MIN_VOLUME 20   // an alarm rings at least this loud, whatever the radio was turned down to
#define ALARM_CATCHUP_MIN 10  // an alarm missed by up to this long (Wi-Fi setup at boot, a clock set forward) still rings

// Volume overlay
static uint32_t volume_shown_ms = 0;
#define VOLUME_SHOW_MS 1500

// One-line banner over the bottom of the page: first-visit hints and prompts. Cleared when the page changes.
static String banner;
static uint32_t banner_until_ms = 0;
static void showBanner(const char *en, const char *tr, uint32_t ms)
{
  banner = settings::tr() ? tr : en;
  banner_until_ms = millis() + ms;
  state.dirty = true;
}
static bool banner_prompt = false;  // the banner is the low-battery question: a tap answers yes
static bool bannerOn() { return banner_until_ms && (int32_t)(banner_until_ms - millis()) > 0; }

// First-visit hints: each page of the ring shows one line the first time it is entered, then never again. The seen
// bits (bit = Mode value) are kept in NVS ("hints2"); POST /cmd name=hints arg=reset brings them all back.
struct Hint {
  Mode mode;
  const char *en, *tr;  // same wording as the Settings > Help pages
};
static const Hint HINTS[] = {
  { Mode::Clock, "TAP THE BELL: ALARM ON/OFF", "ZİLE DOKUN: ALARM AÇ/KAPA" },
  { Mode::Radio, "TAP: PLAY / STOP", "DOKUN: ÇAL / DURDUR" },
  { Mode::Music, "TAP: PLAY / PAUSE · SWIPE UP/DOWN: VOLUME", "DOKUN: ÇAL / DUR · YUKARI/AŞAĞI: SES" },
  { Mode::Weather, "SWIPE LEFT/RIGHT: NEXT PAGE", "SAĞA/SOLA KAYDIR: SAYFA" },
  { Mode::Timer, "TAP: START / PAUSE", "DOKUN: BAŞLAT / DURAKLAT" },
  { Mode::Study, "TAP: START / PAUSE", "DOKUN: BAŞLAT / DURAKLAT" },
  { Mode::Hourglass, "HOURGLASS: TILT TO POUR", "KUM SAATİ: EĞ, KUM AKSIN" },
  { Mode::Aquarium, "FISH TANK: TAP TO FEED", "AKVARYUM: DOKUN, YEM AT" },
  { Mode::Snow, "SNOW: TAP OR SHAKE TO STIR", "KAR: DOKUN YA DA SALLA" },
  { Mode::Fire, "FIREPLACE: TAP, CAT WAKES", "ŞÖMİNE: DOKUN, KEDİ UYANSIN" },
  { Mode::Sea, "LIGHTHOUSE: TAP, BIG WAVE", "FENER: DOKUN, BÜYÜK DALGA" },
  { Mode::Wave, "SHIP: TAP THE WATER", "GEMİ: SUYA DOKUN" },
  { Mode::Lava, "LAVA LAMP: TAP, NEW COLORS", "LAV LAMBASI: DOKUN, YENİ RENK" },
  { Mode::Tools, "TOOLS: TAP A TILE TO OPEN IT", "ARAÇLAR: DOKUN, AÇILSIN" },
  { Mode::Play, "PLAY: TAP A TILE TO OPEN IT", "OYUN: DOKUN, AÇILSIN" },
  { Mode::Settings, "SWIPE UP/DOWN: PICK AN ITEM", "YUKARI/AŞAĞI KAYDIR: SEÇ" },
};
static uint32_t hints_seen = 0;
#define HINT_MS 3000

// Countdown timer: minutes set with the buttons, counts down, rings (the interval programs come back later)
enum class Phase { Idle, Running, Paused, Done };
static Phase phase = Phase::Idle;
static int32_t egg_set_s = 600;  // what it counts down from
static uint32_t egg_end_ms = 0;
static int32_t egg_left_ms = 0;  // while paused
static uint32_t egg_done_ms = 0, egg_beep_ms = 0;
#define EGG_RING_MS 60000

// Radio page spectrum (display side: smoothed, with falling peaks)


static int weekday(int y, int m, int d)
{
  static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
  if (m < 3) y--;
  return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static String two(int v)
{
  char b[4];
  snprintf(b, sizeof(b), "%02d", v);
  return b;
}

// "14:05", or "02:05" with the 12-hour clock chosen in settings
static String hhmm(const DateTime &now)
{
  int h = now.hour;
  if (!settings::h24()) h = h % 12 == 0 ? 12 : h % 12;
  return two(h) + ":" + two(now.minute);
}

static String mss(int32_t secs)
{
  if (secs < 0) secs = 0;
  char b[12];
  snprintf(b, sizeof(b), "%d:%02d", (int)(secs / 60), (int)(secs % 60));
  return b;
}

static bool blinkOn(uint32_t period = 500) { return (millis() / period) % 2 == 0; }

// s as a quoted JSON string: quote, backslash and control characters escaped; UTF-8 passes through as it is.
static String jsonString(const String &s)
{
  String out;
  out.reserve(s.length() + 2);
  out += '"';
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if ((uint8_t)c < 0x20) {
      char esc[8];
      snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)(uint8_t)c);
      out += esc;
    } else {
      out += c;
    }
  }
  out += '"';
  return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// Alarm schedule
// ---------------------------------------------------------------------------------------------------------------------

// Day of the week as the alarm day bits count it: 0 = Monday .. 6 = Sunday.
static int alarmDay(const DateTime &now) { return (weekday(now.year, now.month, now.day) + 6) % 7; }

// Minutes from now until alarm a rings next, -1 when it is off. An alarm at this very minute counts as a week (or, for
// "once", a day) away: it has rung or is ringing.
static int minutesUntil(const Alarm &a, const DateTime &now)
{
  if (!a.on) return -1;
  int now_min = now.hour * 60 + now.minute, at = a.hour * 60 + a.minute, today = alarmDay(now);
  for (int k = 0; k <= 7; k++) {
    int delta = k * 1440 + at - now_min;
    if (delta <= 0) continue;
    if (!a.days || (a.days & (1 << ((today + k) % 7)))) return delta;
  }
  return -1;
}

static int nextAlarm(const DateTime &now)
{
  int best = -1, best_min = 0;
  for (int i = 0; i < settings::alarmCount(); i++) {
    int m = minutesUntil(settings::alarm(i), now);
    if (m >= 0 && (best < 0 || m < best_min)) best = i, best_min = m;
  }
  return best;
}

// The alarm the clock page shows and its taps change: the ringing one, the one just tapped, the next to ring, or (all
// off) the last one picked. -1 when there are none.
static int shownAlarm(const DateTime &now)
{
  int n = settings::alarmCount();
  if (!n) return -1;
  if (ringing && ring_alarm >= 0 && ring_alarm < n) return ring_alarm;
  if (picked_ms && millis() - picked_ms < ALARM_PICK_MS && picked_alarm < n) return picked_alarm;
  int next = nextAlarm(now);
  return next >= 0 ? next : constrain(picked_alarm, 0, n - 1);
}

// The days of an alarm in a few letters, for the clock: MON-FRI, SAT-SUN, DAILY, ONCE, TUE, or M-W-F--.
static String alarmDaysLabel(uint8_t days)
{
  static const char *const EN[] = { "MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN" };
  static const char *const TR[] = { "PZT", "SAL", "ÇAR", "PER", "CUM", "CMT", "PAZ" };
  static const char *const LETTERS_EN[] = { "M", "T", "W", "T", "F", "S", "S" };
  static const char *const LETTERS_TR[] = { "P", "S", "Ç", "P", "C", "C", "P" };
  bool tr = settings::tr();
  days &= settings::DAYS_ALL;
  if (!days) return L("ONCE", "BİR KEZ");
  if (days == settings::DAYS_ALL) return L("DAILY", "HER GÜN");
  if (days == settings::DAYS_WEEKDAYS) return L("MON-FRI", "PZT-CUM");
  if (days == settings::DAYS_WEEKEND) return L("SAT-SUN", "CMT-PAZ");
  for (int d = 0; d < 7; d++)
    if (days == (1 << d)) return (tr ? TR : EN)[d];
  String s;
  for (int d = 0; d < 7; d++) s += (days & (1 << d)) ? (tr ? LETTERS_TR : LETTERS_EN)[d] : "-";
  return s;
}

// Changes the shown alarm (creating the first one if there is none), keeps it picked for the next taps, and beeps.
static void editShownAlarm(const DateTime &now, void (*edit)(Alarm &))
{
  int i = shownAlarm(now);
  Alarm a;
  if (i < 0) {
    i = 0;
    a.days = settings::DAYS_ALL;
  } else {
    a = settings::alarm(i);
  }
  edit(a);
  if (!settings::setAlarm(i, a)) Serial.println("alarm: could not write the settings file");
  picked_alarm = i;
  picked_ms = millis();
  Radio_Beep(a.on ? 1046 : 523, 60);
  state.dirty = true;
}

static bool anyAlarmOn()
{
  for (int i = 0; i < settings::alarmCount(); i++)
    if (settings::alarm(i).on) return true;
  return false;
}

// What the clock page shows of the alarms.
struct AlarmView {
  String time, days;  // "07:30" and "MON-FRI" ("--:--" and "ALARM" without any alarm)
  bool on, lit, any_on;
};

static AlarmView alarmView(const DateTime &now)
{
  AlarmView v;
  int i = shownAlarm(now);
  const Alarm &a = settings::alarm(i);
  v.time = i < 0 ? String("--:--") : two(a.hour) + ":" + two(a.minute);
  v.days = i < 0 ? String("ALARM") : alarmDaysLabel(a.days);
  v.on = a.on || (ringing && i == ring_alarm);  // a "once" alarm switched itself off when it started ringing
  v.lit = v.on && (!ringing || blinkOn(300));
  v.any_on = v.on || anyAlarmOn();
  return v;
}

// ---------------------------------------------------------------------------------------------------------------------
// Alarm and timer logic
// ---------------------------------------------------------------------------------------------------------------------

static void stopAlarm()
{
  if (radio_by_alarm) Radio_Stop();
  if (ringing) Radio_SetVolume(prefs.getUChar("volume", 30));  // startAlarm may have raised it
  ringing = false;
  radio_by_alarm = false;
  ring_alarm = -1;
  state.dirty = true;
}

static void startAlarm()
{
  ringing = true;
  ring_start_ms = millis();
  ring_beep_ms = 0;
  board().setDisplayOn(true);
  state.mode = Mode::Clock;
  state.mode_until_ms = 0;
  state.dirty = true;
  if (Radio_Volume() < ALARM_MIN_VOLUME) Radio_SetVolume(ALARM_MIN_VOLUME);  // the beeps follow it too; not saved
  if (!Radio_On()) {
    radio_by_alarm = true;
    // a card missing when last read is tried again (it may have been put in since); the ringing tick falls back to
    // the station if it is still missing
    alarm_on_card = settings::alarmCard();
    if (alarm_on_card) Radio_PlayCard(-1);  // the music page's track, from its start
    else Radio_Play(Radio_Station());
    Radio_RampVolume(60000);
  }
}

// "HH:MM" into a; false when it does not read.
static bool parseAlarmTime(const String &hm, Alarm &a)
{
  int colon = hm.indexOf(':');
  if (colon <= 0 || !isDigit(hm[0]) || !isDigit(hm[colon + 1])) return false;
  int h = hm.toInt(), m = hm.substring(colon + 1).toInt();
  if (h > 23 || m > 59) return false;
  a.hour = h;
  a.minute = m;
  return true;
}

// POST /cmd name=alarm: "ring" | "stop" | "add HH:MM [days]" | "[N ]on" | "[N ]off" | "[N ]HH:MM" (switches it on) |
// "[N ]days 12345" | "N delete". N is the alarm's place in the list from 0 (default 0, created if there is none); days
// as in the settings file (1 = Monday .. 7 = Sunday, once, daily, weekdays, weekend).
static void alarmCommand(String arg)
{
  arg.trim();
  if (arg == "ring") {
    ring_alarm = -1;
    startAlarm();
    return;
  }
  if (arg == "stop") {
    stopAlarm();
    return;
  }
  int n = settings::alarmCount();
  Alarm a;
  a.on = true;
  a.days = settings::DAYS_ALL;
  if (arg.startsWith("add ")) {
    String rest = arg.substring(4);
    rest.trim();
    int sp = rest.indexOf(' ');
    if (n >= settings::MAX_ALARMS || !parseAlarmTime(sp < 0 ? rest : rest.substring(0, sp), a)) return;
    if (sp > 0 && !settings::parseDays(rest.substring(sp + 1), a.days)) return;
    settings::setAlarm(n, a);
    return;
  }
  int i = 0, sp = arg.indexOf(' ');
  if (sp > 0 && isDigit(arg[0]) && arg.substring(0, sp).indexOf(':') < 0) {
    i = arg.toInt();
    arg = arg.substring(sp + 1);
    arg.trim();
  }
  if (i < 0 || i > n || i >= settings::MAX_ALARMS) return;
  if (arg == "delete") {
    if (i == n) return;
    Alarm list[settings::MAX_ALARMS];
    int k = 0;
    for (int j = 0; j < n; j++)
      if (j != i) list[k++] = settings::alarm(j);
    settings::setAlarms(list, k);
    picked_ms = 0;
    return;
  }
  if (i < n) a = settings::alarm(i);
  if (arg == "on" || arg == "off") a.on = arg == "on";
  else if (arg.startsWith("days ")) {
    if (!settings::parseDays(arg.substring(5), a.days)) return;
  } else if (parseAlarmTime(arg, a)) a.on = true;
  else return;
  settings::setAlarm(i, a);
}

// Minutes of the clock since 1 January 1970 (a Thursday), local time.
static int32_t minuteSerial(const DateTime &t)
{
  int y = t.month < 3 ? t.year - 1 : t.year, m = (t.month + 9) % 12;  // years from March: the leap day comes last
  int32_t days = 365 * y + y / 4 - y / 100 + y / 400 + (m * 306 + 5) / 10 + t.day - 1 - 719468;
  return days * 1440 + t.hour * 60 + t.minute;
}

// Once per minute of the clock: rings for the alarms due since the last check (on that day's weekday, or once). That is
// normally this minute alone; it is more after the Wi-Fi setup held up the start (the first check looks back to the
// minute the board started) or when the clock was set a little forward. After a longer gap or a step back only this
// minute counts. A "once" alarm switches itself off as it rings. Two alarms due together ring once.
static void checkAlarms(const DateTime &now)
{
  int32_t minute = minuteSerial(now);
  if (minute == alarm_checked) return;
  int32_t from = alarm_checked;  // checked up to and including this minute
  if (from == INT32_MIN) from = (int32_t)(((int64_t)minute * 60 + now.second - millis() / 1000) / 60) - 1;
  if (from >= minute || minute - from > ALARM_CATCHUP_MIN) from = minute - 1;
  alarm_checked = minute;
  for (int i = 0; i < settings::alarmCount(); i++) {
    Alarm a = settings::alarm(i);
    int32_t due = minute - minute % 1440 + a.hour * 60 + a.minute;
    if (due > minute) due -= 1440;  // later today: its last time was yesterday
    int day = 1 << ((due / 1440 + 3) % 7);  // bit 0 = Monday
    if (!a.on || due <= from || (a.days && !(a.days & day))) continue;
    if (!a.days) {
      a.on = false;
      if (!settings::setAlarm(i, a)) Serial.println("alarm: could not write the settings file");
    }
    if (!ringing) {
      ring_alarm = i;
      startAlarm();
    }
  }
}

static int32_t eggLeftMs()
{
  switch (phase) {
    case Phase::Idle: return egg_set_s * 1000;
    case Phase::Paused: return egg_left_ms;
    case Phase::Running: return max<int32_t>(0, (int32_t)(egg_end_ms - millis()));
    default: return 0;
  }
}

static void timerTick()
{
  if (phase == Phase::Running && (int32_t)(egg_end_ms - millis()) <= 0) {
    phase = Phase::Done;
    egg_done_ms = millis();
    egg_beep_ms = 0;
    board().setDisplayOn(true);
    state.mode = Mode::Timer;
    state.mode_until_ms = 0;
    state.dirty = true;
  }
  if (phase == Phase::Done) {
    if (millis() - egg_done_ms > EGG_RING_MS) {
      phase = Phase::Idle;
      state.dirty = true;
    } else if (millis() - egg_beep_ms > 1600) {
      egg_beep_ms = millis();
      Radio_Beep(1318, 110, 2, 90);
    }
  }
}

static void timerStartPause()
{
  switch (phase) {
    case Phase::Idle:
      if (egg_set_s <= 0) return;
      egg_end_ms = millis() + egg_set_s * 1000;
      phase = Phase::Running;
      Radio_Beep(880, 60);
      break;
    case Phase::Running:
      egg_left_ms = eggLeftMs();
      phase = Phase::Paused;
      break;
    case Phase::Paused:
      egg_end_ms = millis() + egg_left_ms;
      phase = Phase::Running;
      break;
    case Phase::Done: phase = Phase::Idle; break;
  }
  state.dirty = true;
}

static void timerReset()
{
  phase = Phase::Idle;
  state.dirty = true;
}

static void eggSet(int32_t secs)
{
  egg_set_s = constrain(secs, 0, 99 * 60);
  prefs.putUShort("egg", egg_set_s);
  phase = Phase::Idle;
  state.dirty = true;
}

// Minutes on or off: the running clock, the paused one, a ringing one (counts again) or the setting.
static void eggAddMinutes(int m)
{
  int32_t d = m * 60000;
  if (phase == Phase::Running) {
    int32_t left = max<int32_t>(0, (int32_t)(egg_end_ms - millis()));
    egg_end_ms = millis() + constrain(left + d, 1000, 99 * 60000);
  } else if (phase == Phase::Paused) {
    egg_left_ms = constrain(egg_left_ms + d, 1000, 99 * 60000);
  } else if (phase == Phase::Done) {
    if (m > 0) {
      egg_end_ms = millis() + d;
      phase = Phase::Running;
    }
  } else {
    eggSet(egg_set_s + m * 60);
  }
  state.dirty = true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------------------------------------------------

// The battery percent the clock shows, or -1 for none: unknown, or full (100 % is a cell held at the top on USB, which
// says nothing worth a glance).
static int clockBattery()
{
  if (state.batt_pct < 0 || state.batt_v <= 0 || state.batt_pct >= 100) return -1;
  return state.batt_pct;
}

// Battery level under the seconds: outline, fill by percent, the number; a bolt while charging (state.charging, which
// the battery code infers from the voltage: the board has no charge pin).
static void drawBatteryBadge(const DateTime &now)
{
  if (clockBattery() < 0) return;
  bool charging = state.charging;
  int pct = constrain(state.batt_pct, 0, 100);
  int x = 412, y = 122;
  uint16_t ink = pct <= 15 && !charging ? HOT : DIM;
  frame(x, y, 34, 18, ink);
  rect(x + 34, y + 5, 3, 8, ink);
  rect(x + 3, y + 3, 28 * pct / 100, 12, ink);
  if (charging) {
    static const char *const BOLT[] = { "..##", ".##.", "####", ".##.", "##.." };
    sprite(BOLT, 5, x + 42, y + 4, 2, HOT);
  }
  char buf[8];
  snprintf(buf, sizeof(buf), "%d%%", pct);
  text(buf, x, y + 26, 2, DIM_INK);
}

// Seconds as one magenta dot walking clockwise around the screen edge: 60 stops from the top middle, faint marks at
// the empty ones.
static void drawSecondDot(int second)
{
  const int x0 = 4, y0 = 4, x1 = W - 5, y1 = H - 5;
  const float w = x1 - x0, h = y1 - y0, per = 2 * (w + h);
  auto at = [&](int i, int &x, int &y) {
    float d = fmodf(w / 2 + i * per / 60, per);  // start at the top middle
    if (d < w) x = x0 + d, y = y0;
    else if ((d -= w) < h) x = x1, y = y0 + d;
    else if ((d -= h) < w) x = x1 - d, y = y1;
    else x = x0, y = y1 - (d - w);
  };
  for (int i = 0; i < 60; i++) {
    int x, y;
    at(i, x, y);
    rect(x - 1, y - 1, i % 5 ? 2 : 3, i % 5 ? 2 : 3, i % 15 ? GHOST : DIM);
  }
  int x, y;
  at(second, x, y);
  rect(x - 6, y - 6, 12, 12, HOTH);
  rect(x - 4, y - 4, 8, 8, HOT);
}

// What the drawn clock faces (the machine themes' and the font face) show.
static ClockFace clockFace(const DateTime &now)
{
  int wd = weekday(now.year, now.month, now.day);
  String date = String(now.day) + " " + monthName(now.month);
  AlarmView al = alarmView(now);
  return { hhmm(now), String(weekdayName(wd)) + " " + date,
           String(weekdayName(wd, true)) + " " + String(now.day) + " " + monthTitle(now.month),
           ringing ? String(L("WAKE UP!", "UYAN!")) : al.time,
           al.lit, ringing, now.second % 2 == 0, clockBattery(), state.charging,
           String(weekdayName(wd, true)), String(weekdayName(wd)), date,
           settings::h24() ? "24H" : now.hour < 12 ? "AM" : "PM",
           al.time, al.on, now.second,
           UpdateCheck_Newer(), al.days, al.any_on };
}

static void drawClock(const DateTime &now)
{
  if (settings::fontFace()) {
    FontFace_Draw(clockFace(now));
    return;
  }
  if (theme::current() != theme::VFD) {
    if (theme::current() == theme::C64 || !RetroWorld_Draw()) clear();
    ClockFaces_Draw(clockFace(now));
    return;
  }
  clear();
  String hm = hhmm(now);
  // VFD draws ghost 8s, so the digits fill their cells; the machines show only the lit ones, which leaves a gap on the left
  seg(hm.c_str(), theme::current() == theme::VFD ? 20 : 10, 24, 78, 124, 12, 12, { LIT, HALO, GHOST });
  drawSecondDot(now.second);
  AlarmView al = alarmView(now);
  bool alarm_lit = al.lit;
  text("AL", 412, 26, 2, al.any_on ? HOT_INK : GHOST_INK);
  if (settings::h24()) text("24H", 412, 48, 2, GHOST_INK);
  else text(now.hour < 12 ? "AM" : "PM", 412, 48, 2, DIM_INK);
  text(weekdayName(weekday(now.year, now.month, now.day)), 492, 26, 3, 2, LIT_INK);
  String date = String(now.day) + " " + monthName(now.month);
  text(date.c_str(), 492, 54, 2, DIM_INK);
  rect(492, 80, 132, 1, GHOST);

  static const char *const BELL[] = { "...#...", "..###..", ".#####.", ".#####.", ".#####.", "#######", "...#..." };
  if (alarm_lit) {
    sprite(BELL, 7, 491, 93, 2, HOTH);
    sprite(BELL, 7, 493, 95, 2, HOTH);
    sprite(BELL, 7, 492, 94, 2, HOT);
  } else {
    sprite(BELL, 7, 492, 94, 2, GHOST);
  }
  if (*UpdateCheck_Newer()) {  // a newer release exists (Settings > About has the details)
    static const char *const ARROW[] = { "..#..", ".###.", "#.#.#", "..#..", "..#.." };
    sprite(ARROW, 5, 412, 88, 2, HOT);
    text(L("NEW", "YENİ"), 428, 88, 2, DIM_INK);
  }
  text(ringing ? L("WAKE UP!", "UYAN!") : al.days.c_str(), 512, 96, 2, alarm_lit ? HOT_INK : GHOST_INK);
  seg(al.time.c_str(), 492, 120, 24, 40, 5, 5, al.on ? HOT_INK : Ink{ DIM });
  drawBatteryBadge(now);
}

static void drawVolumeBar(int x, int y)
{
  int v = Radio_Volume();
  int end = text(L("VOL", "SES"), x, y, 2, LIT_INK) + 10;
  for (int i = 0; i < 20; i++) {
    bool on = v >= (i + 1) * 5;
    if (on) rect(end + i * 12 - 1, y - 1, 10, 16, HALO);
    rect(end + i * 12, y, 8, 14, on ? LIT : GHOST);
  }
}

static bool radio_world = false;

// What the radio page shows, for both kinds of look. A card track playing counts as the radio stopped.
static RadioFaceData radioFace(const DateTime &now)
{
  int st = constrain(Radio_Station(), 0, settings::stationCount() - 1);
  const RadioStation &s = settings::station(st);
  RadioState rs = Radio_StateOf(RadioSource::Stream);
  RadioFaceData f;
  f.channel = "CH " + two(st + 1);
  f.genre = settings::group(s.group).name;
  f.genre.toUpperCase();
  f.station = s.name;
  f.time = hhmm(now);
  f.playing = rs == RadioState::Playing;
  f.failed = rs == RadioState::Failed;
  f.station_index = st;
  f.station_count = settings::stationCount();
  f.show_volume = volume_shown_ms && millis() - volume_shown_ms < VOLUME_SHOW_MS;
  f.volume = Radio_Volume();
  f.volume_label = L("VOL", "SES");
  f.group = s.group;
  f.groups = settings::groupCount();
  for (int i = 0; i < f.groups; i++) {
    f.genres[i] = settings::group(i).key;
    f.genres[i].toUpperCase();
  }
  String dots = String("...").substring(0, (millis() / 400) % 4);
  switch (rs) {
    case RadioState::Paused:  // never for a stream
    case RadioState::Off:
      f.line = L("STOPPED: TAP TO PLAY", "DURDU · DOKUN: ÇAL");  // 20 machine cells fit beside the companion
      f.line_vfd = L("STOPPED · TAP TO PLAY", "DURDU · ÇALMAK İÇİN DOKUN");
      break;
    case RadioState::Connecting:
      f.line = f.line_vfd = String(L("CONNECTING", "BAĞLANIYOR")) + dots;
      break;
    case RadioState::Failed:
      f.line = L("NO SIGNAL: TAP AGAIN", "BAĞLANAMADI · DOKUN");
      f.line_vfd = L("NO SIGNAL · TAP TO RETRY", "BAĞLANAMADI · TEKRAR DOKUN");
      break;
    case RadioState::Playing:
      f.line = Radio_Title();
      if (!f.line.length()) f.line = L("LIVE", "CANLI YAYIN");
      f.line_vfd = f.line;
      break;
  }
  return f;
}

// The radio page (and the music page) in the VFD look.
static void drawRadioVfd(const RadioFaceData &f)
{
  clear();
  text(f.channel.c_str(), 16, 10, 2, DIM_INK);
  text(f.genre.c_str(), 96, 10, 2, LIT_INK);
  text("STEREO", 440, 10, 2, f.playing ? HOT_INK : GHOST_INK);
  text(f.time.c_str(), 568, 10, 2, DIM_INK);

  bool slot = RadioFace_Slot();  // the companion left of the equalizer takes the right end of the name and dial
  int right = slot ? 336 : 400;
  char name[17];
  snprintf(name, sizeof(name), slot ? "%-13.13s" : "%-16s", f.station.c_str());
  text(name, 16, 36, 4, 3, { LIT, HALO, GHOST });

  // line under the name: volume while it changes, else what is playing
  if (f.show_volume) {
    drawVolumeBar(16, 78);
  } else {
    const String &line = f.line_vfd;
    Ink ink = f.failed ? HOT_INK : DIM_INK;
    int w = textWidth(line.c_str(), 2), box = right + 12 - 16;
    clip(16, 70, right + 12, 100);
    if (w <= box) {
      text(line.c_str(), 16, 80, 2, ink);
    } else {
      int span = w + 60, off = (millis() / 30) % span;
      text(line.c_str(), 16 - off, 80, 2, ink);
      text(line.c_str(), 16 - off + span, 80, 2, ink);
    }
    noClip();
  }

  // tuning dial with the needle on this station
  for (int x = 16; x <= right; x += 8) {
    bool major = (x - 16) % 64 == 0;
    rect(x, major ? 106 : 110, major ? 2 : 1, major ? 10 : 6, major ? DIM : GHOST);
  }
  int nx = 16 + f.station_index * (right - 16) / max(f.station_count - 1, 1);
  rect(nx - 3, 100, 6, 22, HOTH);
  rect(nx - 1, 102, 2, 18, HOT);

  RadioFace_DrawSlot();
  RadioFace_DrawEq();

  // genre presets
  for (int i = 0; i < f.groups; i++) {
    int x = 16 + i * 87;
    bool cur = i == f.group;
    frame(x, 136, 83, 28, cur ? DIM : GHOST);
    const char *n = f.genres[i].c_str();
    text(n, x + 41 - textWidth(n, 2) / 2, 143, 2, cur ? LIT_INK : GHOST_INK);
  }
}

// The backdrop behind the machine looks' radio and music pages.
static void radioBackdrop()
{
  if (theme::current() == theme::AMIGA) {
    if (!RetroPicture_Draw("radio_amiga") && !RetroWorld_Draw()) clear();
  } else clear(theme::current() == theme::C64 ? px::rgb(53, 40, 121) : 0);
}

// What the music page shows: the card's current track, in the radio page's faces; the keys are the transport.
static RadioFaceData musicFace(const DateTime &now)
{
  RadioState rs = Radio_StateOf(RadioSource::Card);
  CardStatus cs = Radio_Card();
  int n = Radio_TrackCount(), t = constrain(Radio_Track(), 0, max(n - 1, 0));
  String path = Radio_TrackPath();
  if (!path.length()) path = Radio_CardPath(t);
  RadioFaceData f;
  f.channel = n ? "SD " + two(t + 1) : String("SD --");
  int slash = path.lastIndexOf('/');
  String folder = slash > 0 ? path.substring(path.lastIndexOf('/', slash - 1) + 1, slash) : String("SD");
  folder.toUpperCase();
  f.genre = folder;
  if (cs != CardStatus::Ready) {
    f.station = L("MUSIC", "MÜZİK");  // no card, an empty one, or a scan running: no track to name
  } else if (Radio_TrackPath().length()) {
    f.station = Radio_TrackTitle();  // a track has been opened: its tag or file name
  } else if (path.length()) {
    f.station = path.substring(slash + 1);  // nothing played yet: the file name of the current one
    int dot = f.station.lastIndexOf('.');
    if (dot > 0) f.station = f.station.substring(0, dot);
  } else {
    f.station = L("MUSIC", "MÜZİK");
  }
  f.time = hhmm(now);
  f.playing = rs == RadioState::Playing;
  f.failed = rs == RadioState::Failed || cs == CardStatus::NoCard;
  f.station_index = t;
  f.station_count = max(n, 1);
  f.show_volume = volume_shown_ms && millis() - volume_shown_ms < VOLUME_SHOW_MS;
  f.volume = Radio_Volume();
  f.volume_label = L("VOL", "SES");
  f.groups = 4;
  f.genres[0] = L("PREV", "GERİ");
  f.genres[1] = rs == RadioState::Playing ? L("PAUSE", "DUR") : L("PLAY", "ÇAL");
  f.genres[2] = L("NEXT", "İLERİ");
  f.genres[3] = L("SHUF", "KARIŞ");  // five letters fit a key in every look
  f.group = Radio_CardShuffled() ? 3 : -1;
  String dots = String("...").substring(0, (millis() / 400) % 4);
  if (cs == CardStatus::NoCard) f.line = L("NO CARD: FAT32, /MUSIC", "KART YOK: FAT32, /MUSIC");
  else if (cs == CardStatus::Empty) f.line = L("NO MP3 ON THE CARD", "KARTTA MP3 YOK");
  else if (cs == CardStatus::Unknown) f.line = String(L("READING", "OKUNUYOR")) + dots;
  else switch (rs) {
    case RadioState::Off: f.line = L("STOPPED: TAP TO PLAY", "DURDU · DOKUN: ÇAL"); break;
    case RadioState::Connecting: f.line = String(L("READING", "OKUNUYOR")) + dots; break;
    case RadioState::Paused: f.line = L("PAUSED: TAP TO PLAY", "DURAKLADI · DOKUN: ÇAL"); break;
    case RadioState::Failed: f.line = L("CAN'T PLAY THESE FILES", "BU DOSYALAR ÇALINAMIYOR"); break;
    case RadioState::Playing:
      f.line = Radio_TrackArtist();
      if (!f.line.length()) {
        f.line = mss((int32_t)Radio_TrackPosS());
        if (Radio_TrackLenS()) f.line += " / " + mss((int32_t)Radio_TrackLenS());
      }
      break;
  }
  f.line_vfd = f.line;
  return f;
}

static bool music_probed = false;  // the first visit reads the card, so the page shows what is on it

static void drawMusic(const DateTime &now)
{
  if (!music_probed && Radio_Card() == CardStatus::Unknown) {
    music_probed = true;
    Radio_CardRescan();
  }
  RadioFaceData f = musicFace(now);
  radio_world = theme::current() != theme::VFD;
  if (!radio_world) {
    drawRadioVfd(f);
    return;
  }
  radioBackdrop();
  RadioFaces_Draw(f);
}

static void drawRadio(const DateTime &now)
{
  RadioFaceData f = radioFace(now);
  radio_world = theme::current() != theme::VFD;
  if (!radio_world) {
    drawRadioVfd(f);
    return;
  }
  radioBackdrop();
  RadioFaces_Draw(f);
}

// The sky over the desk, one 100x34 dot matrix (4 px pitch) right of the readings: the weather itself fills it, a
// striped synthwave sun, a crescent with stars, drifting clouds in two layers, rain, snow, fog bands, lightning.

static constexpr int SKY_X = 232, SKY_C = 100, SKY_R = 34;
static uint16_t sky[SKY_R][SKY_C];

static uint32_t hash32(uint32_t v)
{
  v ^= v >> 16;
  v *= 0x7feb352d;
  v ^= v >> 15;
  v *= 0x846ca68b;
  return v ^ (v >> 16);
}

static void put(int c, int r, uint16_t col)
{
  if (c >= 0 && c < SKY_C && r >= 0 && r < SKY_R) sky[r][c] = col;
}

static float wrap(float v, float span)
{
  v = fmodf(v, span);
  return v < 0 ? v + span : v;
}

// Puffy cloud shape inside a w x h box: four overlapping puffs on a flat base.
static bool inCloud(float lx, float ly, float w, float h)
{
  if (ly < 0 || ly > h - 1 || lx < 0 || lx > w) return false;
  auto in = [&](float cx, float cy, float r) { return (lx - cx) * (lx - cx) + (ly - cy) * (ly - cy) <= r * r; };
  return in(0.20f * w, 0.70f * h, 0.30f * h) || in(0.42f * w, 0.45f * h, 0.45f * h) ||
         in(0.66f * w, 0.52f * h, 0.40f * h) || in(0.84f * w, 0.72f * h, 0.28f * h) ||
         (lx >= 0.20f * w && lx <= 0.84f * w && ly >= 0.70f * h);
}

// Filled cloud with a lit rim; it hides whatever was stamped behind it.
static void stampCloud(float x, int y, int w, int h, uint16_t fill, uint16_t edge)
{
  for (int r = max(0, y); r < min(SKY_R, y + h); r++) {
    for (int c = max(0, (int)floorf(x)); c < min(SKY_C, (int)ceilf(x + w) + 1); c++) {
      float lx = c - x, ly = r - y;
      if (!inCloud(lx, ly, w, h)) continue;
      bool rim = !inCloud(lx - 1, ly, w, h) || !inCloud(lx + 1, ly, w, h) || !inCloud(lx, ly - 1, w, h) ||
                 !inCloud(lx, ly + 1, w, h);
      sky[r][c] = rim ? edge : fill;
    }
  }
}

// A row of clouds wrapping around the sky: n clouds of w x h at row y, drifting right at speed cells per second.
static void cloudRow(uint32_t t, int n, int w, int h, int y, float speed, int seed, uint16_t fill, uint16_t edge)
{
  float span = SKY_C + w + 6;
  for (int i = 0; i < n; i++) {
    float x = wrap(i * span / n + seed + t * speed / 1000.0f, span) - w - 3;
    int dy = (int)(hash32(seed * 7 + i) % 5) - 2;
    stampCloud(x, y + dy, w, h, fill, edge);
  }
}

// A low, closed cloud deck for rain and snow: two layers, the front one lit.
static void overcast(uint32_t t, bool flash)
{
  cloudRow(t, 4, 40, 16, -6, 0.5f, 11, GHOST, DIM);
  cloudRow(t, 3, 48, 18, -2, 0.9f, 40, flash ? DIM : HALO, flash ? HOT : LIT);
}

static void sun(int cx, int cy, int rad, uint32_t t)
{
  for (int k = 0; k < 12; k++) {  // rays, turning slowly
    float a = k * PI / 6 + t * 0.00012f;
    int len = k % 2 ? 2 : 4;
    for (int d = rad + 3; d < rad + 3 + len; d++) put(cx + lroundf(cosf(a) * d), cy + lroundf(sinf(a) * d), DIM);
  }
  for (int r = -rad; r <= rad; r++) {
    // synthwave stripes, wider towards the bottom
    if (r > rad / 4 && ((r - rad / 4) % 3 == 1 || (r > rad / 2 && (r - rad / 4) % 3 == 2))) continue;
    for (int c = -rad; c <= rad; c++) {
      if (c * c + r * r <= rad * rad + rad) put(cx + c, cy + r, HOT);
    }
  }
}

static void stars(uint32_t t, int n)
{
  for (int i = 0; i < n; i++) {
    uint32_t h = hash32(i + 1);
    int c = h % SKY_C, r = (h >> 8) % SKY_R;
    uint32_t tw = (t / 400 + (h >> 16)) % 9;
    if (tw < 7) put(c, r, tw == 0 ? LIT : (i % 3 ? GHOST : DIM));
  }
  uint32_t ph = t % 11000;  // a shooting star every 11 s
  if (ph < 700) {
    uint32_t h = hash32(t / 11000);
    float p = ph / 700.0f;
    int c0 = 10 + h % 50, r0 = 2 + (h >> 8) % 6;
    for (int k = 0; k < 6; k++) {
      float q = p - k * 0.04f;
      if (q < 0) break;
      put(c0 + lroundf(q * 40), r0 + lroundf(q * 14), k == 0 ? HOT : DIM);
    }
  }
}

static void moon(int cx, int cy, int rad)
{
  for (int r = -rad; r <= rad; r++) {
    for (int c = -rad; c <= rad; c++) {
      if (c * c + r * r > rad * rad + rad) continue;
      int bc = c - rad / 2 - 1, br = r + rad / 3;  // the bite that makes it a crescent
      put(cx + c, cy + r, bc * bc + br * br <= rad * rad ? GHOST : LIT);
    }
  }
}

static void rain(uint32_t t, int n, float rows_per_s, float slant, bool streak)
{
  for (int i = 0; i < n; i++) {
    uint32_t h = hash32(i * 13 + 5);
    float y = 8 + wrap((h >> 8) % 26 + t * rows_per_s / 1000.0f, 27);
    float x = (h % (SKY_C + 12)) - (y - 8) * slant;
    int c = lroundf(x), r = (int)y;
    put(c, r, LIT);
    if (streak) put(lroundf(x + slant), r - 1, DIM);
  }
}

static void snow(uint32_t t)
{
  for (int i = 0; i < 42; i++) {
    uint32_t h = hash32(i * 29 + 3);
    float y = 9 + wrap((h >> 8) % 25 + t * 3.2f / 1000.0f * (1 + (h >> 20) % 3 * 0.3f), 26);
    int c = lroundf((h % SKY_C) + sinf(t * 0.0012f + i) * 1.6f), r = (int)y;
    if (i % 3 == 0) {  // a big flake
      put(c, r, LIT);
      put(c - 1, r, DIM);
      put(c + 1, r, DIM);
      put(c, r - 1, DIM);
      put(c, r + 1, DIM);
    } else {
      put(c, r, i % 2 ? LIT : DIM);
    }
  }
}

// A forked bolt every 4.6 s; true during its first flash.
static bool bolt(uint32_t t)
{
  uint32_t ph = t % 4600;
  if (ph > 300) return false;
  uint32_t seed = t / 4600;
  int c = 14 + hash32(seed) % 76;
  for (int r = 12; r < SKY_R; r++) {
    c += (int)(hash32(seed * 31 + r) % 3) - 1;
    put(c, r, HOT);
    if (r == 20) {  // a short fork
      for (int k = 1; k < 6; k++) put(c + k, r + k, HOT);
    }
  }
  return ph < 90;
}

static void fog(uint32_t t)
{
  for (int k = 0; k < 8; k++) {
    int r = 2 + k * 4 + (k % 2);
    float off = t * (0.8f + k * 0.25f) / 1000.0f * (k % 2 ? 1 : -1);
    int len = 9 + (k * 5) % 8;
    for (int c = 0; c < SKY_C; c++) {
      if (wrap(c + off + k * 7, 24) < len) put(c, r, k % 2 ? DIM : HALO);
    }
  }
}

static void drawSky(Sky s, bool day)
{
  uint32_t t = millis();
  memset(sky, 0, sizeof(sky));
  switch (s) {
    case Sky::Clear:
      if (day) {
        sun(50, 17, 10, t);
      } else {
        stars(t, 60);
        moon(66, 13, 9);
      }
      break;
    case Sky::PartCloud:
      if (day) {
        sun(34, 15, 9, t);
      } else {
        stars(t, 40);
        moon(34, 12, 8);
      }
      cloudRow(t, 2, 40, 16, 13, 1.1f, 30, HALO, LIT);
      break;
    case Sky::Cloud:
      cloudRow(t, 4, 40, 16, 0, 0.5f, 11, GHOST, DIM);
      cloudRow(t, 3, 48, 18, 9, 0.9f, 40, HALO, LIT);
      cloudRow(t, 2, 44, 17, 18, 1.4f, 77, HALO, LIT);
      break;
    case Sky::Fog: fog(t); break;
    case Sky::Drizzle:
      rain(t, 28, 9, 0.15f, false);
      overcast(t, false);
      break;
    case Sky::Rain:
      rain(t, 55, 16, 0.3f, true);
      overcast(t, false);
      break;
    case Sky::Shower:
      rain(t, 90, 22, 0.5f, true);
      overcast(t, false);
      break;
    case Sky::Snow:
      snow(t);
      overcast(t, false);
      break;
    case Sky::Storm: {
      rain(t, 80, 22, 0.5f, true);
      bool flash = bolt(t);
      overcast(t, flash);
      break;
    }
    default: stars(t, 20); break;
  }

  // matrix: unlit dots faint, lit ones with their glow
  for (int r = 0; r < SKY_R; r++) {
    for (int c = 0; c < SKY_C; c++) {
      uint16_t col = sky[r][c];
      if (col == LIT || col == HOT) rect(SKY_X + c * 4 - 1, r * 4 - 1, 5, 5, col == HOT ? HOTH : HALO);
    }
  }
  for (int r = 0; r < SKY_R; r++) {
    for (int c = 0; c < SKY_C; c++) {
      uint16_t col = sky[r][c];
      rect(SKY_X + c * 4, r * 4, 3, 3, col ? col : FAINT);
    }
  }
}

// Small icons for the next days, 9 dots wide.
static void skyIcon(Sky s, int x, int y)
{
  static const char *const SUN[] = { ".#..#..#.", "..#####..", "#.#####.#", "..#####..", ".#..#..#." };
  static const char *const PART[] = { "..#......", "#.###....", ".####.##.", "#.##....#", "..#######" };
  static const char *const CLOUD[] = { "...###...", ".##...##.", "#.......#", "#########", "........." };
  static const char *const FOG[] = { "#########", ".........", ".#######.", ".........", "#########" };
  static const char *const RAIN[] = { "...###...", ".##...##.", "#########", ".#..#..#.", "#..#..#.." };
  static const char *const SNOW[] = { "...###...", ".##...##.", "#########", ".#..#..#.", "...#..#.." };
  static const char *const STORM[] = { "...###...", ".##...##.", "#########", "....##...", "...##...." };
  const char *const *rows = CLOUD;
  uint16_t col = LIT;
  switch (s) {
    case Sky::Clear: rows = SUN; col = HOT; break;
    case Sky::PartCloud: rows = PART; break;
    case Sky::Fog: rows = FOG; break;
    case Sky::Drizzle:
    case Sky::Rain:
    case Sky::Shower: rows = RAIN; break;
    case Sky::Snow: rows = SNOW; break;
    case Sky::Storm: rows = STORM; break;
    default: break;
  }
  sprite(rows, 5, x, y, 2, col);
}

static int sky_force = -1;   // /cmd sky: preview a sky (Sky index), -1 = the real one
static bool sky_night = false;

static uint32_t forecast_until = 0;  // tap on the weather page: the next days, for a while

// The town in the top left corner of the sky, in a window like the time's across from it.
static void weatherTown()
{
  const int p = 2, th = style().font->h * p, x = SKY_X + 14, y = 10;
  String town = WeatherTown(170, p);
  if (!town.length()) return;
  const int tw = textWidth(town.c_str(), p), bx = x - 10, by = y - 7, bw = tw + 20, bh = th + 14;
  rect(bx + 1, by, bw - 2, bh, GHOST);  // rim, corners cut
  rect(bx, by + 1, bw, bh - 2, GHOST);
  rect(bx + 2, by + 1, bw - 4, bh - 2, BG);
  rect(bx + 1, by + 2, bw - 2, bh - 4, BG);
  text(town.c_str(), x, y, p, DIM_INK);
}

// The time in the top right corner of the weather page, where the other pages have it. The sky matrix runs under that
// corner, so the time sits in a dark rounded window with a thin unlit rim: the dots stop at its edge, like glass.
// Under the time: the pressure and its 3-hour trend arrow, right aligned with it.
static void weatherClock(const String &t, const WeatherNow &w)
{
  const int p = 2, tw = textWidth(t.c_str(), p), th = style().font->h * p, y = 10, right = W - 14;
  String pr = Weather_PressureText(w);
  const int pw = pr.length() ? textWidth(pr.c_str(), p) + 2 * p + PRESSURE_ARROW_W * p : 0;
  const int cw = max(tw, pw), gap = 6;
  const int bx = right - cw - 10, by = y - 7, bw = cw + 20, bh = th + 14 + (pw ? th + gap : 0);
  rect(bx + 1, by, bw - 2, bh, GHOST);  // rim, corners cut
  rect(bx, by + 1, bw, bh - 2, GHOST);
  rect(bx + 2, by + 1, bw - 4, bh - 2, BG);
  rect(bx + 1, by + 2, bw - 2, bh - 4, BG);
  text(t.c_str(), right - tw, y, p, LIT_INK);
  if (pw) {
    const int py = y + th + gap;
    text(pr.c_str(), right - pw, py, p, DIM_INK);
    PressureArrow(w.trend, right - PRESSURE_ARROW_W * p, py, p, w.trend ? LIT : DIM);
  }
}

static void drawWeather(const DateTime &now)
{
  WeatherNow w = Weather_Get();
  if (forecast_until && (int32_t)(millis() - forecast_until) < 0) {
    const char *days[3];
    for (int i = 0; i < 3; i++) days[i] = w.next[i].weekday < 0 ? "--" : weekdayName(w.next[i].weekday);
    Forecast_Draw(w, days);
    return;
  }
  forecast_until = 0;
  if (theme::current() != theme::VFD) {
    WeatherFace f;
    f.weather = w; f.day = sky_force >= 0 ? !sky_night : w.day; f.sky = sky_force >= 0 ? (Sky)sky_force : w.valid ? w.sky : Sky::Unknown;
    f.condition = f.sky != Sky::Unknown ? Weather_SkyName(f.sky) : L("WAIT", "BEKLE");
    for (int i = 0; i < 3; i++) f.days[i] = weekdayName(w.next[i].weekday);
    f.time = hhmm(now);
    WeatherFaces_Draw(f);
    return;
  }
  clear();

  // temperature: two 7-segment cells, right aligned, the empty one ghosted
  char tbuf[6];
  if (w.valid) {
    snprintf(tbuf, sizeof(tbuf), "%2d", w.temp);
  } else {
    strcpy(tbuf, "--");
  }
  int end = seg(tbuf, 20, 22, 56, 92, 10, 10, { w.valid ? LIT : DIM, w.valid ? HALO : NONE, GHOST });
  int dx = end - 10 + 8;
  rect(dx, 20, 18, 18, HALO);
  rect(dx + 2, 22, 14, 14, LIT);
  rect(dx + 6, 26, 6, 6, BG);

  Sky s = sky_force >= 0 ? (Sky)sky_force : w.valid ? w.sky : Sky::Unknown;
  bool day = sky_force >= 0 ? !sky_night : w.day;
  const char *cond = s != Sky::Unknown ? Weather_SkyName(s) : L("WAIT", "BEKLE");
  String hum = settings::tr() ? "%" + String(w.humidity) : String(w.humidity) + "%";
  if (glyphCount(cond) <= 6) {
    // short sky name in big letters, humidity and wind beside it
    text(cond, 20, 132, 3, 2, LIT_INK);
    if (w.valid) {
      text((String(L("HUM ", "NEM ")) + hum).c_str(), 140, 126, 2, DIM_INK);
      text((String(L("WIND ", "RÜZGAR ")) + String(w.wind)).c_str(), 140, 150, 2, DIM_INK);
    }
  } else {
    // long name ("PARTLY CLOUDY") takes the line; humidity and wind go under it
    text(cond, 20, 126, 2, LIT_INK);
    if (w.valid) text((hum + "  " + String(w.wind) + (settings::fahrenheit() ? " MPH" : " M/S")).c_str(), 20, 150, 2, DIM_INK);
  }

  drawSky(s, day);

  for (int i = 0; i < 3; i++) {
    const WeatherDay &d = w.next[i];
    if (d.weekday < 0) continue;
    int x = 268 + i * 122;
    skyIcon(d.sky, x, 149);
    text(weekdayName(d.weekday), x + 26, 148, 2, DIM_INK);
    text((String(d.t_max) + "°").c_str(), x + 72, 148, 2, LIT_INK);
  }
  weatherTown();
  weatherClock(hhmm(now), w);  // last: on top of the sky
}

static const int8_t COUNT_STEPS[] = { -1, 1, 5, 10 };
static const char *const COUNT_LABELS_TR[] = { "-1 DK", "+1 DK", "+5 DK", "+10 DK", "SIFIR" };
static const char *const COUNT_LABELS_EN[] = { "-1 MIN", "+1 MIN", "+5 MIN", "+10 MIN", "RESET" };

static void drawTimer()
{
  bool running = phase == Phase::Running, done = phase == Phase::Done;

  int32_t left_s = (eggLeftMs() + 999) / 1000;
  bool show = phase != Phase::Paused || blinkOn(400);
  Ink big = done ? Ink{ HOT, HOTH, GHOST } : Ink{ LIT, HALO, GHOST };
  if (!show || (done && !blinkOn(300))) big = Ink{ GHOST, NONE, GHOST };
  String digits = mss(left_s);
  if (digits.length() < 5) digits = " " + digits;
  if (theme::current() != theme::VFD) {
    TimerFace f;
    f.digits = digits;
    f.title = L("TIMER", "SAYAÇ");
    f.launch_ms = done ? millis() - egg_done_ms : 0;
    f.setting = String(L("SET ", "AYAR ")) + mss(egg_set_s);
    f.running = running; f.paused = phase == Phase::Paused; f.done = done;
    f.visible = show && (!done || blinkOn(300));
    f.state = running ? L("RUNNING", "SAYIYOR") : f.paused ? L("PAUSED", "DURDU") :
              done ? L("TIME'S UP!", "SÜRE DOLDU!") : egg_set_s ? L("TAP: START", "DOKUN: BAŞLA") : L("PICK A TIME", "SÜRE SEÇ");
    int32_t total = max<int32_t>(1, egg_set_s * 1000);
    f.progress = phase == Phase::Idle ? 0 : done ? 604 : constrain((int)(604 * (1 - (float)eggLeftMs()/total)),0,604);
    for (int i=0;i<5;i++) f.buttons[i] = (settings::tr() ? COUNT_LABELS_TR : COUNT_LABELS_EN)[i];
    if (TimerFaces_Draw(f)) return;
  }
  clear();
  seg(digits.c_str(), 20, 12, 70, 100, 12, 12, big);
  Rocket_Draw(done, done ? millis() - egg_done_ms : 0);

  text(L("TIMER", "SAYAÇ"), 470, 16, 3, 2, LIT_INK);
  text((String(L("SET ", "AYAR ")) + mss(egg_set_s)).c_str(), 470, 50, 2, DIM_INK);
  const char *l1 = egg_set_s ? L("TAP: START", "DOKUN: BAŞLA") : L("PICK A TIME", "SÜRE SEÇ");
  Ink ink = GHOST_INK;
  if (running) {
    l1 = L("RUNNING", "SAYIYOR");
    ink = LIT_INK;
  } else if (phase == Phase::Paused) {
    l1 = L("PAUSED", "DURDU");
    ink = DIM_INK;
  } else if (done) {
    l1 = L("TIME'S UP!", "SÜRE DOLDU!");
    ink = HOT_INK;
  }
  text(l1, 470, 84, 2, ink);

  // progress
  int32_t total = max<int32_t>(1, egg_set_s * 1000);
  int w = 604, fill = phase == Phase::Idle ? 0 : done ? w : constrain((int)(w * (1 - (float)eggLeftMs() / total)), 0, w);
  rect(20, 122, w, 4, GHOST);
  if (fill > 0) {
    rect(19, 121, fill + 2, 6, HOTH);
    rect(20, 122, fill, 4, HOT);
  }

  for (int i = 0; i < 5; i++) {
    int x = 16 + i * 122;
    const char *n = (settings::tr() ? COUNT_LABELS_TR : COUNT_LABELS_EN)[i];
    frame(x, 136, 116, 28, i == 4 ? GHOST : DIM);
    text(n, x + 58 - textWidth(n, 2) / 2, 143, 2, i == 4 ? DIM_INK : LIT_INK);
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// Interface
// ---------------------------------------------------------------------------------------------------------------------

void Gadget_Begin(uint16_t *canvas, I2cMasterBus *bus, void (*amp)(bool))
{
  vfd::begin(canvas);
  assets::begin();
  settings::begin();
  prefs.begin("gadget", false);
  px::begin();
  int old_theme = prefs.isKey("theme") ? prefs.getUChar("theme", 2) : -1;  // pre-1.1 scene colors, migrated once
  theme::begin(old_theme);
  if (old_theme >= 0) prefs.remove("theme");
  if (prefs.isKey("al_h")) {  // the single daily alarm of v2.0 and before: becomes the alarm list, once
    Alarm a;
    a.on = prefs.getBool("al_on", false);
    a.hour = prefs.getUChar("al_h", 7) % 24;
    a.minute = prefs.getUChar("al_m", 30) % 60;
    a.days = settings::DAYS_ALL;
    if (settings::setAlarms(&a, 1)) {
      prefs.remove("al_on");
      prefs.remove("al_h");
      prefs.remove("al_m");
    }
  }
  egg_set_s = constrain(prefs.getUShort("egg", 600), 0, 99 * 60);
  Radio_Begin(bus, amp);
  Radio_SetVolume(prefs.getUChar("volume", 30));
  Radio_Play(prefs.getUChar("st2", 6));  // selects it; stop right away, the radio starts silent
  Radio_Stop();
  Radio_CardPrefer(prefs.getString("sdpath", "").c_str());  // the music page starts at the track played last
  if (prefs.getBool("sdshuf", false)) Radio_CardShuffle(true);
  hints_seen = prefs.getUInt("hints2", 0);
  if (prefs.isKey("hints")) {  // before the Tools page the bits counted ring positions: carry them over by page
    static const Mode OLD[] = { Mode::Clock, Mode::Radio, Mode::Weather, Mode::Timer, Mode::Study, Mode::Hourglass,
                                Mode::Aquarium, Mode::Snow, Mode::Fire, Mode::Sea, Mode::Wave, Mode::Lava, Mode::Settings };
    uint16_t old = prefs.getUShort("hints", 0);
    for (int i = 0; i < 13; i++) {
      if (old & (1 << i)) hints_seen |= 1u << (int)OLD[i];
    }
    prefs.putUInt("hints2", hints_seen);
    prefs.remove("hints");
  }
  Weather_Begin();
  UpdateCheck_Begin([]() { return Radio_On(); });  // check only; waits while the radio plays
  Motion_Begin(bus);
}

// Pages the auto page setting turns through: the ones ticked on the settings page ("auto="), the radio only while
// it plays.
static bool autoTurns(int i)
{
  const PageInfo &p = PAGES[i];
  if (!pageInRing(i) || !settings::pageAuto(p.key)) return false;
  if (p.mode == Mode::Radio) return Radio_StateOf(RadioSource::Stream) == RadioState::Playing;
  if (p.mode == Mode::Music) return Radio_StateOf(RadioSource::Card) == RadioState::Playing;
  return true;
}

static uint32_t last_touch_ms = 0, last_cycle_ms = 0;
static bool night_in = false;  // inside the night dim window (dimTick); auto page rests then

static void autoPage()
{
  int secs = SettingsUi_CycleSec();
  if (!secs || ringing || night_in) return;
  int idx = -1;
  for (int i = 0; i < PAGE_COUNT; i++) {
    if (PAGES[i].mode == state.mode) idx = i;
  }
  if (idx < 0 || !autoTurns(idx)) return;  // only from a page of the list: never out of a timer, a game or settings
  uint32_t per = secs * 1000UL;
  if (millis() - last_touch_ms < per || millis() - last_cycle_ms < per) return;
  last_cycle_ms = millis();
  for (int k = 1; k < PAGE_COUNT; k++) {
    int j = (idx + k) % PAGE_COUNT;
    if (autoTurns(j)) {
      board().pageTransition(settings::autoFx());
      state.mode = PAGES[j].mode;
      state.dirty = true;
      return;
    }
  }
}

static void hintTick()
{
  static Mode last = Mode::Info;  // not a ring page: the first tick counts as entering the current one
  if (state.mode != last) {
    last = state.mode;
    banner_until_ms = 0;
    uint32_t bit = 1u << (int)state.mode;
    if (!(hints_seen & bit)) {
      for (const Hint &h : HINTS) {
        if (h.mode != state.mode) continue;
        hints_seen |= bit;
        prefs.putUInt("hints2", hints_seen);
        showBanner(h.en, h.tr, HINT_MS);
      }
    }
    state.dirty = true;
  }
  if (banner_until_ms && !bannerOn()) {
    banner_until_ms = 0;
    state.dirty = true;
  }
  if (!banner_until_ms) banner_prompt = false;
}

// Night dim and the low-battery question. Both use the board's temporary dimming, so the saved brightness is never
// touched, and a manual brightness change (which ends the dimming) wins until the next night window / the next charge.
#define LOW_BATT_PCT 20
#define LOW_BATT_DIM_PCT 20
#define LOW_BATT_PROMPT_MS 8000
static bool lowbatt_armed = true; // ask again only after a charge
static bool lowbatt_dim = false;  // the user said yes: stay dim until charging

// Screen off at night (settings "sleep"): inside the window the screen goes dark once nobody has touched it for
// SLEEP_WAKE_S; a touch or a button wakes it (the board does that) and starts the minute again. A ringing alarm keeps
// it on. When the window ends, a screen it turned off comes back on.
static bool sleep_in = false;    // inside the window
static bool sleep_dark = false;  // the window turned the screen off
static uint32_t awake_ms = 0;    // the last touch, button press, or the screen coming on
static int seen_display = -1;    // board().displayOn() at the last check

static void noteActivity() { awake_ms = millis(); }

static void sleepTick(const DateTime &now)
{
  int disp = board().displayOn();
  if (disp < 0) return;
  if (disp == 1 && seen_display == 0) noteActivity();  // woken: touch, button, alarm, POST /display
  seen_display = disp;
  int from, to;
  if (!settings::sleepWindow(from, to) || !settings::inWindow(now.hour * 60 + now.minute, from, to)) {
    if (sleep_dark && disp == 0) board().setDisplayOn(true);  // morning
    sleep_in = sleep_dark = false;
    return;
  }
  if (!sleep_in) {
    sleep_in = true;
    Serial.println("sleep: screen-off window begins");
  }
  if (disp == 1 && !ringing && millis() - awake_ms > settings::SLEEP_WAKE_S * 1000UL) {
    board().setDisplayOn(false);
    seen_display = 0;
    sleep_dark = true;
  }
}

// Flip to silence (settings "flip"): laid face down and still for FLIP_DOWN_MS, the ringing alarm and the radio stop
// and the screen goes dark; turned up again for FLIP_UP_MS, a screen it darkened comes back (the radio stays off).
// Face down is the only way the board rests with gravity out of the glass: standing on the desk it reads z = -0.6,
// lying on its back -1, face down +1.
#define FLIP_DOWN_MS 1200
#define FLIP_UP_MS 600
#define FLIP_Z 0.85f      // share of gravity out of the glass that counts as face down
#define FLIP_STILL 0.3f   // Motion_Shake() below this: put down, not being carried
static bool flipped = false;    // the board lies face down (and has acted on it)
static bool flip_dark = false;  // the flip turned the screen off
static uint32_t flip_since_ms = 0;

static bool faceDown()
{
  float gx, gy, gz;
  Motion_Gravity(gx, gy, gz);
  float m = sqrtf(gx * gx + gy * gy + gz * gz);
  return m > 0.5f && gz / m > FLIP_Z;
}

static void flipTick()
{
  if (!Motion_Ok() || !settings::flipSilence()) {
    flipped = flip_dark = false;
    flip_since_ms = 0;
    return;
  }
  bool down = faceDown() && Motion_Shake() < FLIP_STILL;
  if (down == flipped) {  // nothing changing
    flip_since_ms = 0;
    return;
  }
  if (!flip_since_ms) flip_since_ms = millis();
  if (millis() - flip_since_ms < (down ? FLIP_DOWN_MS : FLIP_UP_MS)) return;
  flip_since_ms = 0;
  flipped = down;
  if (down) {
    Serial.println("flip: face down, silence");
    if (ringing) stopAlarm();
    if (Radio_On()) Radio_Stop();
    flip_dark = board().displayOn() == 1;
    if (flip_dark) board().setDisplayOn(false);
  } else {
    Serial.println("flip: face up");
    if (flip_dark && board().displayOn() == 0) board().setDisplayOn(true);
    flip_dark = false;
  }
}

static void applyDim()
{
  board().setDim(lowbatt_dim ? LOW_BATT_DIM_PCT : night_in ? settings::NIGHT_DIM_PCT : -1);
}

void Gadget_RestoreDim() { applyDim(); }

static void dimTick(const DateTime &now)
{
  static int last_sec = -1;
  if (now.second == last_sec) return;
  last_sec = now.second;

  sleepTick(now);
  int a, b, m = now.hour * 60 + now.minute;
  bool in = settings::nightWindow(settings::nightMode(), a, b) && settings::inWindow(m, a, b);
  if (in != night_in) {
    night_in = in;
    if (in) {
      board().setDim(lowbatt_dim ? LOW_BATT_DIM_PCT : settings::NIGHT_DIM_PCT);
    } else if (board().dimLevel() >= 0) {  // still dim from the night (not a hand change): back to the saved level
      applyDim();
    }
  }

  if (state.charging) {
    lowbatt_armed = true;
    if (lowbatt_dim) {  // charged (or plugged in): the low-battery dimming ends
      lowbatt_dim = false;
      if (board().dimLevel() >= 0) applyDim();
    }
  } else if (lowbatt_armed && state.batt_pct >= 0 && state.batt_pct < LOW_BATT_PCT && state.batt_v >= 3.2f &&
             millis() > 30000 && !ringing && !bannerOn() && board().displayOn() != 0 &&
             // only where the banner is drawn: elsewhere a tap would answer a question nobody saw
             Gadget_Draws(state.mode) && !(state.mode == Mode::App && Apps_FullScreen())) {
    lowbatt_armed = false;  // one question per battery session
    banner_prompt = true;
    showBanner("LOW BATTERY: DIM SCREEN? TAP = YES", "PİL AZ: EKRAN KISILSIN MI? DOKUN = EVET", LOW_BATT_PROMPT_MS);
  }
}

// The card track playing is saved (NVS "sdpath"), so after a restart the music page starts there.
static void musicTick()
{
  static uint32_t checked_ms = 0;
  static String saved;
  if (millis() - checked_ms < 2000) return;
  checked_ms = millis();
  // An alarm set to the card has it read ahead (at boot, or when the setting is switched on): a big card takes longer
  // to scan than the alarm waits before it beeps.
  static bool alarm_card = false;
  if (settings::alarmCard() != alarm_card) {
    alarm_card = settings::alarmCard();
    if (alarm_card && Radio_Card() == CardStatus::Unknown) Radio_CardRescan();
  }
  if (Radio_StateOf(RadioSource::Card) != RadioState::Playing) return;
  String path = Radio_TrackPath();
  if (path == saved) return;
  if (!saved.length()) saved = prefs.getString("sdpath", "");
  if (path != saved) prefs.putString("sdpath", path);
  saved = path;
}

void Gadget_Tick(const DateTime &now)
{
  settings::tick();
  musicTick();
  hintTick();
  dimTick(now);
  SettingsUi_Tick();
  autoPage();
  tick_now = now;
  checkAlarms(now);
  if (ringing) {
    uint32_t t = millis() - ring_start_ms;
    if (radio_by_alarm && alarm_on_card) {  // the card is missing, empty or will not play: the radio instead
      CardStatus cs = Radio_Card();
      if (cs == CardStatus::NoCard || cs == CardStatus::Empty || Radio_StateOf(RadioSource::Card) == RadioState::Failed) {
        alarm_on_card = false;
        Radio_Play(Radio_Station());  // the volume ramp goes on
      }
    }
    if (t > ALARM_MAX_MS) {
      stopAlarm();
    } else if ((!radio_by_alarm || Radio_State() != RadioState::Playing) && t > ALARM_RADIO_GRACE_MS &&
               millis() - ring_beep_ms > 2000) {
      ring_beep_ms = millis();  // no stream: plain beeps
      Radio_Beep(1046, 140, 3, 90);
    }
  }
  for (int i = 0; i < PAGE_COUNT; i++) {  // the page on screen was just hidden (web settings): back to the clock
    if (PAGES[i].mode == state.mode && !pageInRing(i) && !ringing) {
      state.mode = Mode::Clock;
      state.dirty = true;
    }
  }
  timerTick();
  Apps_Tick();
  Study_Tick();
  Motion_Update();
  flipTick();
}

bool Gadget_Draws(Mode m)
{
  return m == Mode::Clock || m == Mode::Radio || m == Mode::Weather || m == Mode::Aquarium || m == Mode::Snow || m == Mode::Timer ||
         m == Mode::Fire || m == Mode::Sea || m == Mode::Study || m == Mode::Wave || m == Mode::Lava ||
         m == Mode::Hourglass || m == Mode::Settings || m == Mode::Tools || m == Mode::Play || m == Mode::App ||
         m == Mode::Music;
}

void Gadget_Render(const DateTime &now)
{
  switch (state.mode) {
    case Mode::Clock: drawClock(now); break;
    case Mode::Radio: drawRadio(now); break;
    case Mode::Music: drawMusic(now); break;
    case Mode::Weather: drawWeather(now); break;
    case Mode::Timer: drawTimer(); break;
    case Mode::Aquarium: {
      WeatherNow w = Weather_Get();
      String corner = hhmm(now);
      if (w.valid) corner += "  " + String(w.temp) + "°";
      Fishtank_Draw(corner.c_str());
      break;
    }
    case Mode::Snow: Snowglobe_Draw(hhmm(now).c_str()); break;
    case Mode::Fire: Fireplace_Draw(hhmm(now).c_str()); break;
    case Mode::Sea: Seaside_Draw(hhmm(now).c_str()); break;
    case Mode::Study: Study_Draw(hhmm(now).c_str()); break;
    case Mode::Wave: Wave_Draw(hhmm(now).c_str()); break;
    case Mode::Lava: Lava_Draw(""); break;
    case Mode::Hourglass: Hourglass_Draw(""); break;
    case Mode::Settings: SettingsUi_Draw(); break;
    case Mode::Tools:
    case Mode::Play:
      if (Apps_Count(state.mode) > 0) Apps_DrawMenu(state.mode);
      else state.mode = Mode::Clock, state.dirty = true;  // /page play while no app is there
      break;
    case Mode::App: Apps_Draw(now); break;
    default: break;
  }
  // volume bar over the other pages while it changes (the radio page has it in its title line)
  if (state.mode != Mode::Radio && state.mode != Mode::Music && volume_shown_ms && millis() - volume_shown_ms < VOLUME_SHOW_MS) {
    rect(140, 62, 360, 46, BG);
    frame(140, 62, 360, 46, DIM);
    drawVolumeBar(158, 78);
  }
  bool full = state.mode == Mode::App && Apps_FullScreen();  // the lamp is one color all over
  if (state.mode != Mode::Hourglass && !full) theme::decorate();
  if (bannerOn() && !ringing && !full) ClockFaces_Banner(banner);  // the hourglass stands alone on black, no machine border
  if (state.mode == Mode::Radio && radio_world) RadioFaces_Border(Radio_StateOf(RadioSource::Stream) == RadioState::Playing);
  if (state.mode == Mode::Music && radio_world) RadioFaces_Border(Radio_StateOf(RadioSource::Card) == RadioState::Playing);
}

static uint32_t frameMsBase(Mode m);
uint32_t Gadget_FrameMs(Mode m)
{
  uint32_t ms = frameMsBase(m);
  if (banner_until_ms && (!ms || ms > 100)) ms = 100;  // so the banner leaves on time
  return ms;
}

static uint32_t frameMsBase(Mode m)
{
  if (volume_shown_ms && millis() - volume_shown_ms < VOLUME_SHOW_MS + 100) return 100;
  switch (m) {
    case Mode::Clock: return theme::current() == theme::C64 && !settings::fontFace() ? 50 : ringing ? 150 : 500;
    case Mode::Radio:  // user setting: slower redraws help streams and songs that stutter
    case Mode::Music: return SettingsUi_RadioMs();
    case Mode::Weather: return 60;
    case Mode::Aquarium: return 50;
    case Mode::Snow:
    case Mode::Fire:
    case Mode::Sea:
    case Mode::Study:
    case Mode::Wave:
    case Mode::Lava:
    case Mode::Hourglass: return 50;
    case Mode::Timer: return phase == Phase::Running || phase == Phase::Done ? 60 : 400;
    case Mode::Settings: return SettingsUi_Busy() ? 150 : 1000;
    case Mode::App: return Apps_FrameMs();
    default: return 0;
  }
}

static void goPage(int dir)
{
  int idx = 0;
  for (int i = 0; i < PAGE_COUNT; i++) {
    if (PAGES[i].mode == state.mode) idx = i;
  }
  do {
    idx = (idx + dir + PAGE_COUNT) % PAGE_COUNT;
  } while (!pageInRing(idx));
  Mode next = PAGES[idx].mode;
  if (next != state.mode) board().pageTransition(dir > 0 ? PageFx::SlideNext : PageFx::SlidePrev);
  state.mode = next;
  state.mode_until_ms = 0;
  state.dirty = true;
}

static void changeVolume(int delta)
{
  Radio_SetVolume(Radio_Volume() + delta);
  prefs.putUChar("volume", Radio_Volume());
  volume_shown_ms = millis();
  if (!Radio_On()) Radio_Beep(880, 60);  // something to hear the new level by
  state.dirty = true;
}

// Bell: the shown alarm on/off. Its days (the label right of the bell): show the next alarm of the list. Hours: +1,
// minutes: +5 (switching it on). The days themselves are set on the web settings page.
static void tapClock(int x, int y)
{
  if (x < 480) return;
  if (y >= 88 && y < 116 && x >= 528 && settings::alarmCount() > 1) {
    picked_alarm = (shownAlarm(tick_now) + 1) % settings::alarmCount();
    picked_ms = millis();
    Radio_Beep(880, 40);
    state.dirty = true;
  } else if (y >= 88 && y < 116) {
    editShownAlarm(tick_now, [](Alarm &a) { a.on = !a.on; });
  } else if (y >= 116 && x < 553) {
    editShownAlarm(tick_now, [](Alarm &a) { a.hour = (a.hour + 1) % 24, a.on = true; });
  } else if (y >= 116) {
    editShownAlarm(tick_now, [](Alarm &a) { a.minute = (a.minute + 5) % 60, a.on = true; });
  }
}

static void tapRadio(int x, int y)
{
  if (y >= 130) {
    int n = settings::stationCount();
    int g = (x - 16) / 87;
    if (g >= settings::groupCount()) return;
    int cur = constrain(Radio_Station(), 0, n - 1);
    int pick = -1;
    bool tuned = Radio_On() || Radio_State() == RadioState::Failed;  // a station that failed is left for the next one too
    if (settings::station(cur).group == g && tuned && Radio_Source() == RadioSource::Stream) {  // same genre again: next station
      for (int i = 1; i <= n && pick < 0; i++) {
        int k = (cur + i) % n;
        if (settings::station(k).group == g) pick = k;
      }
    } else {
      for (int k = 0; k < n && pick < 0; k++) {
        if (settings::station(k).group == g) pick = k;
      }
    }
    if (pick >= 0) Radio_Play(pick);
  } else {
    Radio_Toggle();
  }
  prefs.putUChar("st2", Radio_Station());
}

// Music page: the four keys under the title are back, play/pause, next and shuffle; any other tap plays or pauses.
static void tapMusic(int x, int y)
{
  int key = y >= 130 ? (x - 16) / 87 : -1;
  if (key == 0) Radio_CardStep(-1);
  else if (key == 2) Radio_CardStep(1);
  else if (key == 3) {
    Radio_CardShuffle(!Radio_CardShuffled());
    prefs.putBool("sdshuf", Radio_CardShuffled());
  } else if (key < 4) Radio_CardPause();  // the play key, or above the keys
}

// Hold the title or the dial: read the card again; the equalizer and the dancers change look as on the radio page.
static void holdMusic(int x, int y)
{
  if (x < 339 && y < 130) {
    Radio_CardRescan();
    showBanner("READING THE CARD", "KART OKUNUYOR", 2000);
  } else {
    RadioFace_Hold(x, y);
  }
}

static void tapTimer(int x, int y)
{
  if (y >= 130) {
    int i = constrain((x - 16) / 122, 0, 4);
    if (i == 4) {
      eggSet(0);
    } else {
      eggAddMinutes(COUNT_STEPS[i]);
    }
    Radio_Beep(1046, 30);
  } else {
    timerStartPause();
  }
}

bool Gadget_TouchDown(int x, int y)
{
  noteActivity();  // a touch keeps a screen woken in the screen-off window on
  if (state.mode != Mode::App || ringing || phase == Phase::Done || (banner_prompt && bannerOn())) return false;
  if (!Apps_TouchDown(x, y)) return false;
  last_touch_ms = millis();
  state.dirty = true;
  return true;
}

void Gadget_Gesture(Gesture g, int x, int y)
{
  noteActivity();
  last_touch_ms = millis();
  if (ringing) {  // before the low-battery question, which is not shown while an alarm rings
    stopAlarm();
    return;
  }
  if (banner_prompt && bannerOn() && g == Gesture::Tap) {  // yes to "dim the screen?"
    banner_prompt = false;
    banner_until_ms = 0;
    lowbatt_dim = true;
    applyDim();
    state.dirty = true;
    return;
  }
  if (phase == Phase::Done) {  // any touch silences the egg timer
    phase = Phase::Idle;
    state.dirty = true;
    return;
  }
  if (state.mode == Mode::App && Apps_Gesture(g, x, y)) {  // an open app owns taps, holds and its own swipes
    state.dirty = true;
    return;
  }
  switch (g) {
    case Gesture::SwipeLeft: goPage(1); return;
    case Gesture::SwipeRight: goPage(-1); return;
    case Gesture::SwipeUp:  // on the settings page: walk the list (finger up = further down it)
      if (state.mode == Mode::Settings) {
        SettingsUi_Step(1);
        break;
      }
      changeVolume(Radio_Volume() < 20 ? 5 : 10);
      return;
    case Gesture::SwipeDown:
      if (state.mode == Mode::Settings) {
        SettingsUi_Step(-1);
        break;
      }
      changeVolume(Radio_Volume() <= 20 ? -5 : -10);
      return;
    case Gesture::LongPress:
      if (state.mode == Mode::Clock) {
        editShownAlarm(tick_now, [](Alarm &a) { a.on = !a.on; });
      } else if (state.mode == Mode::Timer) {
        timerReset();
      } else if (state.mode == Mode::Study) {
        Study_Reset();
      } else if (state.mode == Mode::Hourglass) {
        Hourglass_Reset();
      } else if (state.mode == Mode::Snow) {
        Snowglobe_Hold();
      } else if (state.mode == Mode::Aquarium) {
        Fishtank_Hold();
      } else if (state.mode == Mode::Fire) {
        Fireplace_Hold();
      } else if (state.mode == Mode::Sea) {
        Seaside_Hold();
      } else if (state.mode == Mode::Wave) {
        Wave_Hold();
      } else if (state.mode == Mode::Radio) {
        RadioFace_Hold(x, y);
      } else if (state.mode == Mode::Music) {
        holdMusic(x, y);
      } else if (state.mode == Mode::Settings) {
        SettingsUi_Hold();
      }
      break;
    case Gesture::Tap:
      switch (state.mode) {
        case Mode::Clock: tapClock(x, y); break;
        case Mode::Radio: tapRadio(x, y); break;
        case Mode::Music: tapMusic(x, y); break;
        case Mode::Weather:  // the next days for 12 s; a second tap goes back
          forecast_until = forecast_until && (int32_t)(millis() - forecast_until) < 0 ? 0 : millis() + 12000;
          break;
        case Mode::Aquarium: Fishtank_Feed(x); break;
        case Mode::Snow: Snowglobe_Tap(x, y); break;
        case Mode::Fire: Fireplace_Tap(x, y); break;
        case Mode::Sea: Seaside_Tap(x, y); break;
        case Mode::Study: Study_Tap(); break;
        case Mode::Wave: Wave_Tap(x); break;
        case Mode::Lava: Lava_Tap(); break;
        case Mode::Hourglass: Hourglass_Tap(); break;
        case Mode::Timer: tapTimer(x, y); break;
        case Mode::Settings: SettingsUi_Tap(x, y); break;
        case Mode::Tools:
        case Mode::Play: Apps_TapMenu(state.mode, x, y); break;
        default:
          if (!Gadget_Draws(state.mode)) {  // message, info, image: back home
            state.mode = Mode::Clock;
          }
          break;
      }
      break;
  }
  state.dirty = true;
}

String Gadget_Command(const String &name, const String &arg)
{
  if (name == "hints") {  // "reset": every first-visit hint shows again
    if (arg == "reset") {
      hints_seen = 0;
      prefs.putUInt("hints2", 0);
    }
    return "{\"hints_seen\":" + String(hints_seen) + "}";
  }
  if (name == "touch") {  // "tap,x,y" or "hold,x,y" in screen pixels: a gesture without a finger (screenshots, tests)
    int c1 = arg.indexOf(','), c2 = arg.indexOf(',', c1 + 1);
    if (c1 < 0 || c2 < 0) return "{\"error\":\"tap|hold|left|right|up|down,x,y\"}";
    String kind = arg.substring(0, c1);
    if (kind == "press" || kind == "release") {  // bare finger edges (the runner jumps on these)
      Apps_Touch(kind == "press", arg.substring(c1 + 1, c2).toInt(), arg.substring(c2 + 1).toInt());
      return "{\"ok\":true}";
    }
    Gesture g = kind == "hold" ? Gesture::LongPress : kind == "left" ? Gesture::SwipeLeft : kind == "right" ? Gesture::SwipeRight
              : kind == "up" ? Gesture::SwipeUp : kind == "down" ? Gesture::SwipeDown : Gesture::Tap;
    Gadget_Gesture(g, arg.substring(c1 + 1, c2).toInt(), arg.substring(c2 + 1).toInt());
    return "{\"ok\":true}";
  }
  if (name == "app") {  // open an app by key (level | coin | breathe | score | lamp), "close" or empty = back to its menu
    if (arg == "close" || !arg.length()) Apps_Close();
    else if (!Apps_Open(arg.c_str())) return "{\"error\":\"unknown app\"}";
    return "{\"ok\":true}";
  }
  if (name == "radiotest") {  // settings page: play a stream before adding it
    if (arg.startsWith("http")) Radio_PlayUrl(arg.c_str());
    else Radio_Stop();
    state.dirty = true;
    return "ok";
  }
  if (name == "sdlist") {  // "<from>,<n>": the card's tracks in play order, at most 50 at a time
    int from = max(0, (int)arg.toInt()), comma = arg.indexOf(',');
    int n = constrain(comma > 0 ? (int)arg.substring(comma + 1).toInt() : 50, 0, 50);
    String json = "{\"from\":" + String(from) + ",\"tracks\":[";
    for (int i = from, k = 0; k < n; i++, k++) {
      String p = Radio_CardPath(i);
      if (!p.length()) break;
      if (k) json += ",";
      json += "{\"i\":" + String(i) + ",\"path\":" + jsonString(p) + "}";
    }
    return json + "]}";
  }
  if (name == "sd") {
    // the music card: play | pause | next | prev | stop | <n> | <n>@<seconds> | shuffle | unshuffle | rescan |
    // root:<folder> (tests: list only that folder; "rescan" goes back to /music)
    if (arg == "unroot") {  // tests: back to /music without reading the card, as a card put in after boot
      SdCard_SetRoot(nullptr);
      return "{\"ok\":true}";
    }
    if (arg == "rescan" || arg.startsWith("root:")) {
      SdCard_SetRoot(arg.startsWith("root:") ? arg.substring(5).c_str() : nullptr);
      Radio_CardRescan();
      return "{\"ok\":true}";
    }
    if (arg == "play") Radio_PlayCard(-1);  // the current track (after a restart, the one played last)
    else if (arg == "pause") Radio_CardPause();
    else if (arg == "next") Radio_CardStep(1);
    else if (arg == "prev") Radio_CardStep(-1);
    else if (arg == "stop") Radio_Stop();
    else if (arg == "shuffle" || arg == "unshuffle") Radio_CardShuffle(arg == "shuffle");
    else if (arg == "yank") Radio_CardYank();  // tests: the card read stops under the player
    else if (arg.length() && isDigit(arg[0])) {
      int at = arg.indexOf('@');
      Radio_PlayCard(arg.toInt(), at > 0 ? (uint32_t)arg.substring(at + 1).toInt() : 0);
    } else return "{\"error\":\"play|pause|next|prev|stop|<n>[@s]|shuffle|unshuffle|rescan\"}";
    state.dirty = true;
    delay(20);  // let the radio task take the command, so the reply shows it
  } else if (name == "radio") {
    if (arg == "stop") {
      Radio_Stop();
    } else if (arg == "toggle") {
      Radio_Toggle();
    } else if (arg == "next") {
      Radio_Play((Radio_Station() + 1) % settings::stationCount());
    } else if (arg.length()) {
      Radio_Play(constrain(arg.toInt(), 0, settings::stationCount() - 1));
    }
    prefs.putUChar("st2", Radio_Station());
  } else if (name == "vol") {
    if (arg.length()) {
      Radio_SetVolume(arg.toInt());
      prefs.putUChar("volume", Radio_Volume());
      volume_shown_ms = millis();
    }
  } else if (name == "alarm") {
    alarmCommand(arg);
  } else if (name == "timer") {
    if (arg == "start") {
      timerStartPause();
    } else if (arg == "reset") {
      timerReset();
    } else if (arg.startsWith("+") || arg.startsWith("-")) {
      eggAddMinutes(arg.toInt());  // minutes
    } else if (arg.length()) {
      eggSet(arg.toInt());  // seconds
    }
  } else if (name == "theme") {
    // the whole look: vfd | c64 | amiga | atari (or 0..3), empty = next; "natural" / "themed" = scene colors
    if (arg == "natural" || arg == "themed") {
      theme::setNaturalScenes(arg == "natural");
    } else {
      theme::Id t = arg.length() ? theme::fromName(arg) : (theme::Id)((theme::current() + 1) % theme::COUNT);
      if (t < theme::COUNT) theme::set(t);
    }
  } else if (name == "menu") {
    // settings page at item N (help page after a dot: "8.3"), for screenshots
    SettingsUi_Select(arg.toInt(), arg.indexOf('.') > 0 ? arg.substring(arg.indexOf('.') + 1).toInt() : 0);
    state.mode = Mode::Settings;
  } else if (name == "snow") {
    // snow page: "globe" toggles the snow globe; "auto" | "on" | "off" = holiday lights; "sleigh" | "star" = now
    if (arg == "globe") Snowglobe_Hold();
    else if (arg == "sleigh" || arg == "star" || arg == "deer") Snowglobe_Show(arg.c_str());
    else if (arg == "auto" || arg == "on" || arg == "off") SettingsUi_SetHolidays(arg == "auto" ? 0 : arg == "on" ? 1 : 2);
    state.mode = Mode::Snow;
  } else if (name == "radioface") {
    // radio page looks: "eq" | "comp" = next equalizer / companion, "eq<n>" | "comp<n>" = that one
    RadioFace_Command(arg);
    state.mode = Mode::Radio;
  } else if (name == "sky") {
    // preview: Sky index (1 clear .. 9 storm), "n" after it for night; empty or -1 = the real sky
    sky_force = arg.length() ? constrain(arg.toInt(), -1, 9) : -1;
    sky_night = arg.endsWith("n");
  } else if (name != "state") {
    return String();
  }
  state.dirty = true;
  static const char *const RS[] = { "off", "connecting", "playing", "failed", "paused" };
  float ax, ay, az;
  Motion_Raw(ax, ay, az);
  // "alarm" / "alarm_on": the next alarm to ring (as the clock shows it), as before there were several; "alarms": all.
  const Alarm &shown = settings::alarm(shownAlarm(tick_now));
  char nums[200];
  snprintf(nums, sizeof(nums),
           "\"volume\":%d,\"alarm\":\"%02d:%02d\",\"alarm_on\":%s,\"ringing\":%s,\"timer\":\"%s\",\"timer_state\":%d,"
           "\"accel\":[%.2f,%.2f,%.2f],",
           Radio_Volume(), shown.hour, shown.minute, shown.on ? "true" : "false", ringing ? "true" : "false",
           mss((eggLeftMs() + 999) / 1000).c_str(), (int)phase, ax, ay, az);
  String alarms = "\"alarms\":[";
  for (int i = 0; i < settings::alarmCount(); i++) {
    const Alarm &a = settings::alarm(i);
    char one[64];
    snprintf(one, sizeof(one), "%s{\"on\":%s,\"time\":\"%02d:%02d\",\"days\":\"%s\"}", i ? "," : "",
             a.on ? "true" : "false", a.hour, a.minute, settings::daysText(a.days).c_str());
    alarms += one;
  }
  alarms += "],\"face_down\":";
  alarms += flipped ? "true," : "false,";
  // Built as a String: the station name and the stream title come from outside and may be long or hold any character.
  String json;
  json.reserve(640);
  json += "{\"theme\":\"";
  json += theme::def().key;
  json += "\",\"natural_scenes\":";
  json += theme::naturalScenes() ? "true" : "false";
  json += ",\"radio\":\"";
  json += RS[(int)Radio_State()];
  json += "\",\"station\":";
  json += Radio_Station();
  json += ",\"station_name\":";
  json += jsonString(settings::station(Radio_Station()).name);
  json += ",\"title\":";
  json += jsonString(Radio_Title());
  static const char *const CARD[] = { "unknown", "nocard", "empty", "ready" };
  json += ",\"card\":\"";
  json += CARD[(int)Radio_Card()];
  json += "\",\"track_count\":";
  json += Radio_TrackCount();
  json += ",\"source\":\"";
  json += Radio_Source() == RadioSource::Card ? "card" : "stream";
  json += "\",\"track\":";
  json += Radio_Track();
  json += ",\"track_title\":";
  json += jsonString(Radio_TrackTitle());
  json += ",\"track_artist\":";
  json += jsonString(Radio_TrackArtist());
  json += ",\"position_s\":";
  json += Radio_TrackPosS();
  json += ",\"duration_s\":";
  json += Radio_TrackLenS();
  json += ",\"shuffle\":";
  json += Radio_CardShuffled() ? "true" : "false";
  json += ",\"alarm_sound\":\"";
  json += settings::alarmCard() ? "card\"" : "radio\"";
  json += ",";
  json += nums;
  json += alarms;
  json += RadioFace_Status();
  json += "}";
  return json;
}

// The i-th listed page (see Gadget.h) as an index into PAGES, -1 past the end.
static int listedPage(int i)
{
  for (int k = 0; k < PAGE_COUNT; k++) {
    if (pageListed(PAGES[k]) && i-- == 0) return k;
  }
  return -1;
}

int Gadget_PageCount()
{
  int n = 0;
  for (int k = 0; k < PAGE_COUNT; k++) n += pageListed(PAGES[k]);
  return n;
}

const char *Gadget_PageName(int i)
{
  int k = listedPage(i);
  return k < 0 ? "" : L(PAGES[k].en, PAGES[k].tr);
}

bool Gadget_PageCanHide(int i)
{
  int k = listedPage(i);
  return k >= 0 && PAGES[k].can_hide;
}

bool Gadget_PageShown(int i)
{
  int k = listedPage(i);
  return k >= 0 && !(PAGES[k].can_hide && settings::pageHidden(PAGES[k].key));
}

void Gadget_PageSetShown(int i, bool shown)
{
  int k = listedPage(i);
  if (k < 0 || !PAGES[k].can_hide) return;
  String list;
  for (int j = 0; j < PAGE_COUNT; j++) {
    bool hidden = PAGES[j].can_hide && settings::pageHidden(PAGES[j].key);
    if (j == k) hidden = !shown;
    if (!hidden) continue;
    if (list.length()) list += ",";
    list += PAGES[j].key;
  }
  String err;
  if (!settings::apply("hide=" + list + "\n", err)) Serial.printf("settings: %s\n", err.c_str());
  state.dirty = true;
}

static bool canAuto(const PageInfo &p) { return p.mode != Mode::Settings && p.mode != Mode::Tools && p.mode != Mode::Play; }

bool Gadget_PageCanAuto(int i)
{
  int k = listedPage(i);
  return k >= 0 && canAuto(PAGES[k]);
}

bool Gadget_PageAuto(int i)
{
  int k = listedPage(i);
  return k >= 0 && canAuto(PAGES[k]) && settings::pageAuto(PAGES[k].key);
}

bool Gadget_PageIsRadio(int i)
{
  int k = listedPage(i);
  return k >= 0 && (PAGES[k].mode == Mode::Radio || PAGES[k].mode == Mode::Music);
}

void Gadget_PageSetAuto(int i, bool on)
{
  int k = listedPage(i);
  if (k < 0 || !canAuto(PAGES[k])) return;
  String list;
  for (int j = 0; j < PAGE_COUNT; j++) {
    bool in = settings::pageAuto(PAGES[j].key);
    if (j == k) in = on;
    if (!in) continue;
    if (list.length()) list += ",";
    list += PAGES[j].key;
  }
  String err;
  if (!settings::apply("auto=" + list + "\n", err)) Serial.printf("settings: %s\n", err.c_str());
  state.dirty = true;
}

bool Gadget_ButtonPressed()
{
  noteActivity();
  if (phase == Phase::Done) {
    phase = Phase::Idle;
    state.dirty = true;
    return true;
  }
  if (!ringing) return false;
  stopAlarm();
  return true;
}

#endif
