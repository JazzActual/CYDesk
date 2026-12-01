#include "osrs_hiscores_page.h"

#include <WiFi.h>

#include "count_text.h"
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

void drawXpBar(TFT_eSPI& tft, int x, int y, int w, int h, float frac) {
  if (w < 8 || h < 3) return;
  if (frac < 0.f) frac = 0.f;
  if (frac > 1.f) frac = 1.f;
  tft.fillRoundRect(x, y, w, h, 2, theme::PANEL);
  const int fill = static_cast<int>((w - 2) * frac + 0.5f);
  if (fill > 0) tft.fillRoundRect(x + 1, y + 1, fill, h - 2, 1, theme::accent());
}

void drawStats(TFT_eSPI& tft, const Settings& settings) {
  const layout::HeroStats L = layout::heroStats(tft.height());
  const osrs::hiscores::Snapshot& s = osrs::hiscores::current();
  if (!s.ok) {
    if (osrs::hiscores::lastError().length()) {
      centerMessage(tft, osrs::hiscores::lastError().c_str(), nullptr, theme::PINK);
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
  const int nameMax = tft.width() - 2 * MARGIN - (tagW ? tagW + 8 : 0);
  tft.drawString(fitWidth(tft, s.rsn, nameMax), MARGIN, L.nameY);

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
  tft.drawString(sub, MARGIN, L.subY);

  fonts::use(tft, fonts::Id::Clock);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(theme::TEXT, theme::BG);
  tft.drawString(compactCount(s.overall.level), tft.width() / 2, L.heroY);

  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  tft.drawString("total level", tft.width() / 2, L.heroLabelY);

  // Focus XP strip under the hero label. Sit it in the gap before the skill row.
  const uint8_t focusId = osrs::clampSkillId(settings.osrsFocusSkill);
  const osrs::hiscores::Skill& focus = s.skills[focusId];
  const int stripTop = L.heroLabelY + 16;
  const int icon = 16;
  osrs::icons::drawOrLetter(tft, MARGIN, stripTop, icon, osrs::icons::skill(focusId),
                            osrs::skillShort(focusId)[0], theme::BG, theme::MUTED, theme::TEXT);

  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  tft.drawString(osrs::skillShort(focusId), MARGIN + icon + 6, stripTop);

  fonts::use(tft, fonts::Id::Medium);
  tft.setTextColor(theme::TEXT, theme::BG);
  const String lvl = focus.present ? String(focus.level) : String("—");
  tft.drawString(lvl, MARGIN + icon + 6 + 36, stripTop - 2);

  String xpLabel = "max";
  float frac = 1.f;
  const bool haveXp = focus.present && focus.xp > 0;
  if (haveXp && focus.level < 99) {
    const uint32_t remain = osrs::xpToNext(focus.level, focus.xp);
    xpLabel = osrs::compactXp(remain) + " to next";
    frac = osrs::xpProgress(focus.level, focus.xp);
  } else if (!haveXp && focus.present && focus.level < 99) {
    xpLabel = "";  // hide bar when XP missing
  }
  if (xpLabel.length()) {
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(xpLabel, tft.width() - MARGIN, stripTop);
    if (haveXp || focus.level >= 99) {
      const int barH = layout::tall(tft) ? 8 : 6;
      drawXpBar(tft, MARGIN, stripTop + 18, tft.width() - 2 * MARGIN, barH, frac);
    }
  }

  // Four combat skills: icon above label + level. Shifted down for the XP strip.
  const uint8_t rowSkills[4] = {osrs::SkillAttack, osrs::SkillStrength, osrs::SkillDefence,
                                osrs::SkillHitpoints};
  const int colW = tft.width() / 4;
  const int rowY = L.rowY + 8;
  for (int i = 0; i < 4; i++) {
    const uint8_t sid = rowSkills[i];
    const int cx = colW * i + colW / 2;
    osrs::icons::drawOrLetter(tft, cx - 8, rowY - 6, 16, osrs::icons::skill(sid),
                              osrs::skillShort(sid)[0], theme::BG, theme::MUTED, theme::TEXT);
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(osrs::skillShort(sid), cx, rowY + 14);
    fonts::use(tft, fonts::Id::Medium);
    tft.setTextColor(theme::TEXT, theme::BG);
    const auto& sk = s.skills[sid];
    tft.drawString(sk.present ? String(sk.level) : String("—"), cx, rowY + 30);
  }

  if (s.overall.rank > 0) {
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextDatum(BC_DATUM);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(String("rank ") + compactCount(s.overall.rank), tft.width() / 2, tft.height() - 6);
  }
}
}  // namespace

uint32_t OsrsHiscoresPage::signature() const {
  if (!settings_.osrsRsn.length()) return 0;
  return 0xB0000000u | osrs::hiscores::generation() |
         (static_cast<uint32_t>(settings_.osrsFocusSkill) << 20);
}

void OsrsHiscoresPage::draw(TFT_eSPI& tft) {
  shown_ = signature();
  tft.fillScreen(theme::BG);
  if (!settings_.osrsRsn.length()) {
    centerMessage(tft, "No RSN yet", "Add one on the settings page", theme::TEXT);
    return;
  }
  drawStats(tft, settings_);
}

void OsrsHiscoresPage::update(TFT_eSPI& tft) {
  if (signature() != shown_) draw(tft);
}
