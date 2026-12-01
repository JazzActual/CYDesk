#include "settings.h"

#include <Preferences.h>

#include "home_strip.h"
#include "osrs_helpers.h"
#include "theme.h"

namespace {
// Preferences groups keys into "namespaces" (max 15 chars). Keys are max 15 chars too.
constexpr const char* NVS_NAMESPACE = "cydesk";

// One-shot remap from the pre-Combat/Skills packing:
//   … GE@7 Hiscores@8 Boss@9 Status@10
// to:
//   … GE@7 Hiscores@8 Combat@9 Skills@10 Boss@11 Status@12
// Previous logic remapped whenever bits 11/12 were clear, which also matched
// "Combat+Skills on, Status not yet persisted" and wiped those pages every boot.
struct ScreenMigrateResult {
  uint16_t screens;
  bool dirty;  // caller should write scrbits + scrmig2 back to NVS
};

ScreenMigrateResult migrateScreens(Preferences& prefs) {
  ScreenMigrateResult out{Settings::SCREENS_DEFAULT, false};
  const bool done = prefs.isKey("scrmig2") && prefs.getBool("scrmig2", false);

  if (prefs.isKey("scrbits")) {
    out.screens = prefs.getUShort("scrbits", Settings::SCREENS_DEFAULT);
    if (!done) {
      // First boot on Combat/Skills firmware: Status never lived at bit 12.
      if ((out.screens & (1u << ScreenStatus)) == 0) {
        const bool hadBoss = (out.screens & (1u << 9)) != 0;
        const bool hadHiscores = (out.screens & (1u << ScreenOsrsHiscores)) != 0;
        out.screens &= ~static_cast<uint16_t>((1u << 9) | (1u << 10));
        if (hadBoss) out.screens |= 1u << ScreenOsrsBoss;
        // Old desks with Hiscores on also get Skills (Combat UI is Hiscores bit).
        if (hadHiscores) out.screens |= 1u << ScreenOsrsSkills;
        Serial.printf("[screens] remapped Boss/Status → Combat/Skills packing\n");
      }
      out.dirty = true;  // stamp scrmig2 even when no bit move was needed
    }
  } else if (prefs.isKey("screens")) {
    const uint8_t legacy = prefs.getUChar("screens", 0xFF);
    if (legacy == 0xFF || legacy == 0x7F) {
      out.screens = Settings::SCREENS_DEFAULT;
    } else {
      // Keep Home..Repos (bits 0–6). Old Status bit 7 is discarded.
      out.screens = static_cast<uint16_t>(legacy & 0x7Fu);
    }
    out.dirty = true;
  } else {
    out.dirty = !done;
  }

  out.screens &= Settings::SCREENS_ALL;
  // Legacy all-on values written before OSRS existed should not force OSRS on.
  if (out.screens == 0x00FFu || out.screens == 0x007Fu) {
    out.screens = Settings::SCREENS_DEFAULT;
    out.dirty = true;
  }
  // Fold the short-lived separate Combat bit into Hiscores (now the Combat page).
  if ((out.screens & (1u << ScreenOsrsCombat)) != 0) {
    out.screens |= 1u << ScreenOsrsHiscores;
    out.screens &= ~static_cast<uint16_t>(1u << ScreenOsrsCombat);
    out.dirty = true;
  }
  out.screens |= 1u << ScreenStatus;
  if ((out.screens & ~(1u << ScreenStatus)) == 0) out.screens |= 1u << ScreenHome;
  return out;
}
}  // namespace

