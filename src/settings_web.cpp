#include "settings_web.h"

#include <math.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>

#include "github_service.h"
#include "home_strip.h"
#include "location.h"
#include "osrs_helpers.h"
#include "ota.h"
#include "rgb_led.h"
#include "theme.h"

namespace settings_web {
namespace {

WebServer server(80);
Settings* settings = nullptr;
const String* placeError = nullptr;
bool running = false;
bool changed = false;
bool iconTestRequested = false;

// Makes user text safe to put inside HTML (so a name like <b> can't break the page).
String escapeHtml(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (char c : in) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out += c;
    }
  }
  return out;
}

// "#00e5ff" from the 24-bit color stored in flash. The color input needs
// exactly this form.
String hexColor(uint32_t rgb24) {
  char buf[8];
  snprintf(buf, sizeof(buf), "#%06x", rgb24 & 0xFFFFFFu);
  return String(buf);
}

// Relative luminance, 0 = black, 1 = white. Used so the Save button's text
// stays readable on a dark accent as well as on cyan.
float channel(uint8_t c) {
  const float x = c / 255.f;
  return x <= 0.04045f ? x / 12.92f : powf((x + 0.055f) / 1.055f, 2.4f);
}

float relLuma(uint32_t rgb24) {
  return 0.2126f * channel((rgb24 >> 16) & 255) + 0.7152f * channel((rgb24 >> 8) & 255) +
         0.0722f * channel(rgb24 & 255);
}

float contrast(float a, float b) {
  const float hi = a > b ? a : b;
  const float lo = a > b ? b : a;
  return (hi + 0.05f) / (lo + 0.05f);
}

// Navy when that reads more clearly on the accent, otherwise the off-white.
const char* onAccent(uint32_t rgb24) {
  const float L = relLuma(rgb24);
  const float navy = relLuma(0x0A1018);
  const float paper = relLuma(0xE6EDF3);
  return contrast(L, navy) >= contrast(L, paper) ? "#0a1018" : "#e6edf3";
}

// Accepts the value an <input type="color"> submits: "#rrggbb".
// "04:00" or "4:00" -> minutes after midnight.
bool parseClockTime(const String& in, uint16_t& out) {
  int hour = -1;
  int minute = -1;
  if (sscanf(in.c_str(), "%d:%d", &hour, &minute) != 2) return false;
  if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return false;
  out = static_cast<uint16_t>(hour * 60 + minute);
  return true;
}

String clockTime(uint16_t minuteOfDay) {
  char buf[6];
  snprintf(buf, sizeof(buf), "%02u:%02u", minuteOfDay / 60, minuteOfDay % 60);
  return String(buf);
}

bool parseHexColor(const String& in, uint32_t& out) {
  if (in.length() != 7 || in.charAt(0) != '#') return false;
  for (int i = 1; i < 7; i++) {
    if (!isxdigit(static_cast<unsigned char>(in.charAt(i)))) return false;
  }
  out = strtoul(in.c_str() + 1, nullptr, 16) & 0xFFFFFFu;
  return true;
}

// Section header with page enable on the right. Same screenN names as before.
String panelHead(const char* title, const char* id, uint8_t screenIndex, bool checked) {
  String h = "<div class='panel-head'><h2>";
  h += title;
  h += "</h2><label class='panel-enable'><input type='checkbox' id='";
  h += id;
  h += "' name='screen";
  h += String(screenIndex);
  h += "' value='1'";
  if (checked) h += " checked";
  h += "> On</label></div>";
  return h;
}

// Master enable that is not a screen bit (Wardriving / OSRS).
String panelMaster(const char* title, const char* id, const char* name, bool checked) {
  String h = "<div class='panel-head'><h2>";
  h += title;
  h += "</h2><label class='panel-enable'><input type='checkbox' id='";
  h += id;
  h += "' name='";
  h += name;
  h += "' value='1'";
  if (checked) h += " checked";
  h += "> On</label></div>";
  return h;
}

