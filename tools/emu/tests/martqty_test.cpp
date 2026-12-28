// The Mart buys many at once (v4.20): the buy dialog has - and + between the
// question and YES/NO, the cost on it is the total, YES charges price x count
// and adds that many, and the count never passes what the bag has room for
// (99 a stack) or what the wallet can pay. Driven through the screen's taps.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "items.h"
#include "inventory.h"
#include <cstdio>
#include <string>

uint32_t g_seed = 0x0A17;
FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void render();
void onTap(int16_t x, int16_t y);
void uiTileGo(int i);
void uiConfirmRects(int *a, int *b, int *c, int *d);
void martQtyRect(int which, int *x, int *y, int *w, int *h);
uint8_t martQtyMax(uint8_t k);
extern Pet pet;
extern Inventory bag;
extern bool martOpen, martSelling, martConfirmSell;
uint8_t martSellMax(uint8_t k);
extern ItemKey martConfirmItem;
extern uint8_t martConfirmTm, martQty;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }
static const int CX = 233;
static void tapRow(int i) { onTap(CX, 210 + i * 60 + 25); }
static void tapYes() { int a, b, c, d; uiConfirmRects(&a, &b, &c, &d); onTap(CX, (a + b) / 2); }
static void tapNo() { int a, b, c, d; uiConfirmRects(&a, &b, &c, &d); onTap(CX, (c + d) / 2); }
static void tapQty(int w) { int x, y, ww, h; martQtyRect(w, &x, &y, &ww, &h); onTap(x + ww / 2, y + h / 2); }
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
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  for (uint8_t k = 1; k < ITEM_COUNT; k++) while (bag.count(k)) bag.consume(k);
  pet.wallet = 1000;
  for (int i = 0; i < 16 && !martOpen; i++) uiTileGo(i);
  ck(martOpen && !martSelling, "(the Mart, on BUY)");

  // 1. The dialog opens at one, with the quantity on it.
  tapRow(0);                                         // POKE BALL, $200
  ck(martConfirmItem == IT_POKEBALL && martQty == 1, "a row asks, starting at x1");
  std::string s = printed();
  ck(s.find("x1") != std::string::npos && s.find("200") != std::string::npos, "the panel shows x1 and $200");

  // 2. + and - move it, the cost follows, and - stops at one.
  tapQty(0);
  ck(martQty == 1, "- at one stays one");
  tapQty(1); tapQty(1);
  ck(martQty == 3, "+ twice makes three");
  s = printed();
  ck(s.find("x3") != std::string::npos && s.find("600") != std::string::npos, "the panel shows x3 and the total, $600");
  tapQty(0);
  ck(martQty == 2, "- takes one off");

  // 3. + stops at what the wallet can pay ($1000 / $200 = 5).
  for (int i = 0; i < 10; i++) tapQty(1);
  ck(martQty == 5 && martQtyMax(IT_POKEBALL) == 5, "+ stops at what the wallet pays for (5)");

  // 4. NO buys nothing; YES charges the total and adds them all.
  tapNo();
  ck(!martConfirmItem && bag.count(IT_POKEBALL) == 0 && pet.wallet == 1000, "NO buys nothing");
  tapRow(0); tapQty(1); tapQty(1); tapQty(1);
  ck(martQty == 4, "(x4)");
  tapYes();
  ck(bag.count(IT_POKEBALL) == 4 && pet.wallet == 200, "YES adds four and charges $800");
  ck(!martConfirmItem, "and closes the dialog");

  // 5. A new dialog starts at one again.
  pet.wallet = 100000;
  tapRow(0);
  ck(martQty == 1, "the next purchase starts at x1");
  tapNo();

  // 6. The bag's stack: + stops at its room, and a full stack cannot be bought.
  bag.add(IT_POKEBALL, 93);                          // 97
  tapRow(0);
  for (int i = 0; i < 10; i++) tapQty(1);
  ck(martQty == 2, "+ stops at the bag's room (99 - 97 = 2)");
  tapYes();
  ck(bag.count(IT_POKEBALL) == 99 && pet.wallet == 99600, "the last two fit and are charged");
  tapRow(0);
  ck(!martConfirmItem && pet.wallet == 99600, "a full stack cannot be bought: no dialog, no charge");

  // 7. Selling has the same buttons (v4.20): up to what the bag holds and
  //    what the wallet has room for, paying the total.
  martConfirmItem = ITEM_NONE;
  for (uint8_t k = 1; k < ITEM_COUNT; k++) while (bag.count(k)) bag.consume(k);
  bag.add(IT_FIRESTONE, 4);                          // sells for $1,050
  pet.wallet = 1000;
  onTap(CX + 70, 55);                                // SELL
  ck(martSelling, "(SELL)");
  tapRow(0);
  ck(martConfirmItem == IT_FIRESTONE && martConfirmSell && martQty == 1, "a sell row asks, starting at x1");
  for (int i = 0; i < 10; i++) tapQty(1);
  ck(martQty == 4, "+ stops at what the bag holds (4)");
  s = printed();
  ck(s.find("x4") != std::string::npos && s.find("4200") != std::string::npos, "the panel shows x4 and pays $4200");
  tapQty(0);
  tapNo();
  ck(bag.count(IT_FIRESTONE) == 4 && pet.wallet == 1000, "NO sells nothing");
  tapRow(0); tapQty(1); tapQty(1);
  tapYes();
  ck(bag.count(IT_FIRESTONE) == 1 && pet.wallet == 1000 + 3 * 1050, "YES sells three and pays $3,150");
  bag.add(IT_FIRESTONE, 4);                          // 5
  pet.wallet = Pet::WALLET_CAP - 2200;               // room for two
  tapRow(0);
  for (int i = 0; i < 10; i++) tapQty(1);
  ck(martQty == 2 && martSellMax(IT_FIRESTONE) == 2, "+ stops at the wallet's room (2)");
  tapYes();
  ck(bag.count(IT_FIRESTONE) == 3 && pet.wallet == Pet::WALLET_CAP - 100, "and those two are paid");
  tapRow(0);
  ck(!martConfirmItem, "no room for even one: the row is refused");

  printf("\n%s (%d failure%s)\n", bad ? "FAILED" : "ALL PASSED", bad, bad == 1 ? "" : "s");
  return bad ? 1 : 0;
}