void Settings::load() {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, /*readOnly=*/true);
  name       = prefs.getString("name", "");
  zip        = prefs.getString("zip", "");
  // Saved before countries existed = a US ZIP.
  country    = prefs.isKey("country") ? prefs.getString("country", "US") : "US";
  if (country.length() != 2) country = "US";
  geoQuery   = prefs.isKey("geoq") ? prefs.getString("geoq", "") : "";
  geoFor     = prefs.isKey("geofor") ? prefs.getString("geofor", "") : "";
  weatherKey = prefs.getString("wkey", "");
  // isKey first: getString logs an error when the key has never been saved.
  wdgKey     = prefs.isKey("wdgkey") ? prefs.getString("wdgkey", "") : "";
  wigleName  = prefs.isKey("wiglname") ? prefs.getString("wiglname", "") : "";
  wigleToken = prefs.isKey("wigltoken") ? prefs.getString("wigltoken", "") : "";
  wardriftUser = prefs.isKey("warduser") ? prefs.getString("warduser", "") : "";
  wardriftPass = prefs.isKey("wardpass") ? prefs.getString("wardpass", "") : "";
  githubRepos = prefs.isKey("ghrepos") ? prefs.getString("ghrepos", "") : "";
  osrsRsn = prefs.isKey("osrsrsn") ? prefs.getString("osrsrsn", "") : "";
  osrsWatch = prefs.isKey("osrswatch") ? prefs.getString("osrswatch", "") : "";
  // Cap at MAX_BOSSES (3) so a older 4-line NVS list trims on load.
  osrsBosses = osrs::normalizeBossesText(prefs.isKey("osrsbosses") ? prefs.getString("osrsbosses", "")
                                                                  : "");
  osrsMode = prefs.isKey("osrsmode") ? prefs.getUChar("osrsmode", 0) : 0;
  osrsGeMinutes = prefs.isKey("osrsgemin") ? prefs.getUChar("osrsgemin", 15) : 15;
  osrsHiscoresMinutes = prefs.isKey("osrshmin") ? prefs.getUChar("osrshmin", 30) : 30;
  if (osrsMode > 4) osrsMode = 0;
  if (osrsGeMinutes < 5) osrsGeMinutes = 5;
  if (osrsGeMinutes > 60) osrsGeMinutes = 60;
  if (osrsHiscoresMinutes < 15) osrsHiscoresMinutes = 15;
  if (osrsHiscoresMinutes > 120) osrsHiscoresMinutes = 120;
  wigleMinute = prefs.isKey("wiglmin") ? prefs.getUShort("wiglmin", 4 * 60) : 4 * 60;
  if (wigleMinute > 23 * 60 + 59) wigleMinute = 4 * 60;
  fahrenheit = prefs.getBool("fahrenheit", true);
  clock24h   = prefs.getBool("clock24h", false);
  petAnimal  = prefs.getUChar("pet", static_cast<uint8_t>(PetAnimal::Fox));
  petMode    = prefs.getUChar("petmode", static_cast<uint8_t>(PetMode::Reacts));
  // isKey first: getUInt logs an error when the key has never been saved.
  accent     = prefs.isKey("accent") ? prefs.getUInt("accent", theme::DEFAULT_ACCENT)
                                     : theme::DEFAULT_ACCENT;
  accent &= 0xFFFFFFu;
  ledOn = prefs.isKey("ledon") ? prefs.getBool("ledon", false) : false;
  ledColor = prefs.isKey("ledcolor") ? prefs.getUInt("ledcolor", 0x00E5FFu) : 0x00E5FFu;
  ledColor &= 0xFFFFFFu;
  ledBrightness = prefs.isKey("ledbright") ? prefs.getUChar("ledbright", 40) : 40;
  if (ledBrightness < 1 || ledBrightness > 100) ledBrightness = 40;
  const ScreenMigrateResult migrated = migrateScreens(prefs);
  screens = migrated.screens;
  // Home strip pack (source + three fields). No key yet = never configured =
  // stay Off so fresh installs and upgraded desks without a choice show no
  // strip. A saved pack keeps the user's source (including an explicit Off).
  if (prefs.isKey("hstrip")) {
    const uint32_t strip = prefs.getUInt("hstrip", 0);
    homeStripSource = static_cast<uint8_t>(strip & 0xFFu);
    homeStripField[0] = static_cast<uint8_t>((strip >> 8) & 0xFFu);
    homeStripField[1] = static_cast<uint8_t>((strip >> 16) & 0xFFu);
    homeStripField[2] = static_cast<uint8_t>((strip >> 24) & 0xFFu);
  } else {
    homeStripSource = static_cast<uint8_t>(HomeStripSource::Off);
    homeStripField[0] = homeStripField[1] = homeStripField[2] = 0;
  }
  if (petAnimal > static_cast<uint8_t>(PetAnimal::Bear)) petAnimal = static_cast<uint8_t>(PetAnimal::Fox);
  if (petMode > static_cast<uint8_t>(PetMode::Reacts)) petMode = static_cast<uint8_t>(PetMode::Reacts);
  home_strip::clamp(*this);
  theme::setAccent(accent);
  placeLabel = prefs.getString("place", "");
  const bool dropBadge = prefs.isKey("badge");
  // Nearby-name alerts were removed: Bluetooth left too little memory for HTTPS.
  const bool dropBle = prefs.isKey("blenames");
  const bool stampScreens = migrated.dirty;
  prefs.end();
  // Persist remapped screen bits + one-shot migrate stamp, and drop legacy keys.
  if (dropBadge || dropBle || stampScreens) {
    Preferences wipe;
    wipe.begin(NVS_NAMESPACE, /*readOnly=*/false);
    if (dropBadge) wipe.remove("badge");
    if (dropBle) wipe.remove("blenames");
    if (stampScreens) {
      wipe.putUShort("scrbits", screens);
      wipe.putBool("scrmig2", true);
      wipe.remove("screens");  // legacy 8-bit key
      Serial.printf("[screens] saved mask 0x%04x (Combat=%d Skills=%d Boss=%d)\n", screens,
                    screenOn(ScreenOsrsHiscores) ? 1 : 0, screenOn(ScreenOsrsSkills) ? 1 : 0,
                    screenOn(ScreenOsrsBoss) ? 1 : 0);
    }
    wipe.end();
  }
  Serial.printf("[screens] mask 0x%04x GE=%d Combat=%d Skills=%d Boss=%d\n", screens,
                screenOn(ScreenOsrsGe) ? 1 : 0, screenOn(ScreenOsrsHiscores) ? 1 : 0,
                screenOn(ScreenOsrsSkills) ? 1 : 0, screenOn(ScreenOsrsBoss) ? 1 : 0);
}

