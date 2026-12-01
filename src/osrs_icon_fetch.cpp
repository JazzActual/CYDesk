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

// Same UA story as GE / hiscores: setUserAgent required; HTTP/1.1.
// Icon PNGs are streamed into a small capped heap buffer — never getString()
// a full image (that OOM'd 2.8" boards after on-demand GE icons landed).
constexpr const char* UA = "CYDesk-OSRS/0.1 (contact: cydesk.local)";
constexpr const char* NVS_NAMESPACE = "cydesk";
constexpr const char* NVS_BOSS_KEY = "osrsbic";
constexpr const char* NVS_ITEM_KEY = "osrsic";
constexpr uint32_t HTTP_TIMEOUT_MS = 12000;
constexpr uint32_t RETRY_MS = 60 * 1000;
constexpr int BOSS_PIX = BOSS_ICON_SIZE * BOSS_ICON_SIZE;
constexpr int ITEM_PIX = ITEM_ICON_SIZE * ITEM_ICON_SIZE;
// Navy desk background (matches tools/bake_osrs_icons.py BG).
constexpr uint16_t kNavy565 = 0x0883;
constexpr uint32_t kNavyArgb = 0xFF0A1018u;
// Magenta chroma for GE inventory holes (matches osrs_icons::kChroma / bake).
constexpr uint16_t kChroma565 = 0xF81F;
constexpr uint32_t kChromaArgb = 0xFFFF00FFu;
// Decode scratch capped (boss wiki thumbs are 32 px; inventory art is small).
// Kept modest so the RGB565 work buffer stays a few KB — not 64×64.
constexpr int kMaxSrc = 48;
// Inventory / wiki icon PNGs are tiny; hard-cap so a fat reply cannot OOM.
constexpr int kMaxPngBytes = 16 * 1024;
// Headroom for PNGdec inflate + kMaxSrc RGB565 scratch (not the PNG body).
constexpr uint32_t kDecodeHeapMin = 28 * 1024;
constexpr uint8_t kItemNvsVer = 2;  // 16×16 slots (v1 was 24×24)

struct BossSlot {
  char key[48] = {};
  uint16_t pixels[BOSS_PIX] = {};
  bool ready = false;
  bool failed = false;
};

struct ItemSlot {
  uint32_t id = 0;
  uint16_t pixels[ITEM_PIX] = {};
  bool ready = false;
  bool failed = false;
};

BossSlot bossSlots[MAX_BOSSES];
int bossSlotCount = 0;
String wantedBosses;
bool bossListKnown = false;
bool bossSoon = true;
bool bossBusy = false;
bool bossFetchedOnce = false;
uint32_t bossEpoch = 0;
uint32_t bossLastAttempt = 0;
int bossFetchCursor = 0;
bool bossNvsLoaded = false;

ItemSlot itemSlots[MAX_WATCH];
int itemSlotCount = 0;
String wantedItems;
bool itemListKnown = false;
bool itemSoon = true;
bool itemBusy = false;
bool itemFetchedOnce = false;
uint32_t itemEpoch = 0;
uint32_t itemLastAttempt = 0;
int itemFetchCursor = 0;
bool itemNvsLoaded = false;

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

void bumpBoss() { bossEpoch++; }
void bumpItem() { itemEpoch++; }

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
  uint16_t fill = kNavy565;
  bool ok = false;
};

PngSink gPng;
PNG gPngDec;

int pngDraw(PNGDRAW* pDraw) {
  if (!gPng.src || pDraw->y < 0 || pDraw->y >= gPng.capH) return 0;
  if (pDraw->iWidth > gPng.capW) return 0;
  uint16_t line[kMaxSrc];
  const uint32_t bg =
      gPng.fill == kChroma565 ? kChromaArgb : kNavyArgb;
  gPngDec.getLineAsRGB565(pDraw, line, PNG_RGB565_LITTLE_ENDIAN, bg);
  memcpy(gPng.src + pDraw->y * gPng.capW, line, static_cast<size_t>(pDraw->iWidth) * 2);
  // Clear unused right edge so scale samples the fill color.
  for (int x = pDraw->iWidth; x < gPng.capW; x++) {
    gPng.src[pDraw->y * gPng.capW + x] = gPng.fill;
  }
  return 1;
}

