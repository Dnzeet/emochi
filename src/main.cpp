// Emochi - emoji ala Dasai Mochi untuk LilyGo T-Display (ESP32, 240x135)
// Fitur: 30+ ekspresi berwarna RGB565, animasi halus, Local AI (Markov + kepribadian + energi),
//        mini-game 2 tombol, deteksi charging, auto-sleep, dan penyimpanan state di NVS.
//
// Kontrol:
// - Tombol atas (GPIO35): klik = info baterai | dobel klik = power off | klik lagi = nyala | tahan = atur kecerahan
// - Tombol bawah (GPIO0): klik = colek (1-2x bingung/senang, 3-4x marah, 5x+ pusing) | tahan = ganti mood
// - Combo (klik tombol atas + bawah bersamaan): mulai Mini-Game Tebak Arah
// - Mode kecerahan: tombol atas = terang (+), tombol bawah = redup (-), otomatis tersimpan

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <esp_sleep.h>
#include <Preferences.h>

#define BTN_POWER 35   // tombol atas
#define BTN_POKE  0    // tombol bawah
#define BL_CH      0   // kanal PWM backlight
#define BAT_PIN   34   // ADC baterai (pembagi 2:1)
#define BAT_EN    14   // enable pengukuran baterai (diabaikan kalau tidak terpasang di board)
#define ROTATION 1   // ubah ke 3 kalau tampilan terbalik

TFT_eSPI tft;
TFT_eSprite spr(&tft);

const uint16_t BG     = TFT_BLACK;
const uint16_t FG     = TFT_WHITE;
const uint16_t RED    = 0xF800;
const uint16_t YEL    = 0xFFE0;
const uint16_t GOLD   = 0xFEA0;
const uint16_t PINK   = 0xFC9F;
const uint16_t CYAN   = 0x5E7F;
const uint16_t GREEN  = 0x07E0;
const uint16_t GRAY   = 0x8C71;

// ---- ID ekspresi ----
// 0 normal | 1 melirik | 2 kaget | 3 menguap | 4 ngantuk | 5 sedih | 6 cool | 7 curiga
// 8 vibing/musik | 9 tidur | 10 marah | 11 ketawa | 12 jatuh cinta | 13 kedip sebelah
// 14 nangis | 15 pusing | 16 bosan | 17 malu | 18 mata bintang | 19 mati (X_X)
// 20 takut | 21 mikir | 22 smirk | 23 tenang | 24 cium | 25 berbinar | 26 bingung
// 27 lemas | 28 minta cas | 29 tunjuk colokan | 30 charging

const int NUM_MOODS = 6;
const int POOL_SIZE = 8;
// Mood: 0 normal, 1 happy, 2 sleepy, 3 grumpy, 4 malu/cinta, 5 sedih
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
int blinkPhase = 0, blinkTimer = 0;
int blinkCooldown = 80;
bool doubleBlinkPending = false;
int reactionTimer = 0, pressCount = 0, pressDecay = 0;
int zOffset = 0, zCounter = 0;

// lirikan mata halus (interpolasi 2D)
float curLookX = 0.0f, curLookY = 0.0f;
float targetLookX = 0.0f, targetLookY = 0.0f;
int nextLookIn = 60;

// efek glitch singkat saat di-spam
int glitchFrames = 0;

uint32_t lastFrame = 0;
uint32_t lastInteractAt = 0;
const uint32_t IDLE_SLEEP_MS = 300000;      // 5 menit tanpa interaksi (saat pakai baterai) -> tidur
const uint32_t IDLE_OFF_MS   = 330000;      // 5.5 menit -> deep sleep
bool idleSleepEntered = false;

// interaksi & Local AI: perhatian, energi, kepribadian (tersimpan di NVS)
int attention = 75, energy = 80;
int affection = 50, temper = 25;
int attnTimer = 0, energyTimer = 0, moodHold = 0;
bool stateDirty = false;
uint32_t lastStateSave = 0;

