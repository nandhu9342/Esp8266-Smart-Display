/*
  ============================================================================
  ESP8266 - Display
  ----------------------------------------------------------------------------
  Board    : ESP8266 NodeMCU 1.0 (ESP-12E)   (ESP8266 Arduino core 3.x)
  Display  : 2.4" ILI9341 TFT, 240x320 (touch controller XPT2046 NOT used)
  Libraries: ESP8266WiFi, ESP8266WebServer, SPI, EEPROM  (bundled with core)
             Adafruit GFX Library, Adafruit ILI9341

  WIRING (unchanged)
     TFT VCC   -> 3.3V
     TFT GND   -> GND
     TFT CS    -> D2 (GPIO4)
     TFT RESET -> D0 (GPIO16)
     TFT DC    -> D1 (GPIO5)
     TFT MOSI  -> D7 (GPIO13)
     TFT SCK   -> D5 (GPIO14)
     TFT MISO  -> not connected
     TFT LED   -> 3.3V (if the module has this pin)

  Wi-Fi hotspot : ESP8266-ADBOARD   password: 12345678
  Dashboard     : http://192.168.4.1 or open your serial monitor to get the ip adress

  PROJECT LAYOUT (everything is inside this ONE .ino file, in separate parts)
     Part 1 : Arduino C++ code (display, EEPROM, Wi-Fi, web server)
     Part 2 : index.html   -> INDEX_HTML  (route /)
     Part 3 : style.css    -> STYLE_CSS   (route /style.css)
     Part 4 : script.js    -> SCRIPT_JS   (route /script.js)

  HOW THE RENDERING WORKS (performance)
   * The text is drawn into a 1-bit off-screen canvas (only 9.6 KB of RAM).
   * Only the rows (and for scrolling text only the columns) that really
     changed are converted to RGB565 and streamed to the TFT with ONE address
     window and raw SPI burst writes. The screen is never cleared per frame,
     which means no flicker.
   * Scrolling is time based (pixels per second), so speed stays constant even
     while the web server is busy. A frame is only sent if the position changed.
  ============================================================================
*/

#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <SPI.h>
#include <EEPROM.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

// ------------------------------ Pin wiring ---------------------------------
#define TFT_CS   4    // D2
#define TFT_DC   5    // D1
#define TFT_RST  16   // D0
// MOSI = GPIO13 (D7) and SCK = GPIO14 (D5) are the ESP8266 hardware SPI pins.

// ------------------------- Hardware tuning options -------------------------
#define SPI_FREQ        40000000UL // lower to 24000000UL or 16000000UL if you see noise
#define ROT_PORTRAIT    0          // Adafruit rotation used for 240x320 (try 2 if upside down)
#define ROT_LANDSCAPE   1          // Adafruit rotation used for 320x240 (try 3 if upside down)
#define SWAP_RB         0          // set to 1 if red and blue are swapped
#define INVERT_DISPLAY  0          // set to 1 if colors look inverted (negative)
#define FRAME_MS        12         // minimum time between animation frames

// ------------------------------ Wi-Fi setup --------------------------------
const char *AP_SSID = "ESP8266-BOARD";
const char *AP_PASS = "12345678";

// ------------------------------ EEPROM -------------------------------------
#define EEPROM_SIZE     256
#define SETTINGS_MAGIC  0xAD80A002UL
#define MSG_MAX         99

// ------------------------------ Enums --------------------------------------
enum { DIR_LEFT = 0, DIR_RIGHT = 1, DIR_STATIC = 2 };
enum { EFF_STATIC = 0, EFF_SCROLL = 1, EFF_BOUNCE = 2, EFF_BLINK = 3, EFF_FADE = 4 };
enum { AL_LEFT = 0, AL_CENTER = 1, AL_RIGHT = 2 };

struct Settings {
  uint32_t magic;
  char     message[MSG_MAX + 1];
  uint32_t fgRGB;       // 0xRRGGBB
  uint32_t bgRGB;       // 0xRRGGBB
  uint8_t  fontSize;    // 1..10
  uint8_t  speed;       // 1..100
  uint8_t  orientation; // 0 = portrait, 1 = landscape
  uint8_t  direction;   // DIR_*
  uint8_t  effect;      // EFF_*
  uint8_t  align;       // AL_*
  uint8_t  bold;        // 0/1
  uint8_t  reserved;
};

