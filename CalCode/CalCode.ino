#include "GoogleCalendar.h"
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>

#include <esp_random.h>
#include <time.h>


#include "Display.h"
#include "AgendaView.h"
#include "TouchInput.h"
#include "TapWake.h"
#include "WelcomeQr.h"

namespace {
constexpr uint16_t Background = 0x0863;
constexpr uint16_t Card = 0x1948;
constexpr uint16_t White = 0xffff;
constexpr uint16_t Accent = 0x5e9f;
constexpr uint16_t Muted = 0xadf7;
constexpr uint16_t Warning = 0xfe46;
constexpr uint32_t JoinTimeout = 30000;
constexpr uint32_t OnlineRefresh = 5 * 60 * 1000;
constexpr uint32_t RetryInterval = 30000;
constexpr uint32_t OutlineDuration = 5000;
constexpr size_t PrefetchAhead = 5;
constexpr uint32_t StandbyDelay = 5 * 60 * 1000;
constexpr int64_t AlarmLead = 10 * 60;


struct Settings {
  char ssid[33];
  char password[65];
  char host[16];
  char key[33];
};

enum class State { Connecting, Setup, Testing, Online };
enum class FeedResult { Ready, Loading, Unavailable, AuthorizationRequired };
struct FeedRequest {
  uint32_t generation;
  int64_t afterStart;
  uint32_t afterId;
};
struct FeedReply {
  FeedRequest request;
  FeedResult result;
  size_t count;
  int32_t offset;
  bool more;
};

struct TapSnapshot {
  AgendaSelection selection;
  uint32_t outlineUntil;
  bool browsing;
  bool paging;
  const char* status;
};

State state = State::Connecting;
Settings settings{};
Settings candidate{};
AgendaEvent events[MaxEvents]{};
AgendaEvent incoming[MaxEvents]{};
AgendaEvent homeEvents[MaxEvents]{};
size_t eventCount = 0;
size_t homeCount = 0;
bool homeMore = false;
bool hasMore = false;
bool onHomePage = true;
bool browsing = false;
bool paging = false;
bool listView = false;
bool screenAwake = true;
bool wakingTouch = false;
bool motionReady = false;
uint32_t lastActivity = 0;
int64_t lastAlarmStart = 0;
bool repaintPending = false;
bool fetchBusy = false;
bool savedFirstTap = false;
TapSnapshot beforeTap{};
QueueHandle_t feedRequests = nullptr;
QueueHandle_t feedReplies = nullptr;
uint32_t feedGeneration = 0;
uint32_t nextPageAttempt = 0;
uint32_t outlineUntil = 0;
unsigned visibleEvents = 0;
unsigned touchGestures = 0;
AgendaSelection selection{};
int32_t localOffset = 0;
bool haveCalendarTime = false;
const char* calendarStatus = "Connecting";
WebServer portal(80);
bool portalActive = false;
bool displayReady = false;
bool synced = false;
char setupPassword[9]{};
char setupName[24]{};
char formToken[17]{};
uint32_t connectionStarted = 0;
uint32_t nextRefresh = 0;
uint32_t nextClockCheck = 0;

constexpr char SetupPage[] = R"html(<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Calendar Wi-Fi setup</title>
<style>
body{font:1rem system-ui;background:#101b2c;color:#edf3fc;margin:0;padding:1.4rem}
main{max-width:26rem;margin:auto}label{display:block;margin-top:1.25rem}
input,button{box-sizing:border-box;width:100%;font:inherit;padding:.75rem;border:0;border-radius:.4rem;margin-top:.35rem}
button{background:#87cffa;color:#102137;font-weight:700;margin-top:1.6rem}
p{line-height:1.5;color:#c1d1e4}
</style><main><h1>Wi-Fi setup</h1><p>Join your home 2.4 GHz Wi-Fi.</p>
<form method="post" action="/connect">
<input type="hidden" name="nonce" value="%NONCE%">
<label>Home Wi-Fi name<input name="ssid" maxlength="32" required autocapitalize="none" spellcheck="false"></label>
<label>Home Wi-Fi password<input type="password" name="password" maxlength="64"></label>
<button>Connect calendar</button></form></main></html>)html";

void text(int x, int y, const char* value, uint16_t color, int scale = 2,
          uint16_t background = Background) {
  drawText(x, y, value, color, background, scale);
}

void header(const char* line) {
  fillScreen(Background);
  box(18, 21, 34, 4, Accent);
  text(18, 45, line, White, 3);
  box(18, 98, 784, 1, Card);
}

void showMessage(const char* line) {
  if (!displayReady || !beginFrame()) return;
  header(line);
  presentFrame();
}

void showSetup(const char* message) {
  if (!displayReady || !beginFrame()) return;
  fillScreen(Background);
  const auto centered = [](int y, const char* value, uint16_t color, int scale) {
    text((820 - int(strlen(value)) * 8 * scale) / 2, y, value, color, scale);
  };
  centered(15, "Welcome to MiniCal by Will Cast", White, 3);
  constexpr int Scale = 4;
  constexpr int Left = (820 - WelcomeQrSize * Scale) / 2;
  constexpr int Top = 49;
  box(Left, Top, WelcomeQrSize * Scale, WelcomeQrSize * Scale, White);
  for (int row = 0; row < WelcomeQrSize; ++row) {
    for (int col = 0; col < WelcomeQrSize; ++col) {
      if ((WelcomeQr[row] >> (WelcomeQrSize - 1 - col)) & 1ULL) {
        box(Left + col * Scale, Top + row * Scale, Scale, Scale, 0);
      }
    }
  }
  constexpr int InstructionsY = Top + WelcomeQrSize * Scale + 5;
  centered(InstructionsY, "Scan for setup and controls", Muted, 1);
  char line[64];
  snprintf(line, sizeof(line), "Device Wi-Fi: %s", setupName);
  centered(InstructionsY + 20, line, Accent, 2);
  snprintf(line, sizeof(line), "Password: %s", setupPassword);
  centered(InstructionsY + 43, line, White, 2);
  centered(InstructionsY + 66, "After joining, open http://192.168.4.1", Muted, 1);
  if (strcmp(message, "USE YOUR PHONE TO CONNECT") != 0)
    centered(InstructionsY + 83, message, Warning, 1);
  presentFrame();
}

EventSequence currentEvents(time_t now, tm& local) {
  if (!haveCalendarTime || now <= 1735689600) return {};
  const time_t shifted = now + localOffset;
  gmtime_r(&shifted, &local);
  return upcomingEvents(events, eventCount, now, local, browsing);
}

void showCalendar(bool force = false) {
  static time_t lastClockMinute = -1;
  static int64_t lastCountdown = -1;
  static uint32_t lastFirst = 0;
  static uint32_t lastSecond = 0;
  const time_t now = time(nullptr);
  tm local{};
  const EventSequence sequence = currentEvents(now, local);
  const int selected = selectedPosition(sequence, selection);
  const size_t left = selected > 0 ? size_t(listView ? selected : selected - 1) : 0;
  const bool expanded = selection.expanded && selected >= 0;

  const time_t clockMinute = sequence.today ? (now + localOffset) / 60 : -1;
  const AgendaEvent* first = sequence.count ? sequence.items[expanded ? size_t(selected) : left] : nullptr;
  const AgendaEvent* second = !expanded && left + 1 < sequence.count ? sequence.items[left + 1] : nullptr;
  const int64_t countdown = first && first->date == sequence.today &&
      (!listView || expanded) && (!expanded || selected == 0)
      ? (first->start - now + 59) / 60 : -1;
  const uint32_t firstId = first ? first->id : 0;
  const uint32_t secondId = second ? second->id : 0;
  visibleEvents = expanded ? 1 : listView && left < sequence.count
      ? unsigned(min(ListRows, sequence.count - left))
      : unsigned(first != nullptr) + unsigned(second != nullptr);
  repaintPending |= force || lastClockMinute != clockMinute || lastFirst != firstId ||
                    lastSecond != secondId || lastCountdown != countdown;
  if (displayReady && screenAwake && repaintPending && beginFrame()) {
    fillScreen(Background);
    drawAgenda(sequence.today ? &local : nullptr, sequence, selection, selected, now, calendarStatus,
               listView);
    presentFrame();
    repaintPending = false;
    lastClockMinute = clockMinute;
    lastCountdown = countdown;
    lastFirst = firstId;
    lastSecond = secondId;
  }
}

void loadHome() {
  memcpy(events, homeEvents, homeCount * sizeof(AgendaEvent));
  eventCount = homeCount;
  onHomePage = true;
  hasMore = homeMore;
}

void goHome(bool highlight) {
  ++feedGeneration;
  nextPageAttempt = millis();
  savedFirstTap = false;
  paging = false;
  calendarStatus = synced ? "" : "Connecting";
  selection = AgendaSelection{};
  browsing = highlight;
  loadHome();
  if (highlight) {
    tm local{};
    const EventSequence sequence = currentEvents(time(nullptr), local);
    if (sequence.count) {
      selection.id = sequence.items[0]->id;
      selection.outlined = true;
      outlineUntil = millis() + OutlineDuration;
    }
  }
  showCalendar(true);
}

void wakeScreen() {
  lastActivity = millis();
  if (screenAwake) return;
  screenAwake = true;
  if (displayReady) setScreenAwake(true);
  showCalendar(true);
}

void sleepScreen() {
  screenAwake = false;
  if (displayReady) setScreenAwake(false);
}

void serviceStandby() {
  if (motionReady && enclosureTapped() && !screenAwake) {
    wakeScreen();
    Serial.println("Wake: enclosure tap");
  }
  const time_t now = time(nullptr);
  if (haveCalendarTime && now > 1735689600) {
    int64_t due = lastAlarmStart;
    for (size_t index = 0; index < homeCount; ++index) {
      const int64_t start = homeEvents[index].start;
      if (start > now && start <= now + AlarmLead && start > due) due = start;
    }
    if (due != lastAlarmStart) {
      lastAlarmStart = due;
      wakeScreen();
      goHome(false);
      Serial.println("Wake: upcoming calendar event");
    }
  }
  if (screenAwake && millis() - lastActivity >= StandbyDelay) sleepScreen();
}

void applyGesture(TouchGesture gesture) {
  if (state != State::Online) return;
  wakeScreen();
  if (gesture == TouchGesture::Hold) {
    goHome(true);
    return;
  }
  if (gesture == TouchGesture::LongHold) {
    listView = !listView;
    if (listView) browsing = true;
    selection.expanded = false;
    if (selection.transient) selection = AgendaSelection{};
    showCalendar(true);
    return;
  }
  browsing = true;
  tm local{};
  const EventSequence sequence = currentEvents(time(nullptr), local);
  const int selected = selectedPosition(sequence, selection);
  if (gesture == TouchGesture::Single && hasMore && eventCount &&
      (!sequence.count || (selected >= 0 && size_t(selected + 1) == sequence.count))) {
    if (!paging) {
      paging = true;
      nextPageAttempt = millis();
      calendarStatus = "Loading events";
    }
  } else {
    navigateAgenda(sequence, selection, gesture == TouchGesture::Double);
  }
  if (selection.outlined) outlineUntil = millis() + OutlineDuration;
  showCalendar(true);
}

void applyPhysicalGesture(TouchGesture gesture) {
  if (state != State::Online) return;
  if (gesture == TouchGesture::Contact) {
    wakingTouch = !screenAwake;
    wakeScreen();
    if (wakingTouch) Serial.println("Wake: touch sensor");
    return;
  }
  if (wakingTouch) {
    wakingTouch = false;
    savedFirstTap = false;
    if (gesture == TouchGesture::Single) return;
  }
  if (gesture == TouchGesture::Single) {
    beforeTap = {selection, outlineUntil, browsing, paging, calendarStatus};
    savedFirstTap = true;
  } else if (gesture == TouchGesture::Double && savedFirstTap) {
    selection = beforeTap.selection;
    outlineUntil = beforeTap.outlineUntil;
    browsing = beforeTap.browsing;
    paging = beforeTap.paging;
    calendarStatus = beforeTap.status;
    savedFirstTap = false;
  } else {
    savedFirstTap = false;
  }
  applyGesture(gesture);
}

void join(const Settings& config, State joining) {
  state = joining;
  WiFi.disconnect(false, false);
  WiFi.begin(config.ssid, config.password);
  connectionStarted = millis();
}

void sendPage(int code, const String& content) {
  portal.sendHeader("Cache-Control", "no-store");
  portal.sendHeader("X-Content-Type-Options", "nosniff");
  portal.send(code, "text/html; charset=utf-8", content);
}

bool parseSettings(Settings& result) {
  const String ssid = portal.arg("ssid");
  const String password = portal.arg("password");
  if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 64) return false;
  strlcpy(result.ssid, ssid.c_str(), sizeof(result.ssid));
  strlcpy(result.password, password.c_str(), sizeof(result.password));
  return true;
}

void startSetup(const char* message) {
  state = State::Setup;
  wakeScreen();
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_AP);
  if (!portalActive) {
    snprintf(setupName, sizeof(setupName), "MINICALENDAR-%04X",
             unsigned(ESP.getEfuseMac() & 0xffff));
    snprintf(setupPassword, sizeof(setupPassword), "%08X", unsigned(esp_random()));
    snprintf(formToken, sizeof(formToken), "%08X%08X",
             unsigned(esp_random()), unsigned(esp_random()));
    if (!WiFi.softAP(setupName, setupPassword, 1, false, 1)) {
      Serial.println("Setup access point failed");
      return;
    }
    portal.begin();
    portalActive = true;
    Serial.println("Setup portal ready");
  }
  showSetup(message);
}

void factoryReset() {
  wakeScreen();
  const auto clear = [](const char* name) {
    Preferences preferences;
    return preferences.begin(name, false) && preferences.clear();
  };
  const bool googleCleared = clear("google");
  const bool wifiCleared = clear("minical");
  if (!(googleCleared && wifiCleared)) {
    showMessage("Reset incomplete. Hold to retry.");
    return;
  }
  WiFi.persistent(true);
  WiFi.disconnect(true, true);
  showMessage("Factory reset complete");
  Serial.println("MiniCal factory reset complete.");
  delay(500);
  ESP.restart();
}

void configurePortal() {
  portal.on("/", HTTP_GET, [] {
    String body(SetupPage);
    body.replace("%NONCE%", formToken);
    sendPage(200, body);
  });
  portal.on("/connect", HTTP_POST, [] {
    if (state == State::Testing) {
      sendPage(409, "<p>Already trying to connect. Check the calendar screen.</p>");
      return;
    }
    if (portal.arg("nonce") != formToken || !parseSettings(candidate)) {
      sendPage(400, "<p>Check the Wi-Fi name and password.</p><a href='/'>Try again</a>");
      return;
    }
    sendPage(200, "<p>Connecting. Check the calendar screen. Your phone may return to your home Wi-Fi.</p>");
    WiFi.mode(WIFI_AP_STA);
    join(candidate, State::Testing);
    showMessage("JOINING WI FI");
  });
  portal.onNotFound([] { sendPage(404, "<p><a href='/'>Open calendar setup</a></p>"); });
}

void connectCalendar() {
  if (portalActive) {
    portal.stop();
    WiFi.softAPdisconnect(true);
    portalActive = false;
  }
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  const String zone = googleTimezone();
  configTzTime(zone.c_str(), "time.google.com", "time1.google.com", "time2.google.com");
  state = State::Online;
  wakeScreen();
  ++feedGeneration;
  paging = false;
  nextRefresh = millis();
  synced = false;
  calendarStatus = "Connecting";
  showCalendar(true);
  Serial.println("Home Wi-Fi connected");
}

FeedResult fetchCalendar(FeedReply& reply) {
  switch (readGoogleAgenda(reply.request.afterStart, reply.request.afterId, incoming,
                           reply.count, reply.more, reply.offset)) {
    case GoogleResult::Ready: return FeedResult::Ready;
    case GoogleResult::AuthorizationRequired: return FeedResult::AuthorizationRequired;
    default: return FeedResult::Unavailable;
  }
}

void readFeed(void*) {
  for (;;) {
    FeedReply reply{};
    xQueueReceive(feedRequests, &reply.request, portMAX_DELAY);
    reply.result = fetchCalendar(reply);
    xQueueSend(feedReplies, &reply, portMAX_DELAY);
  }
}

bool beginFeed() {
  feedRequests = xQueueCreate(1, sizeof(FeedRequest));
  feedReplies = xQueueCreate(1, sizeof(FeedReply));
  if (feedRequests && feedReplies &&
      xTaskCreate(readFeed, "calendar-feed", 8192, nullptr, 1, nullptr) == pdPASS) return true;
  if (feedRequests) vQueueDelete(feedRequests);
  if (feedReplies) vQueueDelete(feedReplies);
  feedRequests = feedReplies = nullptr;
  return false;
}

void requestFeed(const AgendaEvent* after) {
  FeedRequest request{};
  request.generation = feedGeneration;
  if (after) {
    request.afterStart = after->start;
    request.afterId = after->id;
  }
  fetchBusy = xQueueSend(feedRequests, &request, 0) == pdTRUE;
}

void acceptHome(const FeedReply& reply) {
  if (reply.result == FeedResult::Ready) {
    memcpy(homeEvents, incoming, reply.count * sizeof(AgendaEvent));
    homeCount = reply.count;
    homeMore = reply.more;
    if (onHomePage) loadHome();
    synced = true;
    Serial.printf("Direct Google sync: %u events.\n", unsigned(reply.count));
} else if (reply.result != FeedResult::Ready) {
    synced = false;
  }
  if (!paging) {
    calendarStatus = synced ? "" : reply.result == FeedResult::AuthorizationRequired ? "USB Google setup" : "Google unavailable";
  }
  showCalendar(true);
  nextRefresh = millis() + (reply.result == FeedResult::Ready ? OnlineRefresh :
      reply.result == FeedResult::Loading ? 600 : RetryInterval);
}

void acceptPage(const FeedReply& reply) {
  if (reply.result == FeedResult::Loading) {
    nextPageAttempt = millis() + 600;
    return;
  }
  const bool advance = paging;
  paging = false;
  if (reply.result == FeedResult::Ready) {
    nextPageAttempt = millis();
    hasMore = reply.more;
    if (reply.count) {
      const size_t keep = min(eventCount, MaxEvents - reply.count);
      memmove(events, events + eventCount - keep, keep * sizeof(AgendaEvent));
      memcpy(events + keep, incoming, reply.count * sizeof(AgendaEvent));
      eventCount = keep + reply.count;
      onHomePage = false;
      if (advance) {
        tm local{};
        navigateAgenda(currentEvents(time(nullptr), local), selection, false);
        if (selection.outlined) outlineUntil = millis() + OutlineDuration;
      }
    }
  } else {
    nextPageAttempt = millis() + 5000;
  }
  if (advance) calendarStatus = reply.result == FeedResult::Ready ? "" : "Tap to retry";
  showCalendar(true);
}

void serviceFeed() {
  if (!feedRequests) return;
  FeedReply reply{};
  if (xQueueReceive(feedReplies, &reply, 0) == pdTRUE) {
    fetchBusy = false;
    if (reply.request.generation == feedGeneration) {
      if (reply.result == FeedResult::Ready) {
        localOffset = reply.offset;
        haveCalendarTime = true;
      }
      if (reply.request.afterId) acceptPage(reply);
      else acceptHome(reply);
    }
  }
  if (fetchBusy) return;
  const bool online = WiFi.status() == WL_CONNECTED;
  const time_t now = time(nullptr);
  const bool timeReady = now > 1735689600;
  const bool refresh = int32_t(millis() - nextRefresh) >= 0;
  if (!online || !timeReady) {
    if (refresh) {
      synced = false;
      calendarStatus = online ? "Getting time" : "Wi-Fi offline";
      nextRefresh = millis() + 3000;
      showCalendar(true);
    }
    return;
  }
  if (browsing && hasMore && eventCount && int32_t(millis() - nextPageAttempt) >= 0) {
    tm local{};
    const EventSequence sequence = currentEvents(now, local);
    const int selected = selectedPosition(sequence, selection);
    const size_t position = selected >= 0 ? size_t(selected) : 0;
    const size_t ahead = sequence.count ? sequence.count - position - 1 : 0;
    if (paging || ahead <= PrefetchAhead) {
      requestFeed(&events[eventCount - 1]);
      return;
    }
  }
  if (refresh && !paging) requestFeed(nullptr);
}
}  // namespace

