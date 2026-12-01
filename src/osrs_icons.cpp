#include "osrs_icons.h"

#include "fonts.h"
#include "theme.h"

namespace osrs {
namespace icons {

Sprite item(uint32_t /*id*/) { return {}; }
Sprite skill(uint8_t /*skillId*/) { return {}; }
Sprite boss(const char* /*activityOrLabel*/) { return {}; }

void drawOrLetter(TFT_eSPI& tft, int x, int y, int size, const Sprite& sprite, char letter,
                  uint16_t bg, uint16_t muted, uint16_t text) {
  if (size < 8) size = 8;
  if (sprite.pixels && sprite.w > 0 && sprite.h > 0) {
    // Center the sprite in the gutter square.
    const int dx = x + (size - sprite.w) / 2;
    const int dy = y + (size - sprite.h) / 2;
    tft.pushImage(dx, dy, sprite.w, sprite.h, sprite.pixels);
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
  // Restore typical draw assumptions for callers.
  tft.setTextColor(text, bg);
}

}  // namespace icons
}  // namespace osrs