void Settings::save() const {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, /*readOnly=*/false);
  prefs.putString("name", name);
  prefs.putString("zip", zip);
  prefs.putString("country", country);
  prefs.putString("geoq", geoQuery);
  prefs.putString("geofor", geoFor);
  prefs.putString("wkey", weatherKey);
  prefs.remove("badge");  // image addresses are no longer used
  prefs.putString("wdgkey", wdgKey);
  prefs.putString("wiglname", wigleName);
  prefs.putString("wigltoken", wigleToken);
  prefs.putString("warduser", wardriftUser);
  prefs.putString("wardpass", wardriftPass);
  prefs.putString("ghrepos", githubRepos);
  prefs.putString("osrsrsn", osrsRsn);
  prefs.putString("osrswatch", osrsWatch);
  prefs.putString("osrsbosses", osrs::normalizeBossesText(osrsBosses));
  prefs.putUChar("osrsmode", osrsMode);
  prefs.putUChar("osrsgemin", osrsGeMinutes);
  prefs.putUChar("osrshmin", osrsHiscoresMinutes);
  prefs.remove("blenames");
  prefs.remove("wardkey");  // an upload key cannot read the dashboard
  prefs.putUShort("wiglmin", wigleMinute);
  prefs.putBool("fahrenheit", fahrenheit);
  prefs.putBool("clock24h", clock24h);
  prefs.putUChar("pet", petAnimal);
  prefs.putUChar("petmode", petMode);
  prefs.putUShort("scrbits", screens);
  prefs.putBool("scrmig2", true);
  prefs.remove("screens");  // legacy 8-bit key
  prefs.putUInt("accent", accent & 0xFFFFFFu);
  prefs.putBool("ledon", ledOn);
  prefs.putUInt("ledcolor", ledColor & 0xFFFFFFu);
  prefs.putUChar("ledbright", ledBrightness);
  const uint32_t strip = static_cast<uint32_t>(homeStripSource) |
                         (static_cast<uint32_t>(homeStripField[0]) << 8) |
                         (static_cast<uint32_t>(homeStripField[1]) << 16) |
                         (static_cast<uint32_t>(homeStripField[2]) << 24);
  prefs.putUInt("hstrip", strip);
  prefs.putString("place", placeLabel);
  prefs.remove("city");  // left over from before the switch to ZIP codes
  prefs.end();
}
