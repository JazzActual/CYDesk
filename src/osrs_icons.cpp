#include "osrs_icons.h"

#include <string.h>

#include "fonts.h"
#include "osrs_icon_data.h"
#include "osrs_icon_fetch.h"
#include "theme.h"

namespace osrs {
namespace icons {
namespace {
bool logged = false;
void logOnce() {
  if (logged) return;
  logged = true;
  size_t skills = 0;
  for (size_t i = 0; i < data::kSkillCount; i++)
    if (data::kSkills[i].pixels) skills++;
  Serial.printf("[osrs-icons] baked skills %u/%u (items/bosses on-demand)\n",
                static_cast<unsigned>(skills), static_cast<unsigned>(data::kSkillCount));
}

void drawLetterGutter(TFT_eSPI& tft, int x, int y, int size, char letter, uint16_t bg,
                      uint16_t muted, uint16_t text) {
  tft.fillRect(x, y, size, size, muted);
  tft.drawRect(x, y, size, size, theme::PANEL);
  if (!letter) letter = '?';
  fonts::use(tft, fonts::Id::Tiny);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(text, muted);
  char buf[2] = {letter, '\0'};
  if (letter >= 'a' && letter <= 'z') buf[0] = static_cast<char>(letter - 'a' + 'A');
  tft.drawString(buf, x + size / 2, y + size / 2);
  tft.setTextColor(text, bg);
}

void scaleInto(int size, const Sprite& sprite, int& scale, int& dw, int& dh, int& ox, int& oy) {
  scale = size / sprite.w;
  const int scaleH = size / sprite.h;
  if (scaleH < scale) scale = scaleH;
  if (scale < 1) scale = 1;
  dw = sprite.w * scale;
  dh = sprite.h * scale;
  ox = (size - dw) / 2;
  oy = (size - dh) / 2;
}

uint16_t blend565(uint16_t fg, uint16_t bg, uint8_t a) {
  // a=255 → fg, a=0 → bg. Expand RGB565 channels, lerp, pack.
  const int fr = (fg >> 11) & 0x1F, fg6 = (fg >> 5) & 0x3F, fb = fg & 0x1F;
  const int br = (bg >> 11) & 0x1F, bg6 = (bg >> 5) & 0x3F, bb = bg & 0x1F;
  const int r = br + ((fr - br) * a) / 255;
  const int g = bg6 + ((fg6 - bg6) * a) / 255;
  const int b = bb + ((fb - bb) * a) / 255;
  return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}
}  // namespace

Sprite item(uint32_t id) {
  logOnce();
  // Prefer the on-demand cache (configured watchlist only). PROGMEM item packs
  // are intentionally empty — see tools/bake_osrs_icons.py.
  Sprite cached = itemCached(id);
  if (cached.pixels) return cached;
  for (size_t i = 0; i < data::kItemCount; i++) {
    if (data::kItems[i].id == id) return data::kItems[i].sprite;
  }
  return Sprite{nullptr, 0, 0};
}

Sprite skill(uint8_t skillId) {
  logOnce();
  if (skillId >= data::kSkillCount) return Sprite{nullptr, 0, 0};
  return data::kSkills[skillId];
}

Sprite boss(const char* activityOrLabel) {
  logOnce();
  // Prefer the on-demand cache (configured bosses only). PROGMEM boss packs
  // are intentionally empty — see tools/bake_osrs_icons.py.
  Sprite cached = bossCached(activityOrLabel);
  if (cached.pixels) return cached;
  for (size_t i = 0; i < data::kBossCount; i++) {
    const char* key = data::kBosses[i].key;
    if (!key) continue;
    if (strcasecmp(activityOrLabel, key) == 0) return data::kBosses[i].sprite;
    // Allow "Theatre of Blood|ToB" style matches on the activity side.
    if (strncasecmp(activityOrLabel, key, strlen(key)) == 0) return data::kBosses[i].sprite;
  }
  return Sprite{nullptr, 0, 0};
}

void drawOrLetter(TFT_eSPI& tft, int x, int y, int size, const Sprite& sprite, char letter,
                  uint16_t bg, uint16_t muted, uint16_t text) {
  if (size < 8) size = 8;
  if (sprite.pixels && sprite.w > 0 && sprite.h > 0) {
    // Integer nearest-neighbor upscale into the gutter (GE hero uses 3×/4×).
    int scale, dw, dh, ox, oy;
    scaleInto(size, sprite, scale, dw, dh, ox, oy);
    const int dx = x + ox;
    const int dy = y + oy;
    // Always per-pixel so item chroma keys leave the page/vignette showing.
    // pgm_read_word is fine for both PROGMEM and RAM sprites on ESP32.
    for (int sy = 0; sy < sprite.h; sy++) {
      for (int sx = 0; sx < sprite.w; sx++) {
        const uint16_t c = pgm_read_word(sprite.pixels + sy * sprite.w + sx);
        if (c == kChroma) continue;
        if (scale == 1) {
          tft.drawPixel(dx + sx, dy + sy, c);
        } else {
          tft.fillRect(dx + sx * scale, dy + sy * scale, scale, scale, c);
        }
      }
    }
    return;
  }
  drawLetterGutter(tft, x, y, size, letter, bg, muted, text);
}

void drawOrLetterSoftCircle(TFT_eSPI& tft, int x, int y, int size, const Sprite& sprite,
                            char letter, uint16_t bg, uint16_t muted, uint16_t text) {
  if (size < 8) size = 8;
  if (!(sprite.pixels && sprite.w > 0 && sprite.h > 0)) {
    // Letter fallback: round muted disc instead of a square gutter.
    const int cx = x + size / 2;
    const int cy = y + size / 2;
    const int r = size / 2 - 1;
    tft.fillCircle(cx, cy, r, muted);
    if (!letter) letter = '?';
    fonts::use(tft, fonts::Id::Tiny);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(text, muted);
    char buf[2] = {letter, '\0'};
    if (letter >= 'a' && letter <= 'z') buf[0] = static_cast<char>(letter - 'a' + 'A');
    tft.drawString(buf, cx, cy);
    tft.setTextColor(text, bg);
    return;
  }

  int scale, dw, dh, ox, oy;
  scaleInto(size, sprite, scale, dw, dh, ox, oy);
  // Soft rim ~3 px wide so the clip reads round, not a hard cookie-cutter.
  const int rOuter = size / 2;
  const int rInner = rOuter > 3 ? rOuter - 3 : rOuter;
  const int rOuter2 = rOuter * rOuter;
  const int rInner2 = rInner * rInner;
  const int half = size / 2;

  for (int py = 0; py < size; py++) {
    const int dy = py - half;
    const int dy2 = dy * dy;
    for (int px = 0; px < size; px++) {
      const int dx = px - half;
      const int dist2 = dx * dx + dy2;
      if (dist2 > rOuter2) continue;  // fully outside — leave page bg

      const int sx = (px - ox) / scale;
      const int sy = (py - oy) / scale;
      if (sx < 0 || sy < 0 || sx >= sprite.w || sy >= sprite.h) continue;
      const uint16_t sample = pgm_read_word(sprite.pixels + sy * sprite.w + sx);
      // Chroma = inventory hole — leave the gray vignette underneath.
      if (sample == kChroma) continue;

      uint16_t c = sample;
      if (dist2 > rInner2) {
        // Feather: approximate coverage from squared radii (no sqrt).
        const int span = rOuter2 - rInner2;
        const int a = span > 0 ? (255 * (rOuter2 - dist2)) / span : 0;
        c = blend565(c, bg, static_cast<uint8_t>(a < 0 ? 0 : (a > 255 ? 255 : a)));
      }
      tft.drawPixel(x + px, y + py, c);
    }
  }
}

}  // namespace icons
}  // namespace osrs