// Styling to match the desk buddy: navy, the saved accent, and pink for errors.
// --accent is filled in per request so the page opens in the saved color.
const char PAGE_HEAD[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>CYDesk settings</title>
<style>
 body{background:#0a1018;color:#e6edf3;font-family:-apple-system,system-ui,sans-serif;margin:0;padding:20px;max-width:520px;accent-color:var(--accent,#00e5ff)}
 h1{color:var(--accent,#00e5ff);font-size:22px;margin:0 0 4px}
 .sub{color:#5d7b8c;font-size:13px;margin-bottom:18px}
 label{display:block;color:#5d7b8c;font-size:12px;letter-spacing:.08em;text-transform:uppercase;margin:16px 0 6px}
 input[type=text],input[type=password],textarea{width:100%;box-sizing:border-box;background:#0f2531;color:#e6edf3;
   border:1px solid #1d3a4a;border-radius:8px;padding:10px;font-size:16px}
 input[type=text]:focus,input[type=password]:focus,input[type=time]:focus,textarea:focus{border-color:var(--accent,#00e5ff);outline:none}
 textarea{min-height:88px;resize:vertical}
 input[type=time]{width:160px;box-sizing:border-box;background:#0f2531;color:#e6edf3;
   border:1px solid #1d3a4a;border-radius:8px;padding:10px;font-size:16px;color-scheme:dark}
 .units label{display:inline;text-transform:none;letter-spacing:0;color:#e6edf3;font-size:16px;margin-right:18px}
 .screens label{display:block;text-transform:none;letter-spacing:0;color:#e6edf3;font-size:16px;margin:8px 0}
 select{width:100%;box-sizing:border-box;background:#0f2531;color:#e6edf3;
   border:1px solid #1d3a4a;border-radius:8px;padding:10px;font-size:16px}
 select:focus{border-color:var(--accent,#00e5ff);outline:none}
 .hint{color:#5d7b8c;font-size:12px;margin-top:4px}
 .hint code{color:#9eb6c4}
 .panel{margin-top:18px;padding:12px 14px 10px;background:#0c1822;border:1px solid #1d3a4a;border-radius:10px}
 .panel>h2,.panel-head h2{color:var(--accent,#00e5ff);font-size:14px;font-weight:600;letter-spacing:.06em;
   text-transform:uppercase;margin:0 0 6px}
 .panel-head{display:flex;align-items:center;justify-content:space-between;gap:12px;margin:0 0 6px}
 .panel-head h2{margin:0}
 .panel-enable{display:inline-flex;align-items:center;gap:8px;margin:0!important;
   text-transform:none;letter-spacing:0;color:#e6edf3;font-size:15px;font-weight:500;cursor:pointer}
 .panel-enable input{width:18px;height:18px}
 .panel-enables{display:flex;flex-wrap:wrap;gap:4px 14px;align-items:center}
 .panel>.sub{margin:0 0 10px}
 .panel-body label{display:block;color:#5d7b8c;font-size:12px;letter-spacing:.08em;
   text-transform:uppercase;margin:12px 0 6px}
 .panel-body label:first-of-type{margin-top:4px}
 .panel[hidden],.panel-body[hidden],.nested[hidden]{display:none!important}
 .nested{margin-top:12px;padding:10px 12px;background:#0f2531;border:1px solid #1d3a4a;border-radius:8px}
 .nested+.nested{margin-top:10px}
 .nested .panel-head{margin-bottom:4px}
 .nested>.sub{margin:0 0 8px;color:#5d7b8c;font-size:13px}
 .linkrow{margin-top:6px;font-size:13px}
 .linkrow a{margin-right:14px}
 .color-row{display:flex;align-items:center;gap:12px}
 input[type=color]{width:72px;height:42px;padding:3px;background:#0f2531;border:1px solid #1d3a4a;border-radius:8px}
 #accent-hex{font-size:16px;letter-spacing:.04em}
 button{margin-top:22px;width:100%;background:var(--accent,#00e5ff);color:var(--on-accent,#0a1018);border:0;border-radius:8px;padding:12px;font-size:17px;font-weight:600}
 .status{background:#0f2531;border-radius:8px;padding:10px 12px;font-size:14px;line-height:1.6}
 .ok{color:var(--accent,#00e5ff)}.bad{color:#ff2d95}.wait{color:#5d7b8c}
 a{color:var(--accent,#00e5ff)}
 input[type=range]{flex:1;min-width:0}
 .swatches{display:flex;flex-wrap:wrap;gap:8px;margin-top:10px}
 .swatches button{margin:0;width:34px;height:34px;padding:0;border-radius:50%;border:2px solid #1d3a4a}
 .swatches button.text{width:auto;border-radius:8px;padding:0 12px;font-size:14px;font-weight:500;
   background:#0f2531;color:#e6edf3}
</style></head><body>
)HTML";

// Updates the page as the picker moves, before Save is pressed. Also keeps
// the Home-strip field menus in sync with the chosen source.
const char PAGE_SCRIPT[] PROGMEM = R"HTML(<script>
(function(){
  var picker=document.getElementById('accent');
  var hex=document.getElementById('accent-hex');
  var root=document.documentElement;
  function channel(c){c=c/255;return c<=0.04045?c/12.92:Math.pow((c+0.055)/1.055,2.4);}
  function luma(h){
    var n=parseInt(h.slice(1),16);
    return 0.2126*channel((n>>16)&255)+0.7152*channel((n>>8)&255)+0.0722*channel(n&255);
  }
  function contrast(a,b){var hi=a>b?a:b, lo=a>b?b:a; return (hi+0.05)/(lo+0.05);}
  var navy=luma('#0a1018'), paper=luma('#e6edf3');
  function apply(){
    var c=picker.value;
    var L=luma(c);
    root.style.setProperty('--accent', c);
    root.style.setProperty('--on-accent', contrast(L,navy)>=contrast(L,paper)?'#0a1018':'#e6edf3');
    hex.textContent=c.toUpperCase();
  }
  picker.addEventListener('input', apply);
  apply();

  var fields=window.CYDESK_STRIP_FIELDS||{};
  var stripSrc=document.getElementById('hstripsrc');
  var lineSelects=[0,1,2].map(function(i){return document.getElementById('hstrip'+i);});
  var linesBox=document.getElementById('hstrip-lines');
  var osrsLines=document.getElementById('hstrip-osrs-lines');
  function selectedSource(){ return stripSrc ? stripSrc.value : '0'; }
  function refill(keepValues){
    var src=selectedSource();
    var isOsrs=src==='4';
    var on=src!=='0' && !isOsrs;
    if(linesBox){ linesBox.hidden=!on; linesBox.style.display=on?'':'none'; }
    if(osrsLines){ osrsLines.hidden=!isOsrs; osrsLines.style.display=isOsrs?'':'none'; }
    if(isOsrs || src==='0') return;
    var list=fields[src]||[];
    lineSelects.forEach(function(sel, idx){
      if(!sel) return;
      var fallback=String(list.length?Math.min(idx, list.length-1):0);
      var want=keepValues ? (sel.getAttribute('data-current')||fallback) : fallback;
      sel.innerHTML='';
      list.forEach(function(pair){
        var o=document.createElement('option');
        o.value=pair[0]; o.textContent=pair[1];
        if(pair[0]===want) o.selected=true;
        sel.appendChild(o);
      });
      if(sel.options.length && sel.selectedIndex<0) sel.selectedIndex=Math.min(idx, sel.options.length-1);
    });
  }
  if(stripSrc) stripSrc.addEventListener('change', function(){refill(false);});
  refill(true);
})();
</script>)HTML";

// Postal code box hint follows the chosen country. The LED controls send a
// preview to the desk while they move (not saved until Save is pressed).
const char PAGE_SCRIPT_2[] PROGMEM = R"HTML(<script>
(function(){
  var country=document.getElementById('country');
  var zip=document.getElementById('zip');
  var zipLabel=document.getElementById('zip-label');
  function hint(){
    var o=country.options[country.selectedIndex];
    zip.placeholder='e.g. '+(o.getAttribute('data-ex')||'');
    var other=country.value==='ZZ';
    zipLabel.textContent=other?'City name or lat,lon (for weather)':'Postal code (for weather)';
    zip.setAttribute('inputmode', country.value==='US'?'numeric':'text');
  }
  if(country&&zip){country.addEventListener('change', hint); hint();}

  var on=document.getElementById('ledon');
  var color=document.getElementById('ledcolor');
  var bright=document.getElementById('ledbright');
  var brightOut=document.getElementById('ledbright-out');
  var colorOut=document.getElementById('ledcolor-hex');
  if(!on||!color||!bright) return;
  var timer=null, busy=false, again=false;
  function send(){
    if(busy){again=true;return;}
    busy=true;
    var body='on='+(on.checked?1:0)+'&color='+encodeURIComponent(color.value)+'&bright='+bright.value;
    fetch('/led',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:body})
      .catch(function(){}).then(function(){busy=false; if(again){again=false; send();}});
  }
  function changed(){
    brightOut.textContent=bright.value+'%';
    colorOut.textContent=color.value.toUpperCase();
    clearTimeout(timer); timer=setTimeout(send, 60);
  }
  colorOut.textContent=color.value.toUpperCase();
  [on,color,bright].forEach(function(el){el.addEventListener('input', changed); el.addEventListener('change', changed);});
  document.querySelectorAll('.swatches button').forEach(function(b){
    b.addEventListener('click', function(e){
      e.preventDefault();
      var v=b.getAttribute('data-color');
      if(v==='accent') v=document.getElementById('accent').value;
      color.value=v; on.checked=true; changed();
    });
  });
})();
</script>)HTML";

// Master + nested section collapse. Fields stay in the DOM so Save keeps values.
const char PAGE_SCRIPT_OSRS[] PROGMEM = R"HTML(<script>
(function(){
  function on(el){return !!(el&&el.checked);}
  function show(el, yes){
    if(!el) return;
    if(yes){ el.hidden=false; el.style.display=''; }
    else { el.hidden=true; el.style.display='none'; }
  }
  function bindBody(cb, body){
    if(!cb||!body) return;
    function sync(){ show(body, on(cb)); }
    cb.addEventListener('change', sync);
    sync();
  }
  bindBody(document.getElementById('pg-wardriving'), document.getElementById('wardriving-body'));
  bindBody(document.getElementById('pg-wdgwars'), document.getElementById('wdgwars-body'));
  bindBody(document.getElementById('pg-wigle'), document.getElementById('wigle-body'));
  bindBody(document.getElementById('pg-wardrift'), document.getElementById('wardrift-body'));
  var stars=document.getElementById('pg-stars');
  var repos=document.getElementById('pg-repos');
  var ghBody=document.getElementById('github-body');
  function syncGh(){ show(ghBody, on(stars)||on(repos)); }
  [stars,repos].forEach(function(el){ if(el) el.addEventListener('change', syncGh); });
  syncGh();
  var osrsMaster=document.getElementById('pg-osrs');
  bindBody(osrsMaster, document.getElementById('osrs-body'));
  var ge=document.getElementById('osrs-pg-ge');
  var combat=document.getElementById('osrs-pg-combat');
  var skills=document.getElementById('osrs-pg-skills');
  var boss=document.getElementById('osrs-pg-boss');
  bindBody(ge, document.getElementById('osrs-ge-body'));
  bindBody(boss, document.getElementById('osrs-boss-body'));
  var account=document.getElementById('osrs-account-panel');
  function syncAccount(){
    show(account, on(osrsMaster)&&(on(combat)||on(skills)||on(boss)));
  }
  [osrsMaster,combat,skills,boss].forEach(function(el){ if(el) el.addEventListener('change', syncAccount); });
  syncAccount();
})();
</script>)HTML";

void handleRoot() {
  const Settings& s = *settings;
  const bool justSaved = server.hasArg("saved");
  const bool checking = s.isComplete() && s.placeLabel.isEmpty() && placeError->isEmpty();

  String html;
  html.reserve(28000);
  html += FPSTR(PAGE_HEAD);
  // The saved color, so the first paint matches the desk buddy before the
  // script runs. Dragging the picker updates the same variables live.
  html += "<style>:root{--accent:" + hexColor(s.accent) + ";--on-accent:" + onAccent(s.accent) +
          "}</style>";
  // While the board is still checking the ZIP/key, reload every 3 s to show the result.
  if (justSaved && checking) html += "<meta http-equiv='refresh' content='3;url=/?saved=1'>";

  html += "<h1>CYDesk settings</h1><div class='sub'>Saved on the desk buddy itself.</div>";

  // Status box
  html += "<div class='status'>";
  if (justSaved) html += "<div class='ok'>&#10003; Saved</div>";
  html += "Wi-Fi: <span class='ok'>" + escapeHtml(WiFi.SSID()) + "</span><br>Weather: ";
  if (s.placeLabel.length()) {
    html += "<span class='ok'>Found: " + escapeHtml(s.placeLabel) + "</span>";
  } else if (placeError->length()) {
    html += "<span class='bad'>" + escapeHtml(*placeError) + "</span>";
  } else if (checking) {
    html += "<span class='wait'>checking&hellip;</span>";
  } else {
    html += "<span class='wait'>needs a postal code and API key</span>";
  }
  html += "</div>";

  // The form
  html += "<form method='POST' action='/save'>";


  // --- Name ---
  html += "<div class='panel'><h2>Name</h2>"
          "<div class='sub'>Used in the greeting on Home.</div>"
          "<label for='name'>Your name</label>"
          "<input type='text' id='name' name='name' maxlength='20' value='" +
          escapeHtml(s.name) + "'></div>";

  // --- Weather ---
  html += "<div class='panel'><h2>Weather</h2>"
          "<div class='sub'>Location, API key, units, clock, and the Hourly page.</div>";
  html += "<label for='country'>Country</label><select id='country' name='country'>";
  const location::Country* chosen = location::findCountry(s.country);
  if (!chosen) chosen = location::findCountry(location::DEFAULT_COUNTRY);
  for (size_t i = 0; i < location::countryCount(); i++) {
    const location::Country& c = location::countryAt(i);
    html += String("<option value='") + c.code + "' data-ex='" + escapeHtml(c.example) + "'";
    if (&c == chosen) html += " selected";
    html += ">" + escapeHtml(c.name) + "</option>";
  }
  html += "</select>";
  const bool other = s.country == location::OTHER;
  html += String("<label for='zip' id='zip-label'>") +
          (other ? "City name or lat,lon (for weather)" : "Postal code") +
          "</label><input type='text' id='zip' name='zip' maxlength='64' autocomplete='postal-code' "
          "placeholder='e.g. " + escapeHtml(chosen->example) + "' value='" + escapeHtml(s.zip) + "'>";
  html += "<div class='hint'>US ZIP, UK and Canadian postcodes go straight to WeatherAPI. "
          "Other countries are looked up once on <a href='https://www.zippopotam.us/'>zippopotam.us</a>. "
          "Country not listed? Pick <i>Other</i> and type a city name or latitude,longitude.</div>";
  html += "<label for='wkey'>WeatherAPI.com key</label>"
          "<input type='password' id='wkey' name='wkey' maxlength='40' autocomplete='off' placeholder='";
  html += s.weatherKey.length() ? "saved &mdash; leave blank to keep it" : "paste your key";
  html += "'><div class='hint'>Free at <a href='https://www.weatherapi.com/signup.aspx'>weatherapi.com</a>"
          " &rarr; dashboard &rarr; API key.</div>";
  html += "<label>Temperature units</label><div class='units'>";
  html += String("<label><input type='radio' name='units' value='F'") +
          (s.fahrenheit ? " checked" : "") + "> &deg;F</label>";
  html += String("<label><input type='radio' name='units' value='C'") +
          (s.fahrenheit ? "" : " checked") + "> &deg;C</label></div>";
  html += "<label>Clock</label><div class='units'>";
  html += String("<label><input type='radio' name='clock' value='12'") +
          (s.clock24h ? "" : " checked") + "> 12-hour (1:07 PM)</label>";
  html += String("<label><input type='radio' name='clock' value='24'") +
          (s.clock24h ? " checked" : "") + "> 24-hour (13:07)</label></div>";
  html += "<div class='panel-head' style='margin-top:14px'><h2 style='font-size:13px'>Hourly page</h2>"
          "<label class='panel-enable'><input type='checkbox' id='pg-hourly' name='screen" +
          String(ScreenHourly) + "' value='1'";
  if (s.screenOn(ScreenHourly)) html += " checked";
  html += "> On</label></div>"
          "<div class='hint'>Home is always on. Status is always on.</div></div>";

  // --- Look ---
  html += "<div class='panel' id='look-panel'><h2>Look</h2>"
          "<div class='sub'>Accent and rear LED.</div>";
  html += "<label for='accent'>Accent color</label><div class='color-row'>"
          "<input type='color' id='accent' name='accent' value='" +
          hexColor(s.accent) + "'><span id='accent-hex'>" + hexColor(s.accent) +
          "</span></div>"
          "<div class='hint'>Colors the heading, links, choices, and Save button on this page, "
          "and the highlights on the desk buddy. Pink stays for errors, the umbrella, and sunset.</div>";
  html += "<label>Rear LED</label><div class='units'><label><input type='checkbox' id='ledon' "
          "name='ledon' value='1'";
  if (s.ledOn) html += " checked";
  html += "> On</label></div>";
  html += "<div class='color-row' style='margin-top:10px'>"
          "<input type='color' id='ledcolor' name='ledcolor' value='" +
          hexColor(s.ledColor) + "'><span id='ledcolor-hex'>" + hexColor(s.ledColor) +
          "</span></div>";
  html += "<div class='swatches'>";
  const char* swatches[] = {"#ff0000", "#ff6a00", "#ffd000", "#00ff40", "#00e5ff",
                            "#0040ff", "#a000ff", "#ff2d95", "#ffffff"};
  for (const char* sw : swatches) {
    html += String("<button type='button' data-color='") + sw + "' style='background:" + sw +
            "' aria-label='" + sw + "'></button>";
  }
  html += "<button type='button' class='text' data-color='accent'>Match accent</button></div>";
  html += "<div class='color-row' style='margin-top:12px'><input type='range' id='ledbright' "
          "name='ledbright' min='1' max='100' value='" +
          String(s.ledBrightness) + "'><span id='ledbright-out'>" + String(s.ledBrightness) +
          "%</span></div>";
  html += "<div class='hint'>The RGB LED on the back of the board. It changes on the desk as you "
          "pick, and keeps the color once you press Save (an unsaved try-out goes back after "
          "two minutes).</div></div>";

  // --- Home strip ---
  const uint8_t stripSrc = s.homeStripSource;
  const bool stripOsrs = stripSrc == static_cast<uint8_t>(HomeStripSource::Osrs);
  const bool stripPick = stripSrc != static_cast<uint8_t>(HomeStripSource::Off) && !stripOsrs;
  html += "<div class='panel'><h2>Home strip</h2>"
          "<div class='sub'>Optional numbers top-right on the Home screen. Off by default.</div>"
          "<label for='hstripsrc'>Source</label><select id='hstripsrc' name='hstripsrc'>";
  auto stripOpt = [&](uint8_t value, const char* label) {
    html += "<option value='" + String(value) + "'";
    if (stripSrc == value) html += " selected";
    html += ">" + String(label) + "</option>";
  };
  stripOpt(static_cast<uint8_t>(HomeStripSource::Off), "Off");
  stripOpt(static_cast<uint8_t>(HomeStripSource::Wdg), "WDGWars");
  stripOpt(static_cast<uint8_t>(HomeStripSource::Wigle), "WiGLE");
  stripOpt(static_cast<uint8_t>(HomeStripSource::Wardrift), "Wardrift");
  stripOpt(static_cast<uint8_t>(HomeStripSource::Osrs), "OSRS");
  html += "</select>";
  html += "<div id='hstrip-lines'";
  if (!stripPick) html += " hidden";
  html += ">";
  for (int i = 0; i < home_strip::LINES; i++) {
    html += "<label for='hstrip" + String(i) + "'>Line " + String(i + 1) + "</label>"
            "<select id='hstrip" + String(i) + "' name='hstrip" + String(i) + "' data-current='" +
            String(s.homeStripField[i]) + "'></select>";
  }
  html += "</div>";
  html += "<div id='hstrip-osrs-lines'";
  if (!stripOsrs) html += " hidden";
  html += " style='margin-top:12px'>"
          "<div class='hint' style='margin-bottom:8px'>When OSRS is selected, the strip shows these three fixed lines:</div>"
          "<label>Line 1</label><input type='text' value='Combat level' readonly>"
          "<label>Line 2</label><input type='text' value='Total level' readonly>"
          "<label>Line 3</label><input type='text' value='Total XP' readonly>"
          "</div>";
  html += "<div class='hint'>A tap on the strip opens that source's page.</div></div>";
  html += "<script>window.CYDESK_STRIP_FIELDS={";
  for (uint8_t src = 1; src <= static_cast<uint8_t>(HomeStripSource::Wardrift); src++) {
    if (src > 1) html += ",";
    html += "\"" + String(src) + "\":[";
    const auto source = static_cast<HomeStripSource>(src);
    const uint8_t n = home_strip::fieldCount(source);
    for (uint8_t f = 0; f < n; f++) {
      if (f) html += ",";
      html += "[\"" + String(f) + "\",\"" + escapeHtml(home_strip::fieldTitle(source, f)) + "\"]";
    }
    html += "]";
  }
  html += "};</script>";

  // --- Wardriving master ---
  const bool wardrivingOn = s.screenOn(ScreenBadge) || s.screenOn(ScreenWigle) ||
                            s.screenOn(ScreenWardrift);
  html += "<div class='panel'>";
  html += panelMaster("Wardriving", "pg-wardriving", "wardriving", wardrivingOn);
  html += "<div class='sub'>WDGWars, WiGLE, and Wardrift. Master Off hides all three; each service still has its own On switch.</div>";
  html += "<div class='panel-body' id='wardriving-body'";
  if (!wardrivingOn) html += " hidden";
  html += ">";

  html += "<div class='nested'>";
  html += panelHead("WDGWars", "pg-wdgwars", ScreenBadge, s.screenOn(ScreenBadge));
  html += "<div class='sub'>Stats page on the desk.</div>";
  html += "<div class='panel-body' id='wdgwars-body'";
  if (!s.screenOn(ScreenBadge)) html += " hidden";
  html += ">";
  html += "<label for='wdgkey'>API key</label>"
          "<input type='password' id='wdgkey' name='wdgkey' maxlength='80' autocomplete='off' placeholder='";
  html += s.wdgKey.length() ? "saved &mdash; leave blank to keep it" : "paste a key for this desk";
  html += "'><div class='hint'>Make a key on your WDGWars profile just for this desk. "
          "Leave blank to keep the saved key.</div>";
  if (s.wdgKey.length()) {
    html += "<div class='hint'><input type='checkbox' name='wdgclear' value='1'> "
            "Remove the saved WDGWars key</div>";
  }
  html += "</div></div>";

  const bool wigleSaved = s.wigleName.length() && s.wigleToken.length();
  html += "<div class='nested'>";
  html += panelHead("WiGLE", "pg-wigle", ScreenWigle, s.screenOn(ScreenWigle));
  html += "<div class='sub'>Rank and discoveries.</div>";
  html += "<div class='panel-body' id='wigle-body'";
  if (!s.screenOn(ScreenWigle)) html += " hidden";
  html += ">";
  html += "<label for='wiglname'>WiGLE API name</label>"
          "<input type='password' id='wiglname' name='wiglname' maxlength='48' autocomplete='off' placeholder='";
  html += s.wigleName.length() ? "saved &mdash; leave blank to keep it" : "paste the API name";
  html += "'>";
  html += "<label for='wigltoken'>WiGLE API token</label>"
          "<input type='password' id='wigltoken' name='wigltoken' maxlength='80' autocomplete='off' placeholder='";
  html += s.wigleToken.length() ? "saved &mdash; leave blank to keep it" : "paste the API token";
  html += "'><div class='hint'>From your WiGLE account page. Leave a box blank to keep what's saved.</div>";
  html += "<label for='wiglat'>Check WiGLE at</label>"
          "<input type='time' id='wiglat' name='wiglat' value='" +
          clockTime(s.wigleMinute) + "'>"
          "<div class='hint'>Once a day, at this time. If the desk is off then, it checks once "
          "the next time it is on.</div>";
  if (wigleSaved) {
    html += "<div class='hint'><input type='checkbox' name='wigleclear' value='1'> "
            "Remove the saved WiGLE login</div>";
  }
  html += "</div></div>";

  const bool wardriftSaved = s.wardriftUser.length() && s.wardriftPass.length();
  html += "<div class='nested'>";
  html += panelHead("Wardrift", "pg-wardrift", ScreenWardrift, s.screenOn(ScreenWardrift));
  html += "<div class='sub'>Dashboard stats from wardrift.net.</div>";
  html += "<div class='panel-body' id='wardrift-body'";
  if (!s.screenOn(ScreenWardrift)) html += " hidden";
  html += ">";
  html += "<label for='warduser'>Wardrift username</label>"
          "<input type='text' id='warduser' name='warduser' maxlength='30' autocomplete='off' value='" +
          escapeHtml(s.wardriftUser) + "'>";
  html += "<label for='wardpass'>Wardrift password</label>"
          "<input type='password' id='wardpass' name='wardpass' maxlength='80' autocomplete='off' placeholder='";
  html += s.wardriftPass.length() ? "saved &mdash; leave blank to keep it" : "password for wardrift.net";
  html += "'><div class='hint'>The API key is only for uploads, so it cannot load this page. "
          "The desk signs in with this username and password instead.</div>";
  if (wardriftSaved) {
    html += "<div class='hint'><input type='checkbox' name='wardclear' value='1'> "
            "Remove the saved Wardrift login</div>";
  }
  html += "</div></div>";

  html += "</div></div>";  // wardriving-body + panel

  // --- GitHub ---
  html += "<div class='panel' id='github-panel'>"
          "<div class='panel-head'><h2>GitHub</h2><div class='panel-enables'>";
  html += "<label class='panel-enable'><input type='checkbox' id='pg-stars' name='screen" +
          String(ScreenStars) + "' value='1'";
  if (s.screenOn(ScreenStars)) html += " checked";
  html += "> Stars</label>";
  html += "<label class='panel-enable'><input type='checkbox' id='pg-repos' name='screen" +
          String(ScreenRepos) + "' value='1'";
  if (s.screenOn(ScreenRepos)) html += " checked";
  html += "> Repos</label></div></div>";
  html += "<div class='sub'>Public repos only. No token.</div>";
  html += "<div class='panel-body' id='github-body'";
  if (!s.screenOn(ScreenStars) && !s.screenOn(ScreenRepos)) html += " hidden";
  html += ">";
  html += "<label for='ghrepos'>Repos</label>"
          "<textarea id='ghrepos' name='ghrepos' maxlength='200'>" +
          escapeHtml(s.githubRepos) + "</textarea>"
          "<div class='hint'>Up to four public repos, one per line, as owner/repo. "
          "The desk reads the star count every 15 minutes.</div></div></div>";

  // --- OSRS master ---
  const bool osrsOn = s.screenOn(ScreenOsrsGe) || s.screenOn(ScreenOsrsHiscores) ||
                      s.screenOn(ScreenOsrsSkills) || s.screenOn(ScreenOsrsBoss);
  html += "<div class='panel'>";
  html += panelMaster("Old School RuneScape", "pg-osrs", "osrsmaster", osrsOn);
  html += "<div class='sub'>Optional. Public hiscores and wiki prices only — no Jagex password. "
          "Master Off collapses everything; page toggles still collapse their own config.</div>";
  html += "<div class='panel-body' id='osrs-body'";
  if (!osrsOn) html += " hidden";
  html += ">";

  html += "<div class='nested'>";
  html += panelHead("Grand Exchange", "osrs-pg-ge", ScreenOsrsGe, s.screenOn(ScreenOsrsGe));
  html += "<div class='sub'>1–3 items. Extra lines are dropped.</div>";
  html += "<div class='panel-body' id='osrs-ge-body'";
  if (!s.screenOn(ScreenOsrsGe)) html += " hidden";
  html += ">";
  html += "<label for='osrswatch'>Watchlist</label>"
          "<textarea id='osrswatch' name='osrswatch' maxlength='160' rows='3'>" +
          escapeHtml(s.osrsWatch) + "</textarea>"
          "<div class='hint'>One per line: <code>id,name</code> — example "
          "<code>4151,Abyssal whip</code>.</div>"
          "<div class='linkrow'>"
          "<a href='https://prices.runescape.wiki/osrs' target='_blank' rel='noopener'>"
          "Find item ID (Wiki Prices)</a>"
          "<a href='https://oldschool.runescape.wiki/' target='_blank' rel='noopener'>"
          "OSRS Wiki</a></div>";
  html += "<label for='osrsgemin'>Refresh (minutes)</label>"
          "<input type='text' id='osrsgemin' name='osrsgemin' maxlength='3' inputmode='numeric' value='" +
          String(s.osrsGeMinutes) + "'>"
          "<div class='hint'>5–60. Default 15.</div></div></div>";

  html += "<div class='nested'>";
  html += panelHead("Combat", "osrs-pg-combat", ScreenOsrsHiscores, s.screenOn(ScreenOsrsHiscores));
  html += "<div class='sub'>Combat level and combat skills. Uses Account below.</div></div>";

  html += "<div class='nested'>";
  html += panelHead("Skills", "osrs-pg-skills", ScreenOsrsSkills, s.screenOn(ScreenOsrsSkills));
  html += "<div class='sub'>All skills. Uses Account below.</div></div>";

  html += "<div class='nested'>";
  html += panelHead("Boss KC", "osrs-pg-boss", ScreenOsrsBoss, s.screenOn(ScreenOsrsBoss));
  html += "<div class='sub'>Up to 3 bosses. Match the official hiscores activity name.</div>";
  html += "<div class='panel-body' id='osrs-boss-body'";
  if (!s.screenOn(ScreenOsrsBoss)) html += " hidden";
  html += ">";
  html += "<label for='osrsbosses'>Boss list</label>"
          "<textarea id='osrsbosses' name='osrsbosses' maxlength='240' rows='3'>" +
          escapeHtml(s.osrsBosses) + "</textarea>"
          "<div class='hint'>One per line: <code>Activity Name|Short</code> — example "
          "<code>Theatre of Blood|ToB</code>.</div></div></div>";

  html += "<div class='nested' id='osrs-account-panel'";
  if (!s.screenOn(ScreenOsrsHiscores) && !s.screenOn(ScreenOsrsSkills) &&
      !s.screenOn(ScreenOsrsBoss)) {
    html += " hidden";
  }
  html += "><h2>Account</h2>"
          "<div class='sub'>Shared by Combat, Skills, and Boss KC.</div>";
  html += "<label for='osrsrsn'>RuneScape name (RSN)</label>"
          "<input type='text' id='osrsrsn' name='osrsrsn' maxlength='12' value='" +
          escapeHtml(s.osrsRsn) + "' autocomplete='off' spellcheck='false'>"
          "<div class='hint'>Exact in-game name, including spaces.</div>";
  html += "<label for='osrsmode'>Hiscores mode</label><select id='osrsmode' name='osrsmode'>";
  const char* modeLabels[] = {"Main", "Ironman", "Hardcore", "Ultimate", "Group"};
  for (uint8_t m = 0; m <= 4; m++) {
    html += "<option value='" + String(m) + "'";
    if (s.osrsMode == m) html += " selected";
    html += ">" + String(modeLabels[m]) + "</option>";
  }
  html += "</select>";
  html += "<label for='osrshmin'>Hiscores refresh (minutes)</label>"
          "<input type='text' id='osrshmin' name='osrshmin' maxlength='3' inputmode='numeric' value='" +
          String(s.osrsHiscoresMinutes) + "'>"
          "<div class='hint'>15–120. Default 30.</div></div>";

  html += "</div></div>";  // osrs-body + panel

  html += "<label>Desk pet</label><div class='units'>";
  html += String("<label><input type='radio' name='petmode' value='off'") +
          (s.petMode == static_cast<uint8_t>(PetMode::Off) ? " checked" : "") + "> Off</label>";
  html += String("<label><input type='radio' name='petmode' value='idle'") +
          (s.petMode == static_cast<uint8_t>(PetMode::Idle) ? " checked" : "") + "> Idle</label>";
  html += String("<label><input type='radio' name='petmode' value='reacts'") +
          (s.petMode == static_cast<uint8_t>(PetMode::Reacts) ? " checked" : "") +
          "> Reacts to weather</label></div>";
  html += "<div class='hint'>Reacts: asleep at night, umbrella in the rain, sunglasses when it's clear.</div>";

  html += "<label>Animal</label><div class='units'>";
  html += String("<label><input type='radio' name='pet' value='none'") +
          (s.petAnimal == static_cast<uint8_t>(PetAnimal::None) ? " checked" : "") + "> None</label>";
  html += String("<label><input type='radio' name='pet' value='fox'") +
          (s.petAnimal == static_cast<uint8_t>(PetAnimal::Fox) ? " checked" : "") + "> Fox</label>";
  html += String("<label><input type='radio' name='pet' value='raccoon'") +
          (s.petAnimal == static_cast<uint8_t>(PetAnimal::Raccoon) ? " checked" : "") + "> Raccoon</label>";
  html += String("<label><input type='radio' name='pet' value='owl'") +
          (s.petAnimal == static_cast<uint8_t>(PetAnimal::Owl) ? " checked" : "") + "> Owl</label>";
  html += String("<label><input type='radio' name='pet' value='bear'") +
          (s.petAnimal == static_cast<uint8_t>(PetAnimal::Bear) ? " checked" : "") +
          "> Bear</label></div>";

  html += "<button type='submit'>Save to desk buddy</button></form>";

  html += "<h1 id='firmware' style='margin-top:28px;font-size:18px'>Firmware</h1>"
          "<div class='sub' style='margin-bottom:10px'>Running <code>" +
          String(ota::version()) + "</code> (" + String(ota::boardId()) + ", compiled " +
          String(ota::buildStamp()) + ").</div>";

  html += "<div class='status'>";
  if (ota::applyPending()) {
    html += "<div class='wait'>Updating on the desk &mdash; watch the screen. "
            "This page will stop responding until it reboots.</div>";
  } else if (ota::applyResult() == ota::ApplyResult::Failed) {
    html += "<div class='bad'>Update failed: " + escapeHtml(ota::applyMessage()) + "</div>";
  } else if (ota::checkResult() == ota::CheckResult::Available) {
    html += "<div class='ok'>Update available: <code>" + escapeHtml(ota::channelVersion()) +
            "</code>";
    if (ota::channelName()[0]) {
      html += " (" + escapeHtml(ota::channelName()) + ")";
    }
    html += "</div>You have <code>" + String(ota::version()) + "</code>.";
  } else if (ota::checkResult() == ota::CheckResult::UpToDate) {
    html += "<div class='ok'>" + escapeHtml(ota::checkMessage()) + "</div>";
  } else if (ota::checkResult() == ota::CheckResult::Failed) {
    html += "<div class='bad'>" + escapeHtml(ota::checkMessage()) + "</div>";
  } else {
    html += "<div class='wait'>Not checked yet this boot.</div>";
  }
  html += "</div>";

  html += "<form method='POST' action='/ota/check' style='margin-top:12px'>"
          "<button type='submit'>Check for updates</button></form>";
  if (ota::updateAvailable() && !ota::applyPending()) {
    html += "<form method='POST' action='/ota/update' style='margin-top:8px' "
            "onsubmit=\"return confirm('Update the desk now? Keep it powered on.');\">"
            "<button type='submit'>Update now</button></form>"
            "<form method='GET' action='/' style='margin-top:8px'>"
            "<button type='submit' style='background:#0f2531;color:#e6edf3;"
            "border:1px solid #5d7b8c'>Cancel</button></form>";
  }

  html += "<div class='hint' style='margin-top:14px'>"
          "Checks <a href='" +
          String(ota::CHANNEL_BASE) + "/" + String(ota::boardId()) +
          "/channel.json'>the published channel</a> for this board size. "
          "USB installer (leave Erase unchecked) and PlatformIO "
          "<code>espota</code> (password <code>" +
          String(ota::PASSWORD) + "</code>) still work as backups. "
          "<a href='https://jazzactual.github.io/CYDesk/'>Open the USB installer</a>."
          "</div>";

  html += "<p class='hint'>To change the Wi-Fi network, hold a finger on the screen for 5 seconds.</p>";
  html += FPSTR(PAGE_SCRIPT);
  html += FPSTR(PAGE_SCRIPT_2);
  html += FPSTR(PAGE_SCRIPT_OSRS);
  html += "</body></html>";

  // Avoid stale collapse JS after firmware updates (Safari likes to keep GET /).
  server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  server.sendHeader("Pragma", "no-cache");
  server.send(200, "text/html; charset=utf-8", html);
}

void handleOtaCheck() {
  ota::checkChannel();
  server.sendHeader("Location", "/#firmware");
  server.send(303);
}

void handleOtaUpdate() {
  if (!ota::updateAvailable()) {
    server.sendHeader("Location", "/#firmware");
    server.send(303);
    return;
  }
  // Reply first, then let loop() run the download so the browser gets a page.
  ota::requestApply();
  String html;
  html.reserve(800);
  html += FPSTR(PAGE_HEAD);
  html += "<style>:root{--accent:#00e5ff;--on-accent:#0a1018}</style>";
  html += "<h1>Updating</h1>"
          "<div class='status'>Watch the desk buddy. It downloads the new image, "
          "writes flash, and reboots. This page will stop responding.</div>"
          "<p class='hint'>When it is back on Wi-Fi, reopen "
          "<a href='/'>settings</a>.</p></body></html>";
  server.send(200, "text/html; charset=utf-8", html);
}

// Live LED preview from the settings page. Nothing is saved.
void handleLedPreview() {
  uint32_t color = settings->ledColor;
  parseHexColor(server.arg("color"), color);
  long bright = server.hasArg("bright") ? server.arg("bright").toInt() : settings->ledBrightness;
  if (bright < 1) bright = 1;
  if (bright > 100) bright = 100;
  rgb_led::preview(server.arg("on") == "1", color, static_cast<uint8_t>(bright));
  server.send(204);
}

void handleSave() {
  Settings& s = *settings;

  String zip = server.arg("zip");
  zip.trim();
  String country = server.arg("country");
  country.trim();
  country.toUpperCase();
  if (!location::findCountry(country)) {
    // Older page still open in a browser (no country box): keep what's saved.
    country = server.hasArg("country") ? String(location::DEFAULT_COUNTRY) : s.country;
  }
  String key = server.arg("wkey");
  key.trim();
  if (key.isEmpty()) key = s.weatherKey;  // blank = keep the saved key

  if (zip != s.zip || country != s.country || key != s.weatherKey) {
    s.placeLabel = "";  // location or key changed: check it again
  }
  s.zip = zip;
  s.country = country;
  s.weatherKey = key;
  s.name = server.arg("name");
  s.name.trim();
  String wdg = server.arg("wdgkey");
  wdg.trim();
  if (wdg.length()) s.wdgKey = wdg;
  else if (server.hasArg("wdgclear")) s.wdgKey = "";
  String wigleName = server.arg("wiglname");
  wigleName.trim();
  String wigleToken = server.arg("wigltoken");
  wigleToken.trim();
  if (server.hasArg("wigleclear")) {
    s.wigleName = "";
    s.wigleToken = "";
  } else {
    if (wigleName.length()) s.wigleName = wigleName;
    if (wigleToken.length()) s.wigleToken = wigleToken;
  }
  uint16_t wigleMinute = s.wigleMinute;
  if (parseClockTime(server.arg("wiglat"), wigleMinute)) s.wigleMinute = wigleMinute;
  s.wardriftUser = server.arg("warduser");
  s.wardriftUser.trim();
  String wardriftPass = server.arg("wardpass");
  wardriftPass.trim();
  if (server.hasArg("wardclear")) {
    s.wardriftUser = "";
    s.wardriftPass = "";
  } else if (wardriftPass.length()) {
    s.wardriftPass = wardriftPass;
  }
  s.githubRepos = github::normalizeRepos(server.arg("ghrepos"));
  s.osrsRsn = osrs::sanitizeRsn(server.arg("osrsrsn"));
  s.osrsWatch = osrs::normalizeWatchlistText(server.arg("osrswatch"));
  s.osrsBosses = osrs::normalizeBossesText(server.arg("osrsbosses"));
  s.osrsMode = static_cast<uint8_t>(server.arg("osrsmode").toInt());
  if (s.osrsMode > 4) s.osrsMode = 0;
  {
    int geMin = server.arg("osrsgemin").toInt();
    if (geMin < 5) geMin = 5;
    if (geMin > 60) geMin = 60;
    s.osrsGeMinutes = static_cast<uint8_t>(geMin);
  }
  {
    int hsMin = server.arg("osrshmin").toInt();
    if (hsMin < 15) hsMin = 15;
    if (hsMin > 120) hsMin = 120;
    s.osrsHiscoresMinutes = static_cast<uint8_t>(hsMin);
  }
  s.fahrenheit = server.arg("units") != "C";
  s.clock24h = server.arg("clock") == "24";
  const String mode = server.arg("petmode");
  s.petMode = mode == "off" ? static_cast<uint8_t>(PetMode::Off)
            : mode == "idle" ? static_cast<uint8_t>(PetMode::Idle)
                             : static_cast<uint8_t>(PetMode::Reacts);
  const String animal = server.arg("pet");
  s.petAnimal = animal == "none" ? static_cast<uint8_t>(PetAnimal::None)
              : animal == "raccoon" ? static_cast<uint8_t>(PetAnimal::Raccoon)
              : animal == "owl" ? static_cast<uint8_t>(PetAnimal::Owl)
              : animal == "bear" ? static_cast<uint8_t>(PetAnimal::Bear)
                                 : static_cast<uint8_t>(PetAnimal::Fox);
  uint32_t accent = s.accent;
  if (parseHexColor(server.arg("accent"), accent)) s.accent = accent;
  s.ledOn = server.hasArg("ledon");
  uint32_t ledColor = s.ledColor;
  if (parseHexColor(server.arg("ledcolor"), ledColor)) s.ledColor = ledColor;
  if (server.hasArg("ledbright")) {
    const long bright = server.arg("ledbright").toInt();
    if (bright >= 1 && bright <= 100) s.ledBrightness = static_cast<uint8_t>(bright);
  }
  // Home is always on. Status is always on. Masters gate nested screen bits.
  uint16_t screens = (1u << ScreenStatus) | (1u << ScreenHome);
  if (server.hasArg("screen" + String(ScreenHourly))) screens |= 1u << ScreenHourly;
  if (server.hasArg("wardriving")) {
    if (server.hasArg("screen" + String(ScreenBadge))) screens |= 1u << ScreenBadge;
    if (server.hasArg("screen" + String(ScreenWigle))) screens |= 1u << ScreenWigle;
    if (server.hasArg("screen" + String(ScreenWardrift))) screens |= 1u << ScreenWardrift;
  }
  if (server.hasArg("screen" + String(ScreenStars))) screens |= 1u << ScreenStars;
  if (server.hasArg("screen" + String(ScreenRepos))) screens |= 1u << ScreenRepos;
  if (server.hasArg("osrsmaster")) {
    if (server.hasArg("screen" + String(ScreenOsrsGe))) screens |= 1u << ScreenOsrsGe;
    if (server.hasArg("screen" + String(ScreenOsrsHiscores))) screens |= 1u << ScreenOsrsHiscores;
    if (server.hasArg("screen" + String(ScreenOsrsSkills))) screens |= 1u << ScreenOsrsSkills;
    if (server.hasArg("screen" + String(ScreenOsrsBoss))) screens |= 1u << ScreenOsrsBoss;
  }
  s.screens = screens;
  if (server.hasArg("hstripsrc")) {
    s.homeStripSource = static_cast<uint8_t>(server.arg("hstripsrc").toInt());
  } else {
    s.homeStripSource = static_cast<uint8_t>(HomeStripSource::Off);
  }
  if (s.homeStripSource == static_cast<uint8_t>(HomeStripSource::Osrs)) {
    s.homeStripField[0] = 0;
    s.homeStripField[1] = 1;
    s.homeStripField[2] = 2;
  } else {
    for (int i = 0; i < home_strip::LINES; i++) {
      const String key = "hstrip" + String(i);
      s.homeStripField[i] = server.hasArg(key) ? static_cast<uint8_t>(server.arg(key).toInt()) : 0;
    }
  }
  home_strip::clamp(s);
  theme::setAccent(s.accent);
  s.save();
  changed = true;

  // Never print either key, only whether one is saved.
  Serial.printf("[web] saved: zip=%s key=%s units=%s clock=%s wdg=%s wigle=%s at %s ward=%s pet=%u mode=%u accent=%s\n",
                s.zip.length() ? "set" : "missing", s.weatherKey.length() ? "set" : "missing",
                s.fahrenheit ? "F" : "C", s.clock24h ? "24h" : "12h",
                s.wdgKey.length() ? "set" : "none",
                (s.wigleName.length() && s.wigleToken.length()) ? "set" : "none",
                clockTime(s.wigleMinute).c_str(),
                (s.wardriftUser.length() && s.wardriftPass.length()) ? "set" : "none",
                s.petAnimal, s.petMode, hexColor(s.accent).c_str());
  Serial.printf("[web] country=%s led=%s %s %u%%\n", s.country.c_str(), s.ledOn ? "on" : "off",
                hexColor(s.ledColor).c_str(), s.ledBrightness);
  Serial.printf("[web] screens: %04x  home-strip: src=%u fields=%u/%u/%u  osrs rsn=%s\n",
                s.screens, s.homeStripSource, s.homeStripField[0], s.homeStripField[1],
                s.homeStripField[2], s.osrsRsn.length() ? "set" : "none");

  // "Post/Redirect/Get": send the browser back to the page, so a refresh
  // doesn't submit the form twice.
  server.sendHeader("Location", "/?saved=1");
  server.send(303);
}

}  // namespace

void begin(Settings& s, const String& error) {
  settings = &s;
  placeError = &error;
  if (running) return;

  static bool routesAdded = false;  // begin() can run again after stop()
  if (!routesAdded) {
    server.on("/", HTTP_GET, handleRoot);
    server.on("/save", HTTP_POST, handleSave);
    server.on("/led", HTTP_POST, handleLedPreview);
    server.on("/ota/check", HTTP_POST, handleOtaCheck);
    server.on("/ota/update", HTTP_POST, handleOtaUpdate);
    server.on("/icons", HTTP_GET, [] {
      iconTestRequested = true;
      server.send(200, "text/plain",
                  "Icon test started: the desk buddy shows every weather icon, 2 s each.");
    });
    server.onNotFound([] {
      server.sendHeader("Location", "/");
      server.send(302);
    });
    routesAdded = true;
  }
  server.begin();

  if (MDNS.begin(HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
  } else {
    Serial.println("[web] mDNS failed; use the IP address instead");
  }
  running = true;
  Serial.printf("[web] settings page at http://%s.local  (http://%s)\n", HOSTNAME,
                WiFi.localIP().toString().c_str());
}

void stop() {
  if (!running) return;
  server.stop();
  MDNS.end();
  running = false;
}

bool isRunning() { return running; }

void handle() {
  if (running) server.handleClient();
}

bool takeIconTestRequest() {
  const bool was = iconTestRequested;
  iconTestRequested = false;
  return was;
}

bool takeChanged() {
  const bool was = changed;
  changed = false;
  return was;
}

}  // namespace settings_web
