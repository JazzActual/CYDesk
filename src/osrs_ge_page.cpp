#include "osrs_ge_page.h"

#include <WiFi.h>

#include "fonts.h"
#include "layout.h"
#include "osrs_ge_service.h"
#include "osrs_helpers.h"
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

char initialOf(const char* name) {
  if (!name || !name[0]) return '?';
  return name[0];
}

// Clock glyphs are digits / k / M only — never append " GP" or Unicode arrows.
String clockPrice(int64_t value, bool stale) {
  if (value < 0) return String("-");
  String t = osrs::compactXp(value);  // same compact rules, no suffix
  if (stale) t += "*";
  return t;
}

String priceText(const osrs::ge::Quote& q, bool preferLow) {
  const int64_t v = preferLow ? q.low : q.high;
  if (!q.ok || v < 0) return q.ok ? String("-") : String("...");
  String t = osrs::formatGp(v);  // Medium/Small fonts can draw " GP"
  if (q.stale) t += "*";
  return t;
}

void drawHero(TFT_eSPI& tft, const osrs::ge::Quote& q) {
  // Roomier 1-item stack: icon+name, one buy price (Clock digits), one sell line.
  const int icon = 24;
  const int gutter = icon + 10;
  const int nameY = 14;
  const int subY = 42;
  const int heroY = layout::tall(tft) ? 120 : 100;
  const int labelY = heroY + 34;
  const int sellY = labelY + 28;

  osrs::icons::drawOrLetter(tft, MARGIN, nameY, icon, osrs::icons::item(q.id), initialOf(q.name),
                            theme::BG, theme::PANEL, theme::TEXT);

  fonts::use(tft, fonts::Id::Medium);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(theme::accent(), theme::BG);
  tft.drawString(fitWidth(tft, q.name, tft.width() - MARGIN - gutter), MARGIN + gutter, nameY + 2);

  if (!q.ok) {
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextColor(theme::MUTED, theme::BG);
    if (osrs::ge::lastError().length()) {
      tft.setTextColor(theme::PINK, theme::BG);
      tft.drawString(osrs::ge::lastError(), MARGIN, subY);
    } else if (WiFi.status() != WL_CONNECTED) {
      tft.drawString("Waiting for Wi-Fi", MARGIN, subY);
    } else {
      tft.drawString("Loading GE...", MARGIN, subY);
    }
    return;
  }

  if (q.stale) {
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString("stale", MARGIN + gutter, subY);
  }

  fonts::use(tft, fonts::Id::Clock);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(theme::TEXT, theme::BG);
  tft.drawString(clockPrice(q.low, q.stale), tft.width() / 2, heroY);

  // Single "buy" label (not also on the name band).
  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  tft.drawString("buy", tft.width() / 2, labelY);

  if (q.high >= 0) {
    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(theme::MUTED, theme::BG);
    // Small font has letters — formatGp is fine here. No Unicode Δ arrows.
    tft.drawString(String("sell ") + osrs::formatGp(q.high), tft.width() / 2, sellY);
  }
}

void drawSplit(TFT_eSPI& tft) {
  const int n = 2;
  const int rowH = (tft.height() - 28) / n;
  for (int i = 0; i < n; i++) {
    const osrs::ge::Quote& q = osrs::ge::at(i);
    const int y = 16 + i * rowH;
    const int icon = 16;
    osrs::icons::drawOrLetter(tft, MARGIN, y + 10, icon, osrs::icons::item(q.id), initialOf(q.name),
                              theme::BG, theme::PANEL, theme::TEXT);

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
                              initialOf(q.name), theme::BG, theme::PANEL, theme::TEXT);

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
    centerMessage(tft, "No GE items yet", "Add 1-3 on the settings page", theme::TEXT);
    return;
  }
  drawBody(tft);
}

void OsrsGePage::update(TFT_eSPI& tft) {
  if (signature() != shown_) draw(tft);
}
