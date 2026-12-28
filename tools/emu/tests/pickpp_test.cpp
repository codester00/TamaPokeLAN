// The move picker shows PP (v4.21): the move already in the slot reads what it
// has left, as the Moves card does; any other reads its full PP in this slot,
// with the slot's PP Ups. Read off the panel's text, through render().
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "moves.h"
#include "pp.h"
#include <cstdio>
#include <cstring>
#include <string>

uint32_t g_seed = 0x99A1;
FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void render();
uint8_t learnableList(uint8_t *out, uint8_t max);
const char *moveName(uint8_t mv);
extern Pet pet;
extern bool movePickOpen;
extern uint8_t movePickSlot, movePickParty, movePickPage;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }
static std::string printed() {
  std::string log;
  Arduino_Canvas::textLog = &log;
  render();
  Arduino_Canvas::textLog = nullptr;
  return log;
}
static bool has(const std::string &s, const char *t) { return s.find(t) != std::string::npos; }

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  pet.ageMinutes = 29u * MINUTES_PER_LEVEL;   // level 30
  uint8_t all[64];
  uint8_t n = learnableList(all, sizeof(all));
  ck(n >= 3, "(Charmander at 30 has moves to choose from)");
  // slot 0 holds the first learnable move, with some PP spent; slot 0 has 1 PP Up
  for (int i = 0; i < MOVE_SLOTS; i++) pet.moves[i] = 0;
  pet.moves[0] = all[0];
  pet.ppUps = 0;
  ck(ppUpAdd(pet.ppUps, pet.moves, 0), "(one PP Up on slot 0)");
  uint8_t full = ppMaxFor(all[0], 1);
  uint8_t left[MOVE_SLOTS] = { (uint8_t)(full - 3), 0, 0, 0 };
  ppRecord(pet.uid, pet.moves, left, pet.ppUps);

  movePickOpen = true; movePickParty = 0; movePickSlot = 0; movePickPage = 0;
  std::string s = printed();
  char want[24];
  snprintf(want, sizeof(want), "PP %u/%u", (unsigned)(full - 3), (unsigned)full);
  ck(has(s, want), "the move in the slot reads what it has left (PP left/max)");
  snprintf(want, sizeof(want), "PP %u", (unsigned)ppMaxFor(all[1], 1));
  char other[24];
  snprintf(other, sizeof(other), "%s", moveName(all[1]));
  ck(has(s, other) && has(s, want), "another move reads its full PP, with the slot's PP Up");
  ck(ppMaxFor(all[1], 1) != MOVE_TBL[all[1]].pp || MOVE_TBL[all[1]].pp < 5,
     "(the PP Up is visible: the figure is not the bare base)");
  // every row on the page has a PP figure
  int rows = n < 5 ? n : 5, pps = 0;
  for (size_t p = s.find("PP "); p != std::string::npos; p = s.find("PP ", p + 1)) pps++;
  ck(pps >= rows, "every row on the page shows its PP");

  // slot 1 has no PP Up: the same other move reads its base PP there
  movePickSlot = 1;
  s = printed();
  snprintf(want, sizeof(want), "PP %u", (unsigned)MOVE_TBL[all[1]].pp);
  ck(has(s, want), "in a slot with no PP Up it reads the base PP");

  printf("\n%s (%d failure%s)\n", bad ? "FAILED" : "ALL PASSED", bad, bad == 1 ? "" : "s");
  return bad ? 1 : 0;
}