void scaleInto(const uint16_t* src, int sw, int sh, uint16_t* dest, int size) {
  for (int dy = 0; dy < size; dy++) {
    const int sy = (dy * sh) / size;
    for (int dx = 0; dx < size; dx++) {
      const int sx = (dx * sw) / size;
      dest[dy * size + dx] = src[sy * sw + sx];
    }
  }
}

void punchItemHoles(uint16_t* pixels, int count) {
  // Match tools/bake_osrs_icons.py is_inventory_hole on RGB565 samples.
  for (int i = 0; i < count; i++) {
    const uint16_t c = pixels[i];
    if (c == kChroma565) continue;
    const int r = (c >> 11) & 0x1F;
    const int g = (c >> 5) & 0x3F;
    const int b = c & 0x1F;
    // Classic magenta key (high R/B, low G).
    if (r >= 24 && b >= 24 && g <= 5) {
      pixels[i] = kChroma565;
      continue;
    }
    // Near-black inventory leftover.
    if (r <= 1 && g <= 2 && b <= 1) {
      pixels[i] = kChroma565;
    }
  }
}

bool decodePng(const uint8_t* data, int len, uint16_t* dest, int destSize, bool punchBg) {
  if (!data || len < 32 || !dest || destSize <= 0) return false;
  if (ESP.getMaxAllocHeap() < kDecodeHeapMin) {
    Serial.printf("[osrs-icons] skip decode heap %u\n", ESP.getMaxAllocHeap());
    return false;
  }

  gPng = PngSink();
  gPng.fill = punchBg ? kChroma565 : kNavy565;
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
  for (int i = 0; i < w * h; i++) src[i] = gPng.fill;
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

  scaleInto(src, w, h, dest, destSize);
  free(src);
  src = nullptr;
  if (punchBg) punchItemHoles(dest, destSize * destSize);
  return true;
}

// Stream into a capped heap buffer. Never keep a String of the PNG body.
bool readPngBody(HTTPClient& http, uint8_t* buf, int cap, int& outLen) {
  outLen = 0;
  if (!buf || cap < 32) return false;
  const int cl = http.getSize();
  if (cl > cap) {
    Serial.printf("[osrs-icons] png Content-Length %d > %d\n", cl, cap);
    return false;
  }
  WiFiClient* stream = http.getStreamPtr();
  if (!stream) return false;

  const uint32_t start = millis();
  while (outLen < cap && millis() - start < HTTP_TIMEOUT_MS) {
    if (!http.connected() && !stream->available()) break;
    const int avail = stream->available();
    if (avail <= 0) {
      delay(1);
      continue;
    }
    const int want = cap - outLen;
    const int n = stream->readBytes(buf + outLen, want < avail ? want : avail);
    if (n <= 0) break;
    outLen += n;
    if (cl > 0 && outLen >= cl) break;
  }
  if (cl > 0 && outLen < cl) {
    Serial.printf("[osrs-icons] png short %d/%d\n", outLen, cl);
    outLen = 0;
    return false;
  }
  if (cl < 0 && outLen >= cap && stream->available() > 0) {
    // Unknown length and more bytes waiting — would truncate.
    Serial.printf("[osrs-icons] png truncated at %d\n", cap);
    outLen = 0;
    return false;
  }
  return outLen >= 32;
}

