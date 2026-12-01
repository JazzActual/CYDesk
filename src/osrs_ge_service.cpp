#include "osrs_ge_service.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <stdlib.h>
#include <string.h>

#include "timekeeping.h"

namespace osrs {
namespace ge {
namespace {

// Wiki / WeirdGloop sit behind Cloudflare. ESP32 HTTPClient's addHeader()
// silently drops "User-Agent"; setUserAgent() is required. Cloudflare also
// challenges HTTP/1.0 requests — keep HTTP/1.1 and read via getString() so
// chunked replies decode correctly.
constexpr const char* UA = "CYDesk-OSRS/0.1 (contact: cydesk.local)";
constexpr const char* NVS_NAMESPACE = "cydesk";
constexpr const char* HISTORY_KEY = "osrsgeh";
constexpr uint32_t HTTP_TIMEOUT_MS = 12000;
constexpr uint32_t RETRY_MS = 60 * 1000;

Quote quotes[MAX_WATCH];
int quoteCount = 0;
String rawWatch;
bool listKnown = false;
String error;
uint32_t epoch = 0;
uint32_t lastAttempt = 0;
uint8_t refreshMin = 15;
bool soon = true;
bool fetchedOnce = false;
bool busy = false;
int wikiCursor = 0;
int seedCursor = 0;
bool seedSoon = true;
uint32_t lastSeedAttempt = 0;

// Per-item sparkline: one sample per local day (GitHub-style), plus an optional
// one-shot seed from the wiki 24h timeseries for the single-item hero.
struct Hist {
  uint32_t id = 0;
  uint32_t day[MAX_HISTORY] = {};
  int32_t price[MAX_HISTORY] = {};
  uint8_t count = 0;
  bool seeded = false;
};
Hist hist[MAX_WATCH];
bool historyLoaded = false;

void fail(const char* why) {
  Serial.printf("[osrs-ge] failed: %s\n", why);
  if (error == why) return;
  error = why;
  epoch++;
}

uint32_t refreshMs() {
  uint8_t m = refreshMin;
  if (m < 5) m = 5;
  if (m > 60) m = 60;
  return static_cast<uint32_t>(m) * 60u * 1000u;
}

uint32_t localDay() {
  struct tm now;
  if (!timekeeping::ready() || !timekeeping::localNow(now)) return 0;
  return (now.tm_year + 1900) * 10000u + (now.tm_mon + 1) * 100u + now.tm_mday;
}

void saveHistory() {
  // ver(1) + count(1) + for each: id(4) + n(1) + n*(day4+price4)
  uint8_t buf[512];
  size_t at = 0;
  buf[at++] = 1;
  buf[at++] = static_cast<uint8_t>(quoteCount);
  for (int i = 0; i < quoteCount; i++) {
    if (at + 5 + hist[i].count * 8 > sizeof(buf)) break;
    memcpy(buf + at, &hist[i].id, 4);
    at += 4;
    buf[at++] = hist[i].count;
    for (uint8_t p = 0; p < hist[i].count; p++) {
      memcpy(buf + at, &hist[i].day[p], 4);
      at += 4;
      memcpy(buf + at, &hist[i].price[p], 4);
      at += 4;
    }
  }
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, false);
  prefs.putBytes(HISTORY_KEY, buf, at);
  prefs.end();
}

void loadHistory() {
  if (historyLoaded) return;
  historyLoaded = true;
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, true);
  if (!prefs.isKey(HISTORY_KEY)) {
    prefs.end();
    return;
  }
  uint8_t buf[512];
  const size_t got = prefs.getBytes(HISTORY_KEY, buf, sizeof(buf));
  prefs.end();
  if (got < 2 || buf[0] != 1) return;
  size_t at = 1;
  const int n = buf[at++];
  if (n < 0 || n > MAX_WATCH) return;
  for (int i = 0; i < n && i < MAX_WATCH; i++) {
    if (at + 5 > got) return;
    uint32_t id = 0;
    memcpy(&id, buf + at, 4);
    at += 4;
    const uint8_t c = buf[at++];
    if (c > MAX_HISTORY || at + c * 8 > got) return;
    hist[i].id = id;
    hist[i].count = c;
    hist[i].seeded = c > 0;
    for (uint8_t p = 0; p < c; p++) {
      memcpy(&hist[i].day[p], buf + at, 4);
      at += 4;
      memcpy(&hist[i].price[p], buf + at, 4);
      at += 4;
    }
  }
}

void clearHist(int index) {
  hist[index] = Hist();
}

// Keep history when the same id moves slots; drop when the id changes.
void remapHistory(const WatchItem* items, int n) {
  Hist next[MAX_WATCH];
  for (int i = 0; i < n; i++) {
    next[i].id = items[i].id;
    for (int j = 0; j < MAX_WATCH; j++) {
      if (hist[j].id == items[i].id && hist[j].count) {
        next[i] = hist[j];
        break;
      }
    }
    next[i].id = items[i].id;
  }
  for (int i = 0; i < MAX_WATCH; i++) hist[i] = i < n ? next[i] : Hist();
}

void notePrice(int index, int32_t price) {
  if (index < 0 || index >= quoteCount || price <= 0) return;
  const uint32_t day = localDay();
  Hist& h = hist[index];
  h.id = quotes[index].id;
  if (day == 0) {
    // Clock not ready: still keep a rolling sample so the sparkline can start.
    if (h.count > 0 && h.price[h.count - 1] == price) return;
    if (h.count == MAX_HISTORY) {
      memmove(h.day, h.day + 1, (MAX_HISTORY - 1) * sizeof(uint32_t));
      memmove(h.price, h.price + 1, (MAX_HISTORY - 1) * sizeof(int32_t));
      h.count = MAX_HISTORY - 1;
    }
    h.day[h.count] = 0;
    h.price[h.count] = price;
    h.count++;
    saveHistory();
    epoch++;
    return;
  }
  if (h.count > 0 && h.day[h.count - 1] == day) {
    if (h.price[h.count - 1] == price) return;
    h.price[h.count - 1] = price;
    saveHistory();
    epoch++;
    return;
  }
  if (h.count == MAX_HISTORY) {
    memmove(h.day, h.day + 1, (MAX_HISTORY - 1) * sizeof(uint32_t));
    memmove(h.price, h.price + 1, (MAX_HISTORY - 1) * sizeof(int32_t));
    h.count = MAX_HISTORY - 1;
  }
  h.day[h.count] = day;
  h.price[h.count] = price;
  h.count++;
  saveHistory();
  epoch++;
  Serial.printf("[osrs-ge] history id %lu points %u\n", static_cast<unsigned long>(h.id), h.count);
}

void applyList(const Settings& settings) {
  loadHistory();
  refreshMin = settings.osrsGeMinutes;
  if (listKnown && settings.osrsWatch == rawWatch) return;
  listKnown = true;
  rawWatch = settings.osrsWatch;
  epoch++;

  WatchItem items[MAX_WATCH];
  const int n = normalizeWatchlist(settings.osrsWatch, items, MAX_WATCH);
  Quote next[MAX_WATCH];
  for (int i = 0; i < n; i++) {
    for (int j = 0; j < quoteCount; j++) {
      if (quotes[j].id == items[i].id) {
        next[i] = quotes[j];
        break;
      }
    }
    next[i].id = items[i].id;
    strncpy(next[i].name, items[i].name, MAX_NAME);
    next[i].name[MAX_NAME] = '\0';
  }
  for (int i = 0; i < n; i++) quotes[i] = next[i];
  quoteCount = n;
  remapHistory(items, n);
  error = "";
  soon = n > 0;
  seedSoon = n > 0;
  wikiCursor = 0;
  seedCursor = 0;
}

bool beginGet(HTTPClient& http, WiFiClientSecure& tls, const String& url) {
  tls.setInsecure();
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(tls, url)) return false;
  http.setUserAgent(UA);
  http.addHeader("Accept", "application/json");
  return true;
}

