// Emochi - emoji ala Dasai Mochi untuk LilyGo T-Display (ESP32, 240x135)
// Fitur: Tema warna Mochi (NVS), Jelly bounce halus, 30+ ekspresi proporsional,
//        Local AI (Markov + kepribadian + energi), Mini-Game 2 tombol,
//        QR Code + Live Touchpad, Speech Bubble, Jam Meja & Pomodoro (sinkron waktu dari HP).
//
// Kontrol:
// - Tombol atas (GPIO35): klik = info baterai | dobel klik = power off | tahan = atur kecerahan
// - Tombol bawah (GPIO0): klik = colek | tahan = ganti mood
// - Combo tap (atas + bawah bersamaan <600ms): Mini-Game Tebak Arah
// - Combo tahan (atas + bawah bersamaan >=800ms): Toggle Wi-Fi Studio + QR Code

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <WebServer.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <esp_sleep.h>
#include <Preferences.h>
#include "web_ui.h"

#define BTN_POWER 35   // tombol atas
#define BTN_POKE  0    // tombol bawah
#define BL_CH      0   // kanal PWM backlight
#define BAT_PIN   34   // ADC baterai (pembagi 2:1)
#define BAT_EN    14   // enable pengukuran baterai
#define ROTATION 1   // ubah ke 3 kalau tampilan terbalik

TFT_eSPI tft;
TFT_eSprite spr(&tft);
WebServer server(80);

const uint16_t BG     = TFT_BLACK;
const uint16_t RED    = 0xF800;
const uint16_t YEL    = 0xFFE0;
const uint16_t GOLD   = 0xFEA0;
const uint16_t PINK   = 0xFC9F;
const uint16_t CYAN   = 0x5E7F;
const uint16_t GREEN  = 0x57EA;
const uint16_t GRAY   = 0x8C71;
const uint16_t DARK   = 0x2104;

// 5 tema warna utama wajah (tersimpan di NVS)
const uint16_t THEMES[5] = {TFT_WHITE, 0x5E7F, 0xFC9F, 0x57EA, 0xFEA0};
uint8_t themeId = 0;
uint16_t FG = TFT_WHITE;

// ---- ID ekspresi ----
// 0 normal | 1 melirik | 2 kaget | 3 menguap | 4 ngantuk | 5 sedih | 6 cool | 7 curiga
// 8 vibing/musik | 9 tidur | 10 marah | 11 ketawa | 12 jatuh cinta | 13 kedip sebelah
// 14 nangis | 15 pusing | 16 bosan | 17 malu | 18 mata bintang | 19 mati (X_X)
// 20 takut | 21 mikir | 22 smirk | 23 tenang | 24 cium | 25 berbinar | 26 bingung
// 27 lemas | 28 minta cas | 29 tunjuk colokan | 30 charging

const int NUM_MOODS = 6;
const int POOL_SIZE = 8;
const uint8_t POOL[NUM_MOODS][POOL_SIZE] = {
  {0, 1, 21, 16, 7, 13, 23, 8},
  {23, 12, 13, 25, 18, 11, 24, 6},
  {4, 9, 3, 4, 9, 5, 21, 9},
  {10, 22, 16, 7, 10, 5, 1, 16},
  {17, 12, 24, 13, 23, 17, 25, 8},
  {5, 14, 5, 21, 1, 16, 3, 14}
};

const int8_t SINE[14] = {0, 1, 2, 3, 3, 2, 1, 0, -1, -2, -3, -3, -2, -1};

int W, H, centerX, centerY, eyeL_X, eyeR_X;

int emojiState = 0, stateTimer = 0, loopCounter = 0;
int sineIndex = 0, floatingY = 0, baseEyeY = 0, mouthY = 0;
int currentMood = 0, moodTimer = 0;
int blinkPhase = 0, blinkTimer = 0, blinkCooldown = 80;
bool doubleBlinkPending = false;
int reactionTimer = 0, pressCount = 0, pressDecay = 0;
int zOffset = 0, zCounter = 0;

// Jelly bounce halus (hanya pada sumbu Y, tanpa mendistorsi proporsi piksel)
float springY = 0.0f, velY = 0.0f;

// Lirikan mata halus (2D)
float curLookX = 0.0f, curLookY = 0.0f;
float targetLookX = 0.0f, targetLookY = 0.0f;
int nextLookIn = 60;
uint32_t webLookUntil = 0;

uint32_t lastFrame = 0, lastInteractAt = 0;
const uint32_t IDLE_SLEEP_MS = 300000;
const uint32_t IDLE_OFF_MS   = 330000;
bool idleSleepEntered = false;

// Local AI (tersimpan di NVS)
int attention = 75, energy = 80, affection = 50, temper = 25;
int attnTimer = 0, energyTimer = 0, moodHold = 0;
bool stateDirty = false;
uint32_t lastStateSave = 0;

// Ambient Background (bintang halus / hujan lembut)
struct AmbDot { int16_t x, y; int8_t vy; uint8_t life; };
AmbDot amb[12];

// Mode Layar: 0=Pet, 1=Jam Meja, 2=Pomodoro
uint8_t displayMode = 0;
bool timeSynced = false;
uint32_t clockBaseSec = 0, clockSyncMs = 0;
bool pomoBreak = false;
uint32_t pomoEndMs = 0;

// Wi-Fi Studio & Speech Bubble
bool wifiOn = false, qrShowOn = false;
char speechText[44] = "";
uint32_t speechUntil = 0;

// Tombol & Debounce
bool prevTop = true, prevBot = true;
uint32_t topChangeAt = 0, botChangeAt = 0;
bool debTop = true, debBot = true;
uint32_t lastTopPress = 0, botDownAt = 0, topDownAt = 0, comboDownAt = 0;
bool haveTop = false, longDone = false, topLongDone = false;
bool comboActive = false, comboLongDone = false;

// Kecerahan (1..10), tersimpan di NVS
Preferences prefs;
uint8_t brightness = 10;
bool setMode = false, brightDirty = false;
uint32_t setUntil = 0;

// Baterai & Charging
int vbat = 0, prevVbat = 0, battPct = 0, critCount = 0, riseCount = 0;
bool battValid = false, lowBattery = false, isCharging = false, battShowOn = false;
uint32_t battShowUntil = 0;

// Transisi ekspresi
bool trans = false;
int transFrame = 0, pendingState = 0;
const uint8_t TRANS_PCT[5] = {75, 45, 20, 45, 75};

// Mini-Game 2 tombol
bool gameMode = false;
int gameRound = 0, gameScore = 0, gameTarget = 0, gameTimer = 0, gameFeedback = 0;

static void go(int s, int react);
static void doPoke();

// ================= helper gambar =================

static int blinkPct = 100;

static void bounce(float impulse) {
  velY = impulse;
}

static void tall(int cx, int y1, int y2, uint16_t c = 0) {
  if (c == 0) c = FG;
  if (blinkPct < 100) {
    int tot = (y2 - y1) + 34;
    int nt = tot * blinkPct / 100;
    if (nt < 34) nt = 34;
    int cy = (y1 + y2) / 2;
    int len = nt - 34;
    y1 = cy - len / 2;
    y2 = y1 + len;
  }
  spr.fillRect(cx - 17, y1, 34, y2 - y1, c);
  spr.fillCircle(cx, y1, 17, c);
  spr.fillCircle(cx, y2, 17, c);
}

