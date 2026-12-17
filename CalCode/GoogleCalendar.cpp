#include "GoogleCalendar.h"
#include "GoogleRoots.h"
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFiClientSecure.h>
#include <cJSON.h>
#include <memory>
#include <algorithm>

namespace {
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
constexpr size_t PageSize = 16;
constexpr char CalendarBase[] = "https://www.googleapis.com/calendar/v3";
String bearer;
time_t renewAt = 0;
String grantInUse;
const char* value(const cJSON* node, const char* field) {
  const char* result = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(node, field));
  return result ? result : "";
}

String encode(const char* text) {
  String result;
  constexpr char hex[] = "0123456789ABCDEF";
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p; ++p) {
    const unsigned char c = *p;
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') result += char(c);
    else { result += '%'; result += hex[c >> 4]; result += hex[c & 15]; }
  }
  return result;
}

class ResponseBody : public Stream {
 public:
  String text;
  size_t write(uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* bytes, size_t size) override {
    if (size > 40000 - text.length()) return 0;
    return text.concat(reinterpret_cast<const char*>(bytes), size) ? size : 0;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
};

int request(const String& url, const String* form, String& result) {
  WiFiClientSecure tls;
  tls.setCACert(GoogleRoots);
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(6000);
  if (!http.begin(tls, url)) return 0;
  if (form) http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  else http.addHeader("Authorization", String("Bearer ") + bearer);
  int code = form ? http.POST(*form) : http.GET();
  if (code == 200 || code == 400) {
    ResponseBody response;
    if (http.writeToStream(&response) < 0) code = 0;
    else result = std::move(response.text);
  }
  if (code <= 0 || (code >= 400 && code != 403 && code != 404)) {
    Serial.printf("Google request failed: %s (%d).\n", form ? "authorization" : "calendar", code);
  }
  http.end();
  return code;
}

bool validGrant(const cJSON* grant) {
  return *value(grant, "id") && *value(grant, "secret") && *value(grant, "refresh");
}

GoogleResult authorize(time_t now) {
  Preferences prefs;
  if (!prefs.begin("google", true)) return GoogleResult::AuthorizationRequired;
  String saved = prefs.getString("grant");
  prefs.end();
  if (saved == grantInUse && bearer.length() && now < renewAt) return GoogleResult::Ready;
  Json grant(cJSON_Parse(saved.c_str()), cJSON_Delete);
  if (!validGrant(grant.get())) return GoogleResult::AuthorizationRequired;
  String form = String("grant_type=refresh_token&client_id=") + encode(value(grant.get(), "id")) +
      "&client_secret=" + encode(value(grant.get(), "secret")) +
      "&refresh_token=" + encode(value(grant.get(), "refresh"));
  String body;
  const int code = request("https://oauth2.googleapis.com/token", &form, body);
  Json reply(cJSON_Parse(body.c_str()), cJSON_Delete);
  if (code != 200 || !*value(reply.get(), "access_token")) {
    return (code == 400 && strcmp(value(reply.get(), "error"), "invalid_grant") == 0) || code == 401
        ? GoogleResult::AuthorizationRequired : GoogleResult::Unavailable;
  }
  bearer = value(reply.get(), "access_token");
  const int ttl = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(reply.get(), "expires_in"));
  renewAt = now + max(30, ttl - 120);
  grantInUse = std::move(saved);
  return GoogleResult::Ready;
}

int64_t civilSeconds(int year, unsigned month, unsigned day, int hour, int minute, int second) {
  year -= month <= 2;
  const int era = year / 400;
  const unsigned yoe = year - era * 400;
  const unsigned shifted = month > 2 ? month - 3 : month + 9;
  const unsigned doy = (153 * shifted + 2) / 5 + day - 1;
  const int64_t days = int64_t(era) * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
  return days * 86400 + hour * 3600 + minute * 60 + second;
}

