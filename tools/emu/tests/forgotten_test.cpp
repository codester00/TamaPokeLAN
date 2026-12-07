// A forgotten creature (v4.14, the owner's rules, after a two-week trip left a
// level 100 IVYSAUR that never evolved, never ran away and was never offered
// its farewell):
//
//   "Care mistakes should not wrap. They should cap at 255. A forgotten
//    Pokemon should run away. When the pokemon wakes up it should run away if
//    it's met the runaway criteria. A pop-up message (or lack of) should not
//    prevent that. If a pokemon gets to level 100 not evolved, there should be
//    a daily check for evolution, if the criteria are met, the player gets the
//    evolution prompt."
//
// What the trip did before: 217 care mistakes pushed IVYSAUR's evolution to
// level 249, so its evolution stayed "levels ahead" forever, and the farewell
// waits for an evolution ahead. The runaway was ready for a few hours each
// afternoon and waited for a tap on a button.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include <cstdio>
uint32_t g_seed = 41; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false; bool wasPressed = false;
static uint32_t g_ms = 1;
uint32_t millis() { return g_ms; } void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; } String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}
static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

static uint32_t T(int d, int h, int m = 0) { return (uint32_t)d * 86400 + h * 3600 + m * 60; }

static void fresh(Pet &p, int16_t dex, uint32_t when) {
  p.begin();
  p.dbgHatchAs(dex, false);
  p.sleeping = false;
  p.sleepAuto = SLEEP_NONE;
  p.lastSeenEpoch = when;
  p.feedCandy();
  p.fullness = p.joy = p.energy = p.hygiene = 100;
  p.poops = 0;
  p.unattended = 0;
  p.careMistakes = 0;
  p.weight = WEIGHT_START;
  p.bond = 50;
  p.holdRunaway = false;
}
static void runTo(Pet &p, uint32_t until) {
  while (p.lastSeenEpoch + 60 <= until) { p.lastSeenEpoch += 60; p.dbgTick(); }
}
static void atLevel(Pet &p, uint8_t lv) { p.ageMinutes = (uint32_t)(lv - 1) * MINUTES_PER_LEVEL; }