// tombol & debounce
bool prevTop = true, prevBot = true;
uint32_t topChangeAt = 0, botChangeAt = 0;
bool debTop = true, debBot = true;
uint32_t lastTopPress = 0, botDownAt = 0, topDownAt = 0;
bool haveTop = false, longDone = false, topLongDone = false;
bool comboHandled = false;

// kecerahan (1..10 = 10%..100%), tersimpan di NVS
Preferences prefs;
uint8_t brightness = 10;
bool setMode = false, brightDirty = false;
uint32_t setUntil = 0;

// baterai & deteksi charging
int vbat = 0, prevVbat = 0, battPct = 0, critCount = 0, riseCount = 0;
bool battValid = false, lowBattery = false, isCharging = false, battShowOn = false;
uint32_t battShowUntil = 0;

// transisi antar ekspresi
bool trans = false;
int transFrame = 0, pendingState = 0;
const uint8_t TRANS_PCT[5] = {75, 45, 20, 45, 75};

// mini-game 2 tombol (Tebak Arah Bintang)
bool gameMode = false;
int gameRound = 0, gameScore = 0, gameTarget = 0, gameTimer = 0;
int gameFeedback = 0; // 0=tunggu, 1=benar, -1=salah

// ================= helper gambar =================

static int blinkPct = 100;

