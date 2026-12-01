#include "osrs_icon_fetch.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <PNGdec.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <stdlib.h>
#include <string.h>

namespace osrs {
namespace icons {
namespace {

// Same UA story as GE / hiscores: setUserAgent required; HTTP/1.1 + getString
// for Cloudflare chunked replies.
constexpr const char* UA = "CYDesk-OSRS/0.1 (contact: cydesk.local)";
constexpr const char* NVS_NAMESPACE = "cydesk";
constexpr const char* NVS_KEY = "osrsbic";
constexpr uint32_t HTTP_TIMEOUT_MS = 12000;
constexpr uint32_t RETRY_MS = 60 * 1000;
constexpr int PIX = BOSS_ICON_SIZE * BOSS_ICON_SIZE;
// Navy desk background (matches tools/bake_osrs_icons.py BG).
constexpr uint16_t kNavy565 = 0x0883;
constexpr uint32_t kNavyArgb = 0xFF0A1018u;
// Decode source capped so the PNG work buffer stays small.
constexpr int kMaxSrc = 64;

struct Slot {
  char key[48] = {};
  uint16_t pixels[PIX] = {};
  bool ready = false;
  bool failed = false;
};

Slot slots[MAX_BOSSES];
int slotCount = 0;
String wantedRaw;
bool listKnown = false;
bool soon = true;
bool busy = false;
bool fetchedOnce = false;
uint32_t epoch = 0;
uint32_t lastAttempt = 0;
int fetchCursor = 0;
bool nvsLoaded = false;

// Hiscores activity (or substring) → wiki File title. Strings only — no pixels.
struct BossFile {
  const char* key;
  const char* file;  // "File:...."
};

constexpr BossFile kBossFiles[] = {
    {"Zulrah", "File:Zulrah icon.png"},
    {"Vorkath", "File:Vorkath icon.png"},
    {"Callisto", "File:Callisto icon.png"},
    {"Vet'ion", "File:Vet'ion icon.png"},
    {"Vetion", "File:Vet'ion icon.png"},
    {"General Graardor", "File:General Graardor icon.png"},
    {"Kree'arra", "File:Kree'arra icon.png"},
    {"Commander Zilyana", "File:Commander Zilyana icon.png"},
    {"K'ril Tsutsaroth", "File:K'ril Tsutsaroth icon.png"},
    {"Chaos Elemental", "File:Chaos Elemental icon.png"},
    {"King Black Dragon", "File:King Black Dragon icon.png"},
    {"Abyssal Sire", "File:Abyssal Sire icon.png"},
    {"Cerberus", "File:Cerberus icon.png"},
    {"Theatre of Blood", "File:Verzik Vitur icon.png"},
    {"Chambers of Xeric", "File:Great Olm icon.png"},
    {"Tombs of Amascut", "File:Tumeken's Warden icon.png"},
    {"The Nightmare", "File:The Nightmare icon.png"},
    {"Phosani's Nightmare", "File:Phosani's Nightmare icon.png"},
    {"Nex", "File:Nex icon.png"},
    {"Duke Sucellus", "File:Duke Sucellus icon.png"},
    {"The Leviathan", "File:The Leviathan icon.png"},
    {"The Whisperer", "File:The Whisperer icon.png"},
    {"Vardorvis", "File:Vardorvis icon.png"},
};

const char* fileTitleFor(const char* activity) {
  if (!activity || !activity[0]) return nullptr;
  for (size_t i = 0; i < sizeof(kBossFiles) / sizeof(kBossFiles[0]); i++) {
    if (strcasecmp(activity, kBossFiles[i].key) == 0) return kBossFiles[i].file;
    if (strncasecmp(activity, kBossFiles[i].key, strlen(kBossFiles[i].key)) == 0) {
      return kBossFiles[i].file;
    }
  }
  return nullptr;
}

void bump() { epoch++; }

bool beginGet(HTTPClient& http, WiFiClientSecure& tls, const String& url, const char* accept) {
  tls.setInsecure();
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(tls, url)) return false;
  http.setUserAgent(UA);
  if (accept && accept[0]) http.addHeader("Accept", accept);
  return true;
}

String urlEncode(const String& s) {
  String out;
  out.reserve(s.length() * 3);
  for (unsigned i = 0; i < s.length(); i++) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
        c == '_' || c == '.' || c == ':' || c == ' ') {
      // MediaWiki titles keep spaces as %20; ':' stays for File:
      if (c == ' ')
        out += "%20";
      else
        out += static_cast<char>(c);
    } else if (c == '\'') {
      out += "%27";
    } else {
      char buf[4];
      snprintf(buf, sizeof(buf), "%%%02X", c);
      out += buf;
    }
  }
  return out;
}

