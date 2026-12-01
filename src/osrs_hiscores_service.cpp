#include "osrs_hiscores_service.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <string.h>

namespace osrs {
namespace hiscores {
namespace {

// setUserAgent() is required (addHeader "User-Agent" is ignored by ESP32
// HTTPClient). Read the body with getString() so HTTP/1.1 chunked replies from
// Cloudflare decode before ArduinoJson sees them.
constexpr const char* UA = "CYDesk-OSRS/0.1 (contact: cydesk.local)";
constexpr uint32_t HTTP_TIMEOUT_MS = 12000;
constexpr uint32_t RETRY_MS = 60 * 1000;

Snapshot snap;
String error;
String activeRsn;
String activeBosses;
uint8_t activeMode = ModeMain;
uint8_t refreshMin = 30;
BossItem bossWanted[MAX_BOSSES];
int bossWantedCount = 0;
uint32_t epoch = 0;
uint32_t lastAttempt = 0;
bool soon = true;
bool fetchedOnce = false;
bool busy = false;

const char* modeSuffix(uint8_t mode) {
  switch (mode) {
    case ModeIronman:
      return "_ironman";
    case ModeHardcore:
      return "_hardcore_ironman";
    case ModeUltimate:
      return "_ultimate";
    case ModeGroup:
      return "_group_ironman";
    default:
      return "";
  }
}

void fail(const char* why) {
  Serial.printf("[osrs-hs] failed: %s\n", why);
  if (error == why) return;
  error = why;
  epoch++;
}

uint32_t refreshMs() {
  uint8_t m = refreshMin;
  if (m < 15) m = 15;
  if (m > 120) m = 120;
  return static_cast<uint32_t>(m) * 60u * 1000u;
}

int skillIndexForName(const char* name) {
  if (!name) return -1;
  for (uint8_t i = 0; i < SkillCount; i++) {
    if (strcasecmp(name, skillName(i)) == 0) return i;
  }
  if (strcasecmp(name, "Runecrafting") == 0) return SkillRunecraft;
  return -1;
}

void applyIdentity(const Settings& settings) {
  refreshMin = settings.osrsHiscoresMinutes;
  const String rsn = settings.osrsRsn;
  const uint8_t mode = settings.osrsMode;
  const bool bossesChanged = settings.osrsBosses != activeBosses;
  if (activeRsn == rsn && activeMode == mode && !bossesChanged) return;
  activeRsn = rsn;
  activeMode = mode;
  activeBosses = settings.osrsBosses;
  bossWantedCount = normalizeBosses(settings.osrsBosses, bossWanted, MAX_BOSSES);
  if (bossesChanged && snap.ok && activeRsn.length()) {
    snap.activityCount = 0;
    soon = true;
    epoch++;
    return;
  }
  snap = Snapshot();
  error = "";
  soon = rsn.length() > 0;
  epoch++;
}

String urlEncodeRsn(const String& rsn) {
  String out;
  out.reserve(rsn.length() * 3);
  for (unsigned i = 0; i < rsn.length(); i++) {
    const unsigned char c = static_cast<unsigned char>(rsn[i]);
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
        c == '_' || c == '.') {
      out += static_cast<char>(c);
    } else if (c == ' ') {
      out += "%20";
    } else {
      char buf[4];
      snprintf(buf, sizeof(buf), "%%%02X", c);
      out += buf;
    }
  }
  return out;
}

bool wantedBoss(const char* name) {
  if (!name || !name[0] || bossWantedCount <= 0) return false;
  for (int i = 0; i < bossWantedCount; i++) {
    if (strcasecmp(bossWanted[i].activity, name) == 0) return true;
  }
  return false;
}

bool parseSnapshot(const String& body) {
  JsonDocument filter;
  filter["name"] = true;
  filter["skills"][0]["id"] = true;
  filter["skills"][0]["name"] = true;
  filter["skills"][0]["rank"] = true;
  filter["skills"][0]["level"] = true;
  filter["skills"][0]["xp"] = true;
  filter["activities"][0]["name"] = true;
  filter["activities"][0]["rank"] = true;
  filter["activities"][0]["score"] = true;

  JsonDocument doc;
  const DeserializationError err =
      deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (err || !doc.is<JsonObject>()) {
    Serial.printf("[osrs-hs] unreadable (%s) body %u\n", err.c_str(), body.length());
    return false;
  }

  Snapshot fresh;
  fresh.ok = true;
  fresh.rsn = doc["name"] | activeRsn;
  fresh.mode = activeMode;

  JsonArray skills = doc["skills"].as<JsonArray>();
  if (!skills.isNull()) {
    for (JsonObject s : skills) {
      const char* name = s["name"] | "";
      if (!name[0]) continue;
      Skill row;
      row.present = true;
      strncpy(row.name, name, sizeof(row.name) - 1);
      row.rank = s["rank"].isNull() ? -1 : s["rank"].as<int32_t>();
      row.level = s["level"] | 1;
      row.xp = s["xp"].isNull() ? 0 : s["xp"].as<int64_t>();
      if (strcasecmp(name, "Overall") == 0) {
        fresh.overall = row;
        continue;
      }
      const int idx = skillIndexForName(name);
      if (idx >= 0) fresh.skills[idx] = row;
    }
  }

  JsonArray acts = doc["activities"].as<JsonArray>();
  if (!acts.isNull()) {
    for (JsonObject a : acts) {
      if (fresh.activityCount >= MAX_BOSSES) break;
      const char* name = a["name"] | "";
      if (!wantedBoss(name)) continue;
      Activity& row = fresh.activities[fresh.activityCount++];
      row.present = true;
      strncpy(row.name, name, sizeof(row.name) - 1);
      row.rank = a["rank"].isNull() ? -1 : a["rank"].as<int32_t>();
      row.score = a["score"].isNull() ? -1 : a["score"].as<int32_t>();
    }
  }

  auto lvl = [&](uint8_t id) -> int {
    return fresh.skills[id].present ? fresh.skills[id].level : 1;
  };
  fresh.combat = combatLevel(lvl(SkillAttack), lvl(SkillStrength), lvl(SkillDefence),
                             lvl(SkillHitpoints), lvl(SkillRanged), lvl(SkillPrayer),
                             lvl(SkillMagic));

  if (!fresh.overall.present) {
    Serial.println("[osrs-hs] missing Overall skill in reply");
    return false;
  }

  snap = fresh;
  return true;
}

void fetch() {
  Serial.printf("[osrs-hs] fetching %s (heap %u max %u)\n", activeRsn.c_str(), ESP.getFreeHeap(),
                ESP.getMaxAllocHeap());
  if (ESP.getMaxAllocHeap() < 40 * 1024) {
    fail("Not enough memory");
    return;
  }

  const String url = String("https://secure.runescape.com/m=hiscore_oldschool") +
                     modeSuffix(activeMode) + "/index_lite.json?player=" + urlEncodeRsn(activeRsn);

  WiFiClientSecure tls;
  tls.setInsecure();
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  // HTTP/1.1 + getString(): Cloudflare may chunk; getString() reassembles.
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(tls, url)) {
    fail("Couldn't load hiscores");
    return;
  }
  http.setUserAgent(UA);
  http.addHeader("Accept", "application/json");

