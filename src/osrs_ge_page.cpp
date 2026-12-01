#include "osrs_ge_page.h"

#include <WiFi.h>
#include <string.h>

#include "fonts.h"
#include "layout.h"
#include "osrs_ge_service.h"
#include "osrs_helpers.h"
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

char initialOf(const char* name) {
  if (!name || !name[0]) return '?';
  return name[0];
}

// Pick the largest smooth font that fits on one line (Medium → Small → Tiny).
fonts::Id nameFontForWidth(TFT_eSPI& tft, const char* name, int maxWidth) {
  fonts::use(tft, fonts::Id::Medium);
  if (tft.textWidth(name) <= maxWidth) return fonts::Id::Medium;
  fonts::use(tft, fonts::Id::Small);
  if (tft.textWidth(name) <= maxWidth) return fonts::Id::Small;
  fonts::use(tft, fonts::Id::Tiny);
  return fonts::Id::Tiny;
}

// Break at the last space that keeps line1 within maxWidth (Tiny already loaded).
int wrapBreak(TFT_eSPI& tft, const char* name, int maxWidth) {
  const int len = strlen(name);
  int best = -1;
  for (int i = 0; i < len; i++) {
    if (name[i] != ' ') continue;
    char buf[osrs::MAX_NAME + 1];
    if (i >= static_cast<int>(sizeof(buf))) break;
    memcpy(buf, name, static_cast<size_t>(i));
    buf[i] = '\0';
    if (tft.textWidth(buf) <= maxWidth) best = i;
  }
  if (best > 0) return best;
  // No space fits — hard-split near half so both lines stay short.
  return len > 1 ? len / 2 : -1;
}

// Draw the full item name: shrink font first; if Tiny still overflows, wrap to
// two Tiny lines. Never ellipsis-clips GE names.
void drawFittedName(TFT_eSPI& tft, const char* name, int x, int y, int maxWidth, uint8_t datum) {
  if (!name || !name[0] || maxWidth < 8) return;
  const fonts::Id id = nameFontForWidth(tft, name, maxWidth);
  fonts::use(tft, id);
  tft.setTextDatum(datum);
  if (tft.textWidth(name) <= maxWidth) {
    tft.drawString(name, x, y);
    return;
  }
  // Overflow only possible at Tiny — wrap rather than truncate.
  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(datum);
  const int br = wrapBreak(tft, name, maxWidth);
  if (br <= 0) {
    tft.drawString(name, x, y);
    return;
  }
  char line1[osrs::MAX_NAME + 1];
  memcpy(line1, name, static_cast<size_t>(br));
  line1[br] = '\0';
  // Skip spaces at the wrap point.
  const char* line2 = name + br;
  while (*line2 == ' ') line2++;
  tft.drawString(line1, x, y);
  tft.drawString(line2, x, y + 14);
}

String clockPrice(int64_t value, bool stale) {
  if (value < 0) return String("-");
  String t = osrs::compactXp(value);
  if (stale) t += "*";
  return t;
}

String priceText(const osrs::ge::Quote& q, bool preferLow) {
  const int64_t v = preferLow ? q.low : q.high;
  if (!q.ok || v < 0) return q.ok ? String("-") : String("...");
  String t = osrs::formatGp(v);
  if (q.stale) t += "*";
  return t;
}

uint16_t softAccent() {
  const uint32_t c = theme::accentRgb();
  return theme::rgb(((c >> 16) & 0xFF) / 2, ((c >> 8) & 0xFF) / 2, (c & 0xFF) / 2);
}

// Soft slate under the hero icon — not accent, not parchment.
constexpr uint16_t kIconGray = theme::rgb(0x2e, 0x3c, 0x48);

