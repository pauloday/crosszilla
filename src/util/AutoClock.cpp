#include "AutoClock.h"

#include <Arduino.h>
#include <HalClock.h>
#include <Logging.h>
#include <NetworkClient.h>
#include <Preferences.h>
#include <TrustedTime.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "timers/Timers.h"
#include "util/Timezones.h"

namespace autoclock {
namespace {

constexpr const char* PREFS_NAMESPACE = "autoclock";
constexpr const char* PREFS_KEY = "tz";
constexpr const char* PREFS_KEY_HAND = "hand";

constexpr const char* ZONE_HOST = "ip-api.com";  // free for personal use, without a key; plain HTTP only
constexpr int TIMEOUT_MS = 5000;
constexpr int TRIES = 2;
constexpr uint32_t TASK_STACK = 6144;

constexpr time_t EARLIEST = 1735689600;  // 2025; a chip that lost its power starts long before it

constexpr long MAX_OFFSET = 14 * 3600;

char savedRule[64] = "";  // "" = no network has given the zone yet
bool byHand = false;      // the time was set by hand before that

// The lookup runs in a task of its own. It owns zoneName and zoneOffset while the state is Running, the main task
// in every other state.
enum class Lookup : uint8_t { Idle, Running, Done };
std::atomic<Lookup> lookup{Lookup::Idle};
char zoneName[48] = "";
long zoneOffset = 0;

bool timeArrived = false;  // NTP answered since the start
bool timeAwaited = false;  // and since onWifiJoined()

// Reads the answer, "success,Europe/Berlin,3600".
bool parseZone(char* line) {
  char* const name = strchr(line, ',');
  if (!name) return false;
  char* const offset = strchr(name + 1, ',');
  if (!offset) return false;
  *name = *offset = '\0';
  if (strcmp(line, "success") != 0) return false;
  char* end = nullptr;
  const long seconds = strtol(offset + 1, &end, 10);
  if (end == offset + 1 || labs(seconds) > MAX_OFFSET) return false;
  if (name[1] == '\0' || strlen(name + 1) >= sizeof(zoneName)) return false;
  snprintf(zoneName, sizeof(zoneName), "%s", name + 1);
  zoneOffset = seconds;
  return true;
}

bool fetchZone() {
  NetworkClient client;
  client.setTimeout(TIMEOUT_MS);
  if (!client.connect(ZONE_HOST, 80, TIMEOUT_MS)) return false;
  // HTTP 1.0: the body comes in one piece and the server closes the connection after it.
  client.print("GET /csv/?fields=status,timezone,offset HTTP/1.0\r\nHost: ip-api.com\r\nConnection: close\r\n\r\n");
  char line[160];
  bool body = false;
  for (int lines = 0; lines < 40; ++lines) {
    const size_t length = client.readBytesUntil('\n', line, sizeof(line) - 1);
    if (length == 0) return false;
    line[length] = '\0';
    if (body) return parseZone(line);
    if (lines == 0 && !strstr(line, " 200")) return false;
    body = strcmp(line, "\r") == 0;
  }
  return false;
}

void lookupTask(void*) {
  bool found = false;
  for (int i = 0; i < TRIES && !found; ++i) {
    if (i > 0) vTaskDelay(pdMS_TO_TICKS(2000));
    found = fetchZone();
  }
  if (!found) LOG_ERR("CLK", "No time zone from the network; keeping the last one");
  lookup.store(found ? Lookup::Done : Lookup::Idle);
  vTaskDelete(nullptr);
}

void save() {
  Preferences prefs;
  if (!prefs.begin(PREFS_NAMESPACE, /*readOnly=*/false)) return;
  prefs.putString(PREFS_KEY, savedRule);
  prefs.putBool(PREFS_KEY_HAND, byHand);
  prefs.end();
}

}  // namespace

void begin() {
  Preferences prefs;
  if (prefs.begin(PREFS_NAMESPACE, /*readOnly=*/true)) {
    prefs.getString(PREFS_KEY, savedRule, sizeof(savedRule));
    byHand = prefs.getBool(PREFS_KEY_HAND, false);
    prefs.end();
  }
  halClock.setTimezone(savedRule);
}

void onWifiJoined() {
  timeAwaited = true;
  if (trustedtime::trustedNow() == 0) {
    trustedtime::syncNow(TIMEOUT_MS);
  } else {
    trustedtime::startSync();
  }
  Lookup idle = Lookup::Idle;
  if (!lookup.compare_exchange_strong(idle, Lookup::Running)) return;
  if (xTaskCreatePinnedToCore(lookupTask, "timezone", TASK_STACK, nullptr, 1, nullptr, 0) != pdPASS) {
    LOG_ERR("CLK", "No memory for the time zone lookup");
    lookup.store(Lookup::Idle);
  }
}

bool syncing() { return timeAwaited || lookup.load() != Lookup::Idle; }

void tick() {
  if (trustedtime::takeSynced()) {
    timeArrived = true;
    timeAwaited = false;
    halClock.set(time(nullptr));
    timers::clockChanged();
  }
  // The zone's rule is checked against the time, so it waits for it.
  if (!timeArrived || lookup.load() != Lookup::Done) return;
  char rule[sizeof(savedRule)];
  timezones::rule(zoneName, zoneOffset, time(nullptr), rule, sizeof(rule));
  LOG_INF("CLK", "Time zone %s: %s", zoneName, rule);
  lookup.store(Lookup::Idle);
  if (strcmp(rule, savedRule) == 0) return;
  snprintf(savedRule, sizeof(savedRule), "%s", rule);
  halClock.setTimezone(savedRule);
  save();
}

bool known() { return byHand || savedRule[0] != '\0'; }

bool now(struct tm& out) {
  time_t utc;
  if (!known() || !halClock.utcNow(utc) || utc < EARLIEST) return false;
  return localtime_r(&utc, &out) != nullptr;
}

void setByHand(const int hour, const int minute) {
  time_t utc;
  if (!halClock.utcNow(utc) || utc < EARLIEST) utc = std::max<time_t>(time(nullptr), EARLIEST);
  struct tm t;
  localtime_r(&utc, &t);
  t.tm_hour = hour;
  t.tm_min = minute;
  t.tm_sec = 0;
  t.tm_isdst = -1;
  time_t to = mktime(&t);
  // Around midnight the other side is meant, not a day ago or ahead.
  constexpr time_t DAY = 24 * 3600;
  if (to - utc > DAY / 2) to -= DAY;
  if (utc - to > DAY / 2) to += DAY;
  halClock.set(to);
  timers::clockChanged();
  if (byHand) return;
  byHand = true;
  save();
}

}  // namespace autoclock
