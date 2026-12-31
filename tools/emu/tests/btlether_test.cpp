// An ETHER in a fight (v4.23): the battle bag offers it, it asks which of the
// creature out's moves, gives that move up to 10 PP back and uses the turn.
// A move with nothing to give back is refused and the item kept; with no such
// move at all the bag refuses it outright. Driven through the battle's taps.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "inventory.h"
#include "items.h"
#include "moves.h"
#include "pp.h"
#include <cstdio>
#include <cstring>
#include <string>

uint32_t g_seed = 0xE7E4;
FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void render();
void onTap(int16_t x, int16_t y);
void startBattle(int16_t dex, uint8_t lvl);
int btlCellIndexAt(int16_t x, int16_t y);
const char *moveName(uint8_t mv);
extern Pet pet;
extern Inventory bag;
extern bool battleOpen;
extern uint8_t btlMenu, btlMsgCount;
extern char btlMsg[8][40];
extern Combatant btlYou;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }
static bool cellPoint(int i, int16_t &x, int16_t &y) {
  for (int16_t py = 240; py < 466; py += 4)
    for (int16_t px = 0; px < 466; px += 4)
      if (btlCellIndexAt(px, py) == i) { x = px + 8; y = py + 8; return true; }
  return false;
}
static void tapCell(int i) { int16_t x = 0, y = 0; cellPoint(i, x, y); onTap(x, y); }
static std::string printed() {
  std::string log;
  Arduino_Canvas::textLog = &log;
  render();
  Arduino_Canvas::textLog = nullptr;
  return log;
}
static bool has(const std::string &s, const char *t) { return s.find(t) != std::string::npos; }
static bool said(const char *t) {
  for (int i = 0; i < btlMsgCount; i++) if (strstr(btlMsg[i], t)) return true;
  return false;
}

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  pet.ageMinutes = 99u * MINUTES_PER_LEVEL;
  pet.relearnFromLevel();
  while (pet.hasLearnOffer()) pet.declineLearn();
  pet.energy = pet.fullness = pet.joy = pet.hygiene = 100;
  pet.sleeping = false;
  ck(itemUsableInBattle(IT_ETHER), "the battle bag offers ETHER");

  bag.clear();
  bag.add(IT_ETHER, 2);
  startBattle(129, 2);                 // a MAGIKARP
  ck(battleOpen && btlYou.ppOn, "(a fight that counts PP)");
  ck(btlYou.moves[0] && btlYou.moves[1], "(the creature knows two moves)");
  uint8_t mx = btlYou.pp[0];           // full at the start
  btlYou.pp[0] = (uint8_t)(mx - 12);   // twelve spent on the first move

  tapCell(1);                          // BAG
  ck(btlMenu == 3, "BAG opens the bag");
  tapCell(0);                          // the ETHER
  ck(btlMenu == 7, "ETHER asks which move");
  std::string t = printed();
  char want[32];
  snprintf(want, sizeof(want), "PP %u/%u -> %u", (unsigned)(mx - 12), (unsigned)mx, (unsigned)(mx - 2));
  ck(has(t, want), "the spent move reads its PP and what it will be (10 back)");
  snprintf(want, sizeof(want), "PP %u/%u ->", (unsigned)btlYou.pp[1], (unsigned)btlYou.pp[1]);
  ck(!has(t, want), "a full move promises nothing");

  tapCell(1);                          // the full move
  ck(btlMenu == 7 && bag.count(IT_ETHER) == 2, "a full move is refused and the ETHER kept");
  tapCell(0);
  ck(btlYou.pp[0] == mx - 2, "the spent move gets 10 PP back");
  ck(bag.count(IT_ETHER) == 1, "one ETHER spent");
  ck(btlMenu == 0, "back to the battle menu");
  ck(said("PP was restored"), "the battle says so");
  ck(said("MAGIKARP"), "it used the turn: the foe acted");
  for (int k = 0; k < 20 && btlMsgCount; k++) onTap(233, 233);

  // never past the max
  btlYou.pp[0] = (uint8_t)(mx - 3);
  tapCell(1); tapCell(0); tapCell(0);
  ck(btlYou.pp[0] == mx && bag.count(IT_ETHER) == 0, "3 short of full: it stops at the max");
  for (int k = 0; k < 20 && btlMsgCount; k++) onTap(233, 233);

  // nothing to give back: the bag refuses it outright
  bag.add(IT_ETHER, 1);
  tapCell(1); tapCell(0);
  ck(btlMenu != 7 && bag.count(IT_ETHER) == 1, "every move full: refused in the bag, kept");
  for (int k = 0; k < 20 && btlMsgCount; k++) onTap(233, 233);

  // BACK returns to the bag
  btlYou.pp[0] = (uint8_t)(mx - 5);
  btlMenu = 0;
  tapCell(1); tapCell(0);
  ck(btlMenu == 7, "(asking again)");
  onTap(233, 30);                      // off the grid
  ck(btlMenu == 3 && bag.count(IT_ETHER) == 1 && btlYou.pp[0] == mx - 5, "a miss goes back to the bag, nothing spent");

  // a fight that counts no PP (unlimited PP): nothing to restore
  btlYou.ppOn = false;
  btlMenu = 0;
  tapCell(1); tapCell(0);
  ck(btlMenu != 7 && bag.count(IT_ETHER) == 1, "no PP counted: refused, kept");

  printf("\n%s (%d failure%s)\n", bad ? "FAILED" : "ALL PASSED", bad, bad == 1 ? "" : "s");
  return bad ? 1 : 0;
}
