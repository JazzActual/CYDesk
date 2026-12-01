#include "osrs_hiscores_page.h"

#include <WiFi.h>

#include "fonts.h"
#include "layout.h"
#include "osrs_helpers.h"
#include "osrs_hiscores_service.h"
#include "osrs_icons.h"
#include "theme.h"

namespace {
constexpr int MARGIN = 14;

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

String fitWidth(TFT_eSPI& tft, const String& text, int maxWidth) {
  if (maxWidth < 8) return String();
  if (tft.textWidth(text) <= maxWidth) return text;
  String fitted = text;
  while (fitted.length() > 1) {
    fitted.remove(fitted.length() - 1);
    if (tft.textWidth(fitted + "...") <= maxWidth) return fitted + "...";
  }
  return fitted;
}

const char* modeTag(uint8_t mode) {
  switch (mode) {
    case osrs::hiscores::ModeIronman:
      return "IM";
    case osrs::hiscores::ModeHardcore:
      return "HC";
    case osrs::hiscores::ModeUltimate:
      return "UIM";
    case osrs::hiscores::ModeGroup:
      return "GIM";
    default:
      return nullptr;
  }
}

void drawCombat(TFT_eSPI& tft, const Settings& /*settings*/) {
  // Combat page: big combat level + the seven combat skills. Total lives on Skills.
  const osrs::hiscores::Snapshot& s = osrs::hiscores::current();
  if (!s.ok) {
    if (osrs::hiscores::lastError().length()) {
      centerMessage(tft, osrs::hiscores::lastError().c_str(), "Check RSN spelling and spaces",
                    theme::PINK);
    } else if (WiFi.status() != WL_CONNECTED) {
      centerMessage(tft, "Waiting for Wi-Fi", nullptr, theme::MUTED);
    } else {
      centerMessage(tft, "Loading combat...", nullptr, theme::MUTED);
    }
    return;
  }

  const char* tag = modeTag(s.mode);
  fonts::use(tft, fonts::Id::Small);
  const int tagW = tag ? tft.textWidth(tag) : 0;

  fonts::use(tft, fonts::Id::Medium);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(theme::accent(), theme::BG);
  const int nameMax = tft.width() - 2 * MARGIN - (tagW ? tagW + 10 : 0);
  tft.drawString(fitWidth(tft, s.rsn, nameMax), MARGIN, 6);

  if (tag) {
    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(theme::PINK, theme::BG);
    tft.drawString(tag, tft.width() - MARGIN, 8);
  }

  // Combat level hero (replaces the old total-level number).
  const int heroY = layout::tall(tft) ? 72 : 58;
  fonts::use(tft, fonts::Id::Clock);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(theme::TEXT, theme::BG);
  String cmb = String(s.combat);
  if (osrs::hiscores::stale()) cmb += "*";
  tft.drawString(cmb, tft.width() / 2, heroY);

  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  tft.drawString("combat", tft.width() / 2, heroY + 30);

  // Seven combat skills under the hero: 4 + 3 centered.
  const uint8_t ids[7] = {osrs::SkillAttack,   osrs::SkillStrength, osrs::SkillDefence,
                          osrs::SkillHitpoints, osrs::SkillRanged,   osrs::SkillPrayer,
                          osrs::SkillMagic};
  const int icon = layout::tall(tft) ? 20 : 18;
  const int gridTop = heroY + 48;
  const int usableH = tft.height() - gridTop - 8;
  const int rowH = usableH / 2;
  const int stackH = icon + 4 + 14 + 2 + 11;

  auto cell = [&](uint8_t sid, int cx, int bandTop, int bandH) {
    const auto& sk = s.skills[sid];
    const int iconY = bandTop + (bandH - stackH) / 2;
    osrs::icons::drawOrLetter(tft, cx - icon / 2, iconY, icon, osrs::icons::skill(sid),
                              osrs::skillShort(sid)[0], theme::BG, theme::PANEL, theme::TEXT);
    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(theme::TEXT, theme::BG);
    tft.drawString(sk.present ? String(sk.level) : String("-"), cx, iconY + icon + 3);
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(osrs::skillShort(sid), cx, iconY + icon + 20);
  };

  const int colsTop = 4;
  const int colsBot = 3;
  const int colW0 = (tft.width() - 2 * MARGIN) / colsTop;
  for (int i = 0; i < colsTop; i++) {
    cell(ids[i], MARGIN + colW0 * i + colW0 / 2, gridTop, rowH);
  }
  const int colW1 = (tft.width() - 2 * MARGIN) / colsBot;
  const int botPad = (tft.width() - 2 * MARGIN - colW1 * colsBot) / 2;
  for (int i = 0; i < colsBot; i++) {
    cell(ids[colsTop + i], MARGIN + botPad + colW1 * i + colW1 / 2, gridTop + rowH, rowH);
  }
}
}  // namespace

uint32_t OsrsHiscoresPage::signature() const {
  if (!settings_.osrsRsn.length()) return 0;
  uint32_t sig = 0xB0000000u | (osrs::hiscores::generation() & 0xFFFFu);
  if (osrs::hiscores::current().ok) sig |= 0x01000000u;
  if (osrs::hiscores::lastError().length()) sig |= 0x02000000u;
  return sig;
}

void OsrsHiscoresPage::draw(TFT_eSPI& tft) {
  shown_ = signature();
  tft.fillScreen(theme::BG);
  if (!settings_.osrsRsn.length()) {
    centerMessage(tft, "No RSN yet", "Add one on the settings page", theme::TEXT);
    return;
  }
  drawCombat(tft, settings_);
}

void OsrsHiscoresPage::update(TFT_eSPI& tft) {
  if (signature() != shown_) draw(tft);
}
