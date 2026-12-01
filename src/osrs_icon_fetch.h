// On-demand OSRS boss + GE item icon download + cache. Only the configured
// bosses (≤ MAX_BOSSES) and watchlist items (≤ MAX_WATCH) are fetched and kept —
// no full boss/item packs in PROGMEM.
#pragma once
#include "osrs_helpers.h"
#include "osrs_icons.h"
#include "settings.h"

namespace osrs {
namespace icons {

constexpr int BOSS_ICON_SIZE = 16;
// Match boss size so GE + boss caches stay lean on 2.8" (hero upscales 4×/6×).
constexpr int ITEM_ICON_SIZE = 16;

// Call after settings load / save so the wanted list matches NVS.
void prepareBosses(const Settings& settings);
void prepareItems(const Settings& settings);

// Drive downloads. Safe to call every loop; only fetches when a configured
// entry is missing and Wi-Fi is up. Forced immediately after the configured
// list changes — not gated on hiscores / GE price refresh intervals.
void updateBosses(const Settings& settings);
void updateItems(const Settings& settings);

// Bumps when a sprite arrives or the configured set changes (page redraw).
uint32_t bossGeneration();
uint32_t itemGeneration();

// Runtime sprite, or empty if not cached yet.
Sprite bossCached(const char* activityOrLabel);
Sprite itemCached(uint32_t id);

// True while at least one configured entry still needs a download.
bool bossesLoading();
bool itemsLoading();

}  // namespace icons
}  // namespace osrs
