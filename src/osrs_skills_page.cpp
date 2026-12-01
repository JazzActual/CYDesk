#include "osrs_skills_page.h"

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
      centerMessage(tft, "Loading skills...", nullptr, theme::MUTED);
    }
    return;
  }

  // Non-combat skills (everything after Magic). 4×4 with centered cells and
  // a clear gap between rows so Tiny labels never collide.
  const uint8_t ids[] = {
      osrs::SkillCooking,    osrs::SkillWoodcutting, osrs::SkillFletching, osrs::SkillFishing,
      osrs::SkillFiremaking, osrs::SkillCrafting,    osrs::SkillSmithing,  osrs::SkillMining,
      osrs::SkillHerblore,   osrs::SkillAgility,     osrs::SkillThieving,  osrs::SkillSlayer,
      osrs::SkillFarming,    osrs::SkillRunecraft,   osrs::SkillHunter,    osrs::SkillConstruction};
  constexpr int n = 16;
  constexpr int cols = 4;
  constexpr int rows = 4;

  const int headerH = 24;
  const int top = headerH;
  const int gridW = tft.width() - 2 * MARGIN;
  const int gridH = tft.height() - top - MARGIN;
  const int cellW = gridW / cols;
  const int cellH = gridH / rows;
  const int icon = layout::tall(tft) ? 18 : 16;
  // icon + Small level + Tiny short, with a few px of air under each cell.
  const int stackH = icon + 18 + 12;

  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  String title = "Skills";
  if (osrs::hiscores::stale()) title += " - stale";
  tft.drawString(title, MARGIN, 6);

  for (int i = 0; i < n; i++) {
    const int col = i % cols;
    const int row = i / cols;
    const int cx = MARGIN + col * cellW + cellW / 2;
    const int cy = top + row * cellH;
    const uint8_t sid = ids[i];
    const auto& sk = s.skills[sid];

    const int iconY = cy + (cellH - stackH) / 2;
    osrs::icons::drawOrLetterSoftCircle(tft, cx - icon / 2, iconY, icon, osrs::icons::skill(sid),
                                        osrs::skillShort(sid)[0], theme::BG, theme::PANEL,
                                        theme::TEXT);

    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(theme::TEXT, theme::BG);
    tft.drawString(sk.present ? String(sk.level) : String("-"), cx, iconY + icon + 2);

    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(osrs::skillShort(sid), cx, iconY + icon + 18);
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