static void wide(int cx, int ry, int rh, int cy, uint16_t c = 0) {
  if (c == 0) c = FG;
  spr.fillRect(cx - 17, ry, 34, rh, c);
  spr.fillCircle(cx - 17, cy, 8, c);
  spr.fillCircle(cx + 17, cy, 8, c);
}

static void thickLine(int x0, int y0, int x1, int y1, int t, uint16_t c = 0) {
  if (c == 0) c = FG;
  float dx = x1 - x0, dy = y1 - y0;
  float len = sqrtf(dx * dx + dy * dy);
  if (len > 0.5f) {
    float nx = -dy / len * t / 2.0f, ny = dx / len * t / 2.0f;
    spr.fillTriangle(x0 + nx, y0 + ny, x0 - nx, y0 - ny, x1 + nx, y1 + ny, c);
    spr.fillTriangle(x0 - nx, y0 - ny, x1 - nx, y1 - ny, x1 + nx, y1 + ny, c);
  }
  spr.fillCircle(x0, y0, t / 2, c);
  spr.fillCircle(x1, y1, t / 2, c);
}

static void ring(int cx, int cy, int r, int th, uint16_t c = 0) {
  if (c == 0) c = FG;
  spr.fillCircle(cx, cy, r, c);
  spr.fillCircle(cx, cy, r - th, BG);
}

static void arch(int cx, int cy, int r, int th, uint16_t c = 0) {
  if (c == 0) c = FG;
  ring(cx, cy, r, th, c);
  spr.fillRect(cx - r - 1, cy + 1, 2 * r + 3, r + 2, BG);
}

static void smile(int cx, int cy, int r, int th, uint16_t c = 0) {
  if (c == 0) c = FG;
  ring(cx, cy, r, th, c);
  spr.fillRect(cx - r - 1, cy - r - 1, 2 * r + 3, r + 1, BG);
}

static void bigD(int cx, int cy, int r, uint16_t c = 0) {
  if (c == 0) c = FG;
  spr.fillCircle(cx, cy, r, c);
  spr.fillRect(cx - r - 1, cy - r - 1, 2 * r + 3, r + 1, BG);
}

static void heart(int cx, int cy, int r, uint16_t c) {
  spr.fillCircle(cx - r, cy, r, c);
  spr.fillCircle(cx + r, cy, r, c);
  int ex = (int)(1.707f * r), ey = (int)(0.707f * r);
  spr.fillRect(cx - r, cy, 2 * r + 1, ey + 1, c);
  spr.fillTriangle(cx - ex, cy + ey, cx + ex, cy + ey, cx, cy + (int)(2.414f * r), c);
}

static void star(int cx, int cy, int s, uint16_t c) {
  int k = (int)(s * 0.32f) + 1;
  spr.fillTriangle(cx, cy - s, cx + k, cy - k, cx - k, cy - k, c);
  spr.fillTriangle(cx + s, cy, cx + k, cy - k, cx + k, cy + k, c);
  spr.fillTriangle(cx, cy + s, cx + k, cy + k, cx - k, cy + k, c);
  spr.fillTriangle(cx - s, cy, cx - k, cy - k, cx - k, cy + k, c);
  spr.fillRect(cx - k, cy - k, 2 * k + 1, 2 * k + 1, c);
}

static void wavy(int cx, int y, int w, int amp, int segs, uint16_t c = 0) {
  if (c == 0) c = FG;
  int px = cx - w / 2, py = y - amp;
  for (int i = 1; i <= segs; i++) {
    int x = cx - w / 2 + (w * i) / segs;
    int yy = y + ((i % 2) ? amp : -amp);
    thickLine(px, py, x, yy, 4, c);
    px = x; py = yy;
  }
}

static void spiral(int cx, int cy, int phase, uint16_t c = 0) {
  if (c == 0) c = FG;
  int px = cx, py = cy;
  for (int i = 1; i < 38; i++) {
    float a = i * 0.55f + phase * 0.35f, r = i * 0.47f;
    int x = cx + (int)(cosf(a) * r), y = cy + (int)(sinf(a) * r);
    thickLine(px, py, x, y, 3, c);
    px = x; py = y;
  }
}

static void drop(int x, int y, uint16_t c) {
  spr.fillCircle(x, y, 5, c);
  spr.fillTriangle(x - 5, y - 1, x + 5, y - 1, x, y - 13, c);
}

static void qmark(int x, int y, int r, uint16_t c) {
  int th = r / 2;
  if (th < 3) th = 3;
  ring(x, y, r, th, c);
  spr.fillRect(x - r - 1, y + 1, r + 1, r + 2, BG);
  thickLine(x + r - th / 2, y + 2, x, y + r + 4, th, c);
  thickLine(x, y + r + 4, x, y + r + 8, th, c);
  spr.fillCircle(x, y + r + 15, th / 2 + 1, c);
}

static void musicNote(int x, int y, uint16_t c) {
  spr.fillCircle(x, y, 4, c);
  spr.fillRect(x + 2, y - 12, 3, 12, c);
  spr.fillRect(x + 2, y - 12, 8, 3, c);
}

static void batteryIcon(int x, int y, int w, int h, int pct, uint16_t col) {
  int r = h / 3, cy = y + h / 2;
  spr.fillCircle(x + w, cy, h / 5 + 1, GRAY);
  spr.fillRoundRect(x, y, w, h, r, GRAY);
  spr.fillRoundRect(x + 2, y + 2, w - 4, h - 4, r > 2 ? r - 2 : 1, BG);
  int iw = ((w - 8) * pct) / 100;
  if (pct > 0 && iw < 3) iw = 3;
  if (iw > 0) spr.fillRoundRect(x + 4, y + 4, iw, h - 8, r > 4 ? r - 4 : 1, col);
}

static void bolt(int cx, int cy, int s, uint16_t c) {
  spr.fillTriangle(cx + s / 4, cy - s, cx - s / 2, cy + s / 8, cx + s / 10, cy + s / 8, c);
  spr.fillTriangle(cx - s / 10, cy - s / 8, cx + s / 2, cy - s / 8, cx - s / 4, cy + s, c);
}

static bool canBlink(int s) {
  return s == 0 || s == 1 || s == 5 || s == 7 || s == 16 || s == 21 || s == 22 || s == 25;
}

// ================= ambient, jam & speech =================

static void initAmbient() {
  for (int i = 0; i < 12; i++) {
    amb[i].x = random(0, W);
    amb[i].y = random(0, H);
    amb[i].vy = random(1, 3);
    amb[i].life = random(10, 100);
  }
}

static void drawAmbientBg() {
  bool rain = (currentMood == 2 || currentMood == 5);
  for (int i = 0; i < 12; i++) {
    if (rain) {
      amb[i].y += amb[i].vy + 1;
      if (amb[i].y >= H) { amb[i].y = 0; amb[i].x = random(0, W); }
      spr.drawFastVLine(amb[i].x, amb[i].y, 4, DARK);
    } else {
      amb[i].life++;
      if ((amb[i].life / 16) % 3 != 0) spr.drawPixel(amb[i].x, amb[i].y, DARK);
      if (amb[i].life > 140) { amb[i].x = random(0, W); amb[i].y = random(0, H); amb[i].life = 0; }
    }
  }
}

static void getClockHM(int& hh, int& mm, int& ss) {
  uint32_t elapsed = timeSynced ? ((millis() - clockSyncMs) / 1000) : (millis() / 1000);
  uint32_t tot = (clockBaseSec + elapsed) % 86400;
  hh = tot / 3600;
  mm = (tot % 3600) / 60;
  ss = tot % 60;
}

