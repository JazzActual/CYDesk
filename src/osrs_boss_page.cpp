#include "osrs_boss_page.h"

#include <WiFi.h>

#include "count_text.h"
#include "fonts.h"
#include "layout.h"
#include "osrs_helpers.h"
#include "osrs_hiscores_service.h"
#include "osrs_icon_fetch.h"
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

void drawColumns(TFT_eSPI& tft, const Settings& settings) {
  osrs::BossItem bosses[osrs::MAX_BOSSES];
  const int n = osrs::normalizeBosses(settings.osrsBosses, bosses, osrs::MAX_BOSSES);
  if (n <= 0) {
    centerMessage(tft, "No bosses selected", "Add up to 3 on the settings page", theme::TEXT);
    return;
  }

  const osrs::hiscores::Snapshot& snap = osrs::hiscores::current();
  if (!settings.osrsRsn.length()) {
    centerMessage(tft, "No RSN yet", "Add one on the settings page", theme::TEXT);
    return;
  }
  if (!snap.ok) {
    if (osrs::hiscores::lastError().length()) {
      centerMessage(tft, osrs::hiscores::lastError().c_str(), nullptr, theme::PINK);
    } else if (WiFi.status() != WL_CONNECTED) {
      centerMessage(tft, "Waiting for Wi-Fi", nullptr, theme::MUTED);
    } else {
      centerMessage(tft, "Loading boss KC...", nullptr, theme::MUTED);
    }
    return;
  }

  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  String title = "Boss KC";
  if (osrs::hiscores::stale()) title += " - stale";
  tft.drawString(title, MARGIN, 6);

  // Horizontal columns: large soft-circle icon, short label, KC count.
  // On-demand boss sprites are 16 px → 3×/4× nearest-neighbor.
  const int headerH = 26;
  const int icon = layout::tall(tft) ? 64 : 48;
  const int bandTop = headerH;
  const int bandH = tft.height() - bandTop - MARGIN;
  // icon + gap + Tiny label + gap + Small/Medium count
  const int stackH = icon + 8 + 14 + 6 + 20;
  const int iconY = bandTop + (bandH - stackH) / 2;
  const int colW = (tft.width() - 2 * MARGIN) / n;

  for (int i = 0; i < n; i++) {
    const int cx = MARGIN + colW * i + colW / 2;
    osrs::icons::drawOrLetterSoftCircle(tft, cx - icon / 2, iconY, icon,
                                        osrs::icons::boss(bosses[i].activity), bosses[i].label[0],
                                        theme::BG, theme::PANEL, theme::TEXT);

    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(fitWidth(tft, bosses[i].label, colW - 8), cx, iconY + icon + 8);

    const osrs::hiscores::Activity* act = osrs::hiscores::findActivity(bosses[i].activity);
    String count = "—";
    bool ok = false;
    if (act && act->score >= 0) {
      count = compactCount(act->score);
      ok = true;
    }
    if (osrs::hiscores::stale() && ok) count += "*";

    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(ok && !osrs::hiscores::stale() ? theme::TEXT : theme::MUTED, theme::BG);
    tft.drawString(count, cx, iconY + icon + 28);
  }
}
}  // namespace

uint32_t OsrsBossPage::signature() const {
  if (!settings_.osrsBosses.length() && !settings_.osrsRsn.length()) return 0;
  // Redraw when hiscores land, when a boss icon finishes downloading, or when
  // the configured list changes (icons must not wait on the hiscores poll).
  uint32_t sig = 0xC0000000u;
  sig |= (osrs::hiscores::generation() & 0x0FFFu);
  sig |= (osrs::icons::bossGeneration() & 0x0FFFu) << 12;
  uint32_t h = 2166136261u;
  for (unsigned i = 0; i < settings_.osrsBosses.length(); i++) {
    h ^= static_cast<uint8_t>(settings_.osrsBosses[i]);
    h *= 16777619u;
  }
  sig ^= (h & 0xFFu) << 24;
  return sig;
}

void OsrsBossPage::draw(TFT_eSPI& tft) {
  shown_ = signature();
  tft.fillScreen(theme::BG);
  drawColumns(tft, settings_);
}

void OsrsBossPage::update(TFT_eSPI& tft) {
  if (signature() != shown_) draw(tft);
}