bool parseWeirdgloop(const String& body) {
  JsonDocument filter;
  for (int i = 0; i < quoteCount; i++) {
    const String key = String(static_cast<unsigned long>(quotes[i].id));
    filter[key]["price"] = true;
    filter[key]["high"] = true;
    filter[key]["low"] = true;
  }
  JsonDocument doc;
  const DeserializationError err =
      deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (err || !doc.is<JsonObject>()) {
    Serial.printf("[osrs-ge] weirdgloop parse %s\n", err.c_str());
    return false;
  }

  int got = 0;
  for (int i = 0; i < quoteCount; i++) {
    const String key = String(static_cast<unsigned long>(quotes[i].id));
    JsonObject obj = doc[key];
    if (obj.isNull()) continue;
    int64_t price = -1;
    int64_t high = -1;
    int64_t low = -1;
    if (!obj["price"].isNull()) price = obj["price"].as<int64_t>();
    if (!obj["high"].isNull()) high = obj["high"].as<int64_t>();
    if (!obj["low"].isNull()) low = obj["low"].as<int64_t>();
    if (low < 0 && price >= 0) low = price;
    if (high < 0 && price >= 0) high = price;
    if (low < 0 && high < 0) continue;
    if (quotes[i].ok && quotes[i].low >= 0) quotes[i].prevLow = quotes[i].low;
    quotes[i].low = low;
    quotes[i].high = high;
    quotes[i].ok = true;
    quotes[i].stale = false;
    got++;
  }
  return got > 0;
}

