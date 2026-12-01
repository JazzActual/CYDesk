#include "osrs_ge_service.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <string.h>

namespace osrs {
namespace ge {
namespace {

constexpr const char* UA = "CYDesk-OSRS/0.1 (contact: cydesk.local)";
constexpr uint32_t HTTP_TIMEOUT_MS = 8000;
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

void applyList(const Settings& settings) {
  refreshMin = settings.osrsGeMinutes;
  if (listKnown && settings.osrsWatch == rawWatch) return;
  listKnown = true;
  rawWatch = settings.osrsWatch;
  epoch++;

  WatchItem items[MAX_WATCH];
  const int n = normalizeWatchlist(settings.osrsWatch, items, MAX_WATCH);
  Quote next[MAX_WATCH];
  for (int i = 0; i < n; i++) {
    // Keep last prices when the same id stays on the list.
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
  error = "";
  soon = n > 0;
  wikiCursor = 0;
}

bool beginGet(HTTPClient& http, WiFiClientSecure& tls, const String& url) {
  tls.setInsecure();
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.useHTTP10(true);
  if (!http.begin(tls, url)) return false;
  http.addHeader("User-Agent", UA);
  http.addHeader("Accept", "application/json");
  return true;
}

bool parseWeirdgloop(Stream& stream) {
  JsonDocument filter;
  for (int i = 0; i < quoteCount; i++) {
    const String key = String(static_cast<unsigned long>(quotes[i].id));
    filter[key]["price"] = true;
    filter[key]["high"] = true;
    filter[key]["low"] = true;
  }
  JsonDocument doc;
  const DeserializationError err =
      deserializeJson(doc, stream, DeserializationOption::Filter(filter));
  if (err || !doc.is<JsonObject>()) return false;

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

bool parseWikiOne(Stream& stream, int index) {
  const String key = String(static_cast<unsigned long>(quotes[index].id));
  JsonDocument filter;
  filter["data"][key]["high"] = true;
  filter["data"][key]["low"] = true;
  JsonDocument doc;
  const DeserializationError err =
      deserializeJson(doc, stream, DeserializationOption::Filter(filter));
  if (err || !doc.is<JsonObject>()) return false;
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

bool fetchWeirdgloop() {
  String ids;
  for (int i = 0; i < quoteCount; i++) {
    if (i) ids += '|';
    ids += String(static_cast<unsigned long>(quotes[i].id));
  }
  const String url =
      String("https://api.weirdgloop.org/exchange/history/osrs/latest?id=") + ids;
  Serial.printf("[osrs-ge] weirdgloop %d ids (heap %u)\n", quoteCount, ESP.getFreeHeap());

  WiFiClientSecure tls;
  HTTPClient http;
  if (!beginGet(http, tls, url)) {
    fail("Couldn't load GE prices");
    return false;
  }
  const int status = http.GET();
  if (status != 200) {
    Serial.printf("[osrs-ge] weirdgloop HTTP %d\n", status);
    http.end();
    return false;
  }
  const bool ok = parseWeirdgloop(http.getStream());
  http.end();
  return ok;
}

bool fetchWikiOne(int index) {
  const String url = String("https://prices.runescape.wiki/api/v2/osrs/latest?id=") +
                     String(static_cast<unsigned long>(quotes[index].id));
  Serial.printf("[osrs-ge] wiki id %lu (heap %u)\n",
                static_cast<unsigned long>(quotes[index].id), ESP.getFreeHeap());

  WiFiClientSecure tls;
  HTTPClient http;
  if (!beginGet(http, tls, url)) return false;
  const int status = http.GET();
  if (status != 200) {
    Serial.printf("[osrs-ge] wiki HTTP %d\n", status);
    http.end();
    return false;
  }
  const bool ok = parseWikiOne(http.getStream(), index);
  http.end();
  return ok;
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
  if (quoteCount >= 2) {
    any = fetchWeirdgloop();
  }
  if (!any && quoteCount == 1) {
    any = fetchWikiOne(0);
  }
  if (!any) {
    // Round-robin wiki singles (also covers WeirdGloop failure for multi).
    for (int n = 0; n < quoteCount; n++) {
      const int i = (wikiCursor + n) % quoteCount;
      if (fetchWikiOne(i)) {
        any = true;
        wikiCursor = (i + 1) % quoteCount;
        break;
      }
    }
  }

  if (any) {
    error = "";
    epoch++;
    int okN = 0;
    for (int i = 0; i < quoteCount; i++)
      if (quotes[i].ok) okN++;
    Serial.printf("[osrs-ge] ok: %d/%d prices\n", okN, quoteCount);
  } else {
    markStale();
    fail("Couldn't load GE prices");
  }
}

}  // namespace

void prepare(const Settings& settings) { applyList(settings); }

void update(const Settings& settings) {
  applyList(settings);
  if (!quoteCount || WiFi.status() != WL_CONNECTED || busy) return;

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

}  // namespace ge
}  // namespace osrs
