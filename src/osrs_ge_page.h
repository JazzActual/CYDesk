// OSRS GE watchlist page. Layout adapts to 1 / 2 / 3 saved items.
#pragma once
#include "pages.h"
#include "settings.h"

class OsrsGePage : public Page {
 public:
  explicit OsrsGePage(const Settings& settings) : settings_(settings) {}
  const char* name() const override { return "GE"; }
  void draw(TFT_eSPI& tft) override;
  void update(TFT_eSPI& tft) override;

 private:
  uint32_t signature() const;

  const Settings& settings_;
  uint32_t shown_ = 0;
};
