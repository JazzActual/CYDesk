// OSRS Combat skills page: Atk / Str / Def / HP / Ranged / Prayer / Magic.
#pragma once
#include "pages.h"
#include "settings.h"

class OsrsCombatPage : public Page {
 public:
  explicit OsrsCombatPage(const Settings& settings) : settings_(settings) {}
  const char* name() const override { return "Combat"; }
  void draw(TFT_eSPI& tft) override;
  void update(TFT_eSPI& tft) override;

 private:
  uint32_t signature() const;

  const Settings& settings_;
  uint32_t shown_ = 0;
};