static void drawSpeechBubble() {
  if (speechText[0] == '\0' || millis() > speechUntil) return;
  int len = strlen(speechText);
  int bw = min(W - 16, len * 6 + 16);
  int bx = (W - bw) / 2, by = 4;
  spr.fillRoundRect(bx, by, bw, 20, 7, FG);
  spr.fillTriangle(centerX - 4, by + 20, centerX + 4, by + 20, centerX, by + 26, FG);
  spr.setTextColor(BG, FG);
  spr.setTextSize(1);
  spr.drawString(speechText, bx + 8, by + 6, 1);
}

static void drawQRScreen() {
  spr.fillSprite(BG);
  int scale = 4, qrSize = 25 * scale;
  int qx = 12, qy = (H - qrSize) / 2;
  spr.fillRoundRect(qx - 5, qy - 5, qrSize + 10, qrSize + 10, 6, TFT_WHITE);
  for (int r = 0; r < 25; r++) {
    uint32_t row = QR_URL[r];
    for (int c = 0; c < 25; c++) {
      if ((row >> (24 - c)) & 1) spr.fillRect(qx + c * scale, qy + r * scale, scale, scale, BG);
    }
  }
  int tx = qx + qrSize + 14;
  spr.setTextColor(CYAN, BG);
  spr.setTextSize(2);
  spr.drawString("Emochi", tx, 18, 1);
  spr.setTextColor(TFT_WHITE, BG);
  spr.setTextSize(1);
  spr.drawString("1. WiFi: Emochi-Pet", tx, 48, 1);
  spr.drawString("2. Scan QR / buka:", tx, 64, 1);
  spr.setTextColor(GOLD, BG);
  spr.drawString("192.168.4.1", tx, 78, 1);
  spr.setTextColor(GRAY, BG);
  spr.drawString("Klik tombol: tutup", tx, 108, 1);
}

// ================= render wajah =================

