// OSRS icon lookup. Skills may be PROGMEM-baked; boss / GE item sprites come
// from the on-demand RAM/NVS cache (configured entries only). Letter fallback
// when missing.
#pragma once
#include <Arduino.h>
#include <TFT_eSPI.h>

namespace osrs {
namespace icons {

struct Sprite {
  const uint16_t* pixels;  // RGB565, row-major, PROGMEM (or nullptr)
  int w;
  int h;
};

// Item bake chroma key (magenta). Draw skips these so the page/vignette shows.
constexpr uint16_t kChroma = 0xF81F;

// Returns a sprite when cached (or baked for skills); otherwise pixels == nullptr.
Sprite item(uint32_t id);
Sprite skill(uint8_t skillId);
Sprite boss(const char* activityOrLabel);

// Draw a sprite, or a muted letter square of the same size when missing.
// Always occupies `size`×`size` so layout gutters stay fixed.
void drawOrLetter(TFT_eSPI& tft, int x, int y, int size, const Sprite& sprite, char letter,
                  uint16_t bg, uint16_t muted, uint16_t text);

// Same as drawOrLetter, but soft-clips the sprite to a circle (feathered rim
// blends into bg). Outside the circle nothing is drawn — no square edges.
void drawOrLetterSoftCircle(TFT_eSPI& tft, int x, int y, int size, const Sprite& sprite,
                            char letter, uint16_t bg, uint16_t muted, uint16_t text);

}  // namespace icons
}  // namespace osrs
