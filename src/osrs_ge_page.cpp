#include "osrs_ge_page.h"

#include <WiFi.h>

#include "fonts.h"
#include "layout.h"
#include "osrs_ge_service.h"
#include "osrs_helpers.h"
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

char initialOf(const char* name) {
  if (!name || !name[0]) return '?';
  return name[0];
}

String priceText(const osrs::ge::Quote& q, bool preferLow) {
  const int64_t v = preferLow ? q.low : q.high;
  if (!q.ok || v < 0) return q.ok ? String("—") : String("...");
  String t = osrs::formatGp(v);
  if (q.stale) t += "*";
  return t;
}

void drawHero(TFT_eSPI& tft, const osrs::ge::Quote& q) {
  const layout::HeroStats L = layout::heroStats(tft.height());
  const int icon = layout::wide(tft) ? 28 : 24;
  const int gutter = icon + 8;

  osrs::icons::drawOrLetter(tft, MARGIN, L.nameY, icon, osrs::icons::item(q.id), initialOf(q.name),
                            theme::BG, theme::MUTED, theme::TEXT);

  fonts::use(tft, fonts::Id::Medium);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(theme::accent(), theme::BG);
  tft.drawString(fitWidth(tft, q.name, tft.width() - MARGIN - gutter), MARGIN + gutter, L.nameY);

  if (!q.ok) {
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextColor(theme::MUTED, theme::BG);
    if (osrs::ge::lastError().length()) {
      tft.setTextColor(theme::PINK, theme::BG);
      tft.drawString(osrs::ge::lastError(), MARGIN, L.subY);
    } else if (WiFi.status() != WL_CONNECTED) {
      tft.drawString("Waiting for Wi-Fi", MARGIN, L.subY);
    } else {
      tft.drawString("Loading GE...", MARGIN, L.subY);
    }
    return;
  }

  String sub = "buy";
  if (q.stale) sub += " - stale";
  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextColor(theme::MUTED, theme::BG);
  tft.drawString(sub, MARGIN, L.subY);

  fonts::use(tft, fonts::Id::Clock);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(theme::TEXT, theme::BG);
  String hero = q.low >= 0 ? osrs::formatGp(q.low) : String("—");
  if (q.stale) hero += "*";
  tft.drawString(hero, tft.width() / 2, L.heroY);

  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  tft.drawString("buy", tft.width() / 2, L.heroLabelY);

  // Secondary: sell / high, and optional absolute Δ on prior low.
  fonts::use(tft, fonts::Id::Small);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  String secondary;
  if (q.high >= 0) secondary = String("sell ") + osrs::formatGp(q.high);
  if (q.prevLow >= 0 && q.low >= 0) {
    const int64_t d = q.low - q.prevLow;
    if (d != 0) {
      if (secondary.length()) secondary += "  ";
      secondary += d > 0 ? "\u25b2 " : "\u25bc ";
      secondary += osrs::compactXp(d < 0 ? -d : d);
    }
  }
  if (secondary.length()) tft.drawString(secondary, tft.width() / 2, L.rowY);
}

void drawSplit(TFT_eSPI& tft) {
  const int n = 2;
  const int rowH = (tft.height() - 28) / n;
  for (int i = 0; i < n; i++) {
    const osrs::ge::Quote& q = osrs::ge::at(i);
    const int y = 16 + i * rowH;
    const int icon = 16;
    osrs::icons::drawOrLetter(tft, MARGIN, y + 10, icon, osrs::icons::item(q.id), initialOf(q.name),
                              theme::BG, theme::MUTED, theme::TEXT);

    String count = priceText(q, true);
    fonts::use(tft, fonts::Id::Small);
    const int countW = tft.textWidth(count);
    fonts::use(tft, fonts::Id::Medium);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(theme::accent(), theme::BG);
    const int nameMax = tft.width() - MARGIN - icon - 10 - countW - MARGIN;
    tft.drawString(fitWidth(tft, q.name, nameMax), MARGIN + icon + 8, y + 8);

    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(q.ok && !q.stale ? theme::TEXT : theme::MUTED, theme::BG);
    tft.drawString(count, tft.width() - MARGIN, y + 10);

    if (q.ok && q.high >= 0) {
      fonts::use(tft, fonts::Id::Tiny);
      tft.setTextDatum(TL_DATUM);
      tft.setTextColor(theme::MUTED, theme::BG);
      tft.drawString(osrs::formatGp(q.high), MARGIN + icon + 8, y + 32);
    }

    if (i + 1 < n) {
      tft.drawFastHLine(MARGIN, y + rowH - 1, tft.width() - 2 * MARGIN, theme::PANEL);
    }
  }
}

void drawRows(TFT_eSPI& tft) {
  const int n = osrs::ge::count();
  const int rowH = (tft.height() - 28) / n;
  for (int i = 0; i < n; i++) {
    const osrs::ge::Quote& q = osrs::ge::at(i);
    const int y = 16 + i * rowH;
    const int icon = 16;
    osrs::icons::drawOrLetter(tft, MARGIN, y + (rowH - icon) / 2, icon, osrs::icons::item(q.id),
                              initialOf(q.name), theme::BG, theme::MUTED, theme::TEXT);

    String count = priceText(q, true);
    fonts::use(tft, fonts::Id::Small);
    const int countW = tft.textWidth(count);
    fonts::use(tft, fonts::Id::Medium);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(theme::accent(), theme::BG);
    const int nameMax = tft.width() - MARGIN - icon - 10 - countW - MARGIN;
    tft.drawString(fitWidth(tft, q.name, nameMax), MARGIN + icon + 8, y + rowH / 2 - 10);

    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(q.ok && !q.stale ? theme::TEXT : theme::MUTED, theme::BG);
    tft.drawString(count, tft.width() - MARGIN, y + rowH / 2 - 8);

    if (layout::wide(tft) && q.ok && q.high >= 0) {
      fonts::use(tft, fonts::Id::Tiny);
      tft.setTextDatum(TL_DATUM);
      tft.setTextColor(theme::MUTED, theme::BG);
      tft.drawString(osrs::formatGp(q.high), MARGIN + icon + 8, y + rowH / 2 + 10);
    }
  }
}

void drawBody(TFT_eSPI& tft) {
  const int n = osrs::ge::count();
  if (n <= 0) return;
  if (n == 1) {
    drawHero(tft, osrs::ge::at(0));
    return;
  }
  if (n == 2) {
    drawSplit(tft);
    return;
  }
  drawRows(tft);
}
}  // namespace

uint32_t OsrsGePage::signature() const {
  if (!settings_.osrsWatch.length()) return 0;
  return 0xA0000000u | osrs::ge::generation();
}

void OsrsGePage::draw(TFT_eSPI& tft) {
  shown_ = signature();
  tft.fillScreen(theme::BG);
  if (!settings_.osrsWatch.length() || osrs::ge::count() == 0) {
    centerMessage(tft, "No GE items yet", "Add 1–3 on the settings page", theme::TEXT);
    return;
  }
  drawBody(tft);
}

void OsrsGePage::update(TFT_eSPI& tft) {
  if (signature() != shown_) draw(tft);
}
