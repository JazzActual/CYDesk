#include "osrs_hiscores_page.h"

#include <WiFi.h>

#include "count_text.h"
#include "fonts.h"
#include "layout.h"
#include "osrs_hiscores_service.h"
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

void drawHero(TFT_eSPI& tft, const Settings& /*settings*/) {
  // Hiscores is RSN + combat + total only. Combat/Skills live on their own pages.
  // No XP bar. Roomy margins so nothing crowds.
  const layout::HeroStats L = layout::heroStats(tft.height());
  const osrs::hiscores::Snapshot& s = osrs::hiscores::current();
  if (!s.ok) {
    if (osrs::hiscores::lastError().length()) {
      centerMessage(tft, osrs::hiscores::lastError().c_str(), "Check RSN spelling and spaces",
                    theme::PINK);
    } else if (WiFi.status() != WL_CONNECTED) {
      centerMessage(tft, "Waiting for Wi-Fi", nullptr, theme::MUTED);
    } else {
      centerMessage(tft, "Loading hiscores...", nullptr, theme::MUTED);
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
  tft.drawString(fitWidth(tft, s.rsn, nameMax), MARGIN, L.nameY + 2);

  if (tag) {
    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(theme::PINK, theme::BG);
    tft.drawString(tag, tft.width() - MARGIN, L.nameY + 6);
  }

  String sub = String("combat ") + String(s.combat);
  if (osrs::hiscores::stale()) sub += " - stale";
  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  tft.drawString(sub, MARGIN, L.subY + 2);

  fonts::use(tft, fonts::Id::Clock);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(theme::TEXT, theme::BG);
  tft.drawString(String(static_cast<long>(s.overall.level)), tft.width() / 2, L.heroY);

  // Clock is 56 px (MC); keep the label clear of the glyph box.
  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  tft.drawString("total level", tft.width() / 2, L.heroY + 34);

  if (s.overall.rank > 0) {
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextDatum(BC_DATUM);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(String("rank ") + compactCount(s.overall.rank), tft.width() / 2,
                   tft.height() - MARGIN);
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
  drawHero(tft, settings_);
}

void OsrsHiscoresPage::update(TFT_eSPI& tft) {
  if (signature() != shown_) draw(tft);
}
