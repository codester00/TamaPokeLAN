// The Master Ball asks before it is thrown (v4.18).
//
// Owner, 2026-12-28: there is one, it is never sold, and a tap on its cell in
// the battle bag used to spend it. Tapping it now asks "Use the MASTER BALL?";
// NO goes back to the bag with the ball kept, YES throws it. Any other ball
// still throws on the tap. Driven through onTap(), the screen's own handler.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "inventory.h"
#include "items.h"
#include <cstdio>

uint32_t g_seed = 0x3A57;
FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void render();
void onTap(int16_t x, int16_t y);
bool startWildBattle(uint8_t region, bool hard);
int btlCellIndexAt(int16_t x, int16_t y);
void uiConfirmRects(int *b1Top, int *b1Bot, int *b2Top, int *b2Bot);
extern Pet pet;
extern Inventory bag;
extern bool battleOpen, btlMasterAsk;
extern uint8_t btlMenu, btlMsgCount;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

static void tapCell(int i) {
  for (int16_t py = 240; py < 466; py += 4)
    for (int16_t px = 0; px < 466; px += 4)
      if (btlCellIndexAt(px, py) == i) { onTap(px + 8, py + 8); return; }
}
static void drain() { for (int t = 0; t < 30 && btlMsgCount; t++) onTap(233, 233); }
static int yesY, noY;
static void openBag(uint8_t balls) {
  for (ItemKey k = 1; k < ITEM_COUNT; k++) while (bag.count(k)) bag.consume(k, bag.count(k));
  bag.add(IT_POKEBALL, balls);                   // cell 0
  bag.add(IT_MASTERBALL, 1);                     // cell 1 (balls sort in bag order)
  pet.energy = pet.fullness = pet.joy = pet.hygiene = 100;
  pet.sleeping = false;
  startWildBattle(0, false);
  drain();
  tapCell(1);                                    // BAG
}

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  pet.ageMinutes = 49 * MINUTES_PER_LEVEL;
  int c1t, c1b, c2t, c2b;
  uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
  yesY = (c1t + c1b) / 2; noY = (c2t + c2b) / 2;

  // ---- NO keeps it
  openBag(1);
  ck(battleOpen && btlMenu == 3, "a wild fight with the bag open");
  tapCell(1);                                    // the MASTER BALL
  ck(btlMasterAsk, "tapping the Master Ball asks first");
  ck(bag.count(IT_MASTERBALL) == 1, "asking spends nothing");
  render();
  onTap(233, (int16_t)noY);
  ck(!btlMasterAsk && btlMenu == 3, "NO closes the question and stays in the bag");
  ck(bag.count(IT_MASTERBALL) == 1 && battleOpen, "NO keeps the ball and the fight");

  // ---- a tap outside the two buttons answers nothing
  tapCell(1);
  onTap(20, 233);
  ck(btlMasterAsk && bag.count(IT_MASTERBALL) == 1, "a stray tap leaves the question up");

  // ---- YES throws it
  onTap(233, (int16_t)yesY);
  ck(!btlMasterAsk, "YES closes the question");
  ck(bag.count(IT_MASTERBALL) == 0, "YES throws the Master Ball");

  // ---- any other ball throws on the tap, unasked
  drain();
  if (battleOpen) { for (int t = 0; t < 10 && battleOpen; t++) onTap(233, 233); }
  openBag(1);
  tapCell(0);                                    // the POKE BALL
  ck(!btlMasterAsk && bag.count(IT_POKEBALL) == 0, "a Poke Ball is thrown with no question");

  printf("\n%s (%d failure%s)\n", bad ? "FAILED" : "ALL PASSED", bad, bad == 1 ? "" : "s");
  return bad ? 1 : 0;
}