bool downloadPng(const String& imageUrl, uint16_t* dest, int destSize, bool punchBg,
                 const char* label) {
  if (!imageUrl.length()) return false;
  if (ESP.getMaxAllocHeap() < static_cast<uint32_t>(kMaxPngBytes) + kDecodeHeapMin) {
    Serial.printf("[osrs-icons] skip download heap %u\n", ESP.getMaxAllocHeap());
    return false;
  }

  uint8_t* body = static_cast<uint8_t*>(malloc(kMaxPngBytes));
  if (!body) return false;

  WiFiClientSecure tls;
  HTTPClient http;
  bool ok = false;
  do {
    if (!beginGet(http, tls, imageUrl, "image/png,image/*;q=0.8,*/*;q=0.5")) break;
    const int status = http.GET();
    if (status != 200) {
      Serial.printf("[osrs-icons] png HTTP %d\n", status);
      break;
    }
    int len = 0;
    if (!readPngBody(http, body, kMaxPngBytes, len)) break;
    http.end();
    Serial.printf("[osrs-icons] png %d bytes for %s\n", len, label ? label : "?");
    ok = decodePng(body, len, dest, destSize, punchBg);
    // Drop the compressed body as soon as pixels are in the slot.
    free(body);
    body = nullptr;
    return ok;
  } while (false);

  http.end();
  free(body);
  return false;
}

String synthesizeFileTitle(const char* activity) {
  // Fallback: File:{Activity} icon.png
  return String("File:") + activity + " icon.png";
}

bool fetchBossOne(BossSlot& slot) {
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
  if (!downloadPng(imageUrl, slot.pixels, BOSS_ICON_SIZE, false, slot.key)) {
    slot.failed = true;
    return false;
  }
  slot.ready = true;
  slot.failed = false;
  Serial.printf("[osrs-icons] ready boss %s\n", slot.key);
  bumpBoss();
  return true;
}

bool fetchItemOne(ItemSlot& slot) {
  if (!slot.id || slot.ready) return false;
  char label[16];
  snprintf(label, sizeof(label), "%lu", static_cast<unsigned long>(slot.id));
  Serial.printf("[osrs-icons] fetch item %s (heap %u max %u)\n", label, ESP.getFreeHeap(),
                ESP.getMaxAllocHeap());
  // Prefer WeirdGloop static inventory sprites (PNG). Jagex obj_sprite is GIF —
  // no GIF decoder on device, so that host-side bake fallback stays host-only.
  const String url =
      String("https://chisel.weirdgloop.org/static/img/osrs-sprite/") + label + ".png";
  if (!downloadPng(url, slot.pixels, ITEM_ICON_SIZE, true, label)) {
    slot.failed = true;
    return false;
  }
  slot.ready = true;
  slot.failed = false;
  Serial.printf("[osrs-icons] ready item %s\n", label);
  bumpItem();
  return true;
}

void saveBossNvs() {
  // ver(1) + n(1) + for each ready: keyLen(1)+key + BOSS_PIX*2 pixels
  const size_t cap = 8 + MAX_BOSSES * (1 + 47 + BOSS_PIX * 2);
  uint8_t* buf = static_cast<uint8_t*>(malloc(cap));
  if (!buf) return;
  size_t at = 0;
  buf[at++] = 1;
  buf[at++] = 0;  // filled below
  uint8_t written = 0;
  for (int i = 0; i < bossSlotCount; i++) {
    if (!bossSlots[i].ready) continue;
    const size_t klen = strnlen(bossSlots[i].key, sizeof(bossSlots[i].key) - 1);
    if (klen == 0 || at + 1 + klen + BOSS_PIX * 2 > cap) break;
    buf[at++] = static_cast<uint8_t>(klen);
    memcpy(buf + at, bossSlots[i].key, klen);
    at += klen;
    memcpy(buf + at, bossSlots[i].pixels, BOSS_PIX * 2);
    at += BOSS_PIX * 2;
    written++;
  }
  buf[1] = written;

  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, false);
  prefs.putBytes(NVS_BOSS_KEY, buf, at);
  prefs.end();
  free(buf);
}

