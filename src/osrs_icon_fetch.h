// On-demand OSRS boss icon download + cache. Only the configured bosses
// (≤ MAX_BOSSES) are fetched and kept — no full boss pack in PROGMEM.
#pragma once
#include "osrs_helpers.h"
#include "osrs_icons.h"
#include "settings.h"

namespace osrs {
namespace icons {

constexpr int BOSS_ICON_SIZE = 16;

// Call after settings load / save so the wanted list matches NVS.
void prepareBosses(const Settings& settings);

// Drive downloads. Safe to call every loop; only fetches when a configured
// boss is missing and Wi-Fi is up. Forced immediately after the boss list
// changes — not gated on the hiscores refresh interval.
void updateBosses(const Settings& settings);

// Bumps when a sprite arrives or the configured set changes (page redraw).
uint32_t bossGeneration();

// Runtime sprite for an activity name, or empty if not cached yet.
Sprite bossCached(const char* activityOrLabel);

// True while at least one configured boss still needs a download.
bool bossesLoading();

}  // namespace icons
}  // namespace osrs