static void drawFace() {
  spr.fillSprite(BG);
  drawAmbientBg();

  int by = baseEyeY, my = mouthY;
  int cx = centerX, L = eyeL_X, R = eyeR_X;
  int p = SINE[sineIndex];
  int lx = (int)roundf(curLookX);
  int ly = (int)roundf(curLookY);

  blinkPct = (blinkPhase == 1 || blinkPhase == 3) ? 85 : (blinkPhase == 2 ? 70 : 100);

  switch (emojiState) {

    case 0:                                   // normal
      tall(L + lx / 3, by - 22 + ly / 2, by + 22 + ly / 2);
      tall(R + lx / 3, by - 22 + ly / 2, by + 22 + ly / 2);
      spr.fillRect(cx - 9, my, 18, 6, FG);
      spr.fillRect(cx - 13, my - 4, 5, 5, FG);
      spr.fillRect(cx + 8, my - 4, 5, 5, FG);
      break;

    case 1:                                   // melirik halus
      tall(L + lx, by - 22 + ly, by + 22 + ly);
      tall(R + lx, by - 22 + ly, by + 22 + ly);
      spr.fillRect(cx - 6, my, 12, 6, FG);
      break;

    case 2:                                   // kaget (gaya pil lebar + pupil kecil + mulut O)
      tall(L, by - 26, by + 26);
      tall(R, by - 26, by + 26);
      spr.fillCircle(L + lx / 3, by + ly / 3, 6, BG);
      spr.fillCircle(R + lx / 3, by + ly / 3, 6, BG);
      spr.fillCircle(cx, my + 2, 7, FG);
      spr.fillCircle(cx, my + 2, 3, BG);
      break;

    case 3: {                                 // menguap
      int ph = (loopCounter % 44);
      int mr = (ph < 22) ? (4 + ph / 3) : (11 - (ph - 22) / 3);
      if (mr < 4) mr = 4;
      smile(L, by - 4, 15, 5);
      smile(R, by - 4, 15, 5);
      spr.fillCircle(cx, my + 2, mr, FG);
      break;
    }

    case 26: {                                // bingung
      int t = ((loopCounter / 14) % 2) ? 4 : -4;
      tall(L + 5, by - 14 - t, by + 10 - t);
      tall(R + 5, by - 14 + t, by + 10 + t);
      wavy(cx, my + 4, 20, 3, 3);
      qmark(cx + 76 + SINE[(loopCounter / 2) % 14], by - 34 + p, 12, GOLD);
      if ((loopCounter / 10) % 2 == 0) qmark(cx - 78, by - 24 - p, 8, GOLD);
      break;
    }

    case 4:                                   // mengantuk
      spr.fillRect(L - 17, by, 34, 26, FG);
      spr.fillCircle(L, by + 26, 17, FG);
      spr.fillRect(R - 17, by, 34, 26, FG);
      spr.fillCircle(R, by + 26, 17, FG);
      spr.fillRect(cx - 9, my + 2, 18, 5, FG);
      break;

    case 5:                                   // sedih
      tall(L, by - 22, by + 33);
      tall(R, by - 22, by + 33);
      spr.fillRect(cx - 9, my + 6, 18, 5, FG);
      spr.fillRect(cx - 9, my + 1, 5, 5, FG);
      spr.fillRect(cx + 4, my + 1, 5, 5, FG);
      break;

    case 6: {                                 // cool (kacamata rounded-pill ala mochi)
      spr.fillRoundRect(L - 22, by - 14, 44, 28, 11, FG);
      spr.fillRoundRect(R - 22, by - 14, 44, 28, 11, FG);
      spr.fillRect(cx - 12, by - 8, 24, 5, FG);
      spr.fillRoundRect(L - 16, by - 8, 32, 16, 6, BG);
      spr.fillRoundRect(R - 16, by - 8, 32, 16, 6, BG);
      int sh = (loopCounter * 2) % 36 - 8;
      if (sh >= 0 && sh <= 20) {
        thickLine(L - 10 + sh, by - 5, L - 14 + sh, by + 5, 3, FG);
        thickLine(R - 10 + sh, by - 5, R - 14 + sh, by + 5, 3, FG);
      }
      thickLine(cx - 10, my + 4, cx + 8, my + 4, 5);
      thickLine(cx + 8, my + 4, cx + 16, my - 4, 5);
      break;
    }

    case 7:                                   // curiga
      tall(L, by - 22, by + 22);
      tall(R, by - 36, by + 8);
      spr.fillRect(cx - 8, my + 2, 16, 5, FG);
      break;

    case 8: {                                 // vibing / musik
      int bop = (loopCounter % 12 < 6) ? -2 : 2;
      arch(L, by + 6 + bop, 17, 6);
      arch(R, by + 6 - bop, 17, 6);
      smile(cx, my - 8, 12, 4);
      int ny1 = by - 20 - ((loopCounter * 2) % 34);
      int ny2 = by - 10 - (((loopCounter + 8) * 2) % 34);
      musicNote(cx - 72 + SINE[sineIndex], ny1, CYAN);
      musicNote(cx + 68 - SINE[sineIndex], ny2, GOLD);
      break;
    }

    case 9: {                                 // tidur zzz
      spr.fillRect(L - 11, by + 2, 22, 4, FG);
      spr.fillRect(R - 11, by + 2, 22, 4, FG);
      spr.fillRect(cx - 4, my + 3, 8, 3, FG);
      int z = zOffset;
      spr.fillRect(cx + 14, by - 18 - z, 8, 2, FG);
      spr.fillRect(cx + 18, by - 16 - z, 2, 2, FG);
      spr.fillRect(cx + 16, by - 14 - z, 2, 2, FG);
      spr.fillRect(cx + 14, by - 12 - z, 8, 2, FG);
      spr.fillRect(cx + 20, by - 30 - z, 10, 2, FG);
      spr.fillRect(cx + 25, by - 28 - z, 2, 3, FG);
      spr.fillRect(cx + 23, by - 25 - z, 2, 3, FG);
      spr.fillRect(cx + 20, by - 22 - z, 10, 2, FG);
      spr.fillRect(cx + 10, by - 46 - z, 13, 2, FG);
      spr.fillRect(cx + 17, by - 44 - z, 2, 4, FG);
      spr.fillRect(cx + 14, by - 40 - z, 2, 4, FG);
      spr.fillRect(cx + 10, by - 36 - z, 13, 2, FG);
      break;
    }

    case 10:                                  // marah
      wide(L, by - 8, 16, by);
      wide(R, by - 8, 16, by);
      spr.fillRect(L - 17, by - 20, 12, 4, FG);
      spr.fillRect(L - 6, by - 17, 12, 4, FG);
      spr.fillRect(L + 5, by - 14, 12, 4, FG);
      spr.fillRect(R - 17, by - 14, 12, 4, FG);
      spr.fillRect(R - 6, by - 17, 12, 4, FG);
      spr.fillRect(R + 5, by - 20, 12, 4, FG);
      spr.fillRect(cx - 9, my, 18, 5, FG);
      spr.fillRect(cx - 13, my + 2, 5, 5, FG);
      spr.fillRect(cx + 8, my + 2, 5, 5, FG);
      break;

    case 11: {                                // ketawa
      int j = (loopCounter % 2) ? 2 : -1;
      arch(L, by + 6 + j, 19, 7);
      arch(R, by + 6 + j, 19, 7);
      bigD(cx, my - 14 + j, 17);
      break;
    }

    case 12: {                                // jatuh cinta
      int r = 11 + p / 2;
      heart(L, by - 8, r, PINK);
      heart(R, by - 8, r, PINK);
      smile(cx, my - 8, 9, 4);
      break;
    }

    case 13:                                  // kedip sebelah
      arch(L, by + 8, 18, 6);
      tall(R, by - 22, by + 22);
      smile(cx, my - 12, 13, 5);
      break;

    case 14: {                                // nangis
      tall(L, by - 10, by + 12);
      tall(R, by - 10, by + 12);
      thickLine(L - 16, by - 36, L + 14, by - 44, 4);
      thickLine(R - 14, by - 44, R + 16, by - 36, 4);
      int t1 = (loopCounter * 2) % 40;
      int t2 = (loopCounter * 2 + 20) % 40;
      drop(L, by + 24 + t1, CYAN);
      drop(R, by + 24 + t2, CYAN);
      int w = (loopCounter % 4 < 2) ? 0 : 1;
      arch(cx, my + 10 + w, 12, 5);
      break;
    }

    case 15:                                  // pusing
      spiral(L, by, loopCounter);
      spiral(R, by, loopCounter);
      wavy(cx, my + 2, 30, 4, 5);
      break;

    case 16: {                                // bosan
      int px = (int)roundf(curLookX * 0.7f);
      int lid = 18 + (100 - blinkPct) * 20 / 100;
      spr.fillCircle(L, by, 19, FG);
      spr.fillRect(L - 20, by - 20, 40, lid, BG);
      spr.fillCircle(L + px, by + 8, 6, BG);
      spr.fillCircle(R, by, 19, FG);
      spr.fillRect(R - 20, by - 20, 40, lid, BG);
      spr.fillCircle(R + px, by + 8, 6, BG);
      spr.fillRect(cx - 10, my + 2, 20, 4, FG);
      break;
    }

    case 17:                                  // malu
      arch(L, by + 4, 17, 6);
      arch(R, by + 4, 17, 6);
      for (int i = 0; i < 3; i++) {
        thickLine(L - 12 + i * 9, by + 32, L - 6 + i * 9, by + 22, 3, PINK);
        thickLine(R - 12 + i * 9, by + 32, R - 6 + i * 9, by + 22, 3, PINK);
      }
      smile(cx, my - 6, 7, 3);
      break;

    case 18:                                  // mata bintang
      star(L, by, 22 + p / 2, GOLD);
      star(R, by, 22 + p / 2, GOLD);
      bigD(cx, my - 12, 14);
      break;

    case 19:                                  // mati X_X
      thickLine(L - 14, by - 14, L + 14, by + 14, 6);
      thickLine(L - 14, by + 14, L + 14, by - 14, 6);
      thickLine(R - 14, by - 14, R + 14, by + 14, 6);
      thickLine(R - 14, by + 14, R + 14, by - 14, 6);
      spr.fillRect(cx - 12, my, 24, 5, FG);
      spr.fillRect(cx - 5, my + 4, 11, 9, FG);
      spr.fillCircle(cx, my + 13, 6, FG);
      break;

    case 20: {                                // takut
      int dx = (loopCounter % 2) ? 2 : -2;
      int jx = (loopCounter % 3) - 1;
      ring(L + dx, by, 19, 6);
      ring(R + dx, by, 19, 6);
      spr.fillCircle(L + dx + jx, by, 4, FG);
      spr.fillCircle(R + dx + jx, by, 4, FG);
      wavy(cx + dx, my + 2, 28, 3, 4);
      drop(cx + 62 + dx, by - 28 + (loopCounter % 16), CYAN);
      break;
    }

    case 21: {                                // mikir
      tall(L + 8, by - 30, by + 8);
      tall(R + 8, by - 30, by + 8);
      thickLine(cx + 2, my + 4, cx + 16, my - 2, 4);
      int n = (loopCounter / 8) % 4;
      for (int i = 0; i < n; i++) spr.fillCircle(cx + 62 + i * 11, by - 36, 3, FG);
      break;
    }

    case 22:                                  // smirk
      tall(L, by - 22, by + 22);
      tall(R, by - 6, by + 18);
      thickLine(cx - 12, my + 4, cx + 8, my + 4, 5);
      thickLine(cx + 8, my + 4, cx + 16, my - 4, 5);
      break;

    case 23:                                  // tenang
      smile(L, by - 4, 17, 6);
      smile(R, by - 4, 17, 6);
      smile(cx, my - 10, 12, 4);
      break;

    case 24: {                                // cium
      thickLine(L - 12, by - 14, L + 10, by, 6);
      thickLine(L + 10, by, L - 12, by + 14, 6);
      thickLine(R + 12, by - 14, R - 10, by, 6);
      thickLine(R - 10, by, R + 12, by + 14, 6);
      ring(cx, my + 2, 8, 4);
      int hy = my - 12 - ((loopCounter * 2) % 56);
      heart(cx + SINE[(loopCounter / 2) % 14], hy, 5, PINK);
      break;
    }

    case 25:                                  // berbinar
      tall(L, by - 22, by + 22);
      tall(R, by - 22, by + 22);
      star(L - 5, by - 10, 8 + (p > 0 ? 1 : 0), BG);
      star(R - 5, by - 10, 8 + (p > 0 ? 1 : 0), BG);
      smile(cx, my - 8, 10, 4);
      break;

    case 27: {                                // lemas
      int w = (loopCounter % 6 < 3) ? 0 : 1;
      spr.fillCircle(L, by + 14, 17, FG);
      spr.fillRect(L - 18, by - 4, 36, 18, BG);
      spr.fillCircle(R, by + 14, 17, FG);
      spr.fillRect(R - 18, by - 4, 36, 18, BG);
      arch(cx, my + 12 + w, 10, 4);
      break;
    }

    case 28: {                                // minta cas
      int on = (loopCounter / 12) % 2;
      tall(L, by - 30, by - 16);
      tall(R, by - 30, by - 16);
      thickLine(L - 16, by - 52, L + 14, by - 60, 4);
      thickLine(R - 14, by - 60, R + 16, by - 52, 4);
      int bw = 76, bh = 38, bx = cx - bw / 2 - 4, bY = by + 16 + (p > 0 ? 1 : 0);
      batteryIcon(bx, bY, bw, bh, battValid ? battPct : 5, RED);
      if (on) bolt(bx + bw / 2, bY + bh / 2, 13, YEL);
      break;
    }

    case 29: {                                // tunjuk colokan
      int dx = -30, nudge = ((loopCounter / 6) % 2) ? 5 : 0;
      tall(L + dx, by - 10, by + 12);
      tall(R + dx, by - 10, by + 12);
      thickLine(L + dx - 16, by - 36, L + dx + 14, by - 44, 4);
      thickLine(R + dx - 14, by - 44, R + dx + 16, by - 36, 4);
      arch(cx + dx, my + 12, 10, 4);
      int px = cx + 50 - nudge, py = by - 4;
      spr.fillRoundRect(px, py, 30, 24, 6, FG);
      spr.fillRect(px - 9, py + 4, 9, 4, FG);
      spr.fillRect(px - 9, py + 16, 9, 4, FG);
      thickLine(px + 30, py + 12, px + 52, py + 12, 5);
      if ((loopCounter / 10) % 2 == 0) bolt(px + 15, py - 16, 9, YEL);
      break;
    }

    case 30: {                                // charging nyaman
      smile(L, by - 2, 16, 5);
      smile(R, by - 2, 16, 5);
      smile(cx, my - 10, 10, 4);
      int pulse = (loopCounter / 8) % 2;
      bolt(cx + 76, by - 24, 10 + pulse * 2, GREEN);
      break;
    }
  }
}