void setup() {
  Serial.setRxBufferSize(4096);
  Serial.begin(115200);
  Serial.setTimeout(30);
  displayReady = beginDisplay();
  Serial.println(displayReady ? "Waveshare display initialized" : "Display needs OPI PSRAM");
  Serial.println(beginTouchInput() ? "Touch input ready on RXD" : "Touch input unavailable");
  Serial.println(beginFeed() ? "Calendar background worker ready" : "Calendar worker unavailable");
  motionReady = beginTapWake();
  Serial.println(motionReady ? "Enclosure tap sensor ready" : "Enclosure tap sensor unavailable");
  WiFi.persistent(false);
  configurePortal();
  Preferences store;
  store.begin("minical", true);
  const bool configured = store.getBytesLength("setup-v1") == sizeof(settings) &&
                          store.getBytes("setup-v1", &settings, sizeof(settings)) == sizeof(settings);
  store.end();
  if (configured && settings.ssid[0]) {
    WiFi.mode(WIFI_STA);
    join(settings, State::Connecting);
    showMessage("JOINING WI FI");
  } else {
    startSetup("USE YOUR PHONE TO CONNECT");
  }
}

void loop() {
  if (Serial.available()) {
    String command = Serial.readStringUntil('\n');
    command.trim();
    if (command.startsWith("google-grant ")) {
      const bool saved = saveGoogleGrant(command.substring(13));
      if (saved) {
        ++feedGeneration;
        nextRefresh = millis();
        const String zone = googleTimezone();
        setenv("TZ", zone.c_str(), 1);
        tzset();
      }
      Serial.println(saved ? "Google authorization stored." : "Google authorization rejected.");
      return;
    }
    if (command == "sync") nextRefresh = millis();
    if (command == "setup") startSetup("CHANGE WI FI");
    if (command == "tap") applyGesture(TouchGesture::Single);
    if (command == "double-tap") applyGesture(TouchGesture::Double);
    if (command == "hold") applyGesture(TouchGesture::Hold);
    if (command == "long-hold") applyGesture(TouchGesture::LongHold);
    if (command == "standby" && state == State::Online) sleepScreen();
    if (command == "wake" && state == State::Online) wakeScreen();
    if (command == "power") {
      Serial.printf("Screen: %s. Accelerometer: %s.\n", screenAwake ? "awake" : "standby",
                    motionReady ? "ready" : "unavailable");
    }
    if (command == "reset-view" && state == State::Online) goHome(false);
    if (command == "selection") {
      Serial.printf("Outline: %s. Home page: %s. Browsing: %s.\n",
                    selection.outlined ? "shown" : "hidden", onHomePage ? "yes" : "no",
                    browsing ? "yes" : "no");
    }
    if (command == "view") {
      tm local{};
      const EventSequence sequence = currentEvents(time(nullptr), local);
      const int selected = selectedPosition(sequence, selection);
      Serial.printf("Agenda: %s. Selected: %d. Eligible: %u. Visible: %u. Physical gestures: %u.\n",
                    selection.expanded ? "detail" : listView ? "list" : "cards",
                    selected + 1,
                    unsigned(sequence.count), visibleEvents, touchGestures);
    }
    if (command == "buffer") {
      Serial.printf("Buffered events: %u. More available: %s. Fetch active: %s.\n",
                    unsigned(eventCount), hasMore ? "yes" : "no", fetchBusy ? "yes" : "no");
    }
    if (command == "status") {
      Serial.printf("Display: %s. Setup portal: %s. Wi-Fi: %s. Feed: %s. Events: %u.\n",
                    displayReady ? "ready" : "unavailable", portalActive ? "open" : "closed",
                    WiFi.status() == WL_CONNECTED ? "connected" : "disconnected",
                    synced ? "synced" : "waiting", visibleEvents);
    }
    if (command == "google-status") {
      Serial.printf("Google status: %s. System clock: %s. Request: %s.\n",
                    *calendarStatus ? calendarStatus : "synced",
                    time(nullptr) > 1735689600 ? "ready" : "waiting",
                    fetchBusy ? "running" : "idle");
    }
  }
  TouchGesture gesture;
  while (readTouchGesture(gesture)) {
    if (gesture == TouchGesture::FactoryReset) {
      factoryReset();
      continue;
    }
    if (gesture != TouchGesture::Contact) ++touchGestures;
    applyPhysicalGesture(gesture);
  }
  if (portalActive) portal.handleClient();

  if (state == State::Connecting || state == State::Testing) {
    if (WiFi.status() == WL_CONNECTED) {
      if (state == State::Testing) {
        Preferences store;
        if (!store.begin("minical", false) ||
            store.putBytes("setup-v1", &candidate, sizeof(candidate)) != sizeof(candidate)) {
          store.end();
          startSetup("COULD NOT SAVE SETTINGS");
          return;
        }
        store.end();
        settings = candidate;
      }
      connectCalendar();
    } else if (millis() - connectionStarted >= JoinTimeout) {
      startSetup("WI FI FAILED. TRY AGAIN.");
    }
  } else if (state == State::Online) {
    serviceStandby();
    if (selection.outlined && int32_t(millis() - outlineUntil) >= 0) {
      selection.outlined = false;
      showCalendar(true);
    }
    serviceFeed();
    if (repaintPending || int32_t(millis() - nextClockCheck) >= 0) {
      showCalendar();
      nextClockCheck = millis() + 1000;
    }
  }
  delay(4);
}
