// OSRS Combat page (screen bit ScreenOsrsHiscores): combat level + combat skills.
// Total level lives on the Skills page. The old separate Combat bit is folded here.
#pragma once
#include "pages.h"
#include "settings.h"

class OsrsHiscoresPage : public Page {
 public:
  explicit OsrsHiscoresPage(const Settings& settings) : settings_(settings) {}
  const char* name() const override { return "Combat"; }
  void draw(TFT_eSPI& tft) override;
  void update(TFT_eSPI& tft) override;

 private:
  uint32_t signature() const;

  const Settings& settings_;
  uint32_t shown_ = 0;
};
