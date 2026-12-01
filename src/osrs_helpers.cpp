#include "osrs_helpers.h"

#include <math.h>
#include <string.h>

namespace osrs {
namespace {

const char* kSkillNames[SkillCount] = {
    "Attack",       "Defence",     "Strength",    "Hitpoints", "Ranged",
    "Prayer",       "Magic",       "Cooking",     "Woodcutting", "Fletching",
    "Fishing",      "Firemaking",  "Crafting",    "Smithing",  "Mining",
    "Herblore",     "Agility",     "Thieving",    "Slayer",    "Farming",
    "Runecraft",    "Hunter",      "Construction", "Sailing"};

const char* kSkillShort[SkillCount] = {
    "Atk", "Def", "Str", "HP",  "Rng", "Pry", "Mag", "Cook", "WC",  "Flet",
    "Fish", "FM",  "Craft", "Smth", "Mine", "Herb", "Agil", "Thiev", "Slay",
    "Farm", "RC",  "Hunt", "Con", "Sail"};

// Cumulative XP to reach each level (index = level). xpForLevel[1] = 0.
// Built once from the official OSRS formula.
uint32_t xpTable[100];
bool xpReady = false;

void buildXpTable() {
  if (xpReady) return;
  xpTable[0] = 0;
  xpTable[1] = 0;
  double points = 0;
  for (int L = 1; L < 99; L++) {
    points += floor(L + 300.0 * pow(2.0, L / 7.0));
    xpTable[L + 1] = static_cast<uint32_t>(floor(points / 4.0));
  }
  xpReady = true;
}

int decimalsFor(int64_t n, int64_t unit) {
  const int64_t whole = n / unit;
  if (whole >= 100) return 0;
  if (whole >= 10) return 1;
  return 2;
}

int64_t roundTo(int64_t n, int64_t unit, int decimals) {
  int64_t factor = 1;
  for (int i = 0; i < decimals; i++) factor *= 10;
  return (n * factor + unit / 2) / unit;
}

void carry(int64_t& rounded, int& decimals) {
  while (decimals > 0 && rounded >= 1000) {
    rounded = (rounded + 5) / 10;
    decimals--;
  }
}

String digits(int64_t rounded, int decimals) {
  while (decimals > 0 && rounded % 10 == 0) {
    rounded /= 10;
    decimals--;
  }
  if (decimals == 0) return String(static_cast<long>(rounded));
  int64_t scale = 1;
  for (int i = 0; i < decimals; i++) scale *= 10;
  char frac[8];
  snprintf(frac, sizeof(frac), "%0*d", decimals, static_cast<int>(rounded % scale));
  return String(static_cast<long>(rounded / scale)) + "." + frac;
}

String compactInt64(int64_t value) {
  if (value < 0) value = 0;
  if (value < 1000) return String(static_cast<long>(value));

  char suffix = 'k';
  int64_t unit = 1000;
  if (value >= 1000000000LL) {
    suffix = 'B';
    unit = 1000000000LL;
  } else if (value >= 1000000LL) {
    suffix = 'M';
    unit = 1000000LL;
  }

  int decimals = decimalsFor(value, unit);
  int64_t rounded = roundTo(value, unit, decimals);
  carry(rounded, decimals);

  if (suffix == 'k' && decimals == 0 && rounded >= 1000) {
    suffix = 'M';
    unit = 1000000LL;
    decimals = decimalsFor(value, unit);
    rounded = roundTo(value, unit, decimals);
    carry(rounded, decimals);
  } else if (suffix == 'M' && decimals == 0 && rounded >= 1000) {
    suffix = 'B';
    unit = 1000000000LL;
    decimals = decimalsFor(value, unit);
    rounded = roundTo(value, unit, decimals);
    carry(rounded, decimals);
  }

  String text = digits(rounded, decimals);
  text += suffix;
  return text;
}

void copyTrimmed(char* dest, size_t cap, const String& src) {
  if (cap == 0) return;
  size_t n = src.length();
  if (n >= cap) n = cap - 1;
  memcpy(dest, src.c_str(), n);
  dest[n] = '\0';
}

}  // namespace

const char* skillName(uint8_t id) {
  if (id >= SkillCount) return kSkillNames[SkillAttack];
  return kSkillNames[id];
}

const char* skillShort(uint8_t id) {
  if (id >= SkillCount) return kSkillShort[SkillAttack];
  return kSkillShort[id];
}

uint8_t clampSkillId(uint8_t id) {
  return id >= SkillCount ? static_cast<uint8_t>(SkillAttack) : id;
}

String formatGp(int64_t value) { return compactInt64(value) + " GP"; }
String compactXp(int64_t value) { return compactInt64(value); }

uint32_t xpForLevel(int level) {
  buildXpTable();
  if (level < 1) return 0;
  if (level > 99) return xpTable[99];
  return xpTable[level];
}

uint32_t xpToNext(int level, int64_t xp) {
  buildXpTable();
  if (level >= 99) return 0;
  if (level < 1) level = 1;
  const uint32_t next = xpTable[level + 1];
  if (xp >= next) return 0;
  return next - static_cast<uint32_t>(xp);
}

float xpProgress(int level, int64_t xp) {
  buildXpTable();
  if (level >= 99) return 1.f;
  if (level < 1) level = 1;
  const uint32_t lo = xpTable[level];
  const uint32_t hi = xpTable[level + 1];
  if (hi <= lo) return 1.f;
  if (xp <= lo) return 0.f;
  if (xp >= hi) return 1.f;
  return static_cast<float>(xp - lo) / static_cast<float>(hi - lo);
}

int combatLevel(int atk, int str, int def, int hp, int ranged, int prayer, int magic) {
  const double base = 0.25 * (def + hp + floor(prayer / 2.0));
  const double melee = 0.325 * (atk + str);
  const double range = 0.325 * floor(ranged * 1.5);
  const double mage = 0.325 * floor(magic * 1.5);
  double best = melee;
  if (range > best) best = range;
  if (mage > best) best = mage;
  int level = static_cast<int>(floor(base + best));
  if (level < 3) level = 3;
  if (level > 126) level = 126;
  return level;
}

int normalizeWatchlist(const String& raw, WatchItem* out, int cap) {
  if (!out || cap <= 0) return 0;
  int n = 0;
  int start = 0;
  const int len = raw.length();
  for (int i = 0; i <= len && n < cap; i++) {
    if (i < len && raw[i] != '\n' && raw[i] != '\r') continue;
    String line = raw.substring(start, i);
    start = i + 1;
    line.trim();
    if (!line.length()) continue;
    const int comma = line.indexOf(',');
    String idPart = comma < 0 ? line : line.substring(0, comma);
    String namePart = comma < 0 ? String("Item ") + idPart : line.substring(comma + 1);
    idPart.trim();
    namePart.trim();
    if (!idPart.length()) continue;
    char* end = nullptr;
    const unsigned long id = strtoul(idPart.c_str(), &end, 10);
    if (end == idPart.c_str() || id == 0) continue;
    // Skip duplicates.
    bool dup = false;
    for (int j = 0; j < n; j++) {
      if (out[j].id == id) {
        dup = true;
        break;
      }
    }
    if (dup) continue;
    out[n].id = static_cast<uint32_t>(id);
    if (!namePart.length()) namePart = String("Item ") + String(static_cast<unsigned long>(id));
    if (namePart.length() > MAX_NAME) namePart = namePart.substring(0, MAX_NAME);
    copyTrimmed(out[n].name, sizeof(out[n].name), namePart);
    n++;
  }
  return n;
}

String normalizeWatchlistText(const String& raw) {
  WatchItem items[MAX_WATCH];
  const int n = normalizeWatchlist(raw, items, MAX_WATCH);
  String out;
  for (int i = 0; i < n; i++) {
    if (i) out += '\n';
    out += String(static_cast<unsigned long>(items[i].id));
    out += ',';
    out += items[i].name;
  }
  return out;
}

int normalizeBosses(const String& raw, BossItem* out, int cap) {
  if (!out || cap <= 0) return 0;
  int n = 0;
  int start = 0;
  const int len = raw.length();
  for (int i = 0; i <= len && n < cap; i++) {
    if (i < len && raw[i] != '\n' && raw[i] != '\r') continue;
    String line = raw.substring(start, i);
    start = i + 1;
    line.trim();
    if (!line.length()) continue;
    const int bar = line.indexOf('|');
    String activity = bar < 0 ? line : line.substring(0, bar);
    String label = bar < 0 ? line : line.substring(bar + 1);
    activity.trim();
    label.trim();
    if (!activity.length()) continue;
    if (!label.length()) {
      label = activity.length() > 12 ? activity.substring(0, 12) : activity;
    }
    if (activity.length() > 47) activity = activity.substring(0, 47);
    if (label.length() > 15) label = label.substring(0, 15);
    bool dup = false;
    for (int j = 0; j < n; j++) {
      if (activity.equalsIgnoreCase(out[j].activity)) {
        dup = true;
        break;
      }
    }
    if (dup) continue;
    copyTrimmed(out[n].activity, sizeof(out[n].activity), activity);
    copyTrimmed(out[n].label, sizeof(out[n].label), label);
    n++;
  }
  return n;
}

String normalizeBossesText(const String& raw) {
  BossItem items[MAX_BOSSES];
  const int n = normalizeBosses(raw, items, MAX_BOSSES);
  String out;
  for (int i = 0; i < n; i++) {
    if (i) out += '\n';
    out += items[i].activity;
    out += '|';
    out += items[i].label;
  }
  return out;
}

String sanitizeRsn(const String& raw) {
  String out;
  out.reserve(MAX_RSN);
  for (unsigned i = 0; i < raw.length() && out.length() < MAX_RSN; i++) {
    const char c = raw[i];
    const unsigned char u = static_cast<unsigned char>(c);
    const bool ok = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') ||
                    (u >= '0' && u <= '9') || c == ' ' || c == '-' || c == '_';
    if (ok) out += c;
  }
  out.trim();
  // Collapse internal runs of spaces.
  String cleaned;
  bool space = false;
  for (unsigned i = 0; i < out.length(); i++) {
    if (out[i] == ' ') {
      if (!space) cleaned += ' ';
      space = true;
    } else {
      cleaned += out[i];
      space = false;
    }
  }
  return cleaned;
}

}  // namespace osrs