static void drawClockMode() {
  spr.fillSprite(BG);
  drawAmbientBg();
  int hh, mm, ss;
  getClockHM(hh, mm, ss);
  char buf[8];
  snprintf(buf, sizeof buf, "%02d%c%02d", hh, (ss % 2) ? ':' : ' ', mm);

  // Mata mochi kecil di bagian atas mengintip
  int my = 30 + SINE[sineIndex] / 2;
  int lx = (int)roundf(curLookX * 0.5f);
  spr.fillRoundRect(centerX - 28 + lx, my - 12, 14, 24, 7, FG);
  spr.fillRoundRect(centerX + 14 + lx, my - 12, 14, 24, 7, FG);

  spr.setTextColor(FG, BG);
  spr.setTextSize(4);
  int tw = 5 * 24;
  spr.drawString(buf, (W - tw) / 2, 68, 1);
}

static void drawPomodoroMode() {
  spr.fillSprite(BG);
  drawAmbientBg();
  uint32_t now = millis();
  if (now >= pomoEndMs) {
    pomoBreak = !pomoBreak;
    pomoEndMs = now + (pomoBreak ? 300000UL : 1500000UL);
    bounce(-5.0f);
  }
  uint32_t rem = (pomoEndMs - now) / 1000;
  uint32_t tot = pomoBreak ? 300 : 1500;
  char buf[8];
  snprintf(buf, sizeof buf, "%02lu:%02lu", rem / 60, rem % 60);

  // Mata fokus / santai di atas
  int my = 32 + SINE[sineIndex] / 2;
  if (pomoBreak) {
    arch(centerX - 24, my + 4, 12, 4, GREEN);
    arch(centerX + 24, my + 4, 12, 4, GREEN);
  } else {
    spr.fillRoundRect(centerX - 28, my - 12, 14, 24, 7, FG);
    spr.fillRoundRect(centerX + 14, my - 12, 14, 24, 7, FG);
  }

  spr.setTextColor(pomoBreak ? GREEN : FG, BG);
  spr.setTextSize(4);
  spr.drawString(buf, (W - 5 * 24) / 2, 66, 1);

  int pw = ((W - 40) * (tot - rem)) / tot;
  spr.fillRoundRect(20, H - 14, W - 40, 6, 3, DARK);
  if (pw > 2) spr.fillRoundRect(20, H - 14, pw, 6, 3, pomoBreak ? GREEN : CYAN);
}

static void squashRows(int c, int pct) {
  uint16_t* b = (uint16_t*)spr.getPointer();
  if (!b || pct >= 100) return;
  for (int d = 0; d <= c; d++) {
    int dst = c - d, src = c - (d * 100) / pct;
    uint16_t* dp = b + dst * W;
    if (src < 0) memset(dp, 0, W * 2);
    else if (src != dst) memcpy(dp, b + src * W, W * 2);
  }
  for (int d = 1; c + d < H; d++) {
    int dst = c + d, src = c + (d * 100) / pct;
    uint16_t* dp = b + dst * W;
    if (src >= H) memset(dp, 0, W * 2);
    else memcpy(dp, b + src * W, W * 2);
  }
}

static void drawBatteryOverlay(bool withText) {
  bool red = battValid && battPct <= 20 && !isCharging;
  uint16_t col = isCharging ? GREEN : (red ? RED : FG);
  int x = W - 48, y = 5;
  batteryIcon(x, y, 38, 18, battValid ? battPct : 0, col);
  if (isCharging) bolt(x + 19, y + 9, 6, YEL);
  if (withText) {
    char b[8];
    if (battValid) snprintf(b, sizeof b, "%d%%", battPct);
    else snprintf(b, sizeof b, "--");
    spr.setTextColor(col, BG);
    spr.setTextSize(2);
    spr.drawString(b, x - 6 - (int)strlen(b) * 12, y + 1, 1);
  }
}

static void applyBrightness() {
  int pct = brightness * 10;
  int duty = (255 * pct * pct) / 10000;
  if (duty < 6) duty = 6;
  ledcWrite(BL_CH, duty);
}

static void drawBrightnessOverlay() {
  int px = 24, py = 26, pw = W - 48, ph = 84;
  spr.fillRoundRect(px, py, pw, ph, 10, GRAY);
  spr.fillRoundRect(px + 2, py + 2, pw - 4, ph - 4, 9, BG);
  char t[24];
  snprintf(t, sizeof t, "Kecerahan %d%%", brightness * 10);
  spr.setTextColor(FG, BG);
  spr.setTextSize(2);
  spr.drawString(t, px + (pw - (int)strlen(t) * 12) / 2, py + 10, 1);
  int segW = 14, gap = 3, total = 10 * segW + 9 * gap;
  int sx = px + (pw - total) / 2, sy = py + 34;
  for (int i = 0; i < 10; i++) {
    spr.fillRoundRect(sx + i * (segW + gap), sy, segW, 16, 3, i < brightness ? FG : DARK);
  }
  spr.setTextSize(1);
  const char* hint = "ATAS: terang    BAWAH: redup";
  spr.drawString(hint, px + (pw - (int)strlen(hint) * 6) / 2, py + 62, 1);
}