void saveItemNvs() {
  // ver(kItemNvsVer) + n(1) + for each ready: id(4) + ITEM_PIX*2 pixels
  const size_t cap = 8 + MAX_WATCH * (4 + ITEM_PIX * 2);
  uint8_t* buf = static_cast<uint8_t*>(malloc(cap));
  if (!buf) return;
  size_t at = 0;
  buf[at++] = kItemNvsVer;
  buf[at++] = 0;
  uint8_t written = 0;
  for (int i = 0; i < itemSlotCount; i++) {
    if (!itemSlots[i].ready || !itemSlots[i].id) continue;
    if (at + 4 + ITEM_PIX * 2 > cap) break;
    memcpy(buf + at, &itemSlots[i].id, 4);
    at += 4;
    memcpy(buf + at, itemSlots[i].pixels, ITEM_PIX * 2);
    at += ITEM_PIX * 2;
    written++;
  }
  buf[1] = written;

  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, false);
  prefs.putBytes(NVS_ITEM_KEY, buf, at);
  prefs.end();
  free(buf);
}

void loadBossNvs() {
  if (bossNvsLoaded) return;
  bossNvsLoaded = true;
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, true);
  if (!prefs.isKey(NVS_BOSS_KEY)) {
    prefs.end();
    return;
  }
  const size_t cap = 8 + MAX_BOSSES * (1 + 47 + BOSS_PIX * 2);
  uint8_t* buf = static_cast<uint8_t*>(malloc(cap));
  if (!buf) {
    prefs.end();
    return;
  }
  const size_t got = prefs.getBytes(NVS_BOSS_KEY, buf, cap);
  prefs.end();
  if (got < 2 || buf[0] != 1) {
    free(buf);
    return;
  }
  size_t at = 2;
  const int n = buf[1];
  for (int i = 0; i < n && i < MAX_BOSSES; i++) {
    if (at + 1 > got) break;
    const uint8_t klen = buf[at++];
    if (klen == 0 || klen > 47 || at + klen + BOSS_PIX * 2 > got) break;
    char key[48] = {};
    memcpy(key, buf + at, klen);
    at += klen;
    strncpy(bossSlots[i].key, key, sizeof(bossSlots[i].key) - 1);
    memcpy(bossSlots[i].pixels, buf + at, BOSS_PIX * 2);
    at += BOSS_PIX * 2;
    bossSlots[i].ready = true;
    bossSlots[i].failed = false;
    bossSlotCount = i + 1;
  }
  free(buf);
  Serial.printf("[osrs-icons] nvs loaded %d boss sprites\n", bossSlotCount);
}

void loadItemNvs() {
  if (itemNvsLoaded) return;
  itemNvsLoaded = true;
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, true);
  if (!prefs.isKey(NVS_ITEM_KEY)) {
    prefs.end();
    return;
  }
  const size_t cap = 8 + MAX_WATCH * (4 + ITEM_PIX * 2);
  uint8_t* buf = static_cast<uint8_t*>(malloc(cap));
  if (!buf) {
    prefs.end();
    return;
  }
  const size_t got = prefs.getBytes(NVS_ITEM_KEY, buf, cap);
  prefs.end();
  // Ignore v1 (24×24) blobs after the 16×16 shrink.
  if (got < 2 || buf[0] != kItemNvsVer) {
    free(buf);
    return;
  }
  size_t at = 2;
  const int n = buf[1];
  for (int i = 0; i < n && i < MAX_WATCH; i++) {
    if (at + 4 + ITEM_PIX * 2 > got) break;
    uint32_t id = 0;
    memcpy(&id, buf + at, 4);
    at += 4;
    itemSlots[i].id = id;
    memcpy(itemSlots[i].pixels, buf + at, ITEM_PIX * 2);
    at += ITEM_PIX * 2;
    itemSlots[i].ready = id != 0;
    itemSlots[i].failed = false;
    itemSlotCount = i + 1;
  }
  free(buf);
  Serial.printf("[osrs-icons] nvs loaded %d item sprites\n", itemSlotCount);
}

