// Shared OSRS helpers: GP formatting, combat level, XP table, watchlist /
// boss list parsing. No network I/O.
#pragma once
#include <Arduino.h>

namespace osrs {

constexpr int MAX_WATCH = 3;
constexpr int MAX_BOSSES = 3;
// Long enough for names like "Scythe of Vitur (uncharged)"; display shrinks to fit.
constexpr int MAX_NAME = 40;
constexpr int MAX_RSN = 12;

// Focus / row skill ids. 0 = Attack (default). Matches the usual skill order
// excluding Overall. Looked up by name in the hiscores snapshot.
enum SkillId : uint8_t {
  SkillAttack = 0,
  SkillDefence,
  SkillStrength,
  SkillHitpoints,
  SkillRanged,
  SkillPrayer,
  SkillMagic,
  SkillCooking,
  SkillWoodcutting,
  SkillFletching,
  SkillFishing,
  SkillFiremaking,
  SkillCrafting,
  SkillSmithing,
  SkillMining,
  SkillHerblore,
  SkillAgility,
  SkillThieving,
  SkillSlayer,
  SkillFarming,
  SkillRunecraft,
  SkillHunter,
  SkillConstruction,
  SkillSailing,
  SkillCount
};

struct WatchItem {
  uint32_t id = 0;
  char name[MAX_NAME + 1] = {};
};

struct BossItem {
  char activity[48] = {};  // official hiscores activity name
  char label[16] = {};     // short display label
};

const char* skillName(uint8_t id);
const char* skillShort(uint8_t id);
uint8_t clampSkillId(uint8_t id);

String formatGp(int64_t value);  // compact + " GP"
String compactXp(int64_t value); // compact without suffix (for "12.4k to next")

// Cumulative XP at the start of `level` (level 1 = 0). level > 99 → xp for 99.
uint32_t xpForLevel(int level);
// XP still needed to reach level+1. 0 at 99+.
uint32_t xpToNext(int level, int64_t xp);
// 0..1 fraction through the current level. 1.0 at 99.
float xpProgress(int level, int64_t xp);

// Standard OSRS combat level from Attack, Strength, Defence, Hitpoints,
// Ranged, Prayer, Magic levels.
int combatLevel(int atk, int str, int def, int hp, int ranged, int prayer, int magic);

// Lines of "id,name". Keeps first MAX_WATCH valid entries.
int normalizeWatchlist(const String& raw, WatchItem* out, int cap);
String normalizeWatchlistText(const String& raw);

// Lines of "Activity Name|Short". Keeps first MAX_BOSSES.
int normalizeBosses(const String& raw, BossItem* out, int cap);
String normalizeBossesText(const String& raw);

String sanitizeRsn(const String& raw);

}  // namespace osrs
