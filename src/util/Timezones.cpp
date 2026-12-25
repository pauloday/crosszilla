#include "Timezones.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace timezones {
namespace {

struct DstRule {
  const char* posixTz;
  const char* names;  // ",name,name,"
};

// Every zone with daylight saving in tzdata 2026.6, with old names such as Europe/Kiev but not US/Pacific and the like. The abbreviations are letters only, and
// Greenland's change is an hour late, because not every C library reads "<-02>" and "/-1".
constexpr DstRule RULES[] = {
    {"GMT0CEST-2,M3.5.0/1,M10.5.0/3",
     ",Antarctica/Troll,"},
    {"LHST-10:30LHDT-11,M10.1.0,M4.1.0",
     ",Australia/LHI,Australia/Lord_Howe,"},
    {"NFT-11NFDT,M10.1.0,M4.1.0/3",
     ",Pacific/Norfolk,"},
    {"CHAST-12:45CHADT,M9.5.0/2:45,M4.1.0/3:45",
     ",Pacific/Chatham,"},
    {"AZOT1AZOST,M3.5.0/0,M10.5.0/1",
     ",Atlantic/Azores,"},
    {"WGT2WGST,M3.5.0/0,M10.5.0/0",
     ",America/Godthab,America/Nuuk,America/Scoresbysund,"},
    {"PMST3PMDT,M3.2.0,M11.1.0",
     ",America/Miquelon,"},
    {"CLT4CLST,M9.1.6/24,M4.1.6/24",
     ",America/Santiago,"},
    {"EAST6EASST,M9.1.6/22,M4.1.6/22",
     ",Pacific/Easter,"},
    {"ACST-9:30ACDT,M10.1.0,M4.1.0/3",
     ",Australia/Adelaide,Australia/Broken_Hill,Australia/South,Australia/Yancowinna,"},
    {"AEST-10AEDT,M10.1.0,M4.1.0/3",
     ",Antarctica/Macquarie,Australia/ACT,Australia/Canberra,Australia/Currie,Australia/Hobart,"
     "Australia/Melbourne,Australia/NSW,Australia/Sydney,Australia/Tasmania,Australia/Victoria,"},
    {"AKST9AKDT,M3.2.0,M11.1.0",
     ",America/Anchorage,America/Juneau,America/Metlakatla,America/Nome,America/Sitka,"
     "America/Yakutat,"},
    {"AST4ADT,M3.2.0,M11.1.0",
     ",America/Glace_Bay,America/Goose_Bay,America/Halifax,America/Moncton,America/Thule,"
     "Atlantic/Bermuda,"},
    {"CET-1CEST,M3.5.0,M10.5.0/3",
     ",Africa/Ceuta,Arctic/Longyearbyen,Atlantic/Jan_Mayen,Europe/Amsterdam,Europe/Andorra,"
     "Europe/Belgrade,Europe/Berlin,Europe/Bratislava,Europe/Brussels,Europe/Budapest,"
     "Europe/Busingen,Europe/Copenhagen,Europe/Gibraltar,Europe/Ljubljana,Europe/Luxembourg,"
     "Europe/Madrid,Europe/Malta,Europe/Monaco,Europe/Oslo,Europe/Paris,Europe/Podgorica,"
     "Europe/Prague,Europe/Rome,Europe/San_Marino,Europe/Sarajevo,Europe/Skopje,Europe/Stockholm,"
     "Europe/Tirane,Europe/Vaduz,Europe/Vatican,Europe/Vienna,Europe/Warsaw,Europe/Zagreb,"
     "Europe/Zurich,"},
    {"CST5CDT,M3.2.0/0,M11.1.0/1",
     ",America/Havana,"},
    {"CST6CDT,M3.2.0,M11.1.0",
     ",America/Chicago,America/Indiana/Knox,America/Indiana/Tell_City,America/Knox_IN,"
     "America/Matamoros,America/Menominee,America/North_Dakota/Beulah,America/North_Dakota/Center,"
     "America/North_Dakota/New_Salem,America/Ojinaga,America/Rankin_Inlet,America/Resolute,"},
    {"EET-2EEST,M3.4.4/50,M10.4.4/50",
     ",Asia/Gaza,Asia/Hebron,"},
    {"EET-2EEST,M3.5.0/0,M10.5.0/0",
     ",Asia/Beirut,"},
    {"EET-2EEST,M3.5.0/3,M10.5.0/4",
     ",Asia/Famagusta,Asia/Nicosia,Europe/Athens,Europe/Bucharest,Europe/Chisinau,Europe/Helsinki,"
     "Europe/Kiev,Europe/Kyiv,Europe/Mariehamn,Europe/Nicosia,Europe/Riga,Europe/Sofia,"
     "Europe/Tallinn,Europe/Tiraspol,Europe/Uzhgorod,Europe/Vilnius,Europe/Zaporozhye,"},
    {"EET-2EEST,M4.5.5/0,M10.5.4/24",
     ",Africa/Cairo,"},
    {"EST5EDT,M3.2.0,M11.1.0",
     ",America/Detroit,America/Fort_Wayne,America/Grand_Turk,America/Indiana/Indianapolis,"
     "America/Indiana/Marengo,America/Indiana/Petersburg,America/Indiana/Vevay,"
     "America/Indiana/Vincennes,America/Indiana/Winamac,America/Indianapolis,America/Iqaluit,"
     "America/Kentucky/Louisville,America/Kentucky/Monticello,America/Louisville,America/Montreal,"
     "America/Nassau,America/New_York,America/Nipigon,America/Pangnirtung,America/Port-au-Prince,"
     "America/Thunder_Bay,America/Toronto,"},
    {"GMT0BST,M3.5.0/1,M10.5.0",
     ",Europe/Belfast,Europe/Guernsey,Europe/Isle_of_Man,Europe/Jersey,Europe/London,"},
    {"HST10HDT,M3.2.0,M11.1.0",
     ",America/Adak,America/Atka,"},
    {"GMT0IST,M3.5.0/1,M10.5.0",
     ",Europe/Dublin,"},
    {"IST-2IDT,M3.4.4/26,M10.5.0",
     ",Asia/Jerusalem,Asia/Tel_Aviv,"},
    {"MST7MDT,M3.2.0,M11.1.0",
     ",America/Boise,America/Cambridge_Bay,America/Ciudad_Juarez,America/Denver,America/Shiprock,"},
    {"NST3:30NDT,M3.2.0,M11.1.0",
     ",America/St_Johns,"},
    {"NZST-12NZDT,M9.5.0,M4.1.0/3",
     ",Antarctica/McMurdo,Antarctica/South_Pole,Pacific/Auckland,"},
    {"PST8PDT,M3.2.0,M11.1.0",
     ",America/Ensenada,America/Los_Angeles,America/Santa_Isabel,America/Tijuana,"},
    {"WET0WEST,M3.5.0/1,M10.5.0",
     ",Atlantic/Canary,Atlantic/Faeroe,Atlantic/Faroe,Atlantic/Madeira,Europe/Lisbon,"},
};

// The offset from UTC that `posixTz` gives at `now`. Leaves that rule set.
long offsetOf(const char* posixTz, const time_t now) {
  setenv("TZ", posixTz, 1);
  tzset();
  struct tm local;
  struct tm utc;
  localtime_r(&now, &local);
  gmtime_r(&now, &utc);
  int days = local.tm_yday - utc.tm_yday;
  if (local.tm_year != utc.tm_year) days = local.tm_year > utc.tm_year ? 1 : -1;
  return ((days * 24L + local.tm_hour - utc.tm_hour) * 60L + local.tm_min - utc.tm_min) * 60L;
}

}  // namespace

void rule(const char* name, const long offsetSeconds, const time_t now, char* out, const size_t size) {
  const long minutes = labs(offsetSeconds) / 60;
  // POSIX counts west of Greenwich as positive.
  snprintf(out, size, "UTC%c%ld:%02ld", offsetSeconds > 0 ? '-' : '+', minutes / 60, minutes % 60);

  char key[64];
  const int length = snprintf(key, sizeof(key), ",%s,", name);
  if (length <= 2 || length >= static_cast<int>(sizeof(key)) || strchr(name, ',')) return;
  for (const DstRule& entry : RULES) {
    if (!strstr(entry.names, key)) continue;
    char before[64];
    const char* tz = getenv("TZ");
    snprintf(before, sizeof(before), "%s", tz ? tz : "UTC0");
    if (offsetOf(entry.posixTz, now) == offsetSeconds) snprintf(out, size, "%s", entry.posixTz);
    setenv("TZ", before, 1);
    tzset();
    return;
  }
}

}  // namespace timezones