void applyBossList(const Settings& settings) {
  loadBossNvs();
  if (bossListKnown && settings.osrsBosses == wantedBosses) return;
  bossListKnown = true;
  const bool changed = wantedBosses != settings.osrsBosses;
  wantedBosses = settings.osrsBosses;

  BossItem bosses[MAX_BOSSES];
  const int n = normalizeBosses(settings.osrsBosses, bosses, MAX_BOSSES);

  BossSlot next[MAX_BOSSES];
  for (int i = 0; i < n; i++) {
    strncpy(next[i].key, bosses[i].activity, sizeof(next[i].key) - 1);
    for (int j = 0; j < bossSlotCount; j++) {
      if (bossSlots[j].ready && strcasecmp(bossSlots[j].key, next[i].key) == 0) {
        next[i] = bossSlots[j];
        break;
      }
    }
    strncpy(next[i].key, bosses[i].activity, sizeof(next[i].key) - 1);
  }
  for (int i = 0; i < MAX_BOSSES; i++) bossSlots[i] = i < n ? next[i] : BossSlot();
  bossSlotCount = n;
  bossFetchCursor = 0;
  if (changed) {
    bossSoon = n > 0;
    bumpBoss();
  }
}

void applyItemList(const Settings& settings) {
  loadItemNvs();
  if (itemListKnown && settings.osrsWatch == wantedItems) return;
  itemListKnown = true;
  const bool changed = wantedItems != settings.osrsWatch;
  wantedItems = settings.osrsWatch;

  WatchItem items[MAX_WATCH];
  const int n = normalizeWatchlist(settings.osrsWatch, items, MAX_WATCH);

  ItemSlot next[MAX_WATCH];
  for (int i = 0; i < n; i++) {
    next[i].id = items[i].id;
    for (int j = 0; j < itemSlotCount; j++) {
      if (itemSlots[j].ready && itemSlots[j].id == next[i].id) {
        next[i] = itemSlots[j];
        break;
      }
    }
    next[i].id = items[i].id;
  }
  for (int i = 0; i < MAX_WATCH; i++) itemSlots[i] = i < n ? next[i] : ItemSlot();
  itemSlotCount = n;
  itemFetchCursor = 0;
  if (changed) {
    itemSoon = n > 0;
    bumpItem();
  }
}

int nextMissingBoss() {
  if (bossSlotCount <= 0) return -1;
  for (int step = 0; step < bossSlotCount; step++) {
    const int i = (bossFetchCursor + step) % bossSlotCount;
    if (!bossSlots[i].ready && !bossSlots[i].failed && bossSlots[i].key[0]) return i;
  }
  return -1;
}

int nextMissingItem() {
  if (itemSlotCount <= 0) return -1;
  for (int step = 0; step < itemSlotCount; step++) {
    const int i = (itemFetchCursor + step) % itemSlotCount;
    if (!itemSlots[i].ready && !itemSlots[i].failed && itemSlots[i].id) return i;
  }
  return -1;
}

void fetchBossPass() {
  const int i = nextMissingBoss();
  if (i < 0) return;
  bossFetchCursor = (i + 1) % bossSlotCount;
  const bool ok = fetchBossOne(bossSlots[i]);
  if (ok) saveBossNvs();
}

void fetchItemPass() {
  const int i = nextMissingItem();
  if (i < 0) return;
  itemFetchCursor = (i + 1) % itemSlotCount;
  const bool ok = fetchItemOne(itemSlots[i]);
  if (ok) saveItemNvs();
}

}  // namespace

void prepareBosses(const Settings& settings) { applyBossList(settings); }

void prepareItems(const Settings& settings) { applyItemList(settings); }