bool parseWikiOne(const String& body, int index) {
  const String key = String(static_cast<unsigned long>(quotes[index].id));
  JsonDocument filter;
  filter["data"][key]["high"] = true;
  filter["data"][key]["low"] = true;
  JsonDocument doc;
  const DeserializationError err =
      deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (err || !doc.is<JsonObject>()) {
    Serial.printf("[osrs-ge] wiki parse %s\n", err.c_str());
    return false;
  }
  JsonObject row = doc["data"][key];
  if (row.isNull()) return false;
  const int64_t high = row["high"].isNull() ? -1 : row["high"].as<int64_t>();
  const int64_t low = row["low"].isNull() ? -1 : row["low"].as<int64_t>();
  if (high < 0 && low < 0) return false;
  if (quotes[index].ok && quotes[index].low >= 0) quotes[index].prevLow = quotes[index].low;
  quotes[index].high = high;
  quotes[index].low = low;
  quotes[index].ok = true;
  quotes[index].stale = false;
  return true;
}

// Pull the last MAX_HISTORY avgLowPrice values without a full JsonDocument of
// 365 rows (body is ~40 KB; a light scan keeps the heap happy). One id only —
// callers must not stack seeds for 2–3 watchlist items in the same pass.
bool seedTimeseries(int index) {
  if (index < 0 || index >= quoteCount || !quotes[index].id) return false;
  Hist& h = hist[index];
  if (h.seeded && h.count >= 2) return true;
  if (ESP.getMaxAllocHeap() < 48 * 1024) return false;

  const String url = String("https://prices.runescape.wiki/api/v1/osrs/timeseries?timestep=24h&id=") +
                     String(static_cast<unsigned long>(quotes[index].id));
  Serial.printf("[osrs-ge] timeseries id %lu (heap %u)\n",
                static_cast<unsigned long>(quotes[index].id), ESP.getFreeHeap());

  WiFiClientSecure tls;
  HTTPClient http;
  if (!beginGet(http, tls, url)) return false;
  const int status = http.GET();
  if (status != 200) {
    Serial.printf("[osrs-ge] timeseries HTTP %d\n", status);
    http.end();
    return false;
  }
  const String body = http.getString();
  http.end();

  int32_t ring[MAX_HISTORY] = {};
  uint8_t n = 0;
  const char* p = body.c_str();
  while ((p = strstr(p, "\"avgLowPrice\":")) != nullptr) {
    p += 14;
    char* end = nullptr;
    const long long v = strtoll(p, &end, 10);
    if (end == p || v <= 0 || v > 2000000000LL) continue;
    if (n < MAX_HISTORY) {
      ring[n++] = static_cast<int32_t>(v);
    } else {
      memmove(ring, ring + 1, (MAX_HISTORY - 1) * sizeof(int32_t));
      ring[MAX_HISTORY - 1] = static_cast<int32_t>(v);
    }
  }
  if (n < 2) {
    Serial.printf("[osrs-ge] timeseries few points %u\n", n);
    return false;
  }

  h.id = quotes[index].id;
  h.count = n;
  h.seeded = true;
  // Synthetic increasing day stamps so notePrice can update "today".
  const uint32_t today = localDay();
  for (uint8_t i = 0; i < n; i++) {
    h.price[i] = ring[i];
    h.day[i] = today ? (today - (n - 1 - i)) : static_cast<uint32_t>(i + 1);
  }
  saveHistory();
  Serial.printf("[osrs-ge] timeseries seeded %u points\n", n);
  epoch++;
  return true;
}