Settings cfg;

// ------------------------------ Globals ------------------------------------
Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_RST);
ESP8266WebServer server(80);
GFXcanvas1 *canvas = nullptr;

int16_t  SW = 240, SH = 320;     // current screen size
int      stride = 30;            // canvas bytes per row
int8_t   curRot = -1;

uint16_t colFg = 0xFFFF, colBg = 0x0000;
uint8_t  fgR, fgG, fgB, bgR, bgG, bgB;

int      curSize = 5, curBold = 0, curAdv = 30;
int      msgLen = 0, textW = 0;
uint8_t  effEff = EFF_SCROLL;

int      bandY = 0, bandH = 40;          // single-line band (scroll / bounce)
int      blockTop = 0, blockH = 0;       // wrapped text block (static/blink/fade)

float    pos = 0;
int      lastX = 0;
bool     lastValid = false;
bool     blinkOn = true;
uint32_t lastToggle = 0;
uint32_t lastFrame = 0;
int      fadeLvl = -1;

// =============================== HTML PAGE =================================
// ============================================================================
// WEB FILE 1 of 3 : index.html   (served at  /)
// ============================================================================
const char INDEX_HTML[] PROGMEM = R"HTMLFILE(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title> Display</title>
<link rel="stylesheet" href="/style.css"></head><body><div class="wrap">
<h1>Smart Display</h1>
<div class="card"><div id="pvw"><div id="pv"><div id="pt"></div></div></div><div id="info"></div></div>
<div class="card">
<label for="msg">Message</label>
<input type="text" id="msg" maxlength="99" autocomplete="off" placeholder="Type your advertisement">
<div class="row">
<div><label for="fg">Text color</label><input type="color" id="fg" value="#ffff00"></div>
<div><label for="bg">Background</label><input type="color" id="bg" value="#000000"></div>
</div>
<label for="size">Font size <span class="val" id="sizeV"></span></label>
<input type="range" id="size" min="1" max="10" value="5">
<label for="speed">Speed <span class="val" id="speedV"></span></label>
<input type="range" id="speed" min="1" max="100" value="40">
<div class="row">
<div><label for="orient">Orientation</label><select id="orient"><option value="0">Portrait 240&times;320</option><option value="1">Landscape 320&times;240</option></select></div>
<div><label for="dir">Direction</label><select id="dir"><option value="0">Left</option><option value="1">Right</option><option value="2">Static</option></select></div>
</div>
<div class="row">
<div><label for="effect">Effect</label><select id="effect"><option value="0">Static</option><option value="1">Continuous scroll</option><option value="2">Bounce</option><option value="3">Blink</option><option value="4">Fade</option></select></div>
<div><label for="align">Alignment</label><select id="align"><option value="0">Left</option><option value="1">Center</option><option value="2">Right</option></select></div>
</div>
<div class="chk"><input type="checkbox" id="bold"><label for="bold">Bold text</label></div>
</div>
<div class="card">
<div class="row"><button class="sec" id="live">Live update: OFF</button></div>
<div class="row" style="margin-top:10px"><button id="apply">Apply &amp; Save</button><button class="bad" id="reset">Reset</button></div>
<div id="st"></div>
</div>
</div>
<script src="/script.js"></script></body></html>)HTMLFILE";

