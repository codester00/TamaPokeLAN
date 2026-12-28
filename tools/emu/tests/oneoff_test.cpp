// A legendary or a fixed one-off asks before its fight opens (v4.19).
//
// Owner, 2026-12-28: confirm before every one-time battle. Tapping EXPLORE
// where a legendary or a one-off is due shows "Battle <NAME> now?". NO opens
// nothing and marks nothing met, so the guaranteed meeting is still due; YES
// opens that same fight. An ordinary encounter never asks. Driven through
// onTap() on the real Explore screen.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "wild.h"
#include <cstdio>
#include <cstring>
#include <string>

uint32_t g_seed = 0x0FF0;
FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void render();
void onTap(int16_t x, int16_t y);
void exploreBtnRect(int *x, int *y, int *w, int *h);
void uiConfirmRects(int *b1Top, int *b1Bot, int *b2Top, int *b2Bot);
extern Pet pet;
extern bool exploreOpen, battleOpen;
extern uint8_t exploreRegion;
extern uint16_t exploreAreaPick[];
extern int16_t wildDex;
extern int8_t wildLegend, wildFixed;
struct WildAsk { bool due; uint8_t region; bool hard; int16_t dex; uint8_t lvl;
                 int8_t legend, fixed; bool cheated; };
extern WildAsk wildAsk;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

static int areaIn(uint8_t region, const char *name) {
  for (uint8_t k = 0; k < wildAreaCount(region); k++) {
    uint16_t a = wildAreaFirst(region) + k;
    if (!strcmp(wildAreaName(a), name)) return a;
  }
  return -1;
}
static int legendOf(int16_t dex) {
  for (uint8_t i = 0; i < wildLegendCount(); i++) if (wildLegendDex(i) == dex) return i;
  return -1;
}
static int fixedOf(int16_t dex) {
  for (uint8_t i = 0; i < wildFixedCount(); i++) if (wildFixedDex(i) == dex) return i;
  return -1;
}
static int yesY, noY;
// Back on the Explore screen in this area, and tap EXPLORE.
static void tapExplore(uint16_t area) {
  battleOpen = false; exploreOpen = true; exploreRegion = 0;
  exploreAreaPick[0] = (uint16_t)(area + 1);
  pet.energy = pet.fullness = pet.joy = pet.hygiene = 100;
  int bx, by, bw, bh;
  exploreBtnRect(&bx, &by, &bw, &bh);
  onTap((int16_t)(bx + bw / 2), (int16_t)(by + bh / 2));
}
static std::string printed() {
  std::string log;
  Arduino_Canvas::textLog = &log;
  render();
  Arduino_Canvas::textLog = nullptr;
  return log;
}

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6, false);
  pet.ageMinutes = 59UL * MINUTES_PER_LEVEL;
  pet.relearnFromLevel();
  while (pet.hasLearnOffer()) pet.declineLearn();
  gRegionArt = 0xFFFF;
  for (uint8_t b = 0; b < 5; b++) pet.winBadge(0, b, false);   // the Power Plant opens
  int plant = areaIn(0, "POWER PLANT"), route1 = areaIn(0, "ROUTE 1");
  int zap = legendOf(145), el1 = fixedOf(101);
  ck(plant >= 0 && route1 >= 0 && zap >= 0 && el1 >= 0, "(the Power Plant, Route 1, Zapdos, Electrode)");
  int c1t, c1b, c2t, c2b;
  uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
  yesY = (c1t + c1b) / 2; noY = (c2t + c2b) / 2;

  // ---- a legendary's meeting asks, and NO keeps it due
  tapExplore((uint16_t)plant);
  ck(wildAsk.due && wildAsk.dex == 145, "EXPLORE at the Power Plant asks about Zapdos");
  ck(!battleOpen && exploreOpen, "and opens no fight yet");
  ck(!pet.legendMet((uint8_t)zap), "nothing is marked met while it asks");
  ck(printed().find("Battle ZAPDOS now?") != std::string::npos, "the question is on the panel");
  onTap(20, 233);
  ck(wildAsk.due && !battleOpen, "a tap off the buttons answers nothing");
  onTap(233, (int16_t)noY);
  ck(!wildAsk.due && !battleOpen && exploreOpen, "NO closes the question, still on Explore");
  ck(!pet.legendMet((uint8_t)zap), "NO marks nothing met");

  // ---- the meeting is still due; YES opens that fight
  tapExplore((uint16_t)plant);
  ck(wildAsk.due && wildAsk.dex == 145, "the next EXPLORE asks about Zapdos again");
  onTap(233, (int16_t)yesY);
  ck(battleOpen && !exploreOpen && wildDex == 145 && wildLegend == zap, "YES opens the Zapdos fight");
  ck(pet.legendMet((uint8_t)zap), "and spends the meeting");

  // ---- a fixed one-off asks the same way
  tapExplore((uint16_t)plant);
  ck(wildAsk.due && wildAsk.fixed == el1 && wildAsk.dex == 101 && !battleOpen,
     "then an Electrode one-off asks too");
  onTap(233, (int16_t)yesY);
  ck(battleOpen && wildFixed == el1 && pet.fixedMet((uint8_t)el1), "YES opens it and spends it");

  // ---- an ordinary encounter never asks
  bool askedPlain = false;
  for (int i = 0; i < 20; i++) {
    tapExplore((uint16_t)route1);
    if (wildAsk.due) askedPlain = true;
    if (!battleOpen) askedPlain = true;
  }
  ck(!askedPlain, "Route 1's ordinary encounters open straight away, 20 of 20");

  tapExplore((uint16_t)plant);
  int el2 = -1;
  for (uint8_t i = 0; i < wildFixedCount(); i++) if (wildFixedDex(i) == 101 && i != el1) el2 = i;
  ck(wildAsk.due && wildAsk.fixed == el2, "the second Electrode's first meeting asks too");
  // ---- a rare repeat does not ask (v4.20): only the certain first meeting
  {
    onTap(233, (int16_t)yesY);                    // the second Electrode's fight
    bool repeat = false, askedRepeat = false;
    for (int i = 0; i < 4000 && !repeat; i++) {
      tapExplore((uint16_t)plant);
      if (wildAsk.due) { askedRepeat = true; wildAsk.due = false; }
      if (battleOpen && (wildLegend >= 0 || wildFixed >= 0)) repeat = true;
    }
    ck(repeat && !askedRepeat, "a met Zapdos or Electrode coming back starts at once, no question");
  }
  printf("\n%s (%d failure%s)\n", bad ? "FAILED" : "ALL PASSED", bad, bad == 1 ? "" : "s");
  return bad ? 1 : 0;
}
