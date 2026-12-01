#include "osrs_combat_page.h"

#include "theme.h"

// Folded into OsrsHiscoresPage (Combat). This slot stays registered for index
// stability but is never enabled after screen-bit migration.
uint32_t OsrsCombatPage::signature() const { return 0; }

void OsrsCombatPage::draw(TFT_eSPI& tft) {
  shown_ = signature();
  tft.fillScreen(theme::BG);
}

void OsrsCombatPage::update(TFT_eSPI& tft) {
  (void)tft;
}
