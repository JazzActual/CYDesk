// OSRS Grand Exchange watchlist prices (≤3 items).
//
// Prefer WeirdGloop multi-id (`id=a|b|c`) when two or more IDs are set; fall
// back to wiki Real-time Prices per id. Never fetch bulk /latest or /mapping.
//
// Each watchlist item keeps a compact buy-price sparkline (up to 21 points),
// seeded from the wiki 24h timeseries (one id at a time) and refreshed locally
// like GitHub stars.
#pragma once
#include "osrs_helpers.h"
#include "settings.h"

namespace osrs {
namespace ge {

constexpr int MAX_HISTORY = 21;

struct Quote {
  uint32_t id = 0;
  char name[MAX_NAME + 1] = {};
  int64_t low = -1;   // buy; -1 = unknown
  int64_t high = -1;  // sell; -1 = unknown
  int64_t prevLow = -1;
  bool ok = false;
  bool stale = false;
};

void prepare(const Settings& settings);
void update(const Settings& settings);

uint32_t generation();
int count();
const Quote& at(int index);
bool stale();
bool loading();
const String& lastError();

// Sparkline samples for watchlist index, oldest first. Empty until ≥2 points.
int historyCount(int index);
int32_t historyPrice(int index, int point);

}  // namespace ge
}  // namespace osrs
