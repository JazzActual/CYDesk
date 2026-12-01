#include "osrs_boss_page.h"

#include <WiFi.h>

#include "count_text.h"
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

String fitWidth(TFT_eSPI& tft, const String& text, int maxWidth) {
  if (tft.textWidth(text) <= maxWidth) return text;
  String fitted = text;
  while (fitted.length() > 1) {
    fitted.remove(fitted.length() - 1);
    if (tft.textWidth(fitted + "...") <= maxWidth) return fitted + "...";
  }
  return fitted;
}

void drawList(TFT_eSPI& tft, const Settings& settings) {
  osrs::BossItem bosses[osrs::MAX_BOSSES];
  const int n = osrs::normalizeBosses(settings.osrsBosses, bosses, osrs::MAX_BOSSES);
  if (n <= 0) {
    centerMessage(tft, "No bosses selected", "Add up to 4 on the settings page", theme::TEXT);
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

  const bool wide = layout::wide(tft);
  const int headerH = 24;
  const int rowH = (tft.height() - headerH - MARGIN) / n;
  const int icon = layout::tall(tft) ? 20 : 18;
  for (int i = 0; i < n; i++) {
    const int y = headerH + i * rowH;
    const int midY = y + rowH / 2;
    osrs::icons::drawOrLetterSoftCircle(tft, MARGIN, midY - icon / 2, icon,
                                        osrs::icons::boss(bosses[i].activity), bosses[i].label[0],
                                        theme::BG, theme::PANEL, theme::TEXT);

    const osrs::hiscores::Activity* act = osrs::hiscores::findActivity(bosses[i].activity);
    String count = "—";
    bool ok = false;
    if (act && act->score >= 0) {
      count = compactCount(act->score);
      ok = true;
    }
    if (osrs::hiscores::stale() && ok) count += "*";

    fonts::use(tft, fonts::Id::Small);
    const int countW = tft.textWidth(count);
    fonts::use(tft, fonts::Id::Medium);
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(theme::accent(), theme::BG);
    const int nameX = MARGIN + icon + 10;
    const int nameMax = tft.width() - nameX - countW - MARGIN - 8;
    const int nameY = (wide && act && act->rank > 0) ? midY - 8 : midY;
    tft.drawString(fitWidth(tft, bosses[i].label, nameMax), nameX, nameY);

    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(MR_DATUM);
    tft.setTextColor(ok && !osrs::hiscores::stale() ? theme::TEXT : theme::MUTED, theme::BG);
    tft.drawString(count, tft.width() - MARGIN, midY);

    if (wide && act && act->rank > 0) {
      fonts::use(tft, fonts::Id::Tiny);
      tft.setTextDatum(TL_DATUM);
      tft.setTextColor(theme::MUTED, theme::BG);
      tft.drawString(String("#") + compactCount(act->rank), nameX, midY + 10);
    }
  }
}
}  // namespace

uint32_t OsrsBossPage::signature() const {
  if (!settings_.osrsBosses.length() && !settings_.osrsRsn.length()) return 0;
  return 0xC0000000u | osrs::hiscores::generation();
}

void OsrsBossPage::draw(TFT_eSPI& tft) {
  shown_ = signature();
  tft.fillScreen(theme::BG);
  drawList(tft, settings_);
}

void OsrsBossPage::update(TFT_eSPI& tft) {
  if (signature() != shown_) draw(tft);
}
