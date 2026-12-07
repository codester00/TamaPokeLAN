// The runaway through the real loop (v4.14): a forgotten creature runs away by
// itself, never out of an open fight, and the egg does not come until the
// ceremony has been on a lit panel -- a player away from the board, or with it
// dimmed, still sees why there is an egg.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include <cstdio>
#include <cstring>

uint32_t g_seed = 0x2A11;
FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop();
uint8_t uiCurrentScreen(); extern const char *const SCREEN_NAME[];
void startBattle(int16_t dex, uint8_t lvl);
extern Pet pet;
extern bool battleOpen;
extern uint32_t lastInteract;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

// a minute of a running board, the loop turning ~10 times a second
static void minutes(uint32_t n, bool touched) {
  for (uint32_t i = 0; i < n * 600; i++) {
    emuAdvanceMs(100);
    if (touched) lastInteract = millis();
    loop();
  }
}

static void forgotten() {
  pet.dbgRunawayReady();               // an hour at zero, past the window
  pet.dbgRunawayReady();
}

int main() {
  emuVirtualClock(true);
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  pet.ageMinutes = 10 * MINUTES_PER_LEVEL;
  pet.sleeping = false;

  // ---- an open fight holds it
  startBattle(19, 2);
  ck(battleOpen, "(a fight is open)");
  forgotten();
  minutes(3, true);
  ck(pet.ceremony == CER_NONE && !pet.isEgg(), "forgotten, but mid-fight it stays for the fight");
  battleOpen = false;                  // the fight closes
  minutes(2, true);
  ck(pet.ceremony == CER_RUNAWAY || pet.isEgg(), "the fight closed: it runs away by itself");

  // ---- unseen: the board dimmed, nobody there -- no egg yet
  pet.newEgg(); pet.dbgHatchAs(4, false);
  pet.ageMinutes = 10 * MINUTES_PER_LEVEL; pet.sleeping = false;
  emuAdvanceMs(200000);                // nobody has touched it for minutes: dimmed
  forgotten();
  minutes(10, false);                  // long enough to dim, and for a shown ceremony to end
  ck(pet.ceremony == CER_RUNAWAY && pet.ceremonyHeld(), "dimmed and alone: it ran away, and its ceremony waits");
  ck(!pet.isEgg(), "no egg until somebody has seen it go");
  minutes(1, true);                    // the player comes back to the board
  ck(!pet.ceremonyHeld(), "back at the board: the ceremony plays");
  minutes(1, true);
  ck(pet.isEgg() && pet.ceremony == CER_NONE, "and then the egg");

  printf("%s\n", bad ? "FAILURES" : "all good");
  return bad ? 1 : 0;
}