void updateBosses(const Settings& settings) {
  applyBossList(settings);
  if (!bossSlotCount || WiFi.status() != WL_CONNECTED || bossBusy || itemBusy) return;
  if (nextMissingBoss() < 0) return;

  const uint32_t wait = RETRY_MS;
  if (!bossSoon && bossFetchedOnce && millis() - bossLastAttempt < wait) return;

  // Need headroom for capped PNG body + PNGdec scratch (shared with items).
  if (ESP.getMaxAllocHeap() < static_cast<uint32_t>(kMaxPngBytes) + kDecodeHeapMin) {
    Serial.printf("[osrs-icons] wait heap %u\n", ESP.getMaxAllocHeap());
    return;
  }

  // After the retry window, clear failed so a transient wiki/CDN miss can recover.
  if (!bossSoon) {
    for (int i = 0; i < bossSlotCount; i++) {
      if (!bossSlots[i].ready) bossSlots[i].failed = false;
    }
  }

  bossSoon = false;
  bossFetchedOnce = true;
  bossLastAttempt = millis();
  bossBusy = true;
  fetchBossPass();
  bossBusy = false;
  // If more bosses still missing, pull again next loop without the retry wait.
  if (nextMissingBoss() >= 0) bossSoon = true;
}

void updateItems(const Settings& settings) {
  applyItemList(settings);
  if (!itemSlotCount || WiFi.status() != WL_CONNECTED || itemBusy || bossBusy) return;
  if (nextMissingItem() < 0) return;

  const uint32_t wait = RETRY_MS;
  if (!itemSoon && itemFetchedOnce && millis() - itemLastAttempt < wait) return;

  if (ESP.getMaxAllocHeap() < static_cast<uint32_t>(kMaxPngBytes) + kDecodeHeapMin) {
    Serial.printf("[osrs-icons] wait heap %u (items)\n", ESP.getMaxAllocHeap());
    return;
  }

  if (!itemSoon) {
    for (int i = 0; i < itemSlotCount; i++) {
      if (!itemSlots[i].ready) itemSlots[i].failed = false;
    }
  }

  itemSoon = false;
  itemFetchedOnce = true;
  itemLastAttempt = millis();
  itemBusy = true;
  fetchItemPass();
  itemBusy = false;
  if (nextMissingItem() >= 0) itemSoon = true;
}

uint32_t bossGeneration() { return bossEpoch; }
uint32_t itemGeneration() { return itemEpoch; }

Sprite bossCached(const char* activityOrLabel) {
  if (!activityOrLabel || !activityOrLabel[0]) return Sprite{nullptr, 0, 0};
  for (int i = 0; i < bossSlotCount; i++) {
    if (!bossSlots[i].ready) continue;
    if (strcasecmp(activityOrLabel, bossSlots[i].key) == 0) {
      return Sprite{bossSlots[i].pixels, BOSS_ICON_SIZE, BOSS_ICON_SIZE};
    }
    if (strncasecmp(activityOrLabel, bossSlots[i].key, strlen(bossSlots[i].key)) == 0) {
      return Sprite{bossSlots[i].pixels, BOSS_ICON_SIZE, BOSS_ICON_SIZE};
    }
  }
  return Sprite{nullptr, 0, 0};
}

Sprite itemCached(uint32_t id) {
  if (!id) return Sprite{nullptr, 0, 0};
  for (int i = 0; i < itemSlotCount; i++) {
    if (!itemSlots[i].ready) continue;
    if (itemSlots[i].id == id) {
      return Sprite{itemSlots[i].pixels, ITEM_ICON_SIZE, ITEM_ICON_SIZE};
    }
  }
  return Sprite{nullptr, 0, 0};
}

bool bossesLoading() { return nextMissingBoss() >= 0; }
bool itemsLoading() { return nextMissingItem() >= 0; }

}  // namespace icons
}  // namespace osrs