static void drawMiniGameOverlay() {
  int tx = W - 26, ty = (gameTarget == 0) ? 24 : (H - 24);
  uint16_t c = (gameFeedback == 1) ? GREEN : (gameFeedback == -1 ? RED : GOLD);
  star(tx, ty, 12 + (SINE[sineIndex] > 0 ? 2 : 0), c);
  for (int i = 0; i < 5; i++) {
    uint16_t dc = (i < gameScore) ? GOLD : (i < gameRound ? GRAY : DARK);
    spr.fillCircle(12 + i * 11, 12, 3, dc);
  }
}

void render(int transPct) {
  if (qrShowOn) {
    drawQRScreen();
    spr.pushSprite(0, 0);
    return;
  }
  if (displayMode == 1 && !gameMode && !setMode) {
    drawClockMode();
  } else if (displayMode == 2 && !gameMode && !setMode) {
    drawPomodoroMode();
  } else {
    drawFace();
    if (transPct < 100) squashRows(baseEyeY, transPct);
  }

  if (setMode) drawBrightnessOverlay();
  else if (gameMode) drawMiniGameOverlay();
  else {
    drawSpeechBubble();
    if (battShowOn) drawBatteryOverlay(true);
    else if (lowBattery && emojiState != 28 && (loopCounter / 12) % 2 == 0) drawBatteryOverlay(false);
  }
  spr.pushSprite(0, 0);
}

// ================= NVS, Baterai & Power =================

static void savePetState() {
  prefs.putUChar("attn", (uint8_t)constrain(attention, 0, 100));
  prefs.putUChar("ener", (uint8_t)constrain(energy, 0, 100));
  prefs.putUChar("aff",  (uint8_t)constrain(affection, 0, 100));
  prefs.putUChar("temp", (uint8_t)constrain(temper, 0, 100));
  prefs.putUChar("mood", (uint8_t)constrain(currentMood, 0, NUM_MOODS - 1));
  prefs.putUChar("thm",  themeId);
  stateDirty = false;
  lastStateSave = millis();
}

static void loadPetState() {
  attention   = prefs.getUChar("attn", 75);
  energy      = prefs.getUChar("ener", 80);
  affection   = prefs.getUChar("aff", 50);
  temper      = prefs.getUChar("temp", 25);
  currentMood = prefs.getUChar("mood", 0) % NUM_MOODS;
  themeId     = prefs.getUChar("thm", 0) % 5;
  FG = THEMES[themeId];
}

static int pctFromMv(int mv) {
  static const int T[9][2] = {{3300, 0}, {3500, 5}, {3600, 15}, {3700, 35}, {3800, 55},
                              {3900, 70}, {4000, 82}, {4100, 92}, {4200, 100}};
  if (mv <= T[0][0]) return 0;
  if (mv >= T[8][0]) return 100;
  for (int i = 1; i < 9; i++) {
    if (mv <= T[i][0]) {
      return T[i - 1][1] + (T[i][1] - T[i - 1][1]) * (mv - T[i - 1][0]) / (T[i][0] - T[i - 1][0]);
    }
  }
  return 100;
}

static void readBattery(bool first) {
  digitalWrite(BAT_EN, HIGH);
  delay(3);
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) { sum += analogReadMilliVolts(BAT_PIN); delay(1); }
  digitalWrite(BAT_EN, LOW);
  int mv = (int)(sum / 8) * 2;
  battValid = mv > 2800;
  if (!battValid) { lowBattery = false; isCharging = false; critCount = 0; return; }
  prevVbat = vbat;
  vbat = (first || vbat == 0) ? mv : (vbat * 7 + mv * 3) / 10;
  battPct = pctFromMv(vbat);

  if (vbat > 4230) { isCharging = true; riseCount = 0; }
  else if (!first && vbat - prevVbat >= 12) { if (++riseCount >= 2) isCharging = true; }
  else if (!first && prevVbat - vbat >= 10) { riseCount = 0; isCharging = false; }

  if (isCharging) { lowBattery = false; critCount = 0; }
  else {
    if (!lowBattery && vbat < 3500) lowBattery = true;
    else if (lowBattery && vbat > 3600) lowBattery = false;
    if (vbat < 3300) critCount++; else critCount = 0;
  }
}

static void powerOff() {
  savePetState();
  if (wifiOn) { server.stop(); WiFi.softAPdisconnect(true); WiFi.mode(WIFI_OFF); }
  emojiState = 9;
  displayMode = 0;
  blinkPhase = 0;
  battShowOn = false;
  qrShowOn = false;
  for (int i = 0; i < 22; i++) {
    zOffset = (zOffset + 1) % 28;
    loopCounter++;
    render(100);
    delay(40);
  }
  while (digitalRead(BTN_POWER) == LOW) delay(10);
  delay(80);
  ledcWrite(BL_CH, 0);
  ledcDetachPin(TFT_BL);
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, LOW);
  tft.writecommand(TFT_DISPOFF);
  tft.writecommand(TFT_SLPIN);
  delay(120);
  esp_sleep_enable_ext0_wakeup(GPIO_NUM_35, 0);
  esp_deep_sleep_start();
}

// ================= Web Server (Studio HP) =================

static void setupWebRoutes() {
  server.on("/", []() { server.send_P(200, "text/html", WEB_HTML); });

  server.on("/api/look", []() {
    float x = server.hasArg("x") ? server.arg("x").toFloat() : 0.0f;
    float y = server.hasArg("y") ? server.arg("y").toFloat() : 0.0f;
    targetLookX = constrain(x, -1.0f, 1.0f) * 14.0f;
    targetLookY = constrain(y, -1.0f, 1.0f) * 8.0f;
    webLookUntil = millis() + 700;
    lastInteractAt = millis();
    if (qrShowOn) qrShowOn = false;
    server.send(200, "text/plain", "ok");
  });

  server.on("/api/poke", []() {
    lastInteractAt = millis();
    doPoke();
    server.send(200, "text/plain", "ok");
  });

  server.on("/api/say", []() {
    if (server.hasArg("t")) {
      String s = server.arg("t");
      s.trim();
      snprintf(speechText, sizeof speechText, "%s", s.c_str());
      speechUntil = millis() + 5000;
      bounce(-4.0f);
    }
    server.send(200, "text/plain", "ok");
  });

  server.on("/api/theme", []() {
    int id = server.hasArg("id") ? server.arg("id").toInt() : 0;
    themeId = (uint8_t)constrain(id, 0, 4);
    FG = THEMES[themeId];
    stateDirty = true;
    bounce(-3.5f);
    server.send(200, "text/plain", "ok");
  });

  server.on("/api/mode", []() {
    int id = server.hasArg("id") ? server.arg("id").toInt() : 0;
    displayMode = (uint8_t)constrain(id, 0, 2);
    if (displayMode == 2) {
      pomoBreak = false;
      pomoEndMs = millis() + 1500000UL;
    }
    if (qrShowOn) qrShowOn = false;
    bounce(-3.5f);
    server.send(200, "text/plain", "ok");
  });

  server.on("/api/time", []() {
    int h = server.hasArg("h") ? server.arg("h").toInt() : 0;
    int m = server.hasArg("m") ? server.arg("m").toInt() : 0;
    int s = server.hasArg("s") ? server.arg("s").toInt() : 0;
    clockBaseSec = (uint32_t)constrain(h, 0, 23) * 3600UL +
                   (uint32_t)constrain(m, 0, 59) * 60UL +
                   (uint32_t)constrain(s, 0, 59);
    clockSyncMs = millis();
    timeSynced = true;
    server.send(200, "text/plain", "ok");
  });

  server.on("/api/state", []() {
    int hh, mm, ss;
    getClockHM(hh, mm, ss);
    char buf[96];
    snprintf(buf, sizeof buf, "{\"at\":%d,\"en\":%d,\"bt\":%d,\"tm\":\"%02d:%02d\"}",
             attention, energy, battValid ? battPct : -1, hh, mm);
    server.send(200, "application/json", buf);
  });
}