bool fetchWeirdgloop() {
  String ids;
  for (int i = 0; i < quoteCount; i++) {
    if (i) ids += "%7C";
    ids += String(static_cast<unsigned long>(quotes[i].id));
  }
  const String url =
      String("https://api.weirdgloop.org/exchange/history/osrs/latest?id=") + ids;
  Serial.printf("[osrs-ge] weirdgloop %d ids (heap %u max %u)\n", quoteCount, ESP.getFreeHeap(),
                ESP.getMaxAllocHeap());

  WiFiClientSecure tls;
  HTTPClient http;
  if (!beginGet(http, tls, url)) {
    fail("Couldn't load GE prices");
    return false;
  }
  const int status = http.GET();
  if (status != 200) {
    Serial.printf("[osrs-ge] weirdgloop HTTP %d (%s)\n", status,
                  status < 0 ? http.errorToString(status).c_str() : "");
    http.end();
    return false;
  }
  const String body = http.getString();
  http.end();
  return parseWeirdgloop(body);
}

bool fetchWikiOne(int index) {
  const String url = String("https://prices.runescape.wiki/api/v2/osrs/latest?id=") +
                     String(static_cast<unsigned long>(quotes[index].id));
  Serial.printf("[osrs-ge] wiki id %lu (heap %u max %u)\n",
                static_cast<unsigned long>(quotes[index].id), ESP.getFreeHeap(),
                ESP.getMaxAllocHeap());

  WiFiClientSecure tls;
  HTTPClient http;
  if (!beginGet(http, tls, url)) return false;
  const int status = http.GET();
  if (status != 200) {
    Serial.printf("[osrs-ge] wiki HTTP %d (%s)\n", status,
                  status < 0 ? http.errorToString(status).c_str() : "");
    http.end();
    return false;
  }
  const String body = http.getString();
  http.end();
  return parseWikiOne(body, index);
}

void markStale() {
  for (int i = 0; i < quoteCount; i++) {
    if (quotes[i].ok) quotes[i].stale = true;
  }
}