  const int status = http.GET();
  if (status == 404) {
    http.end();
    snap = Snapshot();
    fail("Hiscores not found");
    return;
  }
  if (status != 200) {
    Serial.printf("[osrs-hs] HTTP %d (%s)\n", status,
                  status < 0 ? http.errorToString(status).c_str() : "");
    http.end();
    fail("Couldn't load hiscores");
    return;
  }

  const String body = http.getString();
  http.end();
  Serial.printf("[osrs-hs] body %u bytes\n", body.length());
  if (!parseSnapshot(body)) {
    fail("Couldn't load hiscores");
    return;
  }
  error = "";
  epoch++;
  Serial.printf("[osrs-hs] ok: total %ld combat %d atk %d str %d def %d hp %d acts %d\n",
                static_cast<long>(snap.overall.level), snap.combat,
                snap.skills[SkillAttack].present ? snap.skills[SkillAttack].level : -1,
                snap.skills[SkillStrength].present ? snap.skills[SkillStrength].level : -1,
                snap.skills[SkillDefence].present ? snap.skills[SkillDefence].level : -1,
                snap.skills[SkillHitpoints].present ? snap.skills[SkillHitpoints].level : -1,
                snap.activityCount);
}

}  // namespace

void prepare(const Settings& settings) { applyIdentity(settings); }

void update(const Settings& settings) {
  applyIdentity(settings);
  if (!activeRsn.length() || WiFi.status() != WL_CONNECTED || busy) return;

  const uint32_t wait = error.length() ? RETRY_MS : refreshMs();
  if (!soon && fetchedOnce && millis() - lastAttempt < wait) return;

  soon = false;
  fetchedOnce = true;
  lastAttempt = millis();
  busy = true;
  fetch();
  busy = false;
}

uint32_t generation() { return epoch; }
const Snapshot& current() { return snap; }
bool stale() { return snap.ok && error.length() > 0; }
bool loading() { return activeRsn.length() > 0 && !snap.ok && error.length() == 0; }
const String& lastError() { return error; }

const Activity* findActivity(const char* name) {
  if (!name || !name[0] || !snap.ok) return nullptr;
  for (int i = 0; i < snap.activityCount; i++) {
    if (strcasecmp(snap.activities[i].name, name) == 0) return &snap.activities[i];
  }
  return nullptr;
}

}  // namespace hiscores
}  // namespace osrs