String wikiImageUrl(const char* fileTitle) {
  if (!fileTitle || !fileTitle[0]) return String();
  // Ask for a 32 px thumb so decode stays under kMaxSrc (no full monster art).
  const String url = String("https://oldschool.runescape.wiki/api.php?action=query&titles=") +
                     urlEncode(fileTitle) +
                     "&prop=imageinfo&iiprop=url&iiurlwidth=32&format=json";

  WiFiClientSecure tls;
  HTTPClient http;
  if (!beginGet(http, tls, url, "application/json")) return String();
  const int status = http.GET();
  if (status != 200) {
    Serial.printf("[osrs-icons] wiki api HTTP %d\n", status);
    http.end();
    return String();
  }
  const String body = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, body) || !doc["query"]["pages"].is<JsonObject>()) {
    Serial.println("[osrs-icons] wiki api unreadable");
    return String();
  }
  JsonObject pages = doc["query"]["pages"].as<JsonObject>();
  for (JsonPair kv : pages) {
    JsonObject info = kv.value()["imageinfo"][0];
    if (info.isNull()) continue;
    const char* thumb = info["thumburl"] | "";
    if (thumb[0]) return String(thumb);
    const char* full = info["url"] | "";
    if (full[0]) return String(full);
  }
  return String();
}

struct PngSink {
  uint16_t* src = nullptr;
  int srcW = 0;
  int srcH = 0;
  int capW = 0;
  int capH = 0;
  bool ok = false;
};

PngSink gPng;
PNG gPngDec;

int pngDraw(PNGDRAW* pDraw) {
  if (!gPng.src || pDraw->y < 0 || pDraw->y >= gPng.capH) return 0;
  if (pDraw->iWidth > gPng.capW) return 0;
  uint16_t line[kMaxSrc];
  gPngDec.getLineAsRGB565(pDraw, line, PNG_RGB565_LITTLE_ENDIAN, kNavyArgb);
  memcpy(gPng.src + pDraw->y * gPng.capW, line, static_cast<size_t>(pDraw->iWidth) * 2);
  // Clear unused right edge so scale samples navy.
  for (int x = pDraw->iWidth; x < gPng.capW; x++) {
    gPng.src[pDraw->y * gPng.capW + x] = kNavy565;
  }
  return 1;
}

void scaleInto(const uint16_t* src, int sw, int sh, uint16_t* dest) {
  for (int dy = 0; dy < BOSS_ICON_SIZE; dy++) {
    const int sy = (dy * sh) / BOSS_ICON_SIZE;
    for (int dx = 0; dx < BOSS_ICON_SIZE; dx++) {
      const int sx = (dx * sw) / BOSS_ICON_SIZE;
      dest[dy * BOSS_ICON_SIZE + dx] = src[sy * sw + sx];
    }
  }
}

bool decodePngToSlot(const uint8_t* data, int len, Slot& slot) {
  if (!data || len < 32) return false;
  if (ESP.getMaxAllocHeap() < 52 * 1024) {
    Serial.printf("[osrs-icons] skip decode heap %u\n", ESP.getMaxAllocHeap());
    return false;
  }

  gPng = PngSink();
  const int rcOpen = gPngDec.openRAM(const_cast<uint8_t*>(data), len, pngDraw);
  if (rcOpen != PNG_SUCCESS) {
    Serial.printf("[osrs-icons] png open %d\n", rcOpen);
    return false;
  }
  const int w = gPngDec.getWidth();
  const int h = gPngDec.getHeight();
  if (w <= 0 || h <= 0 || w > kMaxSrc || h > kMaxSrc) {
    Serial.printf("[osrs-icons] png size %dx%d unsupported\n", w, h);
    gPngDec.close();
    return false;
  }

  uint16_t* src = static_cast<uint16_t*>(malloc(static_cast<size_t>(w) * h * 2));
  if (!src) {
    gPngDec.close();
    return false;
  }
  for (int i = 0; i < w * h; i++) src[i] = kNavy565;
  gPng.src = src;
  gPng.srcW = w;
  gPng.srcH = h;
  gPng.capW = w;
  gPng.capH = h;

  const int rc = gPngDec.decode(nullptr, 0);
  gPngDec.close();
  gPng.src = nullptr;
  if (rc != PNG_SUCCESS) {
    Serial.printf("[osrs-icons] png decode %d\n", rc);
    free(src);
    return false;
  }

  scaleInto(src, w, h, slot.pixels);
  free(src);
  slot.ready = true;
  slot.failed = false;
  return true;
}

