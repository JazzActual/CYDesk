// OSRS Skills page: all skills (incl. Sailing) + total level.
#pragma once
#include "pages.h"
#include "settings.h"

class OsrsSkillsPage : public Page {
 public:
  explicit OsrsSkillsPage(const Settings& settings) : settings_(settings) {}
  const char* name() const override { return "Skills"; }
  void draw(TFT_eSPI& tft) override;
  void update(TFT_eSPI& tft) override;

 private:
  uint32_t signature() const;

  const Settings& settings_;
  uint32_t shown_ = 0;
};