int main() {
  // --- 1. the owner's trip: an IVYSAUR at level 25, just cared for, then the
  //        board off for two weeks. It runs away while the board is off; the
  //        egg does not come until somebody has seen it go.
  {
    Pet p; fresh(p, 2, T(1, 9));
    atLevel(p, 25);
    p.saveNow();
    p.syncClock(T(15, 9));
    ck(p.ceremony == CER_RUNAWAY, "two weeks forgotten: it ran away while the board was off");
    ck(p.level() < MAX_LEVEL, "long before it could reach level 100");
    ck(p.ceremonyHeld(), "and its ceremony waits for somebody to see it");
    g_ms += 60UL * 60 * 1000;           // an hour with the panel dark
    p.update(g_ms);
    ck(p.ceremony == CER_RUNAWAY && !p.isEgg(), "an hour later, unseen, it is still on the way out (no egg yet)");
    p.ceremonySeen();
    ck(!p.ceremonyHeld(), "seen: its ten seconds start");
    g_ms += CEREMONY_MS - 1000;
    p.update(g_ms);
    ck(p.ceremony == CER_RUNAWAY, "and run their course");
    g_ms += 2000;
    p.update(g_ms);
    ck(p.isEgg() && p.ceremony == CER_NONE, "then the egg");
  }

  // --- 2. a creature that ran away while the board was on, in front of
  //        nobody, is held the same way; the console's RUN is not held
  {
    Pet p; fresh(p, 2, T(1, 9));
    p.startRunaway();
    ck(p.ceremony == CER_RUNAWAY && !p.ceremonyHeld(), "a runaway started by hand plays at once");
  }

  // --- 3. a move offer standing on the screen does not keep it here
  {
    Pet p; fresh(p, 147, T(1, 17));
    p.learnQueue[0] = 1; p.learnQCount = 1;
    p.fullness = p.joy = p.energy = p.hygiene = 0;
    p.unattended = GRACE_MIN;
    runTo(p, T(1, 17) + (RUNAWAY_TICKS + 1) * 60);
    ck(p.ceremony == CER_RUNAWAY, "a pending \"learn a move?\" does not stop the runaway");
    ck(!p.hasLearnOffer(), "and the offer goes with it, so the ceremony is what shows");
  }

  // --- 4. an open fight, trade or LAN session defers it, to the first minute after
  {
    Pet p; fresh(p, 147, T(1, 17));
    p.fullness = p.joy = p.energy = p.hygiene = 0;
    p.unattended = GRACE_MIN;
    p.holdRunaway = true;
    runTo(p, T(1, 17) + (RUNAWAY_TICKS + 30) * 60);
    ck(p.ceremony == CER_NONE && p.canRunawayNow(), "mid-fight it has met the terms, but stays for the fight");
    p.holdRunaway = false;
    runTo(p, p.lastSeenEpoch + 60);
    ck(p.ceremony == CER_RUNAWAY, "the minute the fight closes, it goes");
  }

  // --- 5. care mistakes stop at 255; they never wrap back to a clean record
  {
    Pet p; fresh(p, 147, T(1, 9));
    p.careMistakes = 253;
    p.fullness = 5;                       // hungry, but the rest keep it from total neglect
    p.unattended = GRACE_MIN;
    runTo(p, T(1, 15));
    ck(p.careMistakes == 255, "six hours of hourly slip-ups from 253: 255, not 3");
    ck(p.ceremony == CER_NONE, "(and it never met the runaway's terms)");
    p.careMistakes = 255;
    p.fullness = p.joy = p.hygiene = 60; p.energy = 0;
    p.lastSeenEpoch = T(1, NAP_END);
    runTo(p, T(1, NAP_END) + PASSOUT_MIN * 60 + 120);
    ck(p.sleepAuto == SLEEP_PASSED && p.careMistakes == 255, "passing out at 255 stays at 255");
  }

  // --- 6. level 100 and not evolved: the daily check
  {
    Pet p; fresh(p, 2, T(1, 9));
    atLevel(p, MAX_LEVEL);
    p.careMistakes = 200;                 // IVYSAUR's evolution would be at 232
    ck(p.level() == MAX_LEVEL, "(level 100)");
    ck(p.evoInfo().status == Pet::EVO_READY && p.canEvolveNow(), "at 100 the levels stop gating: cared for, it may evolve");
    ck(p.wantEvolveButton(), "and the player gets the evolution prompt");
    p.fullness = 30;
    ck(p.evoInfo().status == Pet::EVO_BLOCKED && !p.wantEvolveButton(), "below 40 on a need: blocked, no prompt");
    p.fullness = 100;
    ck(!p.canFarewellNow(), "an evolution still ahead holds the farewell, as below 100");
    p.declineEvolve();
    ck(!p.wantEvolveButton(), "declined: no prompt");
    p.ageMinutes += 1439;
    ck(!p.wantEvolveButton(), "not a minute before a day has passed");
    p.ageMinutes += 1;
    ck(p.wantEvolveButton(), "a day later it is offered again (the daily check)");
    ck(p.canFarewellNow(), "and a player who keeps the form is offered the farewell too");
    p.evolve();
    ck(p.speciesId == 3, "evolving at 100 gives VENUSAUR");

    Pet q; fresh(q, 2, T(1, 9));
    atLevel(q, 60);
    q.careMistakes = 200;
    ck(q.evoInfo().status == Pet::EVO_LEVELS, "below 100 the mistakes still delay it, a level each");
  }

  // --- 7. a decline is the creature's, not the next one's
  {
    Pet p; fresh(p, 2, T(1, 9));
    atLevel(p, MAX_LEVEL);
    p.declineEvolve();
    p.declineFarewell();
    p.newEgg();
    p.dbgHatchAs(1, false);               // a BULBASAUR
    p.fullness = p.joy = p.energy = p.hygiene = 100;
    p.careMistakes = 0;
    atLevel(p, 16);
    ck(p.wantEvolveButton(), "the next creature's first evolution is offered on time");
    atLevel(p, 40);                       // kept as a BULBASAUR into the forties
    p.declineEvolve();
    p.evolve();                           // evolved anyway by the button later
    p.fullness = p.joy = p.energy = p.hygiene = 100;
    atLevel(p, 32);
    ck(p.speciesId == 2 && p.wantEvolveButton(), "and a decline before evolving does not follow it into its new form");
  }

  printf("%s\n", bad ? "FAILURES" : "all good");
  return bad ? 1 : 0;
}