void fetch(const Settings& settings) {
  (void)settings;
  if (ESP.getMaxAllocHeap() < 40 * 1024) {
    fail("Not enough memory");
    markStale();
    return;
  }

  bool any = false;
  if (quoteCount == 1) {
    any = fetchWikiOne(0);
  } else if (quoteCount >= 2) {
    any = fetchWeirdgloop();
    if (!any) {
      for (int n = 0; n < quoteCount; n++) {
        const int i = (wikiCursor + n) % quoteCount;
        if (fetchWikiOne(i)) {
          any = true;
          wikiCursor = (i + 1) % quoteCount;
          break;
        }
      }
      if (any) {
        for (int i = 0; i < quoteCount; i++) {
          if (!quotes[i].ok) fetchWikiOne(i);
        }
      }
    }
  }

  if (any) {
    error = "";
    epoch++;
    int okN = 0;
    for (int i = 0; i < quoteCount; i++) {
      if (!quotes[i].ok) continue;
      okN++;
      if (quotes[i].low > 0 && quotes[i].low <= 2000000000LL) {
        notePrice(i, static_cast<int32_t>(quotes[i].low));
      }
    }
    // Prices landed — allow sparkline seeds for any still-empty history slots.
    seedSoon = true;
    Serial.printf("[osrs-ge] ok: %d/%d prices\n", okN, quoteCount);
  } else {
    markStale();
    fail("Couldn't load GE prices");
  }
}

int nextUnseeded() {
  if (quoteCount <= 0) return -1;
  for (int step = 0; step < quoteCount; step++) {
    const int i = (seedCursor + step) % quoteCount;
    if (!quotes[i].ok || !quotes[i].id) continue;
    if (!(hist[i].seeded && hist[i].count >= 2)) return i;
  }
  return -1;
}

// At most one wiki timeseries body in flight — reuses the existing light scan.
// Returns true when a seed was attempted (caller may chain the next id soon).
bool seedPass() {
  const int i = nextUnseeded();
  if (i < 0) return false;
  if (ESP.getMaxAllocHeap() < 48 * 1024) {
    Serial.printf("[osrs-ge] seed wait heap %u\n", ESP.getMaxAllocHeap());
    return false;
  }
  seedCursor = (i + 1) % quoteCount;
  seedTimeseries(i);
  return true;
}

}  // namespace

void prepare(const Settings& settings) { applyList(settings); }

void update(const Settings& settings) {
  applyList(settings);
  if (!quoteCount || WiFi.status() != WL_CONNECTED || busy) return;

  // Sparkline seed is independent of the GE price poll minutes: one watchlist
  // id per pass so 2–3 items each get a chart without stacking ~40 KB bodies.
  if (nextUnseeded() >= 0) {
    const bool due = seedSoon || millis() - lastSeedAttempt >= RETRY_MS;
    if (due) {
      seedSoon = false;
      lastSeedAttempt = millis();
      busy = true;
      const bool attempted = seedPass();
      busy = false;
      // Chain the next id immediately only after an attempt; heap misses wait
      // for RETRY_MS so we do not spin the loop.
      if (attempted && nextUnseeded() >= 0) seedSoon = true;
    }
  }

  const uint32_t wait = error.length() ? RETRY_MS : refreshMs();
  if (!soon && fetchedOnce && millis() - lastAttempt < wait) return;

  soon = false;
  fetchedOnce = true;
  lastAttempt = millis();
  busy = true;
  fetch(settings);
  busy = false;
}

uint32_t generation() { return epoch; }
int count() { return quoteCount; }
const Quote& at(int index) { return quotes[index]; }
bool stale() {
  for (int i = 0; i < quoteCount; i++)
    if (quotes[i].stale) return true;
  return false;
}
bool loading() {
  if (!quoteCount || error.length()) return false;
  for (int i = 0; i < quoteCount; i++)
    if (!quotes[i].ok) return true;
  return false;
}
const String& lastError() { return error; }

int historyCount(int index) {
  if (index < 0 || index >= quoteCount) return 0;
  return hist[index].count;
}

int32_t historyPrice(int index, int point) {
  if (index < 0 || index >= quoteCount || point < 0 || point >= hist[index].count) return 0;
  return hist[index].price[point];
}

}  // namespace ge
}  // namespace osrs