// ============================================================================
// WEB FILE 2 of 3 : style.css    (served at  /style.css)
// ============================================================================
const char STYLE_CSS[] PROGMEM = R"CSSFILE(:root{--bg:#0f172a;--card:#1e293b;--ink:#e2e8f0;--mut:#94a3b8;--acc:#3b82f6;--bad:#ef4444}
*{box-sizing:border-box}
body{margin:0;padding:12px;font-family:system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;background:var(--bg);color:var(--ink)}
.wrap{max-width:520px;margin:0 auto}
h1{font-size:20px;margin:6px 0 12px}
.card{background:var(--card);border-radius:14px;padding:14px;margin-bottom:12px}
label{display:block;font-size:13px;color:var(--mut);margin:12px 0 6px}
label:first-child{margin-top:0}
input[type=text],select{width:100%;padding:12px;border-radius:10px;border:1px solid #334155;background:#0f172a;color:var(--ink);font-size:16px}
input[type=range]{width:100%;height:32px}
input[type=color]{width:100%;height:46px;border:1px solid #334155;border-radius:10px;background:#0f172a;padding:3px}
.row{display:flex;gap:10px}.row>div{flex:1;min-width:0}
.val{float:right;color:var(--ink);font-weight:600}
.chk{display:flex;align-items:center;gap:10px;margin-top:14px;font-size:15px}
.chk input{width:22px;height:22px}
.chk label{margin:0;color:var(--ink);font-size:15px}
button{flex:1;padding:14px;border:0;border-radius:12px;font-size:16px;font-weight:600;color:#fff;background:var(--acc)}
button.sec{background:#475569}
button.bad{background:var(--bad)}
#pvw{width:100%}
#pv{position:relative;overflow:hidden;margin:0 auto;box-shadow:0 0 0 3px #334155;border-radius:4px}
#pt{position:absolute;white-space:nowrap;font-family:"Courier New",monospace;line-height:1;left:0;top:0}
#info,#st{text-align:center;font-size:13px;color:var(--mut);margin-top:10px;min-height:18px}
#st{font-size:14px}
)CSSFILE";

// ============================================================================
// WEB FILE 3 of 3 : script.js    (served at  /script.js)
// ============================================================================
const char SCRIPT_JS[] PROGMEM = R"JSFILE(var $=function(i){return document.getElementById(i)};
var ids=['msg','fg','bg','size','speed','orient','dir','effect','align','bold'];
var live=false,tmr=null,L={},st={p:0,t:0};
function rd(){return{msg:$('msg').value.replace(/[^\x20-\x7E]/g,''),fg:$('fg').value,bg:$('bg').value,size:+$('size').value,speed:+$('speed').value,orient:+$('orient').value,dir:+$('dir').value,effect:+$('effect').value,align:+$('align').value,bold:$('bold').checked?1:0}}
function wr(s){$('msg').value=s.msg;$('fg').value=s.fg;$('bg').value=s.bg;$('size').value=s.size;$('speed').value=s.speed;$('orient').value=s.orient;$('dir').value=s.dir;$('effect').value=s.effect;$('align').value=s.align;$('bold').checked=!!s.bold}
function say(t,ok){var e=$('st');e.textContent=t;e.style.color=ok?'#22c55e':'#ef4444'}
function lay(){
 var s=rd(),W=s.orient?320:240,H=s.orient?240:320;
 var bw=Math.min($('pvw').clientWidth-6,360);if(bw<60)bw=60;
 var k=bw/W,box=$('pv'),t=$('pt');
 box.style.width=bw+'px';box.style.height=(H*k)+'px';box.style.background=s.bg;
 var fs=8*s.size*k,bo=s.bold?((s.size+1)>>1)*k:0;
 t.style.fontSize=fs+'px';t.style.fontWeight=s.bold?'700':'400';t.style.color=s.fg;
 t.style.letterSpacing=(0.15*fs+bo)+'px';t.style.opacity=1;
 t.textContent=s.msg||' ';
 var eff=s.effect;if((eff==1||eff==2)&&s.dir==2)eff=0;
 L={s:s,W:W,H:H,k:k,eff:eff,bw:bw};
 if(eff==1||eff==2){
  t.style.whiteSpace='nowrap';t.style.width='auto';t.style.lineHeight=fs+'px';
  t.style.textAlign='left';t.style.top=((H*k-fs)/2)+'px';L.tw=t.offsetWidth;
 }else{
  var pad=4*k;
  t.style.whiteSpace='normal';t.style.overflowWrap='anywhere';
  t.style.width=(bw-2*pad)+'px';t.style.left=pad+'px';
  t.style.lineHeight=(fs*9/8)+'px';
  t.style.textAlign=['left','center','right'][s.align];
  t.style.top='0px';var h=t.offsetHeight;
  t.style.top=Math.max(0,(H*k-h)/2)+'px';
 }
 st.p=0;
}
function upd(){
 $('sizeV').textContent=$('size').value+' ('+(8*$('size').value)+' px tall)';
 $('speedV').textContent=$('speed').value;
 $('info').textContent='Display '+(+$('orient').value?'320 x 240':'240 x 320')+' px (preview is approximate)';
 lay();
}
function post(save){
 var s=rd(),b=new URLSearchParams();
 b.append('msg',s.msg);b.append('fg',s.fg);b.append('bg',s.bg);b.append('size',s.size);
 b.append('speed',s.speed);b.append('orient',s.orient);b.append('dir',s.dir);
 b.append('effect',s.effect);b.append('align',s.align);b.append('bold',s.bold);
 b.append('save',save?1:0);b.append('_',Date.now());
 return fetch('/api/apply?'+b.toString()).then(function(r){return r.json()}).then(function(){
  say(save?'Applied and saved to memory':'Sent to display',true);
 }).catch(function(){say('Connection error - check the Wi-Fi link',false)});
}
function chg(){
 upd();
 if(live){clearTimeout(tmr);tmr=setTimeout(function(){post(false)},200);}
}
ids.forEach(function(i){$(i).addEventListener('input',chg);$(i).addEventListener('change',chg);});
$('live').onclick=function(){
 live=!live;this.textContent='Live update: '+(live?'ON':'OFF');
 this.style.background=live?'#16a34a':'';
 if(live)post(false);
};
$('apply').onclick=function(){post(true)};
$('reset').onclick=function(){
 if(!confirm('Reset all settings to defaults?'))return;
 fetch('/api/reset?_='+Date.now()).then(function(r){return r.json()}).then(function(s){
  wr(s);upd();say('Defaults restored',true);
 }).catch(function(){say('Connection error - check the Wi-Fi link',false)});
};
window.addEventListener('resize',lay);
function anim(ts){
 requestAnimationFrame(anim);
 var dt=Math.min((ts-st.t)/1000,0.1);st.t=ts;
 if(!L.s)return;
 var s=L.s,t=$('pt'),eff=L.eff,pps=3*s.speed*L.k;
 if(eff==1){
  var per=L.bw+L.tw;st.p=(st.p+pps*dt)%per;
  t.style.left=(s.dir==0?L.bw-st.p:-L.tw+st.p)+'px';
 }else if(eff==2){
  var lo=Math.min(0,L.bw-L.tw),hi=Math.max(0,L.bw-L.tw),R=hi-lo,x=hi;
  if(R>0){st.p=(st.p+pps*dt)%(2*R);var d=st.p<R?st.p:2*R-st.p;x=(s.dir==0)?hi-d:lo+d;}
  t.style.left=x+'px';
 }else if(eff==3){
  var iv=1600-s.speed*15;t.style.opacity=(Math.floor(ts/iv)%2==0)?1:0;
 }else if(eff==4){
  var cy=6200-s.speed*58,ph=(ts%cy)/cy;t.style.opacity=ph<0.5?ph*2:2-ph*2;
 }
}
fetch('/api/state?_='+Date.now()).then(function(r){return r.json()}).then(function(s){wr(s);upd();})
 .catch(function(){say('Cannot read settings from the display',false);upd();});
requestAnimationFrame(anim);
)JSFILE";

// ============================ Settings handling ============================

uint8_t calcChecksum(const Settings &s) {
  const uint8_t *p = (const uint8_t *)&s;
  uint8_t sum = 0xA5;
  for (size_t i = 0; i < sizeof(Settings); i++) {
    sum = (uint8_t)((sum << 1) | (sum >> 7));
    sum ^= p[i];
  }
  return sum;
}

void setDefaults() {
  memset(&cfg, 0, sizeof(cfg));
  cfg.magic = SETTINGS_MAGIC;
  strncpy(cfg.message, "Welcome! Techbynandhu", MSG_MAX);
  cfg.fgRGB = 0xFFFF00;
  cfg.bgRGB = 0x000000;
  cfg.fontSize = 5;
  cfg.speed = 40;
  cfg.orientation = 1;
  cfg.direction = DIR_LEFT;
  cfg.effect = EFF_SCROLL;
  cfg.align = AL_CENTER;
  cfg.bold = 0;
}

void sanitizeSettings() {
  cfg.message[MSG_MAX] = 0;
  for (int i = 0; cfg.message[i]; i++) {
    unsigned char c = (unsigned char)cfg.message[i];
    if (c < 32 || c > 126) cfg.message[i] = ' ';
  }
  if (cfg.fontSize < 1) cfg.fontSize = 1;
  if (cfg.fontSize > 10) cfg.fontSize = 10;
  if (cfg.speed < 1) cfg.speed = 1;
  if (cfg.speed > 100) cfg.speed = 100;
  if (cfg.orientation > 1) cfg.orientation = 1;
  if (cfg.direction > 2) cfg.direction = DIR_LEFT;
  if (cfg.effect > 4) cfg.effect = EFF_SCROLL;
  if (cfg.align > 2) cfg.align = AL_CENTER;
  cfg.bold = cfg.bold ? 1 : 0;
  cfg.fgRGB &= 0xFFFFFF;
  cfg.bgRGB &= 0xFFFFFF;
}

void saveSettings() {
  cfg.magic = SETTINGS_MAGIC;
  EEPROM.put(0, cfg);
  EEPROM.write(sizeof(Settings), calcChecksum(cfg));
  EEPROM.commit();
}

void loadSettings() {
  EEPROM.get(0, cfg);
  uint8_t sum = EEPROM.read(sizeof(Settings));
  if (cfg.magic != SETTINGS_MAGIC || sum != calcChecksum(cfg)) {
    setDefaults();
    saveSettings();
  } else {
    sanitizeSettings();
  }
}

// ============================== Display code ===============================

static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
#if SWAP_RB
  uint8_t t = r; r = b; b = t;
#endif
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline uint16_t swap16(uint16_t c) {
  return (uint16_t)((c >> 8) | (c << 8));
}

uint16_t blendColor(int lvl) { // lvl 0..32 : 0 = background, 32 = text color
  int r = bgR + ((int)fgR - (int)bgR) * lvl / 32;
  int g = bgG + ((int)fgG - (int)bgG) * lvl / 32;
  int b = bgB + ((int)fgB - (int)bgB) * lvl / 32;
  return rgb565((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

void allocCanvas() {
  if (canvas) { delete canvas; canvas = nullptr; }
  GFXcanvas1 *c = new GFXcanvas1(SW, SH);
  if (c && c->getBuffer()) canvas = c;
  else if (c) delete c;
}

// Stream a rectangle of the 1-bit canvas to the TFT (one address window,
// raw SPI burst writes). X is aligned to 8 pixels because the canvas stores
// 8 pixels per byte; that is harmless since the rest of the canvas is blank.
void pushRegion(int x0, int y0, int w, int h, uint16_t fg, uint16_t bg) {
  if (!canvas) return;
  static uint16_t line[320];

  int xa = x0 < 0 ? 0 : x0;
  int xb = x0 + w; if (xb > SW) xb = SW;
  xa &= ~7;
  xb = (xb + 7) & ~7; if (xb > SW) xb = SW;
  int ya = y0 < 0 ? 0 : y0;
  int yb = y0 + h; if (yb > SH) yb = SH;
  if (xb <= xa || yb <= ya) return;

  const int b0 = xa >> 3, b1 = xb >> 3, cw = xb - xa;
  const uint16_t f = swap16(fg), b = swap16(bg);
  const uint8_t *buf = canvas->getBuffer();

  tft.startWrite();
  tft.setAddrWindow(xa, ya, cw, yb - ya);
  for (int y = ya; y < yb; y++) {
    const uint8_t *row = buf + (size_t)y * stride;
    uint16_t *o = line;
    for (int bi = b0; bi < b1; bi++) {
      uint8_t v = row[bi];
      if (!v) {
        o[0] = o[1] = o[2] = o[3] = o[4] = o[5] = o[6] = o[7] = b;
        o += 8;
      } else {
        for (int k = 0; k < 8; k++) { *o++ = (v & 0x80) ? f : b; v <<= 1; }
      }
    }
    SPI.writeBytes((uint8_t *)line, cw * 2);
  }
  tft.endWrite();
}

// Draw n characters at (x,y) into the canvas (transparent: color == bg).
// Characters completely outside the canvas are skipped; partial ones are clipped.
void drawTextLine(int x, int y, const char *s, int n) {
  for (int i = 0; i < n; i++) {
    int cx = x + i * curAdv;
    if (cx >= SW) break;
    if (cx + curAdv < 0) continue;
    canvas->drawChar(cx, y, (unsigned char)s[i], 1, 1, curSize);
    if (curBold) canvas->drawChar(cx + curBold, y, (unsigned char)s[i], 1, 1, curSize);
  }
}

#define MAX_LINES 40

// Word-wrap + align the message into the canvas (static / blink / fade).
void layoutStatic() {
  canvas->fillScreen(0);
  blockTop = 0; blockH = 0;
  if (msgLen == 0) return;

  const int pad = 4;
  int maxChars = (SW - 2 * pad) / curAdv; if (maxChars < 1) maxChars = 1;
  const int pitch = 9 * curSize;
  int maxLines = (SH + curSize) / pitch; if (maxLines < 1) maxLines = 1;
  if (maxLines > MAX_LINES) maxLines = MAX_LINES;

  int starts[MAX_LINES], lens[MAX_LINES];
  int nl = 0, i = 0;
  const char *m = cfg.message;
  while (i < msgLen && nl < maxLines) {
    while (i < msgLen && m[i] == ' ') i++;
    if (i >= msgLen) break;
    int end = i + maxChars;
    if (end < msgLen) {
      int j = end;
      while (j > i && m[j] != ' ') j--;
      if (j > i) end = j;
    } else {
      end = msgLen;
    }
    int e = end;
    while (e > i && m[e - 1] == ' ') e--;
    starts[nl] = i; lens[nl] = e - i; nl++;
    i = end;
  }
  if (nl == 0) return;

  blockH = nl * pitch - curSize;
  if (blockH > SH) blockH = SH;
  blockTop = (SH - blockH) / 2; if (blockTop < 0) blockTop = 0;

  for (int l = 0; l < nl; l++) {
    int lw = lens[l] * curAdv;
    int x;
    if (cfg.align == AL_LEFT) x = pad;
    else if (cfg.align == AL_RIGHT) x = SW - pad - lw;
    else x = (SW - lw) / 2;
    if (x < 0) x = 0;
    drawTextLine(x, blockTop + l * pitch, m + starts[l], lens[l]);
  }
}

// One frame of scroll / bounce: only the band rows and only the columns
// covered by the old + new text are re-sent.
void drawScrollFrame(int x) {
  if (lastValid && x == lastX) return;
  const int ew = textW + curBold + 1;
  int l = x, r = x + ew;
  if (lastValid) {
    if (lastX < l) l = lastX;
    if (lastX + ew > r) r = lastX + ew;
  }
  lastX = x; lastValid = true;
  if (l < 0) l = 0;
  if (r > SW) r = SW;
  if (r <= l) return;

  memset(canvas->getBuffer() + (size_t)bandY * stride, 0, (size_t)bandH * stride);
  drawTextLine(x, bandY, cfg.message, msgLen);
  pushRegion(l, bandY, r - l, bandH, colFg, colBg);
}

void fullRedraw() {
  tft.fillScreen(colBg);
  lastValid = false; pos = 0; fadeLvl = -1; blinkOn = true;
  lastToggle = millis(); lastFrame = millis();

  if (!canvas) {
    tft.setCursor(4, 4);
    tft.setTextColor(colFg);
    tft.setTextSize(2);
    tft.print("Out of memory");
    return;
  }
  canvas->fillScreen(0);
  bandH = 8 * curSize;
  bandY = (SH - bandH) / 2; if (bandY < 0) bandY = 0;

  switch (effEff) {
    case EFF_STATIC:
    case EFF_BLINK:
      layoutStatic();
      pushRegion(0, blockTop, SW, blockH, colFg, colBg);
      break;
    case EFF_FADE:
      layoutStatic();   // first animation frame sends it
      break;
    default:            // scroll / bounce: first animation frame draws
      break;
  }
}

// Apply cfg to the display (rotation, colors, metrics) and redraw.
void applySettings() {
  sanitizeSettings();

  int8_t rot = cfg.orientation ? ROT_LANDSCAPE : ROT_PORTRAIT;
  if (rot != curRot) {
    tft.setRotation(rot);
    curRot = rot;
    SW = tft.width();
    SH = tft.height();
    stride = (SW + 7) >> 3;
    allocCanvas();
  }

  fgR = (cfg.fgRGB >> 16) & 0xFF; fgG = (cfg.fgRGB >> 8) & 0xFF; fgB = cfg.fgRGB & 0xFF;
  bgR = (cfg.bgRGB >> 16) & 0xFF; bgG = (cfg.bgRGB >> 8) & 0xFF; bgB = cfg.bgRGB & 0xFF;
  colFg = rgb565(fgR, fgG, fgB);
  colBg = rgb565(bgR, bgG, bgB);

  curSize = cfg.fontSize;
  int maxSize = SH / 8;                 // never taller than the display
  if (curSize > maxSize) curSize = maxSize;
  if (curSize < 1) curSize = 1;
  curBold = cfg.bold ? (curSize + 1) / 2 : 0;
  curAdv = 6 * curSize + curBold;
  msgLen = strlen(cfg.message);
  textW = msgLen * curAdv;

  effEff = cfg.effect;
  if ((effEff == EFF_SCROLL || effEff == EFF_BOUNCE) && cfg.direction == DIR_STATIC)
    effEff = EFF_STATIC;

  fullRedraw();
}

// Called from loop() every FRAME_MS.
void animate(uint32_t now, float dt) {
  if (!canvas || msgLen == 0) return;
  const float pps = 3.0f * cfg.speed;   // pixels per second (3 .. 300)

  switch (effEff) {
    case EFF_SCROLL: {
      float period = (float)(SW + textW);
      pos = fmodf(pos + pps * dt, period);
      int x = (cfg.direction == DIR_LEFT) ? SW - (int)pos : -textW + (int)pos;
      drawScrollFrame(x);
      break;
    }
    case EFF_BOUNCE: {
      int d1 = SW - textW;
      int lo = d1 < 0 ? d1 : 0;
      int hi = d1 > 0 ? d1 : 0;
      int R = hi - lo;
      int x = hi;
      if (R > 0) {
        pos = fmodf(pos + pps * dt, 2.0f * R);
        float d = (pos < R) ? pos : (2.0f * R - pos);
        x = (cfg.direction == DIR_LEFT) ? hi - (int)d : lo + (int)d;
      }
      drawScrollFrame(x);
      break;
    }
    case EFF_BLINK: {
      uint32_t interval = 1600 - (uint32_t)cfg.speed * 15;   // 1585 .. 100 ms
      if (now - lastToggle >= interval) {
        lastToggle = now;
        blinkOn = !blinkOn;
        if (blinkOn) pushRegion(0, blockTop, SW, blockH, colFg, colBg);
        else if (blockH > 0) tft.fillRect(0, blockTop, SW, blockH, colBg);
      }
      break;
    }
    case EFF_FADE: {
      uint32_t cycle = 6200 - (uint32_t)cfg.speed * 58;      // 6142 .. 400 ms
      float f = (float)(now % cycle) / (float)cycle;
      float tri = (f < 0.5f) ? f * 2.0f : 2.0f - f * 2.0f;
      int lvl = (int)(tri * 32.0f + 0.5f);
      if (lvl != fadeLvl) {
        fadeLvl = lvl;
        pushRegion(0, blockTop, SW, blockH, blendColor(lvl), colBg);
      }
      break;
    }
    default:
      break;
  }
}

// ============================== Web server =================================

void setMessage(const String &in) {
  int n = 0;
  for (unsigned int i = 0; i < in.length() && n < MSG_MAX; i++) {
    unsigned char c = (unsigned char)in[i];
    if (c >= 32 && c <= 126) {
      cfg.message[n++] = (char)c;
    } else if (c == '\n' || c == '\r' || c == '\t') {
      if (n > 0 && cfg.message[n - 1] != ' ') cfg.message[n++] = ' ';
    }
  }
  cfg.message[n] = 0;
}

uint32_t parseColor(const String &s, uint32_t def) {
  if (s.length() == 7 && s[0] == '#') {
    return (uint32_t)(strtoul(s.c_str() + 1, NULL, 16) & 0xFFFFFF);
  }
  return def;
}

int argInt(const char *name, int def, int lo, int hi) {
  if (!server.hasArg(name)) return def;
  long v = server.arg(name).toInt();
  if (v < lo) v = lo;
  if (v > hi) v = hi;
  return (int)v;
}

String stateJson() {
  String j;
  j.reserve(360);
  char b[10];
  j += F("{\"msg\":\"");
  for (const char *p = cfg.message; *p; p++) {
    if (*p == '"' || *p == '\\') j += '\\';
    j += *p;
  }
  snprintf(b, sizeof(b), "#%06X", (unsigned)(cfg.fgRGB & 0xFFFFFF));
  j += F("\",\"fg\":\""); j += b;
  snprintf(b, sizeof(b), "#%06X", (unsigned)(cfg.bgRGB & 0xFFFFFF));
  j += F("\",\"bg\":\""); j += b;
  j += F("\",\"size\":");   j += (int)cfg.fontSize;
  j += F(",\"speed\":");    j += (int)cfg.speed;
  j += F(",\"orient\":");   j += (int)cfg.orientation;
  j += F(",\"dir\":");      j += (int)cfg.direction;
  j += F(",\"effect\":");   j += (int)cfg.effect;
  j += F(",\"align\":");    j += (int)cfg.align;
  j += F(",\"bold\":");     j += (int)cfg.bold;
  j += '}';
  return j;
}

void handleRoot() {
  server.sendHeader(F("Cache-Control"), F("no-cache"));
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleCss() {
  server.sendHeader(F("Cache-Control"), F("no-cache"));
  server.send_P(200, "text/css", STYLE_CSS);
}

void handleJs() {
  server.sendHeader(F("Cache-Control"), F("no-cache"));
  server.send_P(200, "application/javascript", SCRIPT_JS);
}

void handleState() {
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(200, "application/json", stateJson());
}

void handleApply() {
  if (server.hasArg("msg")) setMessage(server.arg("msg"));
  if (server.hasArg("fg")) cfg.fgRGB = parseColor(server.arg("fg"), cfg.fgRGB);
  if (server.hasArg("bg")) cfg.bgRGB = parseColor(server.arg("bg"), cfg.bgRGB);
  cfg.fontSize    = argInt("size",   cfg.fontSize,    1, 10);
  cfg.speed       = argInt("speed",  cfg.speed,       1, 100);
  cfg.orientation = argInt("orient", cfg.orientation, 0, 1);
  cfg.direction   = argInt("dir",    cfg.direction,   0, 2);
  cfg.effect      = argInt("effect", cfg.effect,      0, 4);
  cfg.align       = argInt("align",  cfg.align,       0, 2);
  cfg.bold        = argInt("bold",   cfg.bold,        0, 1);

  applySettings();

  bool save = server.hasArg("save") && server.arg("save") == "1";
  if (save) saveSettings();
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(200, "application/json",
              save ? F("{\"ok\":true,\"saved\":true}") : F("{\"ok\":true,\"saved\":false}"));
}

void handleReset() {
  setDefaults();
  applySettings();
  saveSettings();
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(200, "application/json", stateJson());
}

void handleNotFound() {
  server.send(404, "text/plain", "Not found");
}

// ================================ Arduino ==================================

void setup() {
  Serial.begin(115200);
  delay(50);
  Serial.println();
  Serial.println(F("ESP8266 Smart Display starting..."));

  EEPROM.begin(EEPROM_SIZE);
  loadSettings();

  tft.begin(SPI_FREQ);
#if INVERT_DISPLAY
  tft.invertDisplay(true);
#endif

  // ---- Wi-Fi access point (hotspot) ----
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  IPAddress apIP(192, 168, 4, 1), apGW(192, 168, 4, 1), apMask(255, 255, 255, 0);
  WiFi.softAPConfig(apIP, apGW, apMask);
  bool ok = WiFi.softAP(AP_SSID, AP_PASS, 6, 0, 4);
  Serial.print(F("Hotspot "));
  Serial.print(AP_SSID);
  Serial.println(ok ? F(" started") : F(" FAILED"));
  Serial.print(F("Dashboard: http://"));
  Serial.println(WiFi.softAPIP());

  // ---- Web server ----
  server.on("/", HTTP_GET, handleRoot);
  server.on("/style.css", HTTP_GET, handleCss);
  server.on("/script.js", HTTP_GET, handleJs);
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/apply", HTTP_GET, handleApply);
  server.on("/api/reset", HTTP_GET, handleReset);
  server.onNotFound(handleNotFound);
  server.begin();

  applySettings();   // sets rotation, allocates canvas, draws first screen
}

void loop() {
  server.handleClient();

  uint32_t now = millis();
  uint32_t elapsed = now - lastFrame;
  if (elapsed >= FRAME_MS) {
    float dt = elapsed / 1000.0f;
    if (dt > 0.1f) dt = 0.1f;
    lastFrame = now;
    animate(now, dt);
  }
  yield();
}