bool downloadPng(const String& imageUrl, Slot& slot) {
  if (!imageUrl.length()) return false;
  WiFiClientSecure tls;
  HTTPClient http;
  if (!beginGet(http, tls, imageUrl, "image/png,image/*;q=0.8,*/*;q=0.5")) return false;
  const int status = http.GET();
  if (status != 200) {
    Serial.printf("[osrs-icons] png HTTP %d\n", status);
    http.end();
    return false;
  }
  const int cl = http.getSize();
  if (cl > 200000) {
    Serial.printf("[osrs-icons] png too large %d\n", cl);
    http.end();
    return false;
  }
  // getString() reassembles chunked CDN replies (same as GE / hiscores).
  const String body = http.getString();
  http.end();
  Serial.printf("[osrs-icons] png %u bytes for %s\n", body.length(), slot.key);
  if (body.length() < 32 || body.length() > 200000) return false;
  return decodePngToSlot(reinterpret_cast<const uint8_t*>(body.c_str()), body.length(), slot);
}

String synthesizeFileTitle(const char* activity) {
  // Fallback: File:{Activity} icon.png
  return String("File:") + activity + " icon.png";
}

bool fetchOne(Slot& slot) {
  if (!slot.key[0] || slot.ready) return false;
  Serial.printf("[osrs-icons] fetch boss '%s' (heap %u max %u)\n", slot.key, ESP.getFreeHeap(),
                ESP.getMaxAllocHeap());
  const char* mapped = fileTitleFor(slot.key);
  const String title = mapped ? String(mapped) : synthesizeFileTitle(slot.key);
  const String imageUrl = wikiImageUrl(title.c_str());
  if (!imageUrl.length()) {
    Serial.printf("[osrs-icons] no url for %s (%s)\n", slot.key, title.c_str());
    slot.failed = true;
    return false;
  }
  if (!downloadPng(imageUrl, slot)) {
    slot.failed = true;
    return false;
  }
  Serial.printf("[osrs-icons] ready %s\n", slot.key);
  bump();
  return true;
}

void saveNvs() {
  // ver(1) + n(1) + for each ready: keyLen(1)+key + PIX*2 pixels
  uint8_t buf[8 + MAX_BOSSES * (1 + 47 + PIX * 2)];
  size_t at = 0;
  buf[at++] = 1;
  buf[at++] = 0;  // filled below
  uint8_t written = 0;
  for (int i = 0; i < slotCount; i++) {
    if (!slots[i].ready) continue;
    const size_t klen = strnlen(slots[i].key, sizeof(slots[i].key) - 1);
    if (klen == 0 || at + 1 + klen + PIX * 2 > sizeof(buf)) break;
    buf[at++] = static_cast<uint8_t>(klen);
    memcpy(buf + at, slots[i].key, klen);
    at += klen;
    memcpy(buf + at, slots[i].pixels, PIX * 2);
    at += PIX * 2;
    written++;
  }
  buf[1] = written;

  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, false);
  prefs.putBytes(NVS_KEY, buf, at);
  prefs.end();
}

void loadNvs() {
  if (nvsLoaded) return;
  nvsLoaded = true;
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, true);
  if (!prefs.isKey(NVS_KEY)) {
    prefs.end();
    return;
  }
  uint8_t buf[8 + MAX_BOSSES * (1 + 47 + PIX * 2)];
  const size_t got = prefs.getBytes(NVS_KEY, buf, sizeof(buf));
  prefs.end();
  if (got < 2 || buf[0] != 1) return;
  size_t at = 2;
  const int n = buf[1];
  for (int i = 0; i < n && i < MAX_BOSSES; i++) {
    if (at + 1 > got) return;
    const uint8_t klen = buf[at++];
    if (klen == 0 || klen > 47 || at + klen + PIX * 2 > got) return;
    // Stash into a temporary; applyList remaps by key.
    // Keep in slots temporarily using key match later — store in side buffer via slots if empty.
    char key[48] = {};
    memcpy(key, buf + at, klen);
    at += klen;
    // Find or create: during load before apply, put into sequential slots.
    strncpy(slots[i].key, key, sizeof(slots[i].key) - 1);
    memcpy(slots[i].pixels, buf + at, PIX * 2);
    at += PIX * 2;
    slots[i].ready = true;
    slots[i].failed = false;
    slotCount = i + 1;
  }
  Serial.printf("[osrs-icons] nvs loaded %d boss sprites\n", slotCount);
}

