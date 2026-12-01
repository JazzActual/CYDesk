#include "osrs_skills_page.h"

#include <WiFi.h>

#include "fonts.h"
#include "layout.h"
#include "osrs_helpers.h"
#include "osrs_hiscores_service.h"
#include "osrs_icons.h"
#include "theme.h"

namespace {
constexpr int MARGIN = 10;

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
      centerMessage(tft, "Loading skills...", nullptr, theme::MUTED);
    }
    return;
  }

  // All skills (combat + non-combat, including Sailing) + total in the header.
  constexpr int cols = 6;
  constexpr int rows = 4;  // 24 cells fills SkillCount (incl. Sailing)
  const int headerH = 22;
  const int top = headerH;
  const int gridW = tft.width() - 2 * MARGIN;
  const int gridH = tft.height() - top - 6;
  const int cellW = gridW / cols;
  const int cellH = gridH / rows;
  const int icon = layout::tall(tft) ? 16 : 14;
  const int stackH = icon + 14 + 10;

  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  String title = "Skills";
  if (osrs::hiscores::stale()) title += " - stale";
  tft.drawString(title, MARGIN, 5);

  fonts::use(tft, fonts::Id::Small);
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(theme::TEXT, theme::BG);
  const String total = s.overall.present ? String(static_cast<long>(s.overall.level)) : String("-");
  tft.drawString(String("total ") + total, tft.width() - MARGIN, 4);

  for (int i = 0; i < osrs::SkillCount; i++) {
    const int col = i % cols;
    const int row = i / cols;
    if (row >= rows) break;
    const int cx = MARGIN + col * cellW + cellW / 2;
    const int cy = top + row * cellH;
    const uint8_t sid = static_cast<uint8_t>(i);
    const auto& sk = s.skills[sid];

    const int iconY = cy + (cellH - stackH) / 2;
    osrs::icons::drawOrLetter(tft, cx - icon / 2, iconY, icon, osrs::icons::skill(sid),
                              osrs::skillShort(sid)[0], theme::BG, theme::PANEL, theme::TEXT);

    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(theme::TEXT, theme::BG);
    tft.drawString(sk.present ? String(sk.level) : String("-"), cx, iconY + icon + 1);

    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(osrs::skillShort(sid), cx, iconY + icon + 13);
  }
}
}  // namespace

uint32_t OsrsSkillsPage::signature() const {
  if (!settings_.osrsRsn.length()) return 0;
  uint32_t sig = 0xE0000000u | (osrs::hiscores::generation() & 0xFFFFu);
  if (osrs::hiscores::current().ok) sig |= 0x01000000u;
  if (osrs::hiscores::lastError().length()) sig |= 0x02000000u;
  return sig;
}

void OsrsSkillsPage::draw(TFT_eSPI& tft) {
  shown_ = signature();
  tft.fillScreen(theme::BG);
  drawGrid(tft, settings_);
}

void OsrsSkillsPage::update(TFT_eSPI& tft) {
  if (signature() != shown_) draw(tft);
}
