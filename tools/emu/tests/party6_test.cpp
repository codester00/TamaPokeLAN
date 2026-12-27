// Six in all (v4.15, owner): the creature being raised is a party member, so a
// trainer holds it and at most five banked. A save from before holds seven and
// the player chooses one for Bill's PC before anything else can happen; Explore
// always brings the whole party, the raised one leading, whatever team a gym
// was last fought with. Driven through onTap() and the real storage paths.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "pcstore.h"
#include "trainers.h"
#include <cstdio>
#include <cstring>
#include <string>

uint32_t g_seed = 0x6A6A;
FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop(); void render();
uint8_t uiCurrentScreen(); extern const char *const SCREEN_NAME[];
void onTap(int16_t x, int16_t y);
void onSwipe(int dir);
bool startWildBattle(uint8_t region, bool hard);
bool storeNewCreature(const PartyMon &m);
void partySlotPos(int i, int *cx, int *cy);
int partySlotAt(int16_t x, int16_t y);
void partyPetSlotPos(int *cx, int *cy);
bool partyPetSlotAt(int16_t x, int16_t y);
void ringSlotPos(int r, int *cx, int *cy);
void trimSlotPos(int r, int *x, int *y);
extern Pet pet;
extern bool battleOpen, partyOpen, cardOpen;
extern uint16_t squadMask;
extern uint8_t squadOrder[], squadOrderN;
extern Combatant btlSquad[];
extern uint8_t btlSquadN;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

static PartyMon mon(int16_t dex) {
  PartyMon m;
  m.dex = dex;
  m.level = 20;
  m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 15;
  m.stateVersion = 1;
  m.ageMinutes = 19UL * MINUTES_PER_LEVEL;
  m.uid = pet.mintUid();
  return m;
}
static void clearParty() { for (int i = 0; i < PARTY_SLOTS; i++) party.slots[i] = PartyMon(); party.save(); }
static const char *scr() { return SCREEN_NAME[uiCurrentScreen()]; }

int main() {
  emuVirtualClock(true);
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  pet.ageMinutes = 20 * MINUTES_PER_LEVEL;
  pet.sleeping = false;
  clearParty();

  // ---- 1. the party holds five beside the live pet; the sixth catch goes to the PC
  const int16_t dexes[6] = {16, 19, 21, 23, 27, 29};
  for (int k = 0; k < 6; k++) ck(storeNewCreature(mon(dexes[k])), "a new creature is stored");
  ck(party.count() == PARTY_BANKED, "five banked beside the live pet, not six");
  ck(party.slots[PARTY_SLOTS - 1].empty(), "the slot outside the party stays empty");
  ck(pcCount(29) == 1, "the sixth went to Bill's PC");
  ck(party.isFull() && party.firstFree() < 0 && !party.add(mon(32)), "a full party refuses a sixth");

  // ---- 2. the ring: the live pet first, then the five
  {
    int px, py; partyPetSlotPos(&px, &py);
    int rx, ry; ringSlotPos(0, &rx, &ry);
    ck(px == rx && py == ry && partyPetSlotAt(px, py) && partySlotAt(px, py) < 0,
       "ring position 0 is the live pet, and no party index");
    bool ok = true;
    for (int i = 0; i < PARTY_BANKED; i++) {
      int x, y; partySlotPos(i, &x, &y);
      int qx, qy; ringSlotPos(i + 1, &qx, &qy);
      if (partySlotAt(x, y) != i || x != qx || y != qy || partyPetSlotAt(x, y)) ok = false;
    }
    ck(ok, "party slot i sits at ring position i + 1, and answers as i");

    partyOpen = true;
    render();
    ck(!strcmp(scr(), "party"), "(on the party screen)");
    onTap(px, py);
    ck(cardOpen && !partyOpen, "tapping the live pet's slot opens its card");
    cardOpen = false;
  }

  // ---- 3. Explore brings the whole party, the raised one leading
  squadMask = 0x01 << 3;            // a gym was last fought with party slot 3 alone
  squadOrder[0] = 3; squadOrderN = 1;
  {
    bool started = false;
    for (int r = 0; r < 9 && !started; r++) started = startWildBattle((uint8_t)r, false);
    ck(started, "(a wild encounter starts)");
    ck(btlSquadN == 1 + PARTY_BANKED, "a wild fight brings all six, not the gym's one");
    ck(btlSquad[0].dex == pet.speciesId, "the creature being raised leads");
    bool order = true;
    for (int i = 0; i < PARTY_BANKED; i++) if (btlSquad[i + 1].dex != party.slots[i].dex) order = false;
    ck(order, "then the banked, in slot order");
    battleOpen = false;
  }

  // ---- 4. a save of seven: the player chooses one for the PC
  party.slots[PARTY_SLOTS - 1] = mon(41);
  party.save();
  ck(party.overfull(), "(a pre-v4.15 party of seven)");
  {
    std::string log;
    Arduino_Canvas::textLog = &log;
    render();
    Arduino_Canvas::textLog = nullptr;
    ck(!strcmp(scr(), "trim"), "the trim screen comes first");
    ck(log.find("Send one to BILL'S PC") != std::string::npos, "and it is what the panel shows");
  }
  onSwipe(-1);
  ck(!strcmp(scr(), "trim"), "a swipe does not leave it");
  int x, y;
  trimSlotPos(2, &x, &y);
  int16_t sent = party.slots[2].dex;
  uint8_t before = pcCount(sent);
  onTap(x, y);
  render();
  ck(party.count() == 6, "a tap only asks");
  onTap(233, 294);                    // NO
  ck(party.count() == 6 && !strcmp(scr(), "trim"), "NO keeps all seven, still asking");
  onTap(x, y);
  onTap(233, 232);                    // YES
  ck(party.count() == PARTY_BANKED && !party.overfull(), "YES: five banked again");
  ck(pcCount(sent) == before + 1, "the one chosen is in Bill's PC");
  ck(party.slots[PARTY_SLOTS - 1].empty() && party.slots[2].dex == 41,
     "the last slot moved into the gap");
  render();
  ck(strcmp(scr(), "trim") != 0, "and the game goes on");

  // ---- 5. a gap with the last slot full is put right without asking
  party.slots[1] = PartyMon();
  party.slots[PARTY_SLOTS - 1] = mon(43);
  ck(party.compact() && party.slots[1].dex == 43 && party.slots[PARTY_SLOTS - 1].empty(),
     "compact() moves the last slot into a gap");

  printf(bad ? "\n%d FAILED\n" : "\nall passed\n", bad);
  return bad ? 1 : 0;
}