void applyList(const Settings& settings) {
  loadNvs();
  if (listKnown && settings.osrsBosses == wantedRaw) return;
  listKnown = true;
  const bool changed = wantedRaw != settings.osrsBosses;
  wantedRaw = settings.osrsBosses;

  BossItem bosses[MAX_BOSSES];
  const int n = normalizeBosses(settings.osrsBosses, bosses, MAX_BOSSES);

  Slot next[MAX_BOSSES];
  for (int i = 0; i < n; i++) {
    strncpy(next[i].key, bosses[i].activity, sizeof(next[i].key) - 1);
    for (int j = 0; j < slotCount; j++) {
      if (slots[j].ready && strcasecmp(slots[j].key, next[i].key) == 0) {
        next[i] = slots[j];
        break;
      }
    }
    strncpy(next[i].key, bosses[i].activity, sizeof(next[i].key) - 1);
  }
  for (int i = 0; i < MAX_BOSSES; i++) slots[i] = i < n ? next[i] : Slot();
  slotCount = n;
  fetchCursor = 0;
  if (changed) {
    soon = n > 0;
    bump();
  }
}

int nextMissing() {
  if (slotCount <= 0) return -1;
  for (int step = 0; step < slotCount; step++) {
    const int i = (fetchCursor + step) % slotCount;
    if (!slots[i].ready && !slots[i].failed && slots[i].key[0]) return i;
  }
  return -1;
}

void fetchPass() {
  const int i = nextMissing();
  if (i < 0) return;
  fetchCursor = (i + 1) % slotCount;
  const bool ok = fetchOne(slots[i]);
  if (ok) saveNvs();
}

}  // namespace

void prepareBosses(const Settings& settings) { applyList(settings); }

void updateBosses(const Settings& settings) {
  applyList(settings);
  if (!slotCount || WiFi.status() != WL_CONNECTED || busy) return;
  if (nextMissing() < 0) return;

  const uint32_t wait = RETRY_MS;
  if (!soon && fetchedOnce && millis() - lastAttempt < wait) return;

  // Need headroom for PNGdec (~48 KB) + PNG body.
  if (ESP.getMaxAllocHeap() < 52 * 1024) {
    Serial.printf("[osrs-icons] wait heap %u\n", ESP.getMaxAllocHeap());
    return;
  }

  // After the retry window, clear failed so a transient wiki/CDN miss can recover.
  if (!soon) {
    for (int i = 0; i < slotCount; i++) {
      if (!slots[i].ready) slots[i].failed = false;
    }
  }

  soon = false;
  fetchedOnce = true;
  lastAttempt = millis();
  busy = true;
  fetchPass();
  busy = false;
  // If more bosses still missing, pull again next loop without the retry wait.
  if (nextMissing() >= 0) soon = true;
}

uint32_t bossGeneration() { return epoch; }

Sprite bossCached(const char* activityOrLabel) {
  if (!activityOrLabel || !activityOrLabel[0]) return Sprite{nullptr, 0, 0};
  for (int i = 0; i < slotCount; i++) {
    if (!slots[i].ready) continue;
    if (strcasecmp(activityOrLabel, slots[i].key) == 0) {
      return Sprite{slots[i].pixels, BOSS_ICON_SIZE, BOSS_ICON_SIZE};
    }
    if (strncasecmp(activityOrLabel, slots[i].key, strlen(slots[i].key)) == 0) {
      return Sprite{slots[i].pixels, BOSS_ICON_SIZE, BOSS_ICON_SIZE};
    }
  }
  return Sprite{nullptr, 0, 0};
}

bool bossesLoading() {
  return nextMissing() >= 0;
}

}  // namespace icons
}  // namespace osrs