static void tall(int cx, int y1, int y2, uint16_t c = FG) {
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

static void wide(int cx, int ry, int rh, int cy, uint16_t c = FG) {
  spr.fillRect(cx - 17, ry, 34, rh, c);
  spr.fillCircle(cx - 17, cy, 8, c);
  spr.fillCircle(cx + 17, cy, 8, c);
}

static void thickLine(int x0, int y0, int x1, int y1, int t, uint16_t c = FG) {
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

static void ring(int cx, int cy, int r, int th, uint16_t c = FG) {
  spr.fillCircle(cx, cy, r, c);
  spr.fillCircle(cx, cy, r - th, BG);
}

static void arch(int cx, int cy, int r, int th, uint16_t c = FG) {
  ring(cx, cy, r, th, c);
  spr.fillRect(cx - r - 1, cy + 1, 2 * r + 3, r + 2, BG);
}

static void smile(int cx, int cy, int r, int th, uint16_t c = FG) {
  ring(cx, cy, r, th, c);
  spr.fillRect(cx - r - 1, cy - r - 1, 2 * r + 3, r + 1, BG);
}

static void bigD(int cx, int cy, int r, uint16_t c = FG) {
  spr.fillCircle(cx, cy, r, c);
  spr.fillRect(cx - r - 1, cy - r - 1, 2 * r + 3, r + 1, BG);
}

static void heart(int cx, int cy, int r, uint16_t c = FG) {
  spr.fillCircle(cx - r, cy, r, c);
  spr.fillCircle(cx + r, cy, r, c);
  int ex = (int)(1.707f * r);
  int ey = (int)(0.707f * r);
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

static void wavy(int cx, int y, int w, int amp, int segs, uint16_t c = FG) {
  int px = cx - w / 2, py = y - amp;
  for (int i = 1; i <= segs; i++) {
    int x = cx - w / 2 + (w * i) / segs;
    int yy = y + ((i % 2) ? amp : -amp);
    thickLine(px, py, x, yy, 4, c);
    px = x; py = yy;
  }
}

static void spiral(int cx, int cy, int phase, uint16_t c = FG) {
  int px = cx, py = cy;
  for (int i = 1; i < 38; i++) {
    float a = i * 0.55f + phase * 0.35f;
    float r = i * 0.47f;
    int x = cx + (int)(cosf(a) * r), y = cy + (int)(sinf(a) * r);
    thickLine(px, py, x, y, 3, c);
    px = x; py = y;
  }
}

static void drop(int x, int y, uint16_t c = FG) {
  spr.fillCircle(x, y, 5, c);
  spr.fillTriangle(x - 5, y - 1, x + 5, y - 1, x, y - 13, c);
}

static void qmark(int x, int y, int r, uint16_t c = FG) {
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

static void angryVein(int x, int y, uint16_t c) {
  thickLine(x - 6, y - 2, x - 2, y - 2, 2, c);
  thickLine(x - 2, y - 2, x - 2, y - 6, 2, c);
  thickLine(x + 6, y - 2, x + 2, y - 2, 2, c);
  thickLine(x + 2, y - 2, x + 2, y - 6, 2, c);
  thickLine(x - 6, y + 4, x - 2, y + 4, 2, c);
  thickLine(x - 2, y + 4, x - 2, y + 8, 2, c);
  thickLine(x + 6, y + 4, x + 2, y + 4, 2, c);
  thickLine(x + 2, y + 4, x + 2, y + 8, 2, c);
}

static void batteryIcon(int x, int y, int w, int h, int pct, uint16_t col) {
  int r = h / 3;
  int cy = y + h / 2;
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

// ================= render =================

static void drawFace() {
  spr.fillSprite(BG);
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

    case 2: {                                 // kaget (O_O + !)
      ring(L, by, 21, 5, FG);
      ring(R, by, 21, 5, FG);
      spr.fillCircle(L + lx / 2, by + ly / 2, 5, FG);
      spr.fillCircle(R + lx / 2, by + ly / 2, 5, FG);
      spr.fillCircle(cx, my + 4, 7, FG);
      thickLine(cx + 68, by - 34, cx + 68, by - 10, 5, GOLD);
      spr.fillCircle(cx + 68, by, 3, GOLD);
      break;
    }

    case 3: {                                 // menguap (yawn)
      int ph = (loopCounter % 40);
      int mr = (ph < 20) ? (4 + ph / 2) : (14 - (ph - 20) / 2);
      if (mr < 4) mr = 4;
      smile(L, by - 4, 15, 5);
      smile(R, by - 4, 15, 5);
      spr.fillCircle(cx, my + 2, mr, FG);
      drop(R + 22, by + 10, CYAN);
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

    case 6: {                                 // cool (kacamata hitam + kilau)
      spr.fillRect(L - 24, by - 14, 46, 26, FG);
      spr.fillRect(R - 22, by - 14, 46, 26, FG);
      spr.fillRect(cx - 10, by - 10, 20, 6, FG);
      int sh = (loopCounter * 3) % 52 - 16;
      if (sh >= -12 && sh <= 26) {
        thickLine(L - 14 + sh / 2, by - 10, L - 22 + sh / 2, by + 8, 4, CYAN);
        thickLine(R - 12 + sh / 2, by - 10, R - 20 + sh / 2, by + 8, 4, CYAN);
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
      arch(L, by + 6 + bop, 17, 6, FG);
      arch(R, by + 6 - bop, 17, 6, FG);
      smile(cx, my - 8, 12, 4, FG);
      int ny1 = by - 20 - ((loopCounter * 2) % 34);
      int ny2 = by - 10 - (((loopCounter + 8) * 2) % 34);
      musicNote(cx - 72 + SINE[sineIndex], ny1, CYAN);
      musicNote(cx + 68 - SINE[sineIndex], ny2, GOLD);
      break;
    }

    case 9: {                                 // tidur zzz + sesekali mimpi
      spr.fillRect(L - 11, by + 2, 22, 4, FG);
      spr.fillRect(R - 11, by + 2, 22, 4, FG);
      spr.fillRect(cx - 4, my + 3, 8, 3, FG);
      if ((loopCounter / 80) % 3 == 2) {
        int dy = by - 30 - (zOffset / 2);
        spr.fillCircle(cx + 42, dy, 12, GRAY);
        spr.fillCircle(cx + 42, dy, 10, BG);
        heart(cx + 42, dy - 2, 3, PINK);
      } else {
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
      }
      break;
    }

    case 10:                                  // marah (dengan simbol urat merah)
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
      angryVein(cx + 68, by - 26, RED);
      break;

    case 11: {                                // ketawa
      int j = (loopCounter % 2) ? 2 : -1;
      arch(L, by + 6 + j, 19, 7);
      arch(R, by + 6 + j, 19, 7);
      bigD(cx, my - 14 + j, 17, PINK);
      break;
    }

    case 12: {                                // jatuh cinta (hati pink)
      int r = 11 + p / 2;
      heart(L, by - 8, r, PINK);
      heart(R, by - 8, r, PINK);
      smile(cx, my - 8, 9, 4, FG);
      break;
    }

    case 13:                                  // kedip sebelah
      arch(L, by + 8, 18, 6);
      tall(R, by - 22, by + 22);
      smile(cx, my - 12, 13, 5);
      break;

    case 14: {                                // nangis (air mata cyan)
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

    case 16: {                                // bosan (pupil bergerak halus)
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

    case 17:                                  // malu (pipi merona pink)
      arch(L, by + 4, 17, 6);
      arch(R, by + 4, 17, 6);
      for (int i = 0; i < 3; i++) {
        thickLine(L - 12 + i * 9, by + 32, L - 6 + i * 9, by + 22, 3, PINK);
        thickLine(R - 12 + i * 9, by + 32, R - 6 + i * 9, by + 22, 3, PINK);
      }
      smile(cx, my - 6, 7, 3);
      break;

    case 18:                                  // mata bintang (emas)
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
      spr.fillRect(cx - 5, my + 4, 11, 9, PINK);
      spr.fillCircle(cx, my + 13, 6, PINK);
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

    case 24: {                                // cium (hati pink melayang)
      thickLine(L - 12, by - 14, L + 10, by, 6);
      thickLine(L + 10, by, L - 12, by + 14, 6);
      thickLine(R + 12, by - 14, R - 10, by, 6);
      thickLine(R - 10, by, R + 12, by + 14, 6);
      ring(cx, my + 2, 8, 4);
      int hy = my - 12 - ((loopCounter * 2) % 56);
      heart(cx + SINE[(loopCounter / 2) % 14], hy, 5, PINK);
      break;
    }

    case 25: {                                // berbinar
      tall(L, by - 22, by + 22);
      tall(R, by - 22, by + 22);
      star(L - 5, by - 10, 8 + (p > 0 ? 1 : 0), BG);
      star(R - 5, by - 10, 8 + (p > 0 ? 1 : 0), BG);
      star(L - 5, by - 10, 4, GOLD);
      star(R - 5, by - 10, 4, GOLD);
      smile(cx, my - 8, 10, 4);
      break;
    }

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
      int dx = -30;
      int nudge = ((loopCounter / 6) % 2) ? 5 : 0;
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

// efek glitch horizontal singkat
static void applyGlitch() {
  uint16_t* b = (uint16_t*)spr.getPointer();
  if (!b) return;
  for (int band = 0; band < 4; band++) {
    int y0 = random(10, H - 20);
    int h = random(4, 12);
    int shift = random(-14, 15);
    if (shift == 0) continue;
    for (int y = y0; y < y0 + h && y < H; y++) {
      uint16_t* row = b + y * W;
      if (shift > 0) {
        memmove(row + shift, row, (W - shift) * 2);
        memset(row, 0, shift * 2);
      } else {
        int s = -shift;
        memmove(row, row + s, (W - s) * 2);
        memset(row + W - s, 0, s * 2);
      }
    }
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
    spr.fillRoundRect(sx + i * (segW + gap), sy, segW, 16, 3, i < brightness ? FG : (uint16_t)0x2104);
  }
  spr.setTextSize(1);
  const char* hint = "ATAS: terang    BAWAH: redup";
  spr.drawString(hint, px + (pw - (int)strlen(hint) * 6) / 2, py + 62, 1);
}

static void drawMiniGameOverlay() {
  // Tampilkan target bintang di sisi kanan atas (BTN_POWER) atau kanan bawah (BTN_POKE)
  int tx = W - 26;
  int ty = (gameTarget == 0) ? 24 : (H - 24);
  uint16_t c = (gameFeedback == 1) ? GREEN : (gameFeedback == -1 ? RED : GOLD);
  star(tx, ty, 12 + (SINE[sineIndex] > 0 ? 2 : 0), c);

  // Indikator ronde di kiri atas
  for (int i = 0; i < 5; i++) {
    uint16_t dc = (i < gameScore) ? GOLD : (i < gameRound ? GRAY : (uint16_t)0x2104);
    spr.fillCircle(12 + i * 11, 12, 3, dc);
  }
}

void render(int pct) {
  drawFace();
  if (pct < 100) squashRows(baseEyeY, pct);
  if (glitchFrames > 0) { applyGlitch(); glitchFrames--; }
  if (setMode) drawBrightnessOverlay();
  else if (gameMode) drawMiniGameOverlay();
  else if (battShowOn) drawBatteryOverlay(true);
  else if (lowBattery && emojiState != 28 && (loopCounter / 12) % 2 == 0) drawBatteryOverlay(false);
  spr.pushSprite(0, 0);
}

// ================= NVS & baterai =================

static void savePetState() {
  prefs.putUChar("attn", (uint8_t)constrain(attention, 0, 100));
  prefs.putUChar("ener", (uint8_t)constrain(energy, 0, 100));
  prefs.putUChar("aff",  (uint8_t)constrain(affection, 0, 100));
  prefs.putUChar("temp", (uint8_t)constrain(temper, 0, 100));
  prefs.putUChar("mood", (uint8_t)constrain(currentMood, 0, NUM_MOODS - 1));
  stateDirty = false;
  lastStateSave = millis();
}

static void loadPetState() {
  attention   = prefs.getUChar("attn", 75);
  energy      = prefs.getUChar("ener", 80);
  affection   = prefs.getUChar("aff", 50);
  temper      = prefs.getUChar("temp", 25);
  currentMood = prefs.getUChar("mood", 0) % NUM_MOODS;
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
  if (!battValid) {
    lowBattery = false;
    isCharging = false;
    critCount = 0;
    return;
  }
  prevVbat = vbat;
  vbat = (first || vbat == 0) ? mv : (vbat * 7 + mv * 3) / 10;
  battPct = pctFromMv(vbat);

  // Deteksi charging: tegangan > 4230mV (USB) atau naik konsisten >= 12mV
  if (vbat > 4230) {
    isCharging = true;
    riseCount = 0;
  } else if (!first && vbat - prevVbat >= 12) {
    if (++riseCount >= 2) isCharging = true;
  } else if (!first && prevVbat - vbat >= 10) {
    riseCount = 0;
    isCharging = false;
  }

  if (isCharging) {
    lowBattery = false;
    critCount = 0;
  } else {
    if (!lowBattery && vbat < 3500) lowBattery = true;
    else if (lowBattery && vbat > 3600) lowBattery = false;
    if (vbat < 3300) critCount++; else critCount = 0;
  }
}

// ================= power =================

static void powerOff() {
  savePetState();
  emojiState = 9;
  blinkPhase = 0;
  battShowOn = false;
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

// ================= logika & Local AI =================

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
  if (energy < 20) return 2;                          // lelah -> mengantuk
  if (temper > 65 && attention < 50) return 3;        // gampang kesal
  if (attention >= 70) return (affection >= 60 || random(0, 2)) ? 4 : 1;
  if (attention >= 40) return 0;
  if (attention >= 20) return 3;
  if (attention >= 8)  return 5;
  return 2;
}

// Markov + Kepribadian: memilih ekspresi berikutnya secara kontekstual
static int pickNextState() {
  if (isCharging && random(0, 4) == 0) return 30;
  if (energy < 18) return (emojiState == 3) ? 4 : ((emojiState == 4) ? 9 : 3);

  // Rantai transisi alami (Markov sederhana)
  int r = random(0, 100);
  if (emojiState == 21 && r < 45) return (r < 20) ? 2 : 1;       // mikir -> kaget / melirik
  if (emojiState == 3  && r < 65) return 4;                      // menguap -> ngantuk
  if (emojiState == 4  && r < 60) return 9;                      // ngantuk -> tidur
  if (emojiState == 10 && r < 60) return (r < 30) ? 7 : 16;      // marah -> curiga / bosan

  // Pool berbasis mood + bias kepribadian
  uint8_t cand[10];
  for (int i = 0; i < POOL_SIZE; i++) cand[i] = POOL[currentMood][i];
  cand[8] = (affection >= 65) ? 6 : (temper >= 60 ? 7 : 0);      // bonus cool / curiga
  cand[9] = (affection >= 60) ? 12 : (energy < 40 ? 3 : 8);      // bonus cinta / menguap / musik

  int next = emojiState;
  for (int t = 0; t < 6 && next == emojiState; t++) {
    next = cand[random(0, 10)];
  }
  return next;
}

static void startMiniGame() {
  gameMode = true;
  gameRound = 0;
  gameScore = 0;
  gameFeedback = 0;
  gameTarget = random(0, 2);
  gameTimer = 45;                                     // ~1.8 detik per ronde
  targetLookX = 10.0f;
  targetLookY = (gameTarget == 0) ? -8.0f : 8.0f;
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
    go((gameScore == 5) ? 6 : 18, 90);                // 5/5 = cool, >=3 = mata bintang
  } else {
    attention = min(100, attention + 8);
    go(17, 70);                                       // malu
  }
  stateDirty = true;
}

static void doPoke() {
  pressCount++;
  pressDecay = 60;
  bool lonely = attention < 25;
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
    glitchFrames = 3;
    energy = max(0, energy - 3);
    go(15, 80);
  } else if (pressCount >= 3) {
    go(10, 60);
  } else if (lonely) {
    static const uint8_t joy[3] = {12, 25, 18};
    go(joy[random(0, 3)], 70);
  } else if (affection >= 75 && random(0, 3) == 0) {
    go(24, 60);                                       // cium jika sudah sangat akrab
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

  debTop = prevTop = digitalRead(BTN_POWER);
  debBot = prevBot = digitalRead(BTN_POKE);
  readBattery(true);
  lastInteractAt = millis();
  lastStateSave = millis();
}

void loop() {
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

  bool top = stableTop;
  bool bot = stableBot;
  bool topPressed  = (!top && prevTop);
  bool botPressed  = (!bot && prevBot);
  bool botReleased = (bot && !prevBot);

  if (topPressed || botPressed) {
    lastInteractAt = now;
    if (idleSleepEntered) {
      idleSleepEntered = false;
      applyBrightness();
      go(2, 40);                                      // kaget bangun
    }
  }

  // --- Combo: kedua tombol ditekan bersamaan -> Mini-Game ---
  if (!setMode && !gameMode && !top && !bot && (topPressed || botPressed) && !comboHandled) {
    comboHandled = true;
    haveTop = false;
    longDone = true;
    topLongDone = true;
    startMiniGame();
  }
  if (top && bot) comboHandled = false;

  // --- Mode Mini-Game ---
  if (gameMode) {
    if (gameFeedback != 0) {
      if (--gameTimer <= 0) {
        gameRound++;
        if (gameRound >= 5) {
          finishMiniGame();
        } else {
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
        if (guess == gameTarget) { gameScore++; gameFeedback = 1; }
        else { gameFeedback = -1; }
        gameTimer = 15;
      } else if (--gameTimer <= 0) {
        gameFeedback = -1;
        gameTimer = 15;
      }
    }
  } else if (!comboHandled) {
    // --- tombol atas: klik = info baterai | dobel klik = power off | tahan = kecerahan ---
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

    // --- tombol bawah: klik = colek | tahan = ganti mood | (mode kecerahan: redup) ---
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
    }
    if (botReleased && !longDone) doPoke();
  }

  prevTop = top;
  prevBot = bot;

  // --- keluar mode kecerahan ---
  if (setMode && now > setUntil) {
    setMode = false;
    if (brightDirty) { prefs.putUChar("br", brightness); brightDirty = false; }
  }

  loopCounter++;
  stateTimer++;
  blinkTimer++;
  moodTimer++;

  if (pressDecay > 0) pressDecay--; else pressCount = 0;

  // --- perhatian & energi ---
  if (++attnTimer >= 150) { attnTimer = 0; if (attention > 0) { attention--; stateDirty = true; } }
  if (++energyTimer >= 125) {
    energyTimer = 0;
    if (emojiState == 9 || emojiState == 23 || emojiState == 30) {
      if (energy < 100) { energy += 2; if (energy > 100) energy = 100; stateDirty = true; }
    } else if (emojiState == 11 || emojiState == 15) {
      if (energy > 0) { energy--; stateDirty = true; }
    } else if (loopCounter % 2 == 0 && energy > 0) {
      energy--;
    }
  }

  // --- simpan state berkala tiap 60 detik ---
  if (stateDirty && now - lastStateSave >= 60000) savePetState();

  // --- idle auto-sleep (hanya saat pakai baterai) ---
  if (battValid && !isCharging && !setMode && !gameMode) {
    uint32_t idle = now - lastInteractAt;
    if (idle >= IDLE_OFF_MS) powerOff();
    else if (idle >= IDLE_SLEEP_MS && !idleSleepEntered) {
      idleSleepEntered = true;
      ledcWrite(BL_CH, 12);
      changeState(9);
    }
  }

  // --- mood mengikuti perhatian & energi ---
  if (moodHold > 0) moodHold--;
  else if (moodTimer > 150) { moodTimer = 0; currentMood = moodFromAttention(); }

  // --- baterai tiap ~8 detik ---
  if (loopCounter % 200 == 0) {
    readBattery(false);
    if (critCount >= 3) powerOff();
  }

  // --- ganti ekspresi (Local AI Markov) ---
  if (gameMode) {
    // tetap di mode game
  } else if (reactionTimer > 0) {
    reactionTimer--;
  } else if (lowBattery) {
    static const uint8_t LOW_POOL[6] = {27, 28, 29, 28, 27, 29};
    bool isLow = emojiState == 27 || emojiState == 28 || emojiState == 29;
    if (!isLow) {
      stateTimer = 0;
      changeState(27);
    } else if (stateTimer > 100) {
      stateTimer = 0;
      int next = emojiState;
      for (int t = 0; t < 4 && next == emojiState; t++) next = LOW_POOL[random(0, 6)];
      changeState(next);
    }
  } else if (!idleSleepEntered && stateTimer > 75) {
    stateTimer = 0;
    changeState(pickNextState());
  }

  // --- kedip organik (termasuk double blink) ---
  if (!trans && reactionTimer == 0 && canBlink(emojiState)) {
    if (blinkPhase == 0 && blinkTimer > blinkCooldown) {
      if (random(1, 5) == 1) {
        blinkPhase = 1;
        blinkTimer = 0;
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

  // --- zzz ---
  if (++zCounter >= 3) { zOffset = (zOffset + 1) % 28; zCounter = 0; }

  // --- melayang (sine) ---
  if (loopCounter % 2 == 0) sineIndex = (sineIndex + 1) % 14;
  floatingY = SINE[sineIndex];
  baseEyeY = centerY + 1 + floatingY;
  mouthY = centerY + 37 + floatingY;

  // --- lirikan mata halus (interpolasi 2D) ---
  if (!gameMode && --nextLookIn <= 0) {
    nextLookIn = random(45, 130);
    int dir = random(0, 5);
    if (dir == 0)      { targetLookX = -10.0f; targetLookY = 0.0f; }
    else if (dir == 1) { targetLookX =  10.0f; targetLookY = 0.0f; }
    else if (dir == 2) { targetLookX =   0.0f; targetLookY = -5.0f; }
    else if (dir == 3) { targetLookX =   0.0f; targetLookY =  5.0f; }
    else               { targetLookX =   0.0f; targetLookY = 0.0f; }
  }
  curLookX += (targetLookX - curLookX) * 0.22f;
  curLookY += (targetLookY - curLookY) * 0.22f;

  // --- transisi ---
  int pct = 100;
  if (trans) {
    if (transFrame == 2) emojiState = pendingState;
    pct = TRANS_PCT[transFrame];
    if (++transFrame >= 5) trans = false;
  }

  render(pct);
}