bool eventTime(const cJSON* node, int64_t& stamp, int& date, int& minutes) {
  const char* text = value(node, "dateTime");
  const bool allDay = !*text;
  if (allDay) text = value(node, "date");
  int year, month, day, hour = 0, minute = 0, second = 0, end = 0;
  if (sscanf(text, "%d-%d-%dT%d:%d:%d%n", &year, &month, &day, &hour, &minute, &second, &end)
      != (allDay ? 3 : 6) || month < 1 || month > 12 || day < 1 || day > 31) return false;
  tm local{};
  if (allDay) {
    local.tm_year = year - 1900; local.tm_mon = month - 1; local.tm_mday = day; local.tm_isdst = -1;
    stamp = mktime(&local);
  } else {
    stamp = civilSeconds(year, month, day, hour, minute, second);
    const char* zone = text + end;
    if (*zone == '.') { ++zone; while (isdigit(static_cast<unsigned char>(*zone))) ++zone; }
    if (*zone == '+' || *zone == '-') {
      int zh, zm;
      if (sscanf(zone + 1, "%d:%d", &zh, &zm) != 2) return false;
      stamp -= (*zone == '+' ? 1 : -1) * (zh * 3600 + zm * 60);
    } else if (*zone != 'Z') return false;
    const time_t epoch = stamp;
    localtime_r(&epoch, &local);
  }
  date = (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
  minutes = allDay ? -1 : local.tm_hour * 60 + local.tm_min;
  return stamp > 0;
}

void plain(char* destination, size_t size, const char* source, bool stripTags = false) {
  size_t n = 0;
  bool space = false;
  while (*source && n + 1 < size) {
    unsigned char ch = *source++;
    if (stripTags && ch == '<') {
      if (const char* end = strchr(source, '>')) { source = end + 1; space = n > 0; continue; }
    }
    if (ch <= 32 || ch >= 127) { space = n > 0; continue; }
    if (space && n + 2 < size) destination[n++] = ' ';
    destination[n++] = ch;
    space = false;
  }
  destination[n] = 0;
}

bool before(const AgendaEvent& event, int64_t stamp, uint32_t id) {
  return event.start < stamp || (event.start == stamp && event.id < id);
}

uint32_t identity(const cJSON* item, const char* calendar, int64_t start) {
  const char* uid = value(item, "iCalUID");
  uint32_t hash = 2166136261u;
  auto add = [&](const char* p) { for (; *p; ++p) hash = (hash ^ uint8_t(*p)) * 16777619u; };
  if (*uid) add(uid);
  else { add(calendar); add(value(item, "id")); }
  for (unsigned i = 0; i < 8; ++i) hash = (hash ^ uint8_t(uint64_t(start) >> (8 * i))) * 16777619u;
  return hash ? hash : 1;
}

int readCalendar(const char* calendar, const char* earliest, time_t now, int64_t cursor,
                 uint32_t cursorId, AgendaEvent* events, size_t& count) {
  const String base = String(CalendarBase) + "/calendars/" + encode(calendar) +
      "/events?singleEvents=true&orderBy=startTime&maxResults=8&timeMin=" + encode(earliest) +
      "&fields=nextPageToken,items(id,iCalUID,start,end,status,summary,location,description)";
  String page;
  do {
    String body;
    int code = request(page.isEmpty() ? base : base + "&pageToken=" + encode(page.c_str()), nullptr, body);
    if (code != 200) return code;
    Json doc(cJSON_Parse(body.c_str()), cJSON_Delete);
    if (!doc) return 0;
    cJSON* item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(doc.get(), "items")) {
      AgendaEvent event{};
      if (strcmp(value(item, "status"), "cancelled") == 0 ||
          !eventTime(cJSON_GetObjectItemCaseSensitive(item, "start"), event.start, event.date, event.minutes)) continue;
      if (count > PageSize && event.start > events[PageSize].start + 36 * 3600) return 200;
      event.id = identity(item, calendar, event.start);
      if (event.start <= now || event.start < cursor || (event.start == cursor && event.id <= cursorId)) continue;
      size_t pos = 0;
      while (pos < count && before(events[pos], event.start, event.id)) ++pos;
      if (pos > PageSize || (pos < count && events[pos].start == event.start && events[pos].id == event.id)) continue;
      if (!eventTime(cJSON_GetObjectItemCaseSensitive(item, "end"), event.end, event.endDate, event.endMinutes)) {
        event.end = event.start; event.endDate = event.date; event.endMinutes = event.minutes;
      }
      if (event.end < event.start) event.end = event.start;
      const char* title = value(item, "summary");
      plain(event.title, sizeof(event.title), *title ? title : "Busy");
      if (!*event.title) strlcpy(event.title, "Busy", sizeof(event.title));
      plain(event.location, sizeof(event.location), value(item, "location"));
      plain(event.description, sizeof(event.description), value(item, "description"), true);
      if (count <= PageSize) ++count;
      memmove(events + pos + 1, events + pos, (count - pos - 1) * sizeof(AgendaEvent));
      events[pos] = event;
    }
    page = value(doc.get(), "nextPageToken");
  } while (page.length());
  return 200;
}
}

bool saveGoogleGrant(const String& json) {
  if (json.length() > 2048) return false;
  Json grant(cJSON_Parse(json.c_str()), cJSON_Delete);
  if (!validGrant(grant.get())) return false;
  Preferences prefs;
  return prefs.begin("google", false) && prefs.putString("grant", json) == json.length();
}

String googleTimezone() {
  Preferences prefs;
  String raw;
  if (prefs.begin("google", true)) raw = prefs.getString("grant");
  Json grant(cJSON_Parse(raw.c_str()), cJSON_Delete);
  const char* zone = value(grant.get(), "tz");
  return *zone && strlen(zone) <= 64 ? zone : "PST8PDT,M3.2.0,M11.1.0";
}

GoogleResult readGoogleAgenda(int64_t cursor, uint32_t cursorId, AgendaEvent* events,
                              size_t& count, bool& more, int32_t& offset) {
  const time_t now = time(nullptr);
  const GoogleResult authorized = authorize(now);
  if (authorized != GoogleResult::Ready) return authorized;
  tm local{};
  localtime_r(&now, &local);
  offset = civilSeconds(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                        local.tm_hour, local.tm_min, local.tm_sec) - now;
  const time_t since = std::max<int64_t>(now, cursor) - 1;
  tm utc{};
  gmtime_r(&since, &utc);
  char earliest[32];
  strftime(earliest, sizeof(earliest), "%Y-%m-%dT%H:%M:%SZ", &utc);
  size_t attempted = 0, available = 0;
  String page;
  do {
    String body;
    String url = String(CalendarBase) + "/users/me/calendarList?showHidden=true&fields=nextPageToken,items(id)";
    if (page.length()) url += String("&pageToken=") + encode(page.c_str());
    const int code = request(url, nullptr, body);
    if (code == 401) renewAt = 0;
    if (code != 200) return GoogleResult::Unavailable;
    Json doc(cJSON_Parse(body.c_str()), cJSON_Delete);
    if (!doc) return GoogleResult::Unavailable;
    cJSON* item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(doc.get(), "items")) {
      ++attempted;
      const int status = readCalendar(value(item, "id"), earliest, now, cursor, cursorId, events, count);
      if (status == 401) renewAt = 0;
      if (status == 200) ++available;
      else if (status != 403 && status != 404) return GoogleResult::Unavailable;
    }
    page = value(doc.get(), "nextPageToken");
  } while (page.length());
  if (attempted && !available) return GoogleResult::Unavailable;
  more = count > PageSize;
  count = min(count, PageSize);
  return GoogleResult::Ready;
}