uint16_t blend565(uint16_t fg, uint16_t bg, uint8_t a) {
  const int fr = (fg >> 11) & 0x1F, fg6 = (fg >> 5) & 0x3F, fb = fg & 0x1F;
  const int br = (bg >> 11) & 0x1F, bg6 = (bg >> 5) & 0x3F, bb = bg & 0x1F;
  const int r = br + ((fr - br) * a) / 255;
  const int g = bg6 + ((fg6 - bg6) * a) / 255;
  const int b = bb + ((fb - bb) * a) / 255;
  return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

// Circular gray disc that soft-fades outward into navy BG (no hard ring).
// fillCircle outer→inner so the fade is a solid vignette, not stroke bands.
void drawGrayVignette(TFT_eSPI& tft, int cx, int cy, int rCore, int rOuter) {
  if (rOuter < rCore) rOuter = rCore;
  const int span = rOuter - rCore;
  for (int r = rOuter; r > rCore; r--) {
    const uint8_t a = span > 0 ? static_cast<uint8_t>((255 * (rOuter - r)) / span) : 255;
    tft.fillCircle(cx, cy, r, blend565(kIconGray, theme::BG, a));
  }
  tft.fillCircle(cx, cy, rCore, kIconGray);
}

// GitHub-style thin sparkline from stored buy samples (hero + multi-item rows).
void drawTrendAt(TFT_eSPI& tft, int itemIndex, int left, int top, int width, int height) {
  const int n = osrs::ge::historyCount(itemIndex);
  if (n < 2 || width < 8 || height < 6) return;
  int32_t lo = osrs::ge::historyPrice(itemIndex, 0);
  int32_t hi = lo;
  for (int i = 1; i < n; i++) {
    const int32_t value = osrs::ge::historyPrice(itemIndex, i);
    if (value < lo) lo = value;
    if (value > hi) hi = value;
  }

  const uint16_t color = softAccent();
  int lastX = left;
  int lastY = top + height / 2;
  for (int i = 0; i < n; i++) {
    const int x = left + i * (width - 1) / (n - 1);
    const int32_t value = osrs::ge::historyPrice(itemIndex, i);
    const int y = hi == lo ? top + height / 2
                           : top + (height - 1) -
                                 static_cast<int>((value - lo) * (height - 1LL) / (hi - lo));
    if (i > 0) tft.drawLine(lastX, lastY, x, y, color);
    lastX = x;
    lastY = y;
  }
  tft.fillRect(lastX - 1, lastY - 1, 3, 3, theme::accent());
}

void drawTrend(TFT_eSPI& tft, int itemIndex, int top) {
  const int width = layout::wide(tft) ? 280 : 220;
  drawTrendAt(tft, itemIndex, (tft.width() - width) / 2, top, width, 24);
}

void drawHero(TFT_eSPI& tft, const osrs::ge::Quote& q) {
  // Icon is the visual center on a soft gray circular vignette that fades to
  // navy. Sprite is round-masked so square edges never show. No accent rings,
  // no white/parchment tile. On-demand sprites are 16 px → 4×/6× nearest-neighbor.
  const int cx = tft.width() / 2;
  const int iconSize = layout::tall(tft) ? 96 : 72;
  const int fade = 12;  // gray → navy band outside the icon
  // Keep name clear of the vignette top (Medium ~24 px from y=4).
  const int iconY = layout::tall(tft) ? 56 : 38;
  const int iconCy = iconY + iconSize / 2;
  const int belowIcon = iconY + iconSize + fade;

  tft.setTextColor(theme::accent(), theme::BG);
  drawFittedName(tft, q.name, cx, 4, tft.width() - 2 * MARGIN, TC_DATUM);

  drawGrayVignette(tft, cx, iconCy, iconSize / 2, iconSize / 2 + fade);
  // Feather the sprite into the gray core so square inventory corners dissolve.
  osrs::icons::drawOrLetterSoftCircle(tft, cx - iconSize / 2, iconY, iconSize,
                                      osrs::icons::item(q.id), initialOf(q.name), kIconGray,
                                      theme::PANEL, theme::TEXT);

  if (!q.ok) {
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(theme::MUTED, theme::BG);
    const int msgY = belowIcon + 8;
    if (osrs::ge::lastError().length()) {
      tft.setTextColor(theme::PINK, theme::BG);
      tft.drawString(osrs::ge::lastError(), cx, msgY);
    } else if (WiFi.status() != WL_CONNECTED) {
      tft.drawString("Waiting for Wi-Fi", cx, msgY);
    } else {
      tft.drawString("Loading GE...", cx, msgY);
    }
    return;
  }

  // Clock is 56 px (MC); its top sits on belowIcon. Sell clears the sparkline.
  const int priceY = belowIcon + (layout::tall(tft) ? 34 : 24);
  fonts::use(tft, fonts::Id::Clock);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(theme::TEXT, theme::BG);
  tft.drawString(clockPrice(q.low, q.stale), cx, priceY);

  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(theme::MUTED, theme::BG);
  tft.drawString("buy", cx, priceY + 26);

  if (q.high >= 0) {
    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(theme::MUTED, theme::BG);
    tft.drawString(String("sell ") + osrs::formatGp(q.high), cx, priceY + 40);
  }

  const int trendTop = tft.height() - 14 - 24;
  drawTrend(tft, 0, trendTop);
}

void drawSplit(TFT_eSPI& tft) {
  const int n = 2;
  const int rowH = (tft.height() - 28) / n;
  const int sparkH = layout::tall(tft) ? 20 : 16;
  for (int i = 0; i < n; i++) {
    const osrs::ge::Quote& q = osrs::ge::at(i);
    const int y = 16 + i * rowH;
    const int icon = 16;
    const int textLeft = MARGIN + icon + 8;
    osrs::icons::drawOrLetter(tft, MARGIN, y + 10, icon, osrs::icons::item(q.id), initialOf(q.name),
                              theme::BG, theme::PANEL, theme::TEXT);

    String count = priceText(q, true);
    fonts::use(tft, fonts::Id::Small);
    const int countW = tft.textWidth(count);
    const int nameMax = tft.width() - MARGIN - icon - 10 - countW - MARGIN;
    tft.setTextColor(theme::accent(), theme::BG);
    drawFittedName(tft, q.name, textLeft, y + 8, nameMax, TL_DATUM);

    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(q.ok && !q.stale ? theme::TEXT : theme::MUTED, theme::BG);
    tft.drawString(count, tft.width() - MARGIN, y + 10);

    // Leave room if the name wrapped to a second Tiny line (~y+22).
    const int sellY = y + 36;
    if (q.ok && q.high >= 0) {
      fonts::use(tft, fonts::Id::Tiny);
      tft.setTextDatum(TL_DATUM);
      tft.setTextColor(theme::MUTED, theme::BG);
      tft.drawString(osrs::formatGp(q.high), textLeft, sellY);
    }

    // Compact buy sparkline under the sell line (same hist buffer as the hero).
    const int sparkTop = y + rowH - sparkH - 8;
    const int sparkW = tft.width() - textLeft - MARGIN;
    if (sparkTop > sellY + 14) {
      drawTrendAt(tft, i, textLeft, sparkTop, sparkW, sparkH);
    }

    if (i + 1 < n) {
      tft.drawFastHLine(MARGIN, y + rowH - 1, tft.width() - 2 * MARGIN, theme::PANEL);
    }
  }
}

void drawRows(TFT_eSPI& tft) {
  const int n = osrs::ge::count();
  const int rowH = (tft.height() - 28) / n;
  const int sparkH = layout::tall(tft) ? 16 : 12;
  for (int i = 0; i < n; i++) {
    const osrs::ge::Quote& q = osrs::ge::at(i);
    const int y = 16 + i * rowH;
    const int icon = 16;
    const int textLeft = MARGIN + icon + 8;
    // Keep icon + name/price in the upper band; sparkline owns the lower band.
    const int textBand = rowH - sparkH - 10;
    osrs::icons::drawOrLetter(tft, MARGIN, y + (textBand - icon) / 2, icon, osrs::icons::item(q.id),
                              initialOf(q.name), theme::BG, theme::PANEL, theme::TEXT);

    String count = priceText(q, true);
    fonts::use(tft, fonts::Id::Small);
    const int countW = tft.textWidth(count);
    const int nameMax = tft.width() - MARGIN - icon - 10 - countW - MARGIN;
    // Prefer the upper half of the text band so a wrapped second line stays clear
    // of the sparkline.
    tft.setTextColor(theme::accent(), theme::BG);
    drawFittedName(tft, q.name, textLeft, y + 6, nameMax, TL_DATUM);

    fonts::use(tft, fonts::Id::Small);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(q.ok && !q.stale ? theme::TEXT : theme::MUTED, theme::BG);
    tft.drawString(count, tft.width() - MARGIN, y + 8);

    if (layout::wide(tft) && q.ok && q.high >= 0) {
      fonts::use(tft, fonts::Id::Tiny);
      tft.setTextDatum(TL_DATUM);
      tft.setTextColor(theme::MUTED, theme::BG);
      // Below a possible two-line Tiny name (y+6 / y+20).
      tft.drawString(osrs::formatGp(q.high), textLeft, y + 36);
    }

    const int sparkTop = y + rowH - sparkH - 4;
    const int sparkW = tft.width() - textLeft - MARGIN;
    drawTrendAt(tft, i, textLeft, sparkTop, sparkW, sparkH);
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
  // Redraw when prices land, when an item icon finishes downloading, or when
  // the configured watchlist changes (icons must not wait on the GE poll).
  uint32_t sig = 0xA0000000u;
  sig |= (osrs::ge::generation() & 0x0FFFu);
  sig |= (osrs::icons::itemGeneration() & 0x0FFFu) << 12;
  uint32_t h = 2166136261u;
  for (unsigned i = 0; i < settings_.osrsWatch.length(); i++) {
    h ^= static_cast<uint8_t>(settings_.osrsWatch[i]);
    h *= 16777619u;
  }
  sig ^= (h & 0xFFu) << 24;
  return sig;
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
