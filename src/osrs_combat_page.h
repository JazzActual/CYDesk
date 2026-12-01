// Legacy index holder (ScreenOsrsCombat). Combat UI lives on ScreenOsrsHiscores.
// Kept registered so page indices stay aligned with the Screen enum; always off.
#pragma once
#include "pages.h"
#include "settings.h"

class OsrsCombatPage : public Page {
 public:
  explicit OsrsCombatPage(const Settings& settings) : settings_(settings) {}
  const char* name() const override { return "Combat (folded)"; }
  void draw(TFT_eSPI& tft) override;
  void update(TFT_eSPI& tft) override;

 private:
  uint32_t signature() const;

  const Settings& settings_;
  uint32_t shown_ = 0;
};
