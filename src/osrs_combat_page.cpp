#include "osrs_combat_page.h"

#include <WiFi.h>

#include "fonts.h"
#include "layout.h"
#include "osrs_helpers.h"
#include "osrs_hiscores_service.h"
#include "osrs_icons.h"
#include "theme.h"

namespace {
constexpr int MARGIN = 18;

void centerMessage(TFT_eSPI& tft, const char* primary, const char* secondary, uint16_t color) {
  fonts::use(tft, fonts::Id::Small);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(color, theme::BG);
  if (secondary && secondary[0]) {
    tft.drawString(primary, tft.width() / 2, tft.height() / 2 - 14);
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(secondary, tft.width() / 2, tft.height() / 2 + 12);
  } else {
    tft.drawString(primary, tft.width() / 2, tft.height() / 2);
  }
}

void drawGrid(TFT_eSPI& tft, const Settings& settings) {
  const osrs::hiscores::Snapshot& s = osrs::hiscores::current();
  if (!settings.osrsRsn.length()) {
    centerMessage(tft, "No RSN yet", "Add one on the settings page", theme::TEXT);
    return;
  }
  if (!s.ok) {
    if (osrs::hiscores::lastError().length()) {
      centerMessage(tft, osrs::hiscores::lastError().c_str(), nullptr, theme::PINK);
    } else if (WiFi.status() != WL_CONNECTED) {
      centerMessage(tft, "Waiting for Wi-Fi", nullptr, theme::MUTED);
    } else {
      centerMessage(tft, "Loading combat...", nullptr, theme::MUTED);
    }
    return;
  }

  // Combat set: 7 skills. Top row of 4, bottom row of 3 centered. No XP bar.
  const uint8_t ids[7] = {osrs::SkillAttack,   osrs::SkillStrength, osrs::SkillDefence,
                          osrs::SkillHitpoints, osrs::SkillRanged,   osrs::SkillPrayer,
                          osrs::SkillMagic};
  const int icon = layout::tall(tft) ? 22 : 20;
  const int headerH = 24;
  const int top = headerH;
  const int usableH = tft.height() - top - MARGIN;
  const int rowH = usableH / 2;
  const int colsTop = 4;
  const int colsBot = 3;
  // icon + gap + Small level + gap + Tiny short
  const int stackH = icon + 6 + 16 + 4 + 12;

  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  String title = s.rsn;
  if (osrs::hiscores::stale()) title += " - stale";
  tft.drawString(title, MARGIN, 6);
  tft.setTextDatum(TR_DATUM);
  tft.drawString(String("cmb ") + String(s.combat), tft.width() - MARGIN, 6);

  auto cell = [&](uint8_t sid, int cx, int bandTop, int bandH) {
    const auto& sk = s.skills[sid];
    const int iconY = bandTop + (bandH - stackH) / 2;
    // Dense grid: plain draw (soft-circle is for large GE/Boss heroes).
    osrs::icons::drawOrLetter(tft, cx - icon / 2, iconY, icon, osrs::icons::skill(sid),
                              osrs::skillShort(sid)[0], theme::BG, theme::PANEL, theme::TEXT);
    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(theme::TEXT, theme::BG);
    tft.drawString(sk.present ? String(sk.level) : String("-"), cx, iconY + icon + 6);
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(osrs::skillShort(sid), cx, iconY + icon + 26);
  };

  const int band0 = top;
  const int colW0 = (tft.width() - 2 * MARGIN) / colsTop;
  for (int i = 0; i < colsTop; i++) {
    cell(ids[i], MARGIN + colW0 * i + colW0 / 2, band0, rowH);
  }
  const int band1 = top + rowH;
  const int colW1 = (tft.width() - 2 * MARGIN) / colsBot;
  const int botPad = (tft.width() - 2 * MARGIN - colW1 * colsBot) / 2;
  for (int i = 0; i < colsBot; i++) {
    cell(ids[colsTop + i], MARGIN + botPad + colW1 * i + colW1 / 2, band1, rowH);
  }
}
}  // namespace

uint32_t OsrsCombatPage::signature() const {
  if (!settings_.osrsRsn.length()) return 0;
  uint32_t sig = 0xD0000000u | (osrs::hiscores::generation() & 0xFFFFu);
  if (osrs::hiscores::current().ok) sig |= 0x01000000u;
  if (osrs::hiscores::lastError().length()) sig |= 0x02000000u;
  return sig;
}

void OsrsCombatPage::draw(TFT_eSPI& tft) {
  shown_ = signature();
  tft.fillScreen(theme::BG);
  drawGrid(tft, settings_);
}

void OsrsCombatPage::update(TFT_eSPI& tft) {
  if (signature() != shown_) draw(tft);
}