static void toggleWifiPortal() {
  if (!wifiOn) {
    WiFi.mode(WIFI_AP);
    WiFi.softAP("Emochi-Pet");
    setupWebRoutes();
    server.begin();
    wifiOn = true;
    qrShowOn = true;
  } else {
    server.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    wifiOn = false;
    qrShowOn = false;
    bounce(-3.0f);
  }
}

// ================= Logika & Local AI =================

static void changeState(int s) {
  if (trans && transFrame <= 2) { pendingState = s; return; }
  if (s == emojiState) return;
  pendingState = s;
  trans = true;
  transFrame = 0;
}

static void go(int s, int react) {
  reactionTimer = react;
  stateTimer = 0;
  changeState(s);
}

static int moodFromAttention() {
  if (timeSynced) {
    int hh, mm, ss;
    getClockHM(hh, mm, ss);
    if (hh >= 23 || hh < 5) return 2;                 // malam -> cenderung mengantuk
  }
  if (energy < 20) return 2;
  if (temper > 65 && attention < 50) return 3;
  if (attention >= 70) return (affection >= 60 || random(0, 2)) ? 4 : 1;
  if (attention >= 40) return 0;
  if (attention >= 20) return 3;
  if (attention >= 8)  return 5;
  return 2;
}

static int pickNextState() {
  if (isCharging && random(0, 4) == 0) return 30;
  if (energy < 18) return (emojiState == 3) ? 4 : ((emojiState == 4) ? 9 : 3);

  int r = random(0, 100);
  if (emojiState == 21 && r < 45) return (r < 20) ? 2 : 1;
  if (emojiState == 3  && r < 65) return 4;
  if (emojiState == 4  && r < 60) return 9;
  if (emojiState == 10 && r < 60) return (r < 30) ? 7 : 16;

  uint8_t cand[10];
  for (int i = 0; i < POOL_SIZE; i++) cand[i] = POOL[currentMood][i];
  cand[8] = (affection >= 65) ? 6 : (temper >= 60 ? 7 : 0);
  cand[9] = (affection >= 60) ? 12 : (energy < 40 ? 3 : 8);

  int next = emojiState;
  for (int t = 0; t < 6 && next == emojiState; t++) next = cand[random(0, 10)];
  return next;
}

static void startMiniGame() {
  gameMode = true;
  gameRound = 0;
  gameScore = 0;
  gameFeedback = 0;
  gameTarget = random(0, 2);
  gameTimer = 45;
  targetLookX = 10.0f;
  targetLookY = (gameTarget == 0) ? -8.0f : 8.0f;
  bounce(-4.0f);
  go(1, 50);
}

static void finishMiniGame() {
  gameMode = false;
  targetLookX = 0; targetLookY = 0;
  if (gameScore >= 3) {
    attention = min(100, attention + 20);
    affection = min(100, affection + 6);
    temper    = max(0, temper - 5);
    energy    = max(0, energy - 5);
    bounce(-6.0f);
    go((gameScore == 5) ? 6 : 18, 90);
  } else {
    attention = min(100, attention + 8);
    go(17, 70);
  }
  stateDirty = true;
}

static void doPoke() {
  pressCount++;
  pressDecay = 60;
  bool lonely = attention < 25;
  bounce(-4.5f);

  if (pressCount <= 2) {
    attention = min(100, attention + (lonely ? 25 : 8));
    affection = min(100, affection + 2);
    temper    = max(0, temper - 1);
  } else {
    temper    = min(100, temper + 4);
    affection = max(0, affection - 1);
  }
  stateDirty = true;

  if (pressCount >= 5) {
    energy = max(0, energy - 3);
    go(15, 80);
  } else if (pressCount >= 3) {
    go(10, 60);
  } else if (lonely) {
    static const uint8_t joy[3] = {12, 25, 18};
    go(joy[random(0, 3)], 70);
  } else if (affection >= 75 && random(0, 3) == 0) {
    go(24, 60);
  } else {
    go(26, 50);
  }
}

void setup() {
  pinMode(BTN_POWER, INPUT);
  pinMode(BTN_POKE, INPUT_PULLUP);
  pinMode(BAT_EN, OUTPUT);
  digitalWrite(BAT_EN, LOW);

  tft.init();
  tft.setRotation(ROTATION);
  tft.fillScreen(BG);

  prefs.begin("emochi", false);
  int b = prefs.getUChar("br", 10);
  brightness = (b < 1) ? 1 : (b > 10 ? 10 : b);
  loadPetState();

  ledcSetup(BL_CH, 5000, 8);
  ledcAttachPin(TFT_BL, BL_CH);
  applyBrightness();

  W = tft.width();
  H = tft.height();
  centerX = W / 2;
  centerY = H / 2;
  eyeL_X = centerX - 32;
  eyeR_X = centerX + 32;
  baseEyeY = centerY + 1;
  mouthY = centerY + 37;

  if (!spr.createSprite(W, H)) {
    tft.setTextColor(FG, BG);
    tft.drawString("Sprite gagal (RAM)", 10, 10, 2);
    while (true) delay(1000);
  }

  initAmbient();
  debTop = prevTop = digitalRead(BTN_POWER);
  debBot = prevBot = digitalRead(BTN_POKE);
  readBattery(true);
  lastInteractAt = millis();
  lastStateSave = millis();
}

