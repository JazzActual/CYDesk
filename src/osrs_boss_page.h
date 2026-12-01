// OSRS Boss KC page. Up to four configured bosses from the shared hiscores fetch.
#pragma once
#include "pages.h"
#include "settings.h"

class OsrsBossPage : public Page {
 public:
  explicit OsrsBossPage(const Settings& settings) : settings_(settings) {}
  const char* name() const override { return "Boss KC"; }
  void draw(TFT_eSPI& tft) override;
  void update(TFT_eSPI& tft) override;

 private:
  uint32_t signature() const;

  const Settings& settings_;
  uint32_t shown_ = 0;
};
