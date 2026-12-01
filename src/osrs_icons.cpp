#include "osrs_icons.h"

#include <string.h>

#include "fonts.h"
#include "osrs_icon_data.h"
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
  Serial.printf("[osrs-icons] baked skills %u/%u items %u bosses %u\n",
                static_cast<unsigned>(skills), static_cast<unsigned>(data::kSkillCount),
                static_cast<unsigned>(data::kItemCount),
                static_cast<unsigned>(data::kBossCount));
}
}  // namespace

Sprite item(uint32_t id) {
  logOnce();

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
  if (!activityOrLabel || !activityOrLabel[0]) return Sprite{nullptr, 0, 0};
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
    int scale = size / sprite.w;
    const int scaleH = size / sprite.h;
    if (scaleH < scale) scale = scaleH;
    if (scale < 1) scale = 1;
    const int dw = sprite.w * scale;
    const int dh = sprite.h * scale;
    const int dx = x + (size - dw) / 2;
    const int dy = y + (size - dh) / 2;
    if (scale == 1) {
      // pushImage needs byte-swap on this panel; fillRect does not.
      const bool prev = tft.getSwapBytes();
      tft.setSwapBytes(true);
      tft.pushImage(dx, dy, sprite.w, sprite.h, sprite.pixels);
      tft.setSwapBytes(prev);
    } else {
      for (int sy = 0; sy < sprite.h; sy++) {
        for (int sx = 0; sx < sprite.w; sx++) {
          const uint16_t c = pgm_read_word(sprite.pixels + sy * sprite.w + sx);
          tft.fillRect(dx + sx * scale, dy + sy * scale, scale, scale, c);
        }
      }
    }
    return;
  }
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

}  // namespace icons
}  // namespace osrs