void loop() {
  if (wifiOn) server.handleClient();

  uint32_t now = millis();
  if (now - lastFrame < 40) return;   // ~25 fps
  lastFrame = now;
  battShowOn = now < battShowUntil;

  // --- Debounce tombol (35ms) ---
  bool rawTop = digitalRead(BTN_POWER);
  bool rawBot = digitalRead(BTN_POKE);
  if (rawTop != debTop) { debTop = rawTop; topChangeAt = now; }
  if (rawBot != debBot) { debBot = rawBot; botChangeAt = now; }
  static bool stableTop = true, stableBot = true;
  if (now - topChangeAt >= 35) stableTop = debTop;
  if (now - botChangeAt >= 35) stableBot = debBot;

  bool top = stableTop, bot = stableBot;
  bool topPressed  = (!top && prevTop);
  bool botPressed  = (!bot && prevBot);
  bool botReleased = (bot && !prevBot);

  if (topPressed || botPressed) {
    lastInteractAt = now;
    if (idleSleepEntered) {
      idleSleepEntered = false;
      applyBrightness();
      bounce(-4.0f);
      go(2, 40);
    }
    if (qrShowOn && !comboActive) {
      qrShowOn = false;
      prevTop = top; prevBot = bot;
      return;
    }
  }

  // --- Combo 2 tombol: tap (<600ms) = Mini-Game | tahan (>=800ms) = Wi-Fi QR ---
  if (!setMode && !gameMode && !top && !bot && !comboActive) {
    comboActive = true;
    comboLongDone = false;
    comboDownAt = now;
    haveTop = false;
    longDone = true;
    topLongDone = true;
  }
  if (comboActive) {
    if (!top && !bot && !comboLongDone && now - comboDownAt >= 800) {
      comboLongDone = true;
      toggleWifiPortal();
    }
    if (top && bot) {
      if (!comboLongDone && now - comboDownAt < 600) startMiniGame();
      comboActive = false;
    }
  } else if (gameMode) {
    if (gameFeedback != 0) {
      if (--gameTimer <= 0) {
        if (++gameRound >= 5) finishMiniGame();
        else {
          gameFeedback = 0;
          gameTarget = random(0, 2);
          gameTimer = 45;
          targetLookX = 10.0f;
          targetLookY = (gameTarget == 0) ? -8.0f : 8.0f;
        }
      }
    } else {
      if (topPressed || botPressed) {
        int guess = topPressed ? 0 : 1;
        if (guess == gameTarget) { gameScore++; gameFeedback = 1; bounce(-3.5f); }
        else { gameFeedback = -1; }
        gameTimer = 15;
      } else if (--gameTimer <= 0) {
        gameFeedback = -1;
        gameTimer = 15;
      }
    }
  } else {
    // --- Tombol atas ---
    if (topPressed) {
      topDownAt = now;
      topLongDone = false;
      if (setMode) {
        if (brightness < 10) brightness++;
        applyBrightness();
        brightDirty = true;
        setUntil = now + 4000;
      } else {
        if (haveTop && now - lastTopPress < 450) powerOff();
        lastTopPress = now;
        haveTop = true;
        battShowUntil = now + 3000;
        battShowOn = true;
      }
    }
    if (!top && !topLongDone && !setMode && now - topDownAt >= 800) {
      topLongDone = true;
      setMode = true;
      setUntil = now + 4000;
      battShowUntil = 0;
      battShowOn = false;
    }

    // --- Tombol bawah ---
    if (botPressed) {
      botDownAt = now;
      longDone = false;
      if (setMode) {
        if (brightness > 1) brightness--;
        applyBrightness();
        brightDirty = true;
        setUntil = now + 4000;
        longDone = true;
      }
    }
    if (!setMode && !bot && !longDone && now - botDownAt >= 800) {
      longDone = true;
      currentMood = (currentMood + 1) % NUM_MOODS;
      moodHold = 1500;
      stateTimer = 100;
      stateDirty = true;
      bounce(-3.0f);
    }
    if (botReleased && !longDone) doPoke();
  }

  prevTop = top;
  prevBot = bot;

  if (setMode && now > setUntil) {
    setMode = false;
    if (brightDirty) { prefs.putUChar("br", brightness); brightDirty = false; }
  }

  loopCounter++;
  stateTimer++;
  blinkTimer++;
  moodTimer++;

  if (pressDecay > 0) pressDecay--; else pressCount = 0;

  if (++attnTimer >= 150) { attnTimer = 0; if (attention > 0) { attention--; stateDirty = true; } }
  if (++energyTimer >= 125) {
    energyTimer = 0;
    if (emojiState == 9 || emojiState == 23 || emojiState == 30) {
      if (energy < 100) { energy = min(100, energy + 2); stateDirty = true; }
    } else if (emojiState == 11 || emojiState == 15) {
      if (energy > 0) { energy--; stateDirty = true; }
    } else if (loopCounter % 2 == 0 && energy > 0) {
      energy--;
    }
  }

  if (stateDirty && now - lastStateSave >= 60000) savePetState();

  if (battValid && !isCharging && !wifiOn && !setMode && !gameMode) {
    uint32_t idle = now - lastInteractAt;
    if (idle >= IDLE_OFF_MS) powerOff();
    else if (idle >= IDLE_SLEEP_MS && !idleSleepEntered) {
      idleSleepEntered = true;
      ledcWrite(BL_CH, 12);
      changeState(9);
    }
  }

  if (moodHold > 0) moodHold--;
  else if (moodTimer > 150) { moodTimer = 0; currentMood = moodFromAttention(); }

  if (loopCounter % 200 == 0) {
    readBattery(false);
    if (critCount >= 3) powerOff();
  }

  if (gameMode) {
    // dikendalikan mini-game
  } else if (reactionTimer > 0) {
    reactionTimer--;
  } else if (lowBattery) {
    static const uint8_t LOW_POOL[6] = {27, 28, 29, 28, 27, 29};
    bool isLow = emojiState == 27 || emojiState == 28 || emojiState == 29;
    if (!isLow) { stateTimer = 0; changeState(27); }
    else if (stateTimer > 100) {
      stateTimer = 0;
      int next = emojiState;
      for (int t = 0; t < 4 && next == emojiState; t++) next = LOW_POOL[random(0, 6)];
      changeState(next);
    }
  } else if (!idleSleepEntered && stateTimer > 75) {
    stateTimer = 0;
    changeState(pickNextState());
  }

  if (!trans && reactionTimer == 0 && canBlink(emojiState)) {
    if (blinkPhase == 0 && blinkTimer > blinkCooldown) {
      if (random(1, 5) == 1) {
        blinkPhase = 1; blinkTimer = 0;
        doubleBlinkPending = (random(0, 5) == 0);
        blinkCooldown = random(55, 115);
      }
    } else if (blinkPhase == 1 && blinkTimer > 2) { blinkPhase = 2; blinkTimer = 0; }
      else if (blinkPhase == 2 && blinkTimer > 3) { blinkPhase = 3; blinkTimer = 0; }
      else if (blinkPhase == 3 && blinkTimer > 2) {
        blinkPhase = 0; blinkTimer = 0;
        if (doubleBlinkPending) { doubleBlinkPending = false; blinkPhase = 1; }
      }
  } else {
    blinkPhase = 0; blinkTimer = 0;
  }

  if (++zCounter >= 3) { zOffset = (zOffset + 1) % 28; zCounter = 0; }

  // --- Jelly bounce halus ---
  if (loopCounter % 2 == 0) sineIndex = (sineIndex + 1) % 14;
  velY += (-0.28f * springY) - (0.24f * velY);
  springY += velY;

  floatingY = SINE[sineIndex] + (int)roundf(springY);
  baseEyeY = centerY + 1 + floatingY;
  mouthY = centerY + 37 + floatingY;

  // --- Lirikan mata halus ---
  if (!gameMode && now > webLookUntil && --nextLookIn <= 0) {
    nextLookIn = random(45, 130);
    int dir = random(0, 5);
    if (dir == 0)      { targetLookX = -10.0f; targetLookY = 0.0f; }
    else if (dir == 1) { targetLookX =  10.0f; targetLookY = 0.0f; }
    else if (dir == 2) { targetLookX =   0.0f; targetLookY = -5.0f; }
    else if (dir == 3) { targetLookX =   0.0f; targetLookY =  5.0f; }
    else               { targetLookX =   0.0f; targetLookY = 0.0f; }
  }
  curLookX += (targetLookX - curLookX) * 0.24f;
  curLookY += (targetLookY - curLookY) * 0.24f;

  int transPct = 100;
  if (trans) {
    if (transFrame == 2) emojiState = pendingState;
    transPct = TRANS_PCT[transFrame];
    if (++transFrame >= 5) trans = false;
  }

  render(transPct);
}
