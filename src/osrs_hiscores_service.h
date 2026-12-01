// Official OSRS hiscores (skills + activities). One fetch feeds Hiscores and
// Boss KC pages. Match activities by name — ids shift when Jagex inserts rows.
#pragma once
#include "osrs_helpers.h"
#include "settings.h"

namespace osrs {
namespace hiscores {

enum Mode : uint8_t {
  ModeMain = 0,
  ModeIronman = 1,
  ModeHardcore = 2,
  ModeUltimate = 3,
  ModeGroup = 4
};

struct Skill {
  char name[24] = {};
  int32_t rank = -1;
  int32_t level = 1;
  int64_t xp = 0;
  bool present = false;
};

struct Activity {
  char name[48] = {};
  int32_t rank = -1;
  int32_t score = -1;  // KC; -1 = unranked
  bool present = false;
};

struct Snapshot {
  bool ok = false;
  String rsn;
  uint8_t mode = ModeMain;
  int combat = 3;
  Skill overall;
  Skill skills[SkillCount];  // indexed by SkillId
  // Only the configured bosses (≤4) are kept from the activities list.
  Activity activities[MAX_BOSSES];
  int activityCount = 0;
};

void prepare(const Settings& settings);
void update(const Settings& settings);

uint32_t generation();
const Snapshot& current();
bool stale();
bool loading();
const String& lastError();

// Look up a configured boss activity by exact (case-insensitive) name.
const Activity* findActivity(const char* name);

}  // namespace hiscores
}  // namespace osrs
