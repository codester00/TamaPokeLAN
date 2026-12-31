// TamaPoke - tamagotchi pixel art inspirado en la gen 1
// para Waveshare ESP32-S3-Touch-AMOLED-1.75
//
// Librerias (Library Manager o repo de Waveshare):
//   - "GFX Library for Arduino" (moononournation), con soporte CO5300 QSPI
//   - "SensorLib" (Lewis He), driver tactil CST9217
//
// Placa: ESP32S3 Dev Module | Flash 16MB | PSRAM: OPI PSRAM | USB CDC On Boot: Enabled
//
// Los sprites y la tabla de especies se generan con tools/sprites.py (emit).

#include <Arduino.h>
#include <Wire.h>
#include "Arduino_GFX_Library.h"
#include "TouchDrvCSTXXX.hpp"
#include "pin_config.h"
#include "species.h"
#include "dex.h"
#include "types.h"
#include "moves.h"
#include "battle.h"
#include "trainers.h"
#include "link.h"
#include "linknow.h"
#include "trade.h"
#include "noart.h"
#include "backs.h"
#include "backs_indoor.h"
#include "badges.h"
#include "avatars.h"
#include <stdarg.h>
#include "party.h"
#include "pcstore.h"
#include "save.h"
#include "pet.h"
#include "items.h"
#include "tms.h"
#include "pp.h"
#include "codes.h"
#include "zone.h"
#include "gauntlet.h"
#include "tournament.h"
#include "hall.h"
#include "settings.h"
#include "gamecorner.h"
#include "gamecorner_art.h"
#include "surf.h"
#include "inventory.h"
#include "wild.h"
#include "sdmon.h"
#include "rtcbat.h"
#include "pedometer.h"
#include "nvsinfo.h"
#include "i18n.h"
#include "audio.h"

// Firmware version, shown on the settings screen and printed at boot. Bump it
// with every balance change and every release; the README badge must match, and
// build_web.sh moves web/manifest.json to it when the installer is rebuilt.
// 3.29 was the first build after v3.28 (it was briefly "1.01", which read as a
// downgrade and matched nothing); 3.30 starts creatures at fitness 75.
// 3.33 adds trading between two boards; 3.34 the 8-hour grace decay.
#define FW_VERSION "4.23"

Arduino_DataBus *bus = new Arduino_ESP32QSPI(
  LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
Arduino_CO5300 *panel = new Arduino_CO5300(
  bus, LCD_RESET, 0 /*rotation*/, LCD_WIDTH, LCD_HEIGHT, 6, 0, 0, 0);
// Framebuffer completo en PSRAM: dibujamos todo y hacemos flush() (sin parpadeo)
Arduino_Canvas *gfx = new Arduino_Canvas(LCD_WIDTH, LCD_HEIGHT, panel);

TouchDrvCST92xx touch;
Pet pet;

// sprite animado de la SD para la especie actual (si existe el archivo)
SdMon mon;          // sprite B/N (respaldo y minijuego si no hay PMD)
PmdMon pmd;         // sprite PMD multi-accion (pantalla principal)
PmdMon evoPmd;      // forma anterior, solo durante el parpadeo de evolucion
int16_t monFor = -2;
bool monShinyFor = false;

// comportamiento del bicho en pantalla
struct {
  uint8_t mode = 0;     // 0 idle, 1 paseo, 2 gesto one-shot
  uint8_t act = PMD_IDLE;
  uint32_t t0 = 0;      // inicio de la animacion en curso
  uint32_t until = 0;   // fin del estado actual
  float x = 233, targetX = 233;
} beh;
#define PET_GROUND 304  // linea de suelo de la mascota
PmdMon galleryPmd;  // sprite grande de la vista detalle de la galeria (PMD/TPK2, legal)

// galeria pokedex
bool galleryOpen = false;
bool galleryDirty = false;
// 16 to a page, and the Pokedex is browsed ONE REGION AT A TIME. Three
// generations flat is 25 pages of swiping to reach Hoenn, which is not a
// Pokedex, it is a scroll. A vertical swipe changes region and a horizontal one
// pages within it, so nothing is ever more than ten pages from the front.
// ALL is deliberately not offered here -- it is the thing being replaced.
#define GAL_PER_PAGE 16
#define GAL_X 73       // the 4x4 grid, shared by the Pokedex and Bill's PC
#define GAL_Y 84
#define GAL_CELL 80
// The Pokedex's BACK (v3.88): the band under the grid on every Pokedex screen,
// labelled, so going up one level has one known place. The header above the
// grid is GO TO # (it used to close the whole Pokedex, skipping the chooser).
#define DEX_BACK_Y (GAL_Y + 4 * GAL_CELL)
// v3.96: every BACK pill is 44 tall (it was 30, under UI_TAP_MIN), and its
// tap zone starts a few px below what is above it, so a tap just short of the
// pill lands on nothing. backPillRect()/backZoneY() are THE answer for both the
// drawing and the tap.
enum { BACK_RPICK, BACK_DEX, BACK_JUMP, BACK_ZONE };   // BACK_ZONE (v4.09): the Battle Zone's screens and the Battle Hall
#define BACK_PILL_H 44
#define GAL_REGIONS (REGION_COUNT - 1)          // the real regions, not ALL
#define GAL_LO (REGIONS[galleryRegion % GAL_REGIONS].lo)
#define GAL_HI (REGIONS[galleryRegion % GAL_REGIONS].hi)
#define GAL_SPAN (GAL_HI - GAL_LO + 1)
#define GAL_PAGES ((GAL_SPAN + GAL_PER_PAGE - 1) / GAL_PER_PAGE)
uint8_t galleryRegion = 0;
// Both the Pokedex and the gym ladder now open on a REGION CHOOSER rather than
// dropping you into whichever region was last viewed. The vertical swipe that
// changes region still works, but it is invisible, so on its own it meant the
// Johto and Hoenn content looked absent.
bool galleryPick = false;
bool gymPick = false;
uint8_t rpickPage = 0;      // the region chooser is paged; shared by all 3 modes
uint8_t galleryPage = 0;    // GAL_PAGES paginas de GAL_PER_PAGE
int16_t galleryDetail = 0;  // dex en vista detalle, 0 = rejilla

bool screenOff = false;       // pulsacion corta del boton PWR
bool cardOpen = false;        // ficha del bicho (deslizar vertical)
bool kbOpen = false;
enum : uint8_t { KB_PET = 0, KB_TRAINER };
uint8_t kbTarget = KB_PET;          // teclado para renombrar al bicho
char nameBuf[12] = "";
uint8_t nameLen = 0;
#define CARD_PAGES 4   // profile, stats, moves, progress -- medals moved to
                       // the player card, where the totals already live
uint8_t cardPage = 0;         // 0 perfil, 1 stats+medallas
// Menu overlay: opened by tapping the pet's name on the main screen. The
// horizontal swipe is already taken by the Pokedex (it pages through 10 pages
// internally), so a hub on that axis would be ambiguous; the header was inert
// and is the only free surface left.
bool menuOpen = false;
#define MENU_X 73
// Four rows: PARTY and GYMS came out, since a swipe right and a swipe left now
// reach them directly. Sized to the bezel -- the panel is 320 wide, so 160 from
// the centre, and sqrt(233^2 - 160^2) = 169 means it can only span y 64..402.
#define MENU_Y 70
#define MENU_W 320
#define MENU_H 326
#define MENU_ROW_H 44
#define MENU_ROW_GAP 6
// 6 rows: STATS / BAG / POKEDEX / SETTINGS / RETIRE / CLOSE. The row height came
// down from 52 to fit the sixth: the panel spans 70..396, and the round display
// gives a half-width of 166 there against the 160 a row needs, so the corners
// stay on glass. Anything taller does not -- at 6 rows of 52 it would reach 413
// and the bottom corners would fall off the bezel.
#define MENU_ROWS 6
#define MENU_ROW_Y(i) (MENU_Y + 16 + (i) * (MENU_ROW_H + MENU_ROW_GAP))

// Party screen. partyPick != 0 means the newcomer needs a slot: the player
// either taps someone to replace or lets it go.
bool partyOpen = false;
bool partyPick = false;
// The Linking Cord on a KARRABLAST or SHELMET: the party ring is open to pick
// the creature to link with. Cancelling keeps the cord.
bool cordPick = false;
uint8_t vitPick = 0;   // a vitamin waiting for its target on the party ring (v3.91), 0 = none
// PP UP's move pick (v3.92), on the bag screen: whose moves -- PPUP_LIVE for the
// creature being raised, else a party slot. PPUP_NONE when not picking.
#define PPUP_NONE 0xFF
#define PPUP_LIVE 0xFE
uint8_t ppUpWho = PPUP_NONE;
uint8_t ppPickItem = 0;   // the item the move pick is for: PP UP or ETHER (v3.94)
// The Bottle Cap's row order (v4.08): the card's four IVs, top to bottom.
enum : uint8_t { IVCAP_ATK = 0, IVCAP_DEF, IVCAP_SPE, IVCAP_HP, IVCAP_ROWS };
uint8_t partyDetail = 0;   // 0 = the grid, else slot + 1
// The box, reached from the party screen. `boxSwapFrom` is the party slot
// waiting for something to trade with, 0 when nothing is pending.
bool boxOpen = false;
// Bill's PC (v3.62), behind the party screen's hub: its region chooser, the
// species grid, and the ring of six for one species (pcSpecies != 0).
bool pcOpen = false, pcPick = false;
uint8_t pcRegion = 0, pcPage = 0;
int16_t pcSpecies = 0;
bool pcSeventh = false;    // the ring is choosing who makes room for pet.endedMon
uint8_t boxPage = 0;
uint8_t boxSwapFrom = 0;   // party slot + 1, armed from the party side
uint16_t boxSel = 0;       // box view index + 1, armed from the box side
// The box gets the same detail sheet the party has. Tapping a box slot used to
// yank the creature into the party immediately, which is a surprising amount to
// happen from one tap -- and left nowhere to put a RELEASE button.
uint16_t boxDetail = 0;       // box view index + 1 whose sheet is open
// The RELEASE confirm, on whichever sheet is up. One flag rather than two,
// because only one sheet can be open at a time and partyDetail/boxDetail
// already say which.
bool releaseConfirm = false;
#define BOX_PER_PAGE 6
uint32_t partyBannerUntil = 0;   // "<name> joined the party!"
char partyBannerName[14] = "";
// The party and box moved from a 2x3 grid to a RING; see partySlotPos(). A grid
// on a circle spends its corners on glass that is not there -- the old 150x70
// cells put the outer corners of the top and bottom rows within a few pixels of
// the bezel, and 70 px is 6.7 mm, under the finger floor, on a screen whose
// controls have been reported as hard to hit twice already. Six 104 px discs fit
// inside radius 181 with room to spare, and hand the middle of the panel to the
// hub instead of to two more cell corners.
#define PSLOT_CY 224       // the ring leaves a prompt band under the title and
#define PSLOT_RING 112     // clears the CLOSE bar below
#define PSLOT_R 50         // 100 px across -- 9.5 mm
// 94 px: the hub is the one control here that had room to reach the finger
// floor outright. The slots' inner edge is 62 px from the ring centre, so it
// can grow to 47 without touching them.
#define PSLOT_HUB_R 47
#define PSLOT_PROMPT_Y 68

bool clockOpen = false;       // pantalla de ajuste de hora (deslizar abajo)
int clockH = 12, clockM = 0;  // hora en edicion
// The weekday being set (v4.12, 0 Sunday). Only the time could be set before,
// so a board's weekday was wherever its first boot's seed date had drifted to
// -- and Lapras's Friday was whatever day that happened to be.
uint8_t clockWd = 0;

// escena de bano: espuma sobre el bicho y limpieza al reventar
uint32_t bathUntil = 0;
bool bathPending = false;
struct { int16_t x, y; uint8_t r, ph; } bubbles[14];
uint32_t feedMenuUntil = 0;   // selector de comida abierto hasta este millis

// minijuego "toques": mantener la pokeball en el aire
bool gameOpen = false;
uint32_t gameOverUntil = 0;
// The ball game used to run until you missed three times or walked away, so a
// session had no length and the reward no shape. The bag is 10 s and the
// reaction test 15 s; this sits between them, and whichever comes first --
// the clock or three misses -- ends it.
#define GAME_MS 20000UL
uint32_t gameUntil = 0;
float ballX, ballY, ballVX, ballVY, gamePetX;
uint8_t gameScore, gameMisses;
float hitX, hitY;             // ultimo golpe (anillo de impacto)
uint32_t hitTime = 0;
bool gameNewHi = false;

// saco de entrenamiento (entrena la fuerza)
bool sackOpen = false;
uint32_t sackUntil = 0, sackOverUntil = 0;
uint16_t sackHits = 0;
float sackShake = 0;
uint8_t sackGain = 0;
// What the shown result paid (v3.96): the stats in TR_* order, then joy and
// bond. The three single-stat games fill it through resultPay(); the
// dispatcher's games fill it in mgPay(). drawResultGains() reads it.
uint8_t resGain[3] = { 0, 0, 0 }, resJoy = 0, resBond = 0;
void resultPay(uint8_t game, uint16_t score);
void drawResultGains(int y, uint8_t mask, uint16_t ink);
bool sackNewHi = false;

// The training menu (the 5th icon): a list of GAMES, each row naming what it
// raises (v3.34, the owner's design). A game may train one stat, split its
// points across two (Pet::trainSplit), or raise joy and bond instead. One
// table, TRAIN_GAMES below, drives the rows, the subtitles and the taps.
bool trainOpen = false;
uint8_t trainPage = 0;
// Berry Catch: drag the basket, catch berries, dodge rocks. A joy/bond game --
// it is what makes petting fresh again (Pet::playJoyGame).
bool catchOpen = false;
uint32_t catchUntil = 0, catchOverUntil = 0, catchNextSpawn = 0;
float catchBasketX = 233, catchTarget = 233;
uint16_t catchScore = 0;
uint8_t catchJoyGain = 0, catchBondGain = 0;
uint32_t catchOuchUntil = 0;     // a caught rock flashes "-1" over the basket
#define CATCH_MAX 8
struct CatchThing { float x, y, vy; bool rock, live; };
CatchThing catchThings[CATCH_MAX];
#define CATCH_MS 20000UL
#define CATCH_BASKET_Y 352
#define CATCH_BASKET_HALF 46
void startCatch();
void leaveCatch();
void catchStep(uint32_t now);
void renderCatch();
// The hybrid training games (v3.34): each pays through Pet::trainSplit(), so
// a game training two stats gives half to each -- the same total as a
// single-stat game. One set of state, since only one can be open at a time.
enum { MG_NONE, MG_ROCK, MG_BLOCK, MG_TILT, MG_PUSH, MG_SIMON, MG_SEEK };
uint8_t miniGame = MG_NONE;
// Up here, not beside Block!: arduino-cli's generated prototypes take it.
struct BlockAttack { uint8_t side; uint32_t at, dur; bool live; };
void startRock();
void startBlock();
void startTilt();
void startPush();
void startSimon();
void startSeek();
void leaveMini();
void mgPress(int16_t x, int16_t y, uint32_t now);
void mgStep(uint32_t now);
void renderMini();
int mgLeaveStripY();

// move picker, opened from the MOVES card page. Most learnsets are level 0, so
// a level-up "you learned a move" prompt would almost never fire -- the moveset
// is edited on demand instead.
bool movePickOpen = false;
uint8_t movePickSlot = 0;   // which of the 4 slots is being replaced
uint8_t movePickParty = 0;  // 0 = the live pet, else the party slot + 1
uint8_t movePickPage = 0;
#define MOVE_ROW_Y(i) (96 + (i) * 58)
#define MOVE_PICK_PER_PAGE 5
#define MOVE_PICK_Y(i) (76 + (i) * 58)
// level-up learn prompt: modal, and deliberately without a timeout -- it
// decides what the creature is for the rest of its life, and once banked into
// the party, forever.
#define LEARN_ROW_Y(i) (104 + (i) * 56)
#define LEARN_SKIP_Y 334

// ---------- battle ----------
// The move menu is a 2x2 grid rather than four stacked rows: the round panel
// has to fit both creatures, both HP bars and the menu, and four full-width
// rows do not leave room for the sprites.
bool battleOpen = false;

enum : uint8_t {
  SCR_STARTER = 0, SCR_REGION, SCR_GALLERY, SCR_DEXPICK, SCR_MOVEPICK, SCR_BOX,
  SCR_PARTY, SCR_KEYBOARD, SCR_CARD, SCR_PLAYER, SCR_CLOCK, SCR_GYM, SCR_GYMPICK,
  SCR_EXPLORE, SCR_MART, SCR_LAN, SCR_PICK, SCR_BATTLE, SCR_WIN, SCR_LEARN, SCR_TRAIN, SCR_MENU,
  SCR_BAGSCR, SCR_GAME, SCR_MAIN, SCR_TRADE, SCR_AVATAR, SCR_BLACKOUT, SCR_AREA, SCR_HALL, SCR_CODES, SCR_PC, SCR_PCPICK, SCR_PCRING, SCR_JUMP, SCR_LEAGUE, SCR_PLAZA, SCR_ZONE, SCR_BHALL, SCR_TRIM, SCR_COUNT
};
extern const char *const SCREEN_NAME[];   // const is internal linkage in C++

// Declared HERE, above every use. tools/emu/build.sh generates a proto.h with
// every prototype at the top, so the emulator compiled these happily while
// arduino-cli -- which relies on the IDE's auto-prototyping and does not always
// produce one -- did not. A green emulator build is not proof the firmware
// builds; only arduino-cli is.
void bootReport();
uint8_t uiCurrentScreen();
// The gesture model, defined next to uiCurrentScreen() but used by handleTouch()
// ~1000 lines above it.
int uiTileIndex();
void uiTileGo(int i);
void onRim(int dir);
uint8_t uiRimPages();
uint8_t uiRimPage();
bool uiOnRim(int16_t x, int16_t y);
float uiRimAngle(int16_t x, int16_t y);
float uiRimRadius(int16_t x, int16_t y);
void uiDrawRimBar();
void uiChrome();
// A species learns up to ~140 moves since v3.50's move expansion; the picker
// lists them all. Was 64, which would have silently cut the list short.
#define MOVE_PICK_MAX 192
uint8_t learnableList(uint8_t *out, uint8_t max);
uint8_t pickCandidates();
// Declared here because renderMonSheet() and the sheet's tap handlers use both
// ~4000 lines above where they are defined. The emulator generates a proto.h and
// would compile it either way; arduino-cli would not, and that has shipped once.
void uiConfirmRects(int *b1Top, int *b1Bot, int *b2Top, int *b2Bot);
void renderParty();
void renderBox();
bool monSheetPcBtn(int16_t x, int16_t y);
// The avatar picker and the blackout screen sit below the handlers that open
// them (v3.38).
uint8_t avatarPages();
void avatarCellPos(uint8_t slot, int *x, int *y);
int avatarAt(int16_t x, int16_t y);
void avatarPickTap(int16_t x, int16_t y);
void renderAvatarPick();
void renderBlackout();
void blackoutDismiss();
static void drawArt(const AvatarArt &a, int x, int y, int s);   // static: no generated prototype
// The bag and wild encounters are defined ~3000 lines below render() and the
// touch handler that reach them. arduino-cli does not always auto-prototype,
// and the emulator's generated proto.h would hide that -- see the note above.
void renderBag();
void bagTap(int16_t x, int16_t y);
void renderHall();
void hallTap(int16_t x, int16_t y);
void hallBack();
void openHall(uint8_t h);
// The box view over Bill's PC (v3.61), used by the party screen ~8000 lines
// above where it is defined.
struct BoxLoc { int16_t dex; uint8_t slot; int16_t left; };   // dex 0: a leftover
uint16_t boxViewPages();
bool boxViewAt(uint16_t idx, PartyMon &out);
bool boxViewSwap(uint8_t partyIdx, uint16_t idx);
bool boxViewRelease(uint16_t idx);
uint8_t ownedCount(int16_t dex);
bool dexObtained(int16_t dex);
// The hidden screens (v3.59), defined beside the halls but reached from the
// gesture handlers and the Memory game well above and below them.
extern bool codesOpen;
// GO TO # (v3.63): a number pad over the Pokedex or Bill's PC.
extern bool jumpOpen;
void renderJump();
void jumpTap(int16_t x, int16_t y);
void jumpOpenFor(bool forPc);
extern uint8_t codesPage;
uint8_t codesPages();
void renderCodes();
void codesTap(int16_t x, int16_t y);
void codeApply(uint8_t id);
bool cheatApply(uint8_t id);
extern bool cheatLegendNext;
void surfStart();
void surfPay();
void surfFrame(uint32_t now);
void surfTap(int16_t x, int16_t y);
uint8_t hallPrizePages();
bool storeNewCreature(const PartyMon &m);
void cordFromBag();
void cordPickTap(int16_t x, int16_t y);
void vitPickTap(int16_t x, int16_t y);
uint8_t bagPages();
void renderMart();
void martTap(int16_t x, int16_t y);
uint8_t martPages();
bool startWildBattle(uint8_t region, bool hard);
PartyMon wildToPartyMon();
int backfillUids();
int backfillTransform();
void focusSwap(uint8_t slot);
void drawConfirmPanel(const char *q, const char *sub1, const char *sub2,
                      uint16_t subCol, const char *o1, uint16_t c1, uint16_t t1,
                      const char *o2, uint16_t c2, uint16_t t2);
const char *const SCREEN_NAME[] = {
  "starter", "region", "gallery", "dexpick", "movepick", "box",
  "party", "keyboard", "card", "player", "clock", "gym", "gympick",
  "explore", "mart", "lan", "pick", "battle", "win", "learn", "train", "menu",
  "bag", "minigame", "main", "trade", "avatar", "blackout", "area", "hall",
  "codes", "pc", "pcpick", "pcring", "jump", "league", "plaza", "zone", "bhall", "trim"
};
// Unsized on purpose: sized by SCR_COUNT, five missing names compiled to null
// and HEALTH and the crash breadcrumb printed "(null)" (v3.63-v3.92).
static_assert(sizeof(SCREEN_NAME) / sizeof(SCREEN_NAME[0]) == SCR_COUNT, "a screen without a name");

// Badge art for a region, or nullptr when that region has none yet.
//
// NEVER `BADGES_ART[region % BADGE_REGIONS]`. The moment GYM_REGIONS outgrew
// BADGE_REGIONS -- which happened when Kalos landed and the upstream badge set
// stops at Unova -- 5 % 5 = 0 silently dressed Kalos in KANTO's badges, on both
// the win screen and the player card. A wrong badge is worse than an honest
// blank: it claims you won something you did not. The callers draw a
// placeholder instead, and static_assert below stops the array being indexed
// out of range whatever the two counts are.
static_assert(BADGE_REGIONS <= GYM_REGIONS,
              "more badge sheets than ladders -- BADGES_ART would be indexed by a region that does not exist");
static const BadgeArt *badgeArtFor(uint8_t region, uint8_t i) {
  if (region >= BADGE_REGIONS || i >= TRAINER_GYMS) return nullptr;
  return &BADGES_ART[region][i];
}

// Does this region have its own badge art? Split out with a primitive return
// type so the tests can ask: the emulator's genproto.py emits every prototype
// ABOVE the includes, where the BadgeArt struct does not exist yet.
bool badgeArtExists(uint8_t region, uint8_t i) { return badgeArtFor(region, i) != nullptr; }

Combatant btlYou, btlFoe;
bool btlOver = false;
bool btlWon = false;
bool btlNewBadge = false;
uint32_t btlPrize = 0;   // the win's prize money, for the win screen (v3.79)
uint32_t btlWinUntil = 0;   // the win screen is up
// A gym win waits for its last turn to be read: the final hit, the bar draining
// and the faint play out first, and the badge screen opens on the tap that
// clears the last message (battleTap()).
bool btlWinPending = false;
// A gym or wild fight was lost: when its last message is dismissed, the
// blackout screen comes up and Mom sends you home (v3.38). Never for a LAN
// fight -- a friendly match with a rival is not a blackout.
bool btlLost = false;
bool blackoutOpen = false;
uint32_t blackoutAt = 0;
// A trainer fight is a run of 1v1s: both sides queue their squad and the next
// one steps up when the current one faints. This is the whole difficulty curve
// -- no gating, just attrition, so one strong creature sweeps Brock and dies
// four deep into Lance.
// The ladder is now sequential: a leader opens once the previous one is beaten,
// tracked per difficulty so hard mode is its own run. This replaces the earlier
// "no gating, attrition is the gate" rule -- with both ladders level-capped,
// nothing stopped you opening with Lance and simply losing, which read as a
// dead end rather than a challenge.
// reaction test (trains SPEED)
bool spdOpen = false;
uint32_t spdUntil = 0, spdOverUntil = 0, spdBorn = 0;
int16_t spdX = 0, spdY = 0;
uint16_t spdHits = 0, spdMisses = 0;
uint8_t spdGain = 0;
bool spdNewHi = false;

bool gymOpen = false;
bool gymHard = false;   // which ladder the list is showing

// The list's difficulty survives a restart. It used to start EASY every boot,
// so a player whose badges were all on HARD opened the list after an update
// and read it as "my badges are gone". A setting, saved beside lang and vol.
void gymHardLoad() {
  Preferences p;
  p.begin("tamapoke", true);
  gymHard = p.getBool("ghard", false);
  p.end();
}
void gymHardSet(bool hard) {
  gymHard = hard;
  Preferences p;
  p.begin("tamapoke", false);
  if (!p.putBool("ghard", hard)) logKeyFailure("gym", "ghard");
  p.end();
}

// LAN battle. `lanOpen` is the pairing screen; once both squads are known the
// normal battle screen takes over with btlLink set.
bool lanOpen = false;
bool plazaOpen = false;   // the PLAZA tile (v4.01); LAN and trading open over it
// The Battle Zone (v4.03): its screen opens over the PLAZA. zoneViaCode is the
// secret code's way in for this visit, with no marks; it lapses when the zone
// closes with no run on.
bool zoneOpen = false;
// The Battle Hall (v4.07, hall.h): its screen over the PLAZA, its saved run,
// QUIT's second tap, and whether the fight on is a Hall fight.
bool bhallOpen = false;
HallSave bhall;
bool bhallQuitArmed = false;
bool btlHall = false;
void bhallLoad();
bool bhallBegin();
bool bhallNextFight();
void bhallQuit();
static void bhallAfterFight(bool won);
void renderBHall();
void bhallTap(int16_t x, int16_t y);
bool zoneViaCode = false;
enum : uint8_t { ZM_HOME = 0, ZM_PRIZES, ZM_GAUNT, ZM_RULES, ZM_TOUR };
uint8_t zoneMode = ZM_HOME;
uint8_t zonePage = 0;
uint8_t zoneConfirm = 0xFF;   // the prize being asked about, 0xFF none
// A zone fight (v4.03): a team that came in with the run, PP carried from
// fight to fight in the run's own ledger and never the PP book, no bag, SKETCH
// not kept, SET style, the smart AI.
bool btlZone = false;
ZoneFoe zoneFoe;   // zone.h
ZoneRun zoneRun;
// The zone AI's switch cooldown (v4.05): turns the foe's creature at
// btlFoeCoolAt has been out.
uint8_t btlFoeCoolAt = 0xFF, btlFoeCool = 0;
// The gauntlet (v4.04): its saved run, the rules about to be entered, the
// custom rules being edited, and two screen flags.
GauntletSave gaunt;
GauntletRules gauntPending;
bool gauntPendingDaily = false;
GauntletRules gauntCustom;
bool gauntQuitArmed = false;
bool gauntBroken = false;    // the last CONTINUE found the team broken
#define PICK_ZONE 0xFE       // the team picker, for a zone format (pickZoneKind)
uint8_t pickZoneKind = ZONE_GAUNTLET;
// The tournament (v4.06): its saved run, and QUIT's second tap.
TourSave tour;
bool tourQuitArmed = false;
void tourLoad();
bool tourBegin(uint16_t mask);
bool tourNextFight();
void tourQuit();
static void tourAfterFight(bool won);
void gauntLoad();
bool gauntletBegin(const GauntletRules &r, bool daily, uint16_t mask);
bool gauntletNextFight();
void gauntletQuit();
bool gauntPickEligible(uint8_t n);
static uint8_t gauntWinBp();
static void gauntAfterFight(bool won);
bool zoneUnlocked();
bool zoneAccessible();
void renderZone();
void zoneTap(int16_t x, int16_t y);
void zoneBack();
uint8_t zonePrizePages();
void zoneAfterFight(bool won);
static int8_t btlZoneNext();
Link lan;
// Trading (trade.h): one screen for the whole flow, opened from the LAN screen.
// `tradePicking` is its own creature picker on the party ring; `tradeAsk` the
// cannot-be-undone confirm in front of REVERT (1) or KEEP (2).
bool tradeOpen = false;
bool tradePicking = false;
uint8_t tradePickSrc = 0;      // 0 the party, 1.. a box page (since v4.12 the leftovers only)
// v4.12: choosing what to give opens the creature's card first (TRADE / BACK),
// and the picker's hub opens Bill's PC itself rather than paging the old box.
// The card shows a COPY: the creature stays where it is until it is offered.
bool tradeSheetOpen = false;
PartyMon tradeSheetMon;
// Which layer of the trade screen is on top -- THE one answer render(),
// uiCurrentScreen(), onTap() and the swipe all ask, so the PC screens opened
// from a trade can never be drawn but not tapped, or tapped but not drawn.
enum : uint8_t { TL_MAIN = 0, TL_SHEET, TL_JUMP, TL_PC };
uint8_t tradeLayer();
uint8_t tradeAsk = 0;
bool tradeNoRadio = false;
Trade trade;
void renderTrade();
void tradeTap(int16_t x, int16_t y);
void tradeOpenScreen();
void tradeBoot();
void tradeLeave();
void tradePoll(uint32_t now);
bool tradeLocked(const PartyMon &m);
bool tradePending();
int thumbCell();
// What the shared region chooser is being used FOR. It only changes the
// subtitle and whether there is a way back: at first boot every count would
// read zero, which tells the player nothing, and there is nowhere to go back to.
#define RPICK_FOR_GYMS  0
#define RPICK_FOR_DEX   1
#define RPICK_FOR_START 2
#define RPICK_FOR_PC    3   // Bill's PC (v3.62): the Pokedex's regions
// Three rows is what the round panel fits above the BACK label. The dex now
// lists four regions and will list more, so the chooser PAGES rather than
// growing -- and every paged screen in this sketch has to be driven by
// swipe_test, which is why that test exists at all.
#define RPICK_PER_PAGE  3
extern uint8_t rpickPage;
static void renderRegionPick(uint8_t mode);   // the region chooser, defined below
// Not static: swipe_test drives these so it asks the FIRMWARE for the page
// count instead of recomputing it from its own copy of RPICK_PER_PAGE, which
// would prove the transcription rather than the screen.
uint8_t rpickRegions(uint8_t mode);           // rows this mode lists (gyms: 3)
uint8_t rpickPageCount(uint8_t mode);
uint8_t rpickModeNow();                       // which chooser is up, 0xFF for none
uint8_t rpickModeNow();                       // which chooser is up, or 0xFF
static bool rpickSwipe(int dir);              // true if it handled the gesture
static int regionPickTap(int16_t x, int16_t y, uint8_t mode);
// Pure hit tests -- no sound, no state -- shared by the tap handlers, the
// renderer and the gesture resolver, so they can never disagree about where a
// control is.
int rpickRowAt(int16_t x, int16_t y, uint8_t mode);
bool lanBtnHit(int16_t x, int16_t y);   // the PLAZA's LAN BATTLE (v4.01; was the gym chooser's)
void plazaBtnRect(uint8_t i, int *x, int *y, int *w, int *h);
int plazaBtnAt(int16_t x, int16_t y);
bool zoneUnlocked();
void renderPlaza();
void plazaTap(int16_t x, int16_t y);
bool rpickBackHit(int16_t x, int16_t y, uint8_t mode);
void galleryBack();
void galleryHeaderText(char *buf, size_t n);
bool uiOnControl(int16_t x, int16_t y);
static void drawEggRegion();          // defined with the egg screen helpers
static void drawBackPill(uint8_t which);   // the Pokedex's BACK button, with the gallery
void backPillRect(uint8_t which, int *x, int *y, int *w, int *h);
int backZoneY(uint8_t which);
static bool ppUpTarget(uint8_t who, const uint8_t **moves, uint8_t *ups, const CreatureUid **uid);   // with the bag
static int eggRegionTap(int16_t x, int16_t y);
static void drawBtlBack();
void renderLeague();                  // the League run's screen (v3.94), with the gyms
void leagueTap(int16_t x, int16_t y);
void leagueLeave();
static void btlLinkPoll();   // defined with the battle code, called from render()
static uint8_t btlStandingOthers();
static uint8_t btlFoeStandingOthers();
static void btlResolvePick();
static void btlSwitchTo(uint8_t i);
static void btlResolve(uint8_t yourMove);
// The peer's whole team, kept live. A trainer's replacements are built fresh
// from TRAINERS[] because they only ever arrive once; a linked opponent can
// switch OUT and back IN, so its creatures have to remember how battered they
// are. Host side only -- the guest takes absolute health off the wire.
Combatant btlFoeSquad[TRAINER_TEAM_MAX];
uint8_t btlFoeSquadN = 0;
uint8_t btlMyAct = 0;        // host: our own action, latched until theirs lands
// A LAN pick turn (v4.02): a side fainted with more than one to follow, so its
// PLAYER chooses. The host marks it LINK_PICK in the result; the next turn is
// then no attack, only both boards' picks (or LINK_ACT_READY from a board with
// nothing to choose), and the host's result for it carries only who is out.
bool btlLinkPick = false;
// Which ladder the gym screen and the current fight belong to. The battle keeps
// its own copy so that leaving the gym list mid-fight cannot retarget the badge.
// The BOX button on the party screen. It was 150x32 with a pixel-exact hit
// test, which is a small target on a round panel -- reported as hard to press,
// same complaint as the battle grid. Now bigger AND padded: the drawn size grew
// too, so the button looks like the size it actually is rather than hiding a
// generous hit area behind a small graphic.
// The smallest a button may be. Three separate "hard to hit" reports -- the
// battle grid's bottom row, the party screen's BOX, and the LAN button -- were
// all the same mistake: a control sized to fit its label rather than a finger.
//
// 44 is the number everyone quotes, but it is 44 POINTS. This panel is 466 px
// across 1.75 in = 266 ppi, so a pixel is 0.095 mm and 44 px is 4.2 mm, under
// half a fingertip. It survives as the HARD FLOOR because several laid-out
// screens cannot grow without being redesigned, but nothing new may use it.
#define UI_TAP_MIN 44
// 9 mm -- what watchOS and Wear OS both land on -- in this panel's pixels.
// Every control laid out from here on is held to THIS by hit_test.
#define UI_TAP_FINGER 94

// The PLAZA tile's four buttons (v4.01): LAN BATTLE, LAN TRADE, BATTLE HALL,
// BATTLE ZONE, a 2 x 2 grid of finger-sized cells. LAN used to be a button on
// the gym chooser and TRADE one on the LAN screen; both moved here, so the gym
// tile holds only ladders. The grid's corners stay inside the glass: the
// widest point (x 155 from the centre) sits ~103 px from it vertically, where
// the half-chord is ~209.
#define PLAZA_W 150
#define PLAZA_H UI_TAP_FINGER
#define PLAZA_GAP 10
#define PLAZA_Y0 130
enum : uint8_t { PLAZA_LAN = 0, PLAZA_TRADE, PLAZA_HALL, PLAZA_ZONE, PLAZA_COUNT };
static_assert(PLAZA_Y0 + 2 * PLAZA_H + PLAZA_GAP + 20 < 440 - 3, "the PLAZA grid runs into the tile dots");
// The Pokedex chooser has no LAN button, so it keeps its BACK label and the
// tap zone under it.
#define RPICK_BACK_PILL_Y 376

// The BOX button is the hub in the middle of the party ring now (PSLOT_HUB_R),
// so it has no rectangle of its own any more.
// CLOSE sits below BOX with a real gap between them. They used to touch at
// y=372, and BOX's padding then reached to 380 -- so the top of CLOSE was
// inside BOX's hit area and taps there opened the box instead of closing the
// screen. Padding one button into its neighbour just moves the problem along.
#define PARTYCLOSE_Y 376
#define PARTYCLOSE_H UI_TAP_MIN
#define PARTYCLOSE_X 133
#define PARTYCLOSE_W 200

// The confirm panel, in ONE place. Three callers draw it -- the evolve/farewell/
// retire dialog on the main screen, and letting a banked creature go from the
// party or box sheet -- and hit_test asserts against the same numbers through
// uiConfirmRects(). Copies of this geometry in the tap handler are exactly how
// a YES button ends up somewhere the drawing is not.
#define CONFIRM_X 73
#define CONFIRM_Y 156
#define CONFIRM_W 320
#define CONFIRM_H 188
#define CONFIRM_BTN_X 93
#define CONFIRM_BTN_W 280
#define CONFIRM_BTN_H 52
#define CONFIRM_B1_Y 206
#define CONFIRM_B2_Y 268

// The two buttons on the party/box detail sheet. A third full-width row would
// not fit above BACK, and BRING BACK was h=38 -- under UI_TAP_MIN, the shape
// section 4 of CLAUDE.md keeps warning about.
//
// THEY ARE NOT EQUAL HALVES, and that is the whole point. The first version
// centred the pair on 233 with a dead gap between them -- which put the gap at
// the CENTRE OF THE PANEL, the one place a thumb naturally lands, so BRING BACK
// "did not work" and was reported as broken. Worse, every build up to v3.5 drew
// BRING BACK as a FULL-WIDTH button centred exactly there, so muscle memory
// aimed straight at the dead zone.
//
// The primary action now owns the centre. RELEASE is narrower, offset right,
// and still over UI_TAP_MIN -- it is irreversible, so it should be reachable
// but never the thing you hit by aiming at the middle. The gap between them is
// wider than before, not narrower.
#define PDET_BTN_Y 336
#define PDET_BTN_H 48
// v3.96: TO PC on the left, the primary still on the centre, RELEASE
// narrowed to the floor (owner: rarely used, fewer misses).
#define PDET_L_X 140
#define PDET_L_W 186
#define PDET_R_X 342
#define PDET_R_W 64
#define PDET_P_X 64
#define PDET_P_W 60
// The trade card's two buttons (v4.12): TRADE and BACK, side by side and the
// same size, so leaving without offering is as plain as offering.
#define TRSH_TRADE_X 76
#define TRSH_BACK_X 240
#define TRSH_W 150
static_assert(PDET_L_X > PDET_P_X + PDET_P_W + 8, "TO PC needs a dead gap before the primary");
static_assert(PDET_L_X < 233 && 233 < PDET_L_X + PDET_L_W,
              "the panel centre must land on the sheet's PRIMARY button, not between the two");
static_assert(PDET_R_X > PDET_L_X + PDET_L_W + 8,
              "the destructive button needs a real dead gap before it");

uint8_t gymRegion = 0;
uint8_t btlRegion = 0;
#define TRAINERS (TRAINER_SETS[gymRegion % GYM_REGIONS].list)
#define BTL_TRAINERS (TRAINER_SETS[btlRegion % GYM_REGIONS].list)
bool gShowAllAvatars = false;  // emulator screenshot aid, never set on hardware
bool btlPetIn = false;       // was the live pet in the squad?
uint8_t btlTrainGain = 0;    // what the win trained, for the win screen
uint8_t btlTrainWhich = 0;
bool btlLink = false;      // this fight is against another device
bool btlLinkHost = false;

// "Waiting for the rival" has no upper bound of its own -- the idle heartbeat
// that keeps the link alive during a slow decision looks identical to a peer
// that will never answer. Rather than guess a timeout on the player's behalf,
// a QUIT button appears once the wait has run a while, and the player judges
// for themself. Both host and guest can be the one purely waiting (see
// lanIsWaiting()), so this is not a host/guest split.
#define LAN_QUIT_AFTER_MS 30000
bool lanQuitConfirm = false;
// RUN from any fight but a wild one asks first (v4.12): running is a loss.
bool btlRunAsk = false;
// The Master Ball asks before it is thrown (owner, v4.18): there is one, it
// is never sold, and a stray tap in the battle bag used to spend it.
bool btlMasterAsk = false;
// A legendary's or a fixed one-off's FIRST, certain meeting asks before its
// fight opens (owner, v4.19; v4.20: the rare repeat does not ask): tapping
// EXPLORE draws the encounter as usual, and if it is that meeting the fight
// waits for YES. NO opens nothing and marks nothing met, so a guaranteed
// meeting is still due on the next tap. Only the Explore button asks
// (wildAskFirst); the console and the tests start the fight straight away.
struct WildAsk { bool due; uint8_t region; bool hard; int16_t dex; uint8_t lvl;
                 int8_t legend, fixed; bool cheated; };
WildAsk wildAsk = {};
bool wildAskFirst = false;   // the Explore button's call asks
bool wildAskTake = false;    // YES: the start uses wildAsk's encounter
uint32_t lanWaitSince = 0;   // 0 = not currently waiting on the rival

// True whenever this device has done everything it can for the current turn
// and is purely waiting on the rival's radio -- render() and battleTap() must
// agree on this or a tap that looks swallowed by the wait screen could still
// land on whatever is invisibly underneath it.
static bool lanIsWaiting() {
  return btlLink && !btlOver &&
         (btlLinkHost ? (btlMyAct && !lan.hasPeerAct())
                      : (lan.state == LINK_WAITING));
}
static bool gymUnlocked(uint8_t idx, bool hard) {
  return idx == 0 || pet.hasBadge(gymRegion, idx - 1, hard);
}

// THE LEAGUE RUN (v3.94, owner). The Elite Four and the champion are fought in
// one run, as in the games: it starts at the first Elite Four seat and ends on
// a loss, GIVE UP, the champion's defeat, a reboot or LEAGUE_RUN_MS. Each seat's
// badge is still kept the moment it is won, but a seat past the first can only
// be fought as the run's next fight -- so a lost run starts again at the first
// member, whose badge then pays the rematch half (trainerPrize()).
// HP comes back every fight, as always; PP does NOT: no rest (the bed button is
// refused) and no refill (ppHoldRefill) while a run is on. That is what makes
// PP UP and ETHER matter. RAM only.
#define LEAGUE_FIRST (TRAINER_COUNT - TRAINER_ELITE4 - 1)   // the first Elite Four seat
#define LEAGUE_FIGHTS (TRAINER_ELITE4 + 1)
#define LEAGUE_RUN_MS (60UL * 60UL * 1000UL)
static_assert(LEAGUE_FIRST > 0 && LEAGUE_FIRST + LEAGUE_FIGHTS == TRAINER_COUNT, "the League is the ladder's tail");
struct LeagueRun { bool on; uint8_t region; bool hard; uint8_t next; uint32_t until; };
LeagueRun league = { false, 0, false, 0, 0 };
bool leagueOpen = false;   // the screen between League fights
bool leagueQuitArmed = false;
void leagueEnd() {
  league.on = false;
  leagueOpen = false;
  leagueQuitArmed = false;
  ppHoldRefill(false);
}
// THE one answer to "is a run on?". Ends a run whose hour is up, so every caller
// sees the same moment.
bool leagueActive() {
  if (league.on && !timerRunning(millis(), league.until)) leagueEnd();
  return league.on;
}
static void leagueBegin(uint8_t region, bool hard) {
  league.on = true;
  league.region = region;
  league.hard = hard;
  league.next = LEAGUE_FIRST;
  league.until = millis() + LEAGUE_RUN_MS;
  if (!league.until) league.until = 1;   // 0 means "no timer"
  leagueQuitArmed = false;
  ppHoldRefill(true);
}
// Tests only: a run already at `seat`, as if the seats before it had been won.
void leagueDbgAt(uint8_t region, bool hard, uint8_t seat) {
  leagueBegin(region, hard);
  league.next = seat < LEAGUE_FIRST ? (uint8_t)LEAGUE_FIRST : seat;
}
// The seat the run fights next, or -1 with no run (for tests and the bot).
int leagueNext() { return leagueActive() ? league.next : -1; }
// May seat idx be challenged now, on this region and difficulty? The gym list's
// drawing and tapping and startTrainerBattle() all ask this one.
bool gymSeatOpen(uint8_t region, uint8_t idx, bool hard) {
  if (idx < LEAGUE_FIRST) return idx == 0 || pet.hasBadge(region, idx - 1, hard);
  if (leagueActive())
    return league.region == region && league.hard == hard && league.next == idx;
  return idx == LEAGUE_FIRST && pet.hasBadge(region, LEAGUE_FIRST - 1, hard);
}
// After a League fight: the next seat, or the run is over.
static void leagueAfterFight(uint8_t seat, bool won) {
  if (!leagueActive() || seat != league.next) return;
  if (!won || seat + 1 >= TRAINER_COUNT) { leagueEnd(); return; }
  league.next = seat + 1;
}

// Team select. Candidate 0 is the live pet, 1..PARTY_SLOTS are the banked
// members, so one bitmask covers the whole pool.
bool pickOpen = false;
// The team picker serves the gym ladder and the LAN screen both. PICK_LAN is
// not a trainer index: squadCap() already returns an uncapped six for anything
// past the roster, which is what a LAN battle wants -- two players who know
// each other can bring what they like.
#define PICK_LAN 0xFF
static void lanOffer(bool host);
uint8_t pickTrainer = 0;
bool pickHard = false;
// Which region the picker was opened FOR, snapshotted when it opens -- the same
// arrangement as btlRegion, and for the same reason. gymRegion belongs to the
// chooser and the player can move it; anything the picker decides has to keep
// pointing at the ladder it was opened from. Forgetting to fill in btlRegion is
// what sent Brock's Onix into every region's gym (issue #4), so the two reads
// this alias replaces are the same shape one screen earlier.
uint8_t pickRegion = 0;
#define PICK_TRAINERS (TRAINER_SETS[pickRegion % GYM_REGIONS].list)
bool lanWantHost = true;   // which button opened the picker
uint16_t squadMask = 0xFFFF;   // everything, until the player says otherwise
// The ORDER the player picked them in (v3.70): candidate numbers, the first
// leads. squadMask says who is in; squadSequence() is the one answer for in
// what order, so a mask set without an order (a test, the console) still
// fights in pool order. The last team picked is remembered by creature ID, so
// a slot swapped in the party between fights cannot change who it means.
uint8_t squadOrder[PARTY_SLOTS + 1];
uint8_t squadOrderN = 0;
CreatureUid pickMemory[TRAINER_TEAM_MAX];
uint8_t pickMemoryN = 0;
bool pickExists(uint8_t n);
uint8_t squadSequence(uint16_t mask, uint8_t *out);
CreatureUid lanMineUid[TRAINER_TEAM_MAX];   // lan.mine's IDs, this board only (v3.69)
uint8_t pickPage = 0;
#define PICK_PER_PAGE 6
static_assert(PARTY_BANKED + 1 <= PICK_PER_PAGE, "the team picker shows the whole party on one page (v4.15)");
#define PICK_CELL_W 150
#define PICK_CELL_H 74
#define PICK_X(i) (78 + ((i) % 2) * (PICK_CELL_W + 10))
#define PICK_Y(i) (86 + ((i) / 2) * (PICK_CELL_H + 6))
#define PICK_GO_Y 350
// BACK beside FIGHT on the team-select screen. There was no way out of it but a
// swipe, which is invisible -- the same complaint as everywhere else.
#define PICK_BTN_W 155
#define PICK_BTN_H UI_TAP_MIN
#define PICK_BACK_X (233 - PICK_BTN_W - 7)
#define PICK_GO_X (233 + 7)
bool playerOpen = false;
// One badge page per gym region, then the medals. Three ladders will not fit on
// one page, and the page you are on IS the region -- no extra control needed,
// and horizontal paging already works everywhere else.
uint8_t playerPage = 0;
// The avatar picker, opened from the avatar on the player card (v3.38). There
// are too many trainer classes now to step through one tap at a time.
bool avatarPickOpen = false;
uint8_t avatarPage = 0;
// A 3x3 grid of finger-sized cells: UI_TAP_FINGER each, and the grid's corners
// stay inside the glass (radius ~205 of 233).
#define AV_COLS 3
#define AV_PER_PAGE 9
#define AV_CELL UI_TAP_FINGER
#define AV_GRID_Y 96
#define PLAYER_PAGES (GYM_REGIONS + 1)
#define playerBadgeRegion (playerPage % GYM_REGIONS)
uint8_t gymPage = 0;
#define GYM_ROWS 5
#define GYM_ROW_Y(i) (110 + (i) * 50)
#define GYM_ROW_H 44
#define GYM_ROW_INSET 18   // how far a row stops short of the glass, so the
                           // arc scrollbar at RIM_BAR_R has its own lane
void gymRowRect(int i, int *x, int *y, int *w, int *h);
int8_t btlTrainer = -1;      // index into TRAINERS, -1 = a one-off fight
bool btlHard = false;
Combatant btlSquad[TRAINER_TEAM_MAX + 1];
uint8_t btlSquadN = 0, btlSquadAt = 0;
uint8_t btlFoeAt = 0;
uint8_t btlFoeSent = 1;   // a trainer's creatures already sent out, a bit each (v4.02)

// ---------------------------------------------------------------------------
// The bag, and wild encounters.
bool exploreOpen = false;
bool exploreHard = false;
uint8_t exploreRegion = 0xFF;
// The ALL region in Explore is switched off for now (owner's call, 2026-10-21):
// the code stays and still compiles, and setting this to 1 brings it back.
#define EXPLORE_ALLOW_ALL 0
// Explore's areas (wild_areas.h). The area chosen in each region, stored as
// index + 1 so 0 means "not chosen yet". RAM only, like exploreRegion: an
// encounter is not saved, so neither is where it was looked for.
uint16_t exploreAreaPick[REGION_COUNT] = { 0 };
bool areaListOpen = false;   // SCR_AREA, the paged list of a region's areas
// SCR_HALL: a Game Corner, opened from the top of its region's area list.
// hallOpen is the hall + 1 (0 = none); the rest is that screen's state.
enum : uint8_t { HM_MENU, HM_SLOTS, HM_CARDS, HM_PRIZES, HM_SURF };
uint8_t hallOpen = 0;
uint8_t hallMode = HM_MENU;
uint8_t hallPage = 0;          // the prize list's page
uint8_t hallConfirm = 0;       // a prize being exchanged, index + 1; 0 = none
bool hallBuyConfirm = false;   // "Buy 50 coins?" is up
char hallMsg[40] = "";         // the last result line
uint8_t slotBet = 1;
SlotResult slotRes;
SlotSession slotSess;               // the machine sat at (slotSit), its luck and state
uint8_t slotShown = SLOT_REELS;   // reels revealed of slotRes; SLOT_REELS = idle
int8_t cardGuessC = CARD_ANY, cardGuessN = CARD_ANY;
int8_t cardShown = -1;         // the card just turned over, -1 = none
CardDeck cardDeck;
// Surfing Pikachu (v3.54): the run, the clock it is stepped by, the level
// tilt read at the start (like Tilt Maze), and what the run paid.
SurfGame surfRun;
uint32_t surfLast = 0;
float surfTilt0x = 0, surfTilt0y = 0;
bool surfSensor = false;
float surfTouch = 0;            // a held side of the screen leans the board
uint32_t surfTouchUntil = 0;
bool surfPaid = false;
bool surfNewBest = false;
uint16_t surfCoinsWon = 0;
uint8_t areaPage = 0;
#define AREA_ROWS 3
#define AREA_ROW_Y(i) (108 + (i) * 100)
#define AREA_ROW_H UI_TAP_FINGER
// Explore's layout, top to bottom: the title, the region selector, the area
// row, the difficulty pill and the big action. Rows the tests aim at are
// functions (exploreAreaRect(), exploreBtnRect()), never numbers to re-type.
#define EXPLORE_REGION_X 78
#define EXPLORE_REGION_Y 86
#define EXPLORE_REGION_W 310
#define EXPLORE_REGION_H UI_TAP_FINGER
#define EXPLORE_REGION_ARROW_W UI_TAP_FINGER
#define EXPLORE_AREA_Y 184
#define EXPLORE_AREA_H UI_TAP_FINGER
#define EXPLORE_DIF_Y 282
#define EXPLORE_DIF_H UI_TAP_MIN
// 72 + 2 x 11 of padding = the 94 px finger floor hit_test holds every primary
// control to; the padding starts below the difficulty pill, so the two never
// share a pixel (the pill is checked first and would win it).
#define EXPLORE_BTN_Y 340
#define EXPLORE_BTN_H 72
#define EXPLORE_BTN_PAD 11
static_assert(EXPLORE_DIF_Y + EXPLORE_DIF_H < EXPLORE_BTN_Y - EXPLORE_BTN_PAD,
              "the Explore button's hit area would reach into the difficulty pill");
bool bagOpen = false;
uint8_t bagPage = 0;
#define BAG_PER_PAGE 5
#define BAG_ROW_Y(i) (112 + (i) * 58)

// ---------------------------------------------------------------------------
// The Poke Mart. Between EXPLORE and GYM on the tile axis: walk to earn,
// spend at the Mart, then prove it at the gym.
bool martOpen = false;
uint8_t martPage = 0;
// The item pending a buy confirmation; ITEM_NONE means no dialog is up. A
// value rather than a bool, like partyDetail/galleryDetail, since the dialog
// needs to remember WHICH row was tapped.
ItemKey martConfirmItem = ITEM_NONE;
uint8_t martConfirmTm = 0;   // a TM row being bought (a move index), 0 = none
bool martSelling = false;    // the SELL half of the Mart (v3.90): the bag's items
bool martConfirmSell = false;   // martConfirmItem is being SOLD, not bought
// How many of martConfirmItem the buy dialog will buy (v4.20): - and + on the
// dialog move it between 1 and martQtyMax(). TMs are owned once and never ask.
uint8_t martQty = 1;
#define MART_PER_PAGE 3
// Rows start well below the wallet block -- it is bold/size-4 and, per
// uiSafeHalfWidth(), needs to sit lower on the round panel than a plain title
// to have the chord width to not hang off the glass. See renderMart().
#define MART_ROW_Y(i) (210 + (i) * 60)

// A wild fight is a different fight, not a trainer fight with a flag: a ball
// works, the foe can run, and RUN is a roll rather than a certainty. Every one
// of those is asked through btlWild, so there is no second opinion about what
// kind of battle is on screen.
bool btlWild = false;
// A Safari encounter (v3.75): no team, Safari Balls, BAIT and ROCK. Set only by
// startWildBattle() in a Safari area, cleared wherever btlWild is.
bool btlSafari = false;
SafariState btlSafariSt;
// Which theme this fight plays (v3.56), and which jingle a win plays -- THE one
// answer every battle start and every win asks, so a wild win cannot end on the
// gym fanfare. Red's own choices: wild, trainer, gym leader (the Elite Four too)
// and the champion's final battle; a LAN rival is a trainer.
static uint8_t btlMusic(bool won) {
  // Asked by the trainer index, never btlLink: startTrainerBattle() does not
  // clear the link flag, and a LAN fight always sets btlTrainer to -1.
  if (btlWild) return won ? MUS_WIN_WILD : MUS_WILD;
  if (btlTrainer < 0) return won ? MUS_WIN_TRAINER : MUS_TRAINER;   // LAN, or a one-off
  if (won) return MUS_WIN_GYM;
  return btlTrainer == TRAINER_COUNT - 1 ? MUS_FINAL : MUS_GYM;
}
// The wild creature's durable state, kept BESIDE the Combatant because a
// Combatant carries no IVs and none of what a stored record needs. Without it a
// capture would have to re-roll the individual it just caught, and the creature
// you fought would not be the creature you kept.
int16_t wildDex = 0;
uint8_t wildLvl = 1;
bool cheatLegendNext = false;   // CHEAT_LEGEND armed: RAM only, for the next encounter
bool wildCheated = false;       // this wild foe came from that cheat
uint8_t wildIv[4] = { 0, 0, 0, 0 };   // atk, def, spe, hp
int8_t wildLegend = -1;   // the WILD_LEGENDS index being fought, or -1 (wild.h)
int8_t wildFixed = -1;    // the WILD_FIXED index being fought, or -1 (v3.77)
bool wildShiny = false;
bool wildCaught = false;
// What a win handed over, for the settlement lines on the win screen.
ItemKey wildDrops[4] = { ITEM_NONE, ITEM_NONE, ITEM_NONE, ITEM_NONE };
uint8_t wildDropN = 0;
uint16_t wildAreaNow = WILD_NO_AREA;   // the area this wild fight is in (v3.84: its stones)
uint8_t btlBagPage = 0;
// The battle bag's list: what may be used in a fight (itemUsableInBattle()),
// four to a page, paged along the rim (v3.71). Drawing, tapping and the rim
// all ask these two, so the list cannot be cut short in one place again --
// v3.70 and earlier drew only the first four and had no way to page.
#define BTL_BAG_PER_PAGE 4
static uint8_t btlBagCount();
static bool btlBagAt(uint8_t i, ItemKey *out);

// Animation. Deliberately built on the thumbnails the screen already draws
// rather than on PmdMon: three PmdMon blobs are live already, and the battle
// has to stay graceful on a board with no SD at all (S_NO_SPRITES). Index 0 is
// you, 1 is the foe.
uint32_t btlLungeUntil[2] = { 0, 0 };   // acted: leans toward the opponent
uint32_t btlHitUntil[2] = { 0, 0 };     // was hit: jitters and flashes
uint16_t btlHpShown[2] = { 0, 0 };      // bars ease toward the real value
// Two streamed sprites, so the creatures can actually swing and flinch. They
// cost ~135 KB of PSRAM each on average and are freed when the fight ends. The
// player's side is NOT the global `pmd`: the active creature may be a banked
// party member rather than the live pet.
PmdMon btlPmd[2];
int16_t btlPmdDex[2] = { 0, 0 };
// What each side's sprite SHOULD be (dex, negative = shiny), whether or not it
// streamed (v3.98). btlSyncSprite() sets it; a test reads it, since the
// emulator usually has no sprites to load.
int16_t btlShowDex[2] = { 0, 0 };
// A faint used to swap the next creature in instantly, inside the same call
// that resolved the turn -- which is why it felt like a jump cut. The swap is
// now deferred: the fainted one drops out of frame, and the replacement slides
// in only once the player dismisses that message.
uint32_t btlFaintUntil[2] = { 0, 0 };
uint32_t btlEnterUntil[2] = { 0, 0 };
// A two-turn move's hiding place on screen (v4.12): the HIDE_* kind the sprite
// is in (0 = on the field) and when it last left or came back.
uint8_t btlHideKind[2] = { 0, 0 };
uint8_t btlHideShown[2] = { 0, 0 };    // the kind it is animating out of / into
uint32_t btlHideAt[2] = { 0, 0 };
#define BTL_HIDE_MS 360
// Replacements due after a faint: bit 0 your side, bit 1 the foe's -- both can
// fall in one turn (recoil, a poison tick). btlNextAt/Hp/Ail say who comes on.
// The HOST decides them at resolution and ships them in the result, so in a LAN
// fight both boards bring on the same creature (v3.57); before, the host chose
// after its own faint message was dismissed and never told the guest.
uint8_t btlSwapDue = 0;
uint8_t btlNextAt[2] = { 0, 0 };
uint16_t btlNextHp[2] = { 0, 0 };
uint8_t btlNextAil[2] = { 0, 0 };
// The scene, chosen once when the fight starts (btlFixScene()). It used to be
// the foe's biome looked up every frame, so every replacement changed it.
int16_t btlSceneDex = 0;
// An indoor scene (INDOOR_*) for a trainer or LAN fight, -1 outdoors. Set with
// btlSceneDex by btlFixScene(), from btlIndoorScene().
int8_t btlSceneIndoor = -1;
#define BTL_INDOOR_Y 6   // an indoor scene's top; the lower band starts at 254
int btlIndoorY() { return BTL_INDOOR_Y; }   // for tests: the layout, not a copy of it
#define BTL_FAINT_MS 700
#define BTL_ENTER_MS 420
// battle menu: 0 = FIGHT/POKEMON, 1 = the moves, 2 = the switch list, 3 = the
// bag; after a faint (v4.02): 4 = choose who comes on (no way back), 5 = the
// shift prompt ("X is about to use Y. Change POKEMON?"), 6 = the shift's own
// switch list (BACK keeps the one out)
uint8_t btlMenu = 0;
#define BTL_MENU_PICK 4
#define BTL_MENU_SHIFT_Q 5
#define BTL_MENU_SHIFT 6
// An ETHER from the battle bag (v4.23): which of the creature out's moves.
// The four move cells, BACK returns to the bag.
#define BTL_MENU_ETHER 7
uint8_t btlEtherItem = 0;   // the ItemKey being used (IC_ETHER)
#define BTL_LUNGE_MS 260
#define BTL_HIT_MS 420
char btlMsg[8][40];   // a turn now narrates stat changes too
uint8_t btlMsgCount = 0;   // queued lines; a tap shows the next
// Both sides' HP at the moment each queued line was said (v3.64). The bars
// drain to the HP of the line on screen, so a hit shows with its own text and a
// poison tick with its own -- as the games do -- not all at once when the
// moves are picked.
uint16_t btlMsgHp[8][2];
// And WHO was out on each side when it was said (v4.12): the squad index of
// yours and of theirs. A line written before a creature came on (the foe's
// "sends out" before your replacement, "Go, X!" before the trainer's next)
// holds the HP of the one it replaced -- usually 0 -- and the newcomer's bar
// drained to it and refilled a line later. btlEaseBars() uses a line's HP only
// for the creature that line was said about.
uint8_t btlMsgAt[8][2];
// Which side's faint each queued line announces (bit 0 ours, bit 1 theirs).
// The sprite drops out of frame when that line comes on screen (v3.71), with
// the text and the empty bar -- not when the moves resolve, which hid a foe
// while "X used Y" was still being read.
// Bits 2 and 3 (BTL_MSG_XFORM(who)) mark the line announcing that side's
// TRANSFORM (v3.98): its sprite becomes the creature it copied when that line
// comes on screen, the same way.
uint8_t btlMsgFaint[8];
#define BTL_MSG_XFORM(who) ((uint8_t)(4 << (who)))
// Bits 4-5 (BTL_MSG_HIDE) mark a two-turn move's wind-up line ("X dug a
// hole!"), bits 6-7 (BTL_MSG_SHOW) its strike (v4.12): the sprite leaves the
// field -- up into the sky, down into the ground or the water, or blinking out
// -- and comes back with the lines, as the faint and TRANSFORM do.
#define BTL_MSG_HIDE(who) ((uint8_t)(16 << (who)))
#define BTL_MSG_SHOW(who) ((uint8_t)(64 << (who)))
#define BTL_CELL_W 160
#define BTL_CELL_H 54
#define BTL_GRID_X 69
#define BTL_GRID_Y 270
#define BTL_GRID_H (BTL_CELL_H * 2 + 8)
#define BTL_CELL_X(i) (BTL_GRID_X + ((i) % 2) * (BTL_CELL_W + 8))
#define BTL_CELL_Y(i) (BTL_GRID_Y + ((i) / 2) * (BTL_CELL_H + 8))

// A cell's HIT area is bigger than the cell that is drawn. On the board the two
// bottom buttons were much harder to hit than the top two: the drawn cells are
// only 44 px tall, there was an 8 px dead gap between the rows, and everything
// below the bottom row was dead too -- so a finger landing low, or a touch panel
// reading a few pixels high, missed entirely. Nothing else is tappable in this
// area while the grid is open, so the slop costs nothing.
//
// The gap between the two rows and the two columns is split down the middle, and
// the bottom row additionally claims the empty space beneath it.
#define BTL_HIT_PAD 4
// The bottom row keeps extra room downward, but not so much that it reaches the
// BACK bar below it -- the mistake made once already with BOX and CLOSE.
#define BTL_HIT_BOTTOM 6
// BACK, under the grid: the move and switch screens had no way out except
// choosing something.
// The gym list's EASY/HARD pill. It was 24 px tall, which is half a fingertip.
// Sits between the title and the first leader row. At 72 with a 44 px height it
// ran to 116 and overlapped the first row, which begins at 110 -- introduced
// when the pill was enlarged to a real tap target.
#define GYMDIF_Y 60
#define GYMDIF_H UI_TAP_MIN
#define BTL_BACK_W 190
#define BTL_BACK_H UI_TAP_MIN
#define BTL_BACK_X (233 - BTL_BACK_W / 2)
#define BTL_BACK_Y 396
#define BTL_HIT_X0(i) (BTL_CELL_X(i) - BTL_HIT_PAD)
// The far edges stop one pixel short so the four boxes TILE: the gap between
// two cells is split down the middle with no pixel left over and none shared.
#define BTL_HIT_X1(i) (BTL_CELL_X(i) + BTL_CELL_W + BTL_HIT_PAD - 1)
#define BTL_HIT_Y0(i) (BTL_CELL_Y(i) - BTL_HIT_PAD)
#define BTL_HIT_Y1(i) (BTL_CELL_Y(i) + BTL_CELL_H - 1 + \
                       ((i) / 2 ? BTL_HIT_BOTTOM : BTL_HIT_PAD))

// Which cell a point falls in, or -1. Exposed (not static) so a test can sweep
// the panel and prove there are no dead pixels between the cells -- the bug that
// made the bottom row hard to press was a gap, not a wrong rectangle.
int btlCellIndexAt(int16_t x, int16_t y);

// Used by BOTH the move grid and the switch grid. They had a copy each of the
// same rectangle test, which is exactly how two halves of one control drift.
static inline bool btlCellHit(int i, int16_t x, int16_t y) {
  return x >= BTL_HIT_X0(i) && x <= BTL_HIT_X1(i) &&
         y >= BTL_HIT_Y0(i) && y <= BTL_HIT_Y1(i);
}

// las 9 especies con sprite propio en flash (respaldo sin SD): dex -> indice
int flashIdxForDex(int16_t dex) {
  static const int8_t IDX[10] = { -1, 3, 4, 5, 0, 1, 2, 6, 7, 8 };
  return (dex >= 1 && dex <= 9) ? IDX[dex] : -1;
}

#define CX 233  // centro de la pantalla redonda
#define CY 233
#define UI_R 233   // the glass is a CIRCLE, and every full-width layout must ask
#define HEADER_NAME_Y 52
#define HEADER_NAME_H 24
#define PET_CY 202  // centro vertical del sprite

// Half the usable width at row y: the chord of the panel at that height.
//
// A layout that picks ONE width for every row is wrong twice -- it wastes the
// middle, where the full 466 px is available, and it hangs the corners of its
// top and bottom rows off the glass. Both had shipped: the gym ladder drew five
// identical 326 px rows over y 110..374, where the real chord runs 448 down to
// 372. Derive it, never restate it; this is the only place the circle is solved.
int uiSafeHalfWidth(int y) {
  int dy = y - CY;
  if (dy <= -UI_R || dy >= UI_R) return 0;
  return (int)sqrtf((float)(UI_R * UI_R - dy * dy));
}

// The narrower of the two chords a box spanning y0..y1 must fit inside. A
// rounded row is widest at its vertical middle, but its CORNERS are what leave
// the circle, so it has to be sized by its worst edge rather than its centre.
int uiSafeHalfWidthFor(int y0, int y1) {
  int a = uiSafeHalfWidth(y0), b = uiSafeHalfWidth(y1);
  return a < b ? a : b;
}

// An arc segment: Arduino_GFX has no arc primitive, so it is stamped from
// overlapping dots. Angles are degrees clockwise from 12 o'clock.
void uiArc(int cx, int cy, int r, int a0, int a1, int w, uint16_t col) {
  if (a1 < a0) { int t = a0; a0 = a1; a1 = t; }
  int rad = w / 2;
  if (rad < 1) rad = 1;
  int n = (int)(((a1 - a0) * 0.01745f * r) / rad) + 1;   // dots must overlap
  for (int i = 0; i <= n; i++) {
    float ang = ((float)a0 + (float)(a1 - a0) * (float)i / (float)n - 90.0f) * 0.01745329f;
    gfx->fillCircle(cx + (int)(cosf(ang) * r), cy + (int)(sinf(ang) * r), rad, col);
  }
}

// The gesture model. Its tables and handlers live down beside uiCurrentScreen(),
// but handleTouch() and onSwipe() sit ~1000 lines above them.
#define TILE_COUNT 8   // PLAYER . DEX . MART . PARTY . [PET] . EXPLORE . GYM . PLAZA
#define TILE_PET 4
#define RIM_R0 186     // a drag starting outside this radius pages, not swipes
#define RIM_STEP 20    // degrees of arc per page
#define RIM_LEAVE_PX 28 // a rim drag that comes this far in is a swipe
#define RIM_BAR_R 222  // where the arc scrollbar is drawn
// 2 to 5 o'clock. Angles are clockwise from 12, so this is the right flank --
// the top is the title's and the bottom is the tile dots'.
#define RIM_BAR_A0 55
#define RIM_BAR_A1 145

// A gym row's rectangle -- as wide as the panel allows AT ITS OWN HEIGHT, so
// the ladder bulges in the middle instead of throwing away 66 px there and
// hanging its top and bottom corners off the glass. The draw path and the tap
// path both ask this; they used to share the literals 70 and 396.
void gymRowRect(int i, int *x, int *y, int *w, int *h) {
  int ry = GYM_ROW_Y(i);
  int half = uiSafeHalfWidthFor(ry, ry + GYM_ROW_H) - GYM_ROW_INSET;
  if (x) *x = CX - half;
  if (y) *y = ry;
  if (w) *w = half * 2;
  if (h) *h = GYM_ROW_H;
}

static const uint16_t INK_K = 0x18C4;  // spriteColor('k')

// botones de icono siguiendo el arco inferior de la pantalla redonda
// (los exteriores van mas altos para no salirse del circulo)
struct Btn {
  int16_t cx, cy;
  const char *const *icon;
};
// Five across the arc: spacing tightened 62 -> 54 so the outer pair stays far
// enough in to keep its old y. Lifting them instead would have run the row into
// the ENE/HYG bars, which end at y=361 -- the buttons are 52 tall, so any centre
// above 387 overlaps them.
// Four, not five. The ball had its own icon here until it became DEFENCE's
// trainer and moved into the training menu -- at which point tapping it just
// opened the same menu the dumbbell does, two icons for one destination.
//
// They sit on the panel's curve: y = 372 - dx^2/1100, the outer pair lifted so
// the row stays on glass. At 80 px and 88 px apart the outermost reaches radius
// 220 of 233 -- the row cannot grow again without losing an icon, because four
// UI_TAP_FINGER targets need 392 px of chord and reach radius 222.
#define BTN_COUNT 4
// Referred to by NAME, never by literal index. Removing the ball icon shifted
// every index by one and drawButtons() still had `i != 2` meaning LIGHT -- which
// silently made the BATH button the one that wakes the pet.
#define BTN_FOOD  0
#define BTN_LIGHT 1
#define BTN_BATH  2
#define BTN_TRAIN 3
Btn buttons[BTN_COUNT] = {
  {  92, 352, SPR_ICON_FOOD },   // comer
  { 186, 370, SPR_ICON_LIGHT },  // luz
  { 280, 370, SPR_ICON_CLEAN },  // bano
  { 374, 352, SPR_ICON_TRAIN },  // entrenar
};
// The GRAPHIC is 72 px and the HIT AREA is 94. They were the same 80 px, which
// looked heavy without actually reaching the finger floor -- the usual answer
// here is a target bigger than the thing it draws, which is what the battle
// grid and the egg pill already do. At a 94 px pitch the four hit discs are
// exactly tangent: no overlap to make a tap ambiguous, no gap to swallow one.
#define BTN_HALF 36
#define BTN_HIT 47

// grietas del huevo (pixeles 'k' sobre el sprite)
static const uint8_t CRACK1[][2] = { {15,8},{16,9},{15,10} };
static const uint8_t CRACK2[][2] = { {11,13},{12,14},{11,15},{20,12},{19,13},{20,14} };
// estrellas del modo noche
static const uint16_t STARS[][2] = { {120,140},{330,120},{370,210},{95,230},{280,90},{160,95} };

bool wasPressed = false;
// eleccion de inicial (primera partida): Bulbasaur / Charmander / Squirtle, 3 filas
// The first-boot starter list is the FRONT of each region's starter array in
// dex.h -- not a copy of it. That array is also the pool a region's first egg
// is drawn from (pet.cpp rollInRegion), where Kanto's five deliberately include
// Pikachu and Eevee; the choice screen shows the canonical three and leaves the
// rest to the egg. starter_test pins the first three of every region, so
// reordering that array cannot silently change the first screen anyone sees.
#define STARTER_SHOWN 3
int16_t starterOf(uint8_t region, uint8_t i) {
  const RegionInfo &rg = REGIONS[region % REGION_COUNT];
  if (i >= rg.starterCount) i = 0;
  return rg.starters[i];
}
uint8_t starterCountShown(uint8_t region) {
  uint8_t n = REGIONS[region % REGION_COUNT].starterCount;
  return n < STARTER_SHOWN ? n : STARTER_SHOWN;
}

// First boot runs region -> starter. This is NOT persisted: a reset between the
// two lands back on the region, which is the harmless direction to fail in --
// nothing has been chosen yet, and pet.setRegion() is idempotent.
static bool starterRegionDone = false;
#define STARTER_ROW_Y 110
#define STARTER_ROW_H 70
#define STARTER_ROW_GAP 8
// boton-CTA de evolucion (centrado, mitad de pantalla)
#define EVO_BTN_W 256
#define EVO_BTN_H 64
#define EVO_BTN_X (CX - EVO_BTN_W / 2)
#define EVO_BTN_Y 172
// boton-CTA de despedida (mas ancho: lleva el nombre + frase)
#define FAR_BTN_W 408
#define FAR_BTN_H 58
#define FAR_BTN_X (CX - FAR_BTN_W / 2)
#define FAR_BTN_Y 176

// The food popup. It had its rectangle written out twice -- once where it is
// drawn and once in the tap handler -- which is the shape that drifts the
// moment either moves, and it had to move: the home row grew up into it.
#define FEED_MENU_X 101
#define FEED_MENU_Y 236
#define FEED_MENU_W 264
#define FEED_MENU_H 64
// el CST9217 avisa por el pin INT cuando hay datos tactiles; lo usamos para no
// leer el bus I2C mientras el chip esta dormido (esa lectura se colgaba ~1s)
volatile bool gTouchIrq = false;
void IRAM_ATTR touchIsr() { gTouchIrq = true; }
uint32_t lastRender = 0;
// proteccion del AMOLED: atenuado por inactividad
uint32_t lastInteract = 0;
uint8_t dimStage = 0;        // 0 despierto, 1 atenuado (90s), 2 casi apagado (5min)
bool swallowGesture = false; // el toque que despierta no acciona nada
uint32_t holdStart = 0;     // pulsacion larga sobre el bicho
uint32_t confirmUntil = 0;  // dialogo "soltar?" activo hasta este millis
uint8_t choiceKind = 0;     // dialogo de decision: 0 ninguno, 1 evolucion, 2 despedida
uint32_t choiceUntil = 0;   // se cierra solo a este millis
int16_t tX0, tY0, tXl, tYl; // gesto en curso (inicio y ultima posicion)
// Touch noise. The CST9217 occasionally reports one reading far from where the
// finger is -- and a single stray just before lift-off became the gesture's END
// point, so a tap on LAN BATTLE read as a swipe down and left the screen.
//
// A plain distance cap cannot tell that from a real flick: at 0.095 mm a pixel,
// a 1 m/s flick covers ~200 px between 20 ms polls. So a reading that jumps
// more than TOUCH_JUMP_PX is HELD, not accepted. If the next reading carries on
// from it (is closer to it than to the last accepted point), the finger really
// moved and both are taken; if the next one comes back, or the finger lifts
// first, it was noise and is dropped.
#define TOUCH_JUMP_PX 60
#define TOUCH_MOVING_PX 30            // "already travelling" at lift-off
bool tHeld = false;
int16_t tHeldX, tHeldY;
// How many accepted polls moved the finger at least TOUCH_STEP_PX in each
// direction. A swipe that starts on a control must show TOUCH_SWIPE_STEPS of
// progress its own way; anything less from a control is a tap.
#define TOUCH_STEP_PX 4
#define TOUCH_SWIPE_STEPS 2
uint8_t tStepsL, tStepsR, tStepsU, tStepsD;
bool tOnControl = false;
uint32_t tStart = 0;
bool holdFired = false;
// Rim-drag state. Decided at touch-down: a gesture that starts outside RIM_R0
// is a scroll for its whole life, and never also resolves as a swipe or a tap.
bool rimActive = false;
float rimR0 = 0;
bool rimMoved = false;
float rimA0 = 0;
int rimSteps = 0;

// NVS has just been wiped (WIPE) or replaced (IMPORT) and we are waiting to
// restart. Nothing may write the in-RAM creature back over it in the meantime.
bool saveInhibited = false;

// Flush a pending save because power is about to go away: the PWR key on its way
// to the AXP2101's hardware cut, the battery's low warning, or a software
// restart. THE single answer for all three, so the one case where it must NOT
// happen cannot be forgotten by whoever adds the fourth -- see CLAUDE.md § "A
// rule enforced in one path but not in its twin", which is a list of what
// happens when three callers each keep their own copy of a guard.
//
// Deliberately ignores the dim/off gate that the periodic autosave in loop()
// obeys. That gate exists so a ~1 s flash write is never visible mid-animation;
// a visible stutter is a far smaller price than the last few minutes of a
// creature's life.
void flushBeforePowerLoss(const char *why) {
  if (saveInhibited) return;
  ppFlush();
  if (!pet.savePending()) return;
  Serial.printf("save: flushing (%s)\n", why);
  pet.flushSave();
}

void setup() {
  Serial.setRxBufferSize(8192);  // la transferencia a SD llega en bloques de 2 KB
  Serial.begin(115200);
  // CRITICO: sin esto, Serial.print BLOQUEA el juego cuando no hay un
  // monitor serie abierto en el host (el bufer TX del USB CDC se llena
  // y nadie lo vacia) -> con timeout 0 los mensajes se descartan
  Serial.setTxTimeoutMs(0);
  Serial.printf("TamaPoke fw v%s\n", FW_VERSION);
  bootReport();   // why the last run ended, and what it was doing
  loadLang();  // idioma guardado (ES por defecto)
  gymHardLoad();
  Wire.begin(IIC_SDA, IIC_SCL);
  // CST9217 (tactil), AXP2101 (PMU) y PCF85063 (RTC) comparten este bus I2C.
  // Red de seguridad para PMU/RTC (SensorLib NO respeta este timeout en el
  // tactil; el cuelgue del tactil dormido se resuelve gateando por INT, ver
  // handleTouch).
  Wire.setTimeOut(50);

  // CRITICO: encender la alimentacion del panel (BLDO1=OLED VDD 3.3V) ANTES de
  // inicializar el display. Si el PMU se reseteo (drenaje total), este rail
  // queda OFF y la pantalla se ve negra aunque el resto de la placa funcione.
  pmuEnablePanel();

  // QSPI a 80MHz (por defecto 40): el flush del framebuffer es el cuello de
  // botella del fps (~56ms a 40MHz). Si el panel mostrara basura, bajar a 40M.
  if (!gfx->begin(80000000)) Serial.println("gfx->begin() failed");
  panel->setBrightness(180);

  touch.setPins(TP_RESET, TP_INT);
  bool touchOk = false;
  for (int i = 0; i < 3 && !touchOk; i++) {  // a veces falla al primer intento
    touchOk = touch.begin(Wire, 0x5A, IIC_SDA, IIC_SCL);
    if (!touchOk) delay(150);
  }
  if (!touchOk) Serial.println("CST9217 not detected");
  // begin() deja el chip en modo comando (lee la identidad y no sale);
  // hace falta un reset por hardware para que vuelva a reportar toques
  touch.reset();
  touch.setMaxCoordinates(LCD_WIDTH, LCD_HEIGHT);
  touch.setMirrorXY(true, true);  // el panel esta montado girado 180 grados
  // INT activo-bajo: salta cuando hay datos. Gatea las lecturas I2C (ver loop)
  pinMode(TP_INT, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(TP_INT), touchIsr, FALLING);

  party.begin();
  party.compact();   // v4.15: a creature in the slot outside the party moves into a gap
  bag.begin();
  ppLoad();          // before anything can run the clock: a rest refills it
  pet.begin();
  backfillUids();
  if (pcBegin(!pcEverHeld())) pcMarkHeld();
  else Serial.println("pc: Bill's PC would not mount -- it reads as unavailable, not empty");
  pcMigrateBox();
  backfillTransform();
  gauntLoad();          // a run saved mid-battle is the loss (v4.04)
  tourLoad();           // the same for a tournament (v4.06)
  bhallLoad();          // and for the Battle Hall (v4.07)
  sdBegin();
  thumbs.load();

  // reloj real: aplica el tiempo que estuvo apagado
  rtcBegin();
  batBegin();
  pwrSetup();
  if (!pedoBegin()) Serial.println("pedometer: no QMI8658 -- the Mart earns nothing this session");
  // After the party, the RTC and the SD scan: it may finish a trade the power
  // cut (party writes), stamps a time, and reopens a pending trade's screen.
  tradeBoot();
  uint32_t e = rtcEpoch();
  if (e == 0) {
    rtcSetEpoch(1767225600UL);  // RTC virgen: semilla (la hora absoluta da igual,
    e = rtcEpoch();             // solo importan las diferencias)
    Serial.println("RTC has no time: seeded, no offline progression this time");
  }
  pet.syncClock(e);

  audioBegin();  // ES8311 + I2S + amplificador (suena un jingle de arranque)

  // After everything has loaded, so the figure reflects a real save rather than
  // an empty one. A full partition is erased WHOLE by the core on the next boot,
  // so this number trending down over a soak test is the only warning there is.
  nvsReport("boot");

  // Covers the SOFTWARE restarts -- ESP.restart() after an IMPORT, and the one
  // the serial console does. It does NOT cover the AXP2101's 4-second hardware
  // power-off, which tells the firmware nothing at all; that is what the
  // long-press flush in loop() is for.
  esp_register_shutdown_handler([]() { flushBeforePowerLoss("shutdown"); });

  lastInteract = millis();
}

// carga/descarga el sprite de SD cuando cambia la especie
void ensureMon() {
  if (pet.speciesId == monFor && monShinyFor == pet.shiny && !sdDirty) return;
  sdDirty = false;
  monFor = pet.speciesId;
  monShinyFor = pet.shiny;
  mon.unload();
  pmd.unload();
  beh.x = beh.targetX = 233;
  beh.mode = 0;
  beh.until = 0;
  if (pet.speciesId >= 1 && pet.speciesId <= DEX_COUNT) {
    pmd.load(pet.speciesId, pet.shiny);          // principal: PMD
    if (!pmd.loaded) mon.load(pet.speciesId, pet.shiny);  // respaldo: B/N
  }
}

// v3.96: which part of loop() took long. One board froze its picture for
// about a second, now and then, mid-game, while the game's clock ran on (the
// other board never did); nothing in the game's own code can stall, so the
// loop names the slow part on the console, with the screen it was on.
#define SLOW_SECTION_MS 150
static bool serialCommandRan = false;   // set by handleSerial() for this pass (v3.98)
static void slowCheck(const char *what, uint32_t t0) {
  uint32_t d = millis() - t0;
  static uint32_t lastSaid = 0;
  if (d >= SLOW_SECTION_MS && (!lastSaid || millis() - lastSaid > 2000)) {
    lastSaid = millis();
    Serial.printf("slow: %s took %lu ms on '%s'\n", what, (unsigned long)d, SCREEN_NAME[uiCurrentScreen()]);
  }
}
#define TIMED(what, stmt) do { uint32_t t0_ = millis(); stmt; slowCheck(what, t0_); } while (0)

void loop() {
  uint32_t now = millis();
  // v3.98: the time spent OUTSIDE loop() since the last pass (the core, other
  // tasks, the radio) and the whole pass -- v3.96's parts alone printed nothing
  // while the board that stalls was stalling, so the stall is between them.
  // A pass that answered a console command is not timed (a backup takes many
  // seconds, and an extra line in its reply would spoil the capture).
  static uint32_t loopEnd = 0;
  if (loopEnd) slowCheck("between loops", loopEnd);
  serialCommandRan = false;
  struct PassTimer {
    uint32_t t0;
    ~PassTimer() { if (!serialCommandRan) slowCheck("whole loop", t0); loopEnd = millis(); }
  } pass{ now };
  // A forgotten creature runs away by itself (v4.14), but never out of an open
  // fight, trade or LAN session: those finish first.
  pet.holdRunaway = battleOpen || tradeOpen || lanOpen;
  TIMED("pet update", pet.update(now));

  // The link is pumped here rather than from the LAN screen, because it has to
  // keep running through the battle too: linkNowPoll() drains what the radio
  // parked on the WiFi task, and tick() is what resends a lost packet and gives
  // up on a peer that has gone quiet.
  if (lan.live()) {
    linkNowPoll();
    lan.tick(now);
  }
  tradePoll(now);   // the same, for a trade: resends, timeouts, the countdown
  // PP spent in a fight is written once it is over, not every turn.
  if (!battleOpen && !saveInhibited && ppDirty()) TIMED("pp save", ppFlush());

  // avisa con un sonido cuando el bicho pasa a estar listo para evolucionar
  // (incluye el caso de cumplir al despertar). canEvolveNow es false durmiendo.
  static bool wasEvoReady = false;
  bool evoReady = pet.wantEvolveButton();
  if (evoReady && !wasEvoReady) sfxPlay(SFX_MEDAL);
  wasEvoReady = evoReady;
  // aviso sombrio cuando el bicho esta a punto de escaparse por abandono
  static bool wasRunReady = false;
  bool runReady = pet.canRunawayNow();
  if (runReady && !wasRunReady) sfxPlay(SFX_DENY);
  wasRunReady = runReady;

  TIMED("touch", handleTouch());
  handleSerial();   // never timed: a backup is being read over it
  TIMED("sprite load", ensureMon());

  // A sprite pack can arrive long after the card was mounted: the web installer
  // streams it over PUT into the FIRMWARE THAT IS ALREADY RUNNING. gRegionArt was
  // computed once in sdBegin(), so without this the region a player just spent ten
  // minutes downloading stayed greyed out reading NEEDS PACK until they rebooted --
  // indistinguishable, from the player's side, from the download having failed.
  // Quietly, because the host is still parsing this serial stream.
  if (sdArtDirty) {
    sdArtDirty = false;
    TIMED("sd scan", sdScanRegionArt(false));
  }

  // A farewell or release just finished: the creature is waiting for a slot.
  // With room it simply joins; with a full party the player is taken straight
  // to the party screen to choose who it replaces, or to let it go.
  if (pet.endedKind != CER_NONE && !partyPick) {
    // party first, then Bill's PC; only no room in either makes it your choice
    if (storeNewCreature(pet.endedMon)) {
      snprintf(partyBannerName, sizeof(partyBannerName), "%s",
               pet.endedMon.nick[0] ? pet.endedMon.nick : DEX_TBL[pet.endedMon.dex].name);
      partyBannerUntil = now + 3500;
      pet.clearEnded();
      sfxPlay(SFX_MEDAL);
    } else {
      partyPick = true;
      partyOpen = true;
      menuOpen = false;
    }
  }

  // El PMU late sus interrupciones: se leen TODAS de una vez (pwrPoll) y los
  // accesores de abajo consumen lo que vio. Ver rtcbat.cpp: dos sondeos
  // independientes se borrarian los bits el uno al otro.
  static uint32_t lastPwr = 0;
  if (now - lastPwr > 250) {
    lastPwr = now;
    TIMED("power chip", pwrPoll());
    if (pwrShortPressed()) {
      screenOff = !screenOff;
      pet.setScreenOff(screenOff);   // screen on wakes an old screen-off sleep
      if (!screenOff) lastInteract = now;
    }
    // The hold is on its way to the AXP2101's own power-off, and the firmware
    // gets no second warning. Flush NOW, ignoring the dim/off gate below: that
    // gate exists so a ~1 s flash write is never visible mid-animation, and a
    // visible stutter is a much smaller price than the last few minutes of a
    // creature's life. Same for the battery's low warning.
    if (pwrLongPressed()) flushBeforePowerLoss("pwr long press");
    if (batLowWarning()) flushBeforePowerLoss("battery low");
  }

  TIMED("brightness", updateBrightness(now));

  // vuelca el autoguardado periodico SOLO con la pantalla atenuada/apagada o
  // durmiendo: la escritura a NVS congela ~1s ambos cores (caché de flash off),
  // y aqui no hay animacion que se corte ni dedo esperando respuesta. Con 90s
  // de inactividad la pantalla ya atenua, asi que se vuelca enseguida; el uso
  // activo persiste igual por los guardados de cada accion (comer/jugar/...).
  // retryDue() only matters here: a save that just SUCCEEDED clears
  // savePending() regardless, so this can never delay a normal save -- it
  // only throttles retrying a save that is still failing. See its comment in
  // pet.h; without it, this ran on every single loop iteration while dimmed.
  if (pet.savePending() && pet.retryDue() && (screenOff || dimStage >= 1 || pet.sleeping)) {
    TIMED("save", pet.flushSave());
  }

  // anota la hora real cada 30 s (se persiste en cada save del juego)
  static uint32_t lastClock = 0;
  if (now - lastClock > 30000) {
    lastClock = now;
    uint32_t e;
    TIMED("clock", e = rtcEpoch());
    if (e) pet.lastSeenEpoch = e;
  }

  // A software magnitude-threshold step detector (see pedometer.cpp -- the
  // chip's own onboard pedometer engine turned out to not work through this
  // library, on this board or apparently anywhere) needs to actually see a
  // footstep's ~50-150ms impact peak, not just sample it once in a while.
  // 30ms keeps that margin without polling every single loop iteration; the
  // CPU is already awake this whole time regardless (loop() never sleeps
  // while the screen is on), so this costs a few extra I2C microseconds per
  // iteration, not a new wake source.
  static uint32_t lastPedo = 0;
  if (now - lastPedo > 30) {
    lastPedo = now;
    uint32_t steps;
    TIMED("pedometer", steps = pedoPollSteps());
    if (steps) pet.addSteps(steps);
  }

  // latido de salud cada 5 min (para el soak test; se descarta si no hay monitor)
  static uint32_t lastHealth = 0;
  if (now - lastHealth > 300000) {
    lastHealth = now;
    Serial.printf("HEALTH up=%lus heap=%u min=%u save=%s\n",
                  (unsigned long)(now / 1000), ESP.getFreeHeap(),
                  ESP.getMinFreeHeap(), pet.saveHealthy() ? "ok" : "BROKEN");
    // NVS headroom rides the same heartbeat as the heap, and for the same
    // reason: the value on its own says little, the trend over a soak says
    // everything. See nvsinfo.cpp for what running out costs.
    nvsReport("health");
  }

  // 85 ms en juego/saco: margen seguro para que el redibujado no pise el envio
  // DMA del frame anterior (a 40-65 ms solapaba y causaba flashes negros; con
  // sprites grandes el dibujo tarda mas, asi que se deja colchon)
  if (now - lastRender >= (uint32_t)((gameOpen || sackOpen || spdOpen || catchOpen || miniGame) ? 85 : 100)) {
    lastRender = now;
    TIMED("draw", render());
  }
}

// brillo segun sueno + inactividad (proteccion del AMOLED)
void updateBrightness(uint32_t now) {
  // los eventos visibles despiertan la pantalla solos
  // ... except a runaway nobody saw start (v4.14): it waits for a person, and
  // lighting the panel for it would play it to an empty room.
  if (pet.evolving() || (pet.ceremony && !pet.ceremonyHeld()) || pet.eating() || pet.showHeart()) {
    lastInteract = now;
  }
  uint32_t idle = now - lastInteract;
  dimStage = (idle > 300000) ? 2 : (idle > 90000) ? 1 : 0;
  uint8_t target = pet.sleeping ? 25 : (usbPresent() ? 180 : 145);
  if (dimStage == 1) target = pet.sleeping ? 10 : 60;
  else if (dimStage == 2) target = 8;
  if (screenOff) target = 0;
  static uint8_t current = 255;
  if (target != current) {
    current = target;
    panel->setBrightness(target);
  }
}

// ---------- consola serie (provision de SD + depuracion) ----------

// setup() sends with no wait (timeout 0) so a board with nobody reading never
// stalls on a full USB buffer -- but then a full buffer DROPS bytes. A reply to
// a console command has a reader by definition, so while one is being answered
// the send waits for the host instead. Before v3.68 a backup with Bill's PC in
// it lost 45 bytes this way and the installer refused it as short.
static const uint32_t CONSOLE_TX_WAIT_MS = 50;
struct ConsoleReply {
  ConsoleReply() { Serial.setTxTimeoutMs(CONSOLE_TX_WAIT_MS); }
  ~ConsoleReply() { Serial.setTxTimeoutMs(0); }
};

void handleSerial() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line.length() == 0) return;
  serialCommandRan = true;   // loop()'s timers stay quiet: a host is reading the reply
  ConsoleReply waitForHost;
  if (sdSerialCommand(line)) return;

  if (line == "HATCH") {
    pet.eggTap(); pet.eggTap(); pet.eggTap();
    Serial.println("DONE");
  } else if (line.startsWith("SPEC ")) {
    int n = line.substring(5).toInt();
    if (n >= 1 && n <= DEX_COUNT) {
      pet.prevSpeciesId = pet.speciesId;
      pet.speciesId = n;
      Serial.printf("species #%d %s\n", n, DEX_TBL[n].name);
    }
    Serial.println("DONE");
  } else if (line.startsWith("LVL ")) {
    // level() is 1 + age/rate, so the age for level N is (N-1) rates -- this
    // used to set N and hand back N+1, which is a poor thing for a command
    // named LVL to do when it is what every balance check is anchored on.
    long want = line.substring(4).toInt();
    if (want < 1) want = 1;
    if (want > MAX_LEVEL) want = MAX_LEVEL;
    pet.ageMinutes = (uint32_t)(want - 1) * MINUTES_PER_LEVEL;
    pet.saveNow();
    Serial.printf("lvl=%u\n", pet.level());
  } else if (line.startsWith("MISS ")) {
    // MISS <n>: sets the care mistakes -- "descuidos", the desc= on STATS.
    // Each one pushes every evolution threshold up a level, so a creature that
    // was neglected early evolves late; MISS 0 forgives that. Its sibling
    // commands are IV, TR and LVL.
    long m = line.substring(5).toInt();
    if (m < 0) m = 0;
    if (m > 255) m = 255;
    pet.careMistakes = (uint8_t)m;
    pet.saveNow();
    Serial.printf("desc=%u\n", pet.careMistakes);
  } else if (line.startsWith("TR ")) {
    // TR <atk> <def> <spe>: sets the TRAINING (this game's EVs), for testing a
    // fully-raised creature without playing the minigames for an hour. Each is
    // clamped to trMaxFor(iv), the same IV-bound ceiling the games enforce, so
    // this cannot produce a creature the player could not have raised.
    int v[3] = { 0, 0, 0 };
    int n = sscanf(line.c_str() + 3, "%d %d %d", &v[0], &v[1], &v[2]);
    if (n >= 1) {
      int a = v[0], d = (n >= 2) ? v[1] : v[0], e = (n >= 3) ? v[2] : v[0];
      pet.trAtk = (uint8_t)(a < 0 ? 0 : (a > pet.trMaxAtk() ? pet.trMaxAtk() : a));
      pet.trDef = (uint8_t)(d < 0 ? 0 : (d > pet.trMaxDef() ? pet.trMaxDef() : d));
      pet.trSpe = (uint8_t)(e < 0 ? 0 : (e > pet.trMaxSpe() ? pet.trMaxSpe() : e));
      pet.saveNow();
    }
    Serial.printf("tr=%u/%u/%u topes=%u/%u/%u\n", pet.trAtk, pet.trDef, pet.trSpe,
                  pet.trMaxAtk(), pet.trMaxDef(), pet.trMaxSpe());
  } else if (line.startsWith("STEPS ")) {
    // STEPS <n>: credits n pedometer steps without the QMI8658 -- the only way
    // to test the Mart's wallet/purchase flow in the emulator, which has no
    // IMU, and a quick way to fast-forward it on a board too.
    long n = line.substring(6).toInt();
    if (n < 0) n = 0;
    pet.addSteps((uint32_t)n);
    pet.saveNow();
    Serial.printf("wallet=%lu steps=%lu\n", (unsigned long)pet.wallet,
                  (unsigned long)pet.stepsTotal);
  } else if (line == "PWRTRACE") {
    // v3.98, for the board that stalls: time-stamps every power-chip read
    gPowerTrace = !gPowerTrace;
    Serial.printf("power trace %s\n", gPowerTrace ? "ON" : "OFF");
  } else if (line == "ACCEL") {
    // Live magnitude from the software step detector's own last read --
    // diagnostic only, so a real board can show whether the accelerometer
    // is producing sane, moving values at all, independent of whether
    // anything crossed the step threshold.
    Serial.printf("accel magnitude=%.3fg\n", pedoLastMagnitude());
    Serial.println("DONE");
  } else if (line.startsWith("IV ")) {
    // IV <fue> <def> <vel> <vit>: fija los valores individuales (pruebas).
    // Con "IV 31 31 31 31" se ve el techo; con "IV 8 8 8 8" el suelo.
    int v[4] = { 16, 16, 16, 16 };
    int n = sscanf(line.c_str() + 3, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]);
    if (n >= 1) {
      for (int i = 0; i < 4; i++) v[i] = v[i] < 0 ? 0 : (v[i] > 31 ? 31 : v[i]);
      pet.ivAtk = v[0];
      pet.ivDef = (n >= 2) ? v[1] : v[0];
      pet.ivSpe = (n >= 3) ? v[2] : v[0];
      pet.ivHp = (n >= 4) ? v[3] : v[0];
      if (pet.trAtk > pet.trMaxAtk()) pet.trAtk = pet.trMaxAtk();
      if (pet.trDef > pet.trMaxDef()) pet.trDef = pet.trMaxDef();
      if (pet.trSpe > pet.trMaxSpe()) pet.trSpe = pet.trMaxSpe();
    }
    pet.saveNow();   // IV used to change RAM only and never write
    Serial.printf("iv=%u/%u/%u/%u topes=%u/%u/%u\n", pet.ivAtk, pet.ivDef,
                  pet.ivSpe, pet.ivHp, pet.trMaxAtk(), pet.trMaxDef(), pet.trMaxSpe());
    Serial.println("DONE");
  } else if (line.startsWith("TIME ")) {
    uint32_t e = (uint32_t)line.substring(5).toInt();
    rtcSetEpoch(e);
    pet.setClock(e);
    Serial.printf("rtc=%u\n", rtcEpoch());
    Serial.println("DONE");
  } else if (line.startsWith("RTCSET ")) {  // solo RTC (simular apagados en pruebas)
    rtcSetEpoch((uint32_t)line.substring(7).toInt());
    Serial.printf("rtc=%u\n", rtcEpoch());
    Serial.println("DONE");
  } else if (line == "TIME") {
    Serial.printf("rtc=%u\n", rtcEpoch());
    Serial.println("DONE");
  } else if (line == "GAL") {
    galleryOpen = !galleryOpen;
    galleryDetail = 0;
    galleryDirty = true;
    if (!galleryOpen) galleryPmd.unload();
    Serial.println("DONE");
  } else if (line == "EGGS") {
    // simula 20 tiradas de huevo (no cambia el estado del juego)
    for (int i = 0; i < 20; i++) {
      int16_t d = pet.pickEggSpecies();
      Serial.printf("%d:%s(r%u) ", d, DEX_TBL[d].name, DEX_TBL[d].rarity);
    }
    Serial.println();
    Serial.println("DONE");
  } else if (line == "BAG") {
    for (uint8_t i = 0; i < bag.distinctCount(); i++) {
      ItemKey k = bag.keyAt(i);
      Serial.printf("%u:%s x%u\n", k, itemEntry(k).name, bag.count(k));
    }
    Serial.println("DONE");
  } else if (line.startsWith("GIVE ")) {
    // GIVE <key> [n]: stock the bag, so catching can be exercised without
    // grinding wild wins first.
    int key = 0, n = 1;
    if (sscanf(line.c_str() + 5, "%d %d", &key, &n) >= 1 &&
        itemValid((ItemKey)key)) {
      uint8_t got = bag.add((ItemKey)key, (uint8_t)(n > 0 ? n : 1));
      Serial.printf("%s x%u (+%u)\n", ITEM_TBL[key].name,
                    bag.count((ItemKey)key), got);
    } else {
      Serial.println("bad item");
    }
    Serial.println("DONE");
  } else if (line == "TMS") {
    // TMS: what the player owns, and today's TMs at the Mart
    Serial.printf("TMs owned %u/%u:", pet.tmOwnedCount(), (unsigned)TM_COUNT);
    for (uint16_t i = 0; i < TM_COUNT; i++)
      if (pet.hasTm(TM_MOVES[i])) Serial.printf(" %s", MOVE_TBL[TM_MOVES[i]].name);
    uint8_t today[MART_TM_PER_DAY];
    uint8_t k = martTmToday(pet, pet.today(), today);
    Serial.print("\nMart today:");
    for (uint8_t i = 0; i < k; i++) Serial.printf(" %s $%u", MOVE_TBL[today[i]].name, tmPrice(today[i]));
    Serial.println();
    Serial.println("DONE");
  } else if (line.startsWith("TM ")) {
    // TM <move index> | TM ALL: hand the player TMs, so teaching can be tried
    // without walking for them
    if (line == "TM ALL") {
      for (uint16_t i = 0; i < TM_COUNT; i++) pet.giveTm(TM_MOVES[i]);
    } else {
      int mv = atoi(line.c_str() + 3);
      bool isTm = false;
      for (uint16_t i = 0; i < TM_COUNT; i++) if (TM_MOVES[i] == mv) isTm = true;
      if (!isTm) Serial.println("not a TM move");
      else pet.giveTm((uint8_t)mv);
    }
    Serial.printf("TMs owned %u/%u\n", pet.tmOwnedCount(), (unsigned)TM_COUNT);
    Serial.println("DONE");
  } else if (line == "WILD" || line == "WILD HARD") {
    bool hard = (line == "WILD HARD");
    uint8_t rg = currentExploreRegion();
    uint16_t area = exploreAreaOf(rg);
    if (startWildBattle(rg, hard))
      Serial.printf("wild %s%s Lv.%u%s iv=%u/%u/%u/%u in %s\n", DEX_TBL[wildDex].name,
                    wildLegend >= 0 ? " (LEGENDARY)" : wildFixed >= 0 ? " (ONE-OFF)" : "", wildLvl, wildShiny ? " *SHINY*" : "",
                    wildIv[0], wildIv[1], wildIv[2], wildIv[3],
                    area == WILD_NO_AREA ? REGIONS[rg].name : wildAreaName(area));
    else
      Serial.println("no encounter (egg, ceremony, locked area, or no sprite pack)");
    Serial.println("DONE");
  } else if (line == "AREA" || line.startsWith("AREA ")) {
    // AREA lists the Explore region's areas with their gate and band; AREA <n>
    // picks the n-th, through the same rule the list's tap uses.
    uint8_t rg = currentExploreRegion(), n = wildAreaCount(rg);
    uint16_t first = wildAreaFirst(rg);
    int want = -1;
    if (line.length() > 5) sscanf(line.c_str() + 5, "%d", &want);
    if (!n) Serial.printf("%s has no areas yet (whole-region pool)\n", REGIONS[rg].name);
    if (want >= 0 && want < n) {
      uint16_t a = (uint16_t)(first + want);
      if (wildAreaUnlocked(a, pet)) exploreAreaPick[rg] = (uint16_t)(a + 1);
      else Serial.println("locked");
    }
    uint16_t cur = exploreAreaOf(rg);
    for (uint8_t i = 0; i < n; i++) {
      uint16_t a = (uint16_t)(first + i);
      int8_t wx = wildAreaWeather(a, pet);
      Serial.printf("%c%2u %-16s gate %-2u Lv.%u-%u%s%s%s%s%s%s\n", a == cur ? '>' : ' ', i,
                    wildAreaName(a), wildAreaGate(a), wildAreaLvMin(a), wildAreaLvMax(a),
                    wildAreaUnlocked(a, pet) ? "" : "  locked",
                    wildAreaLegendDue(a, pet) ? "  legendary due"
                    : wildAreaHasLegend(a, pet) ? "  legendary" : "",
                    wildAreaFixedDue(a, pet) ? "  one-off due" : "",
                    wildSwarmAt(a, pet) >= 0 ? "  swarm today" : "",
                    wx >= 0 ? "  today: " : "", wildWeatherName(wx));
    }
    Serial.println("DONE");
  } else if (line.startsWith("FOCUS ")) {
    // FOCUS <slot>: swap the creature on the main screen with a party slot,
    // which is the console half of the RAISE THIS ONE button.
    int s = -1;
    if (sscanf(line.c_str() + 6, "%d", &s) == 1 && s >= 0 && s < PARTY_SLOTS &&
        !party.slots[s].empty()) {
      focusSwap((uint8_t)s);
      Serial.printf("raising %s Lv.%u\n", DEX_TBL[pet.speciesId].name, pet.level());
    } else {
      Serial.println("empty or out of range");
    }
    Serial.println("DONE");
  } else if (line.startsWith("EGG ")) {
    // EGG <dex> [shiny]: hatch a chosen species right now. The legendary and
    // shiny IV guarantees only apply at hatch time, so this is the only way to
    // exercise them on hardware (SHINY below just toggles the flag afterwards).
    int dex = 0, sh = 0;
    int n = sscanf(line.c_str() + 4, "%d %d", &dex, &sh);
    if (n >= 1 && dex >= 1 && dex <= DEX_COUNT) {
      pet.dbgHatchAs(dex, sh != 0);
      Serial.printf("%s%s iv=%u/%u/%u/%u\n", DEX_TBL[dex].name,
                    pet.shiny ? " *SHINY*" : "", pet.ivAtk, pet.ivDef,
                    pet.ivSpe, pet.ivHp);
    }
    Serial.println("DONE");
  } else if (line.startsWith("BATTLE")) {
    // BATTLE <dex> [level] -- the only way in until the trainer roster exists
    int dex = 0, lvl = 0;
    int n = sscanf(line.c_str() + 6, "%d %d", &dex, &lvl);
    if (n >= 1 && dex >= 1 && dex <= DEX_COUNT) {
      startBattle(dex, lvl > 0 ? (uint8_t)lvl : pet.level());
      Serial.printf("battle vs %s Lv.%u\n", DEX_TBL[dex].name, btlFoe.level);
    } else {
      Serial.println("usage: BATTLE <dex> [level]");
    }
    Serial.println("DONE");
  } else if (line == "SHINY") {  // alterna shiny del actual (pruebas)
    pet.shiny = !pet.shiny;
    Serial.printf("shiny=%d\n", pet.shiny);
    Serial.println("DONE");
  } else if (line.startsWith("NICK ")) {
    pet.rename(line.substring(5).c_str());
    Serial.printf("nick=%s\n", pet.nick);
    Serial.println("DONE");
  } else if (line == "CAREDAY") {  // simula un dia nuevo cuidado (pruebas)
    pet.setClock(pet.lastSeenEpoch + 86400);
    pet.caress();
    Serial.printf("streak=%u bond=%u medals=0x%X\n", pet.streak, pet.bond, pet.medals);
    Serial.println("DONE");
  } else if (line == "BYE") {
    pet.startFarewell();
    Serial.println("DONE");
  } else if (line == "RUN") {
    pet.startRunaway();
    Serial.println("DONE");
  } else if (line == "BEEP") {
    sfxPlay(SFX_HATCH);  // prueba de audio
    Serial.println("DONE");
  } else if (line == "ABANDON") {
    pet.dbgRunawayReady();  // forces the runaway-ready state; it leaves by itself on the next minute (v4.14)
    Serial.println("DONE");
  } else if (line == "EXPORT") {
    // Prints the whole save as a block of IMPORT commands. Pasting that block
    // back is the restore -- there is no separate format to get wrong, and no
    // single 2000-character line for a terminal to mangle.
    // Streamed since v3.61: Bill's PC rides in the same backup and a full one
    // (~400 KB) does not fit in RAM. The byte count is known before the first
    // line, so the header still declares it -- the installer checks against it.
    // The backup reads flash, so write what the player has first (v3.85): a TM
    // or a medal not saved yet was missing from it, and the installer backs up
    // right before flashing. Never after a WIPE or IMPORT waiting to reboot.
    if (!saveInhibited) { ppFlush(); pet.saveNow(); }
    size_t n = saveExportStream(
        [](size_t total) {
          Serial.printf("# TamaPoke save, %u bytes. Paste this whole block back.\n", (unsigned)total);
        },
        [](const char *hex) { Serial.print("IMPORT "); Serial.println(hex); });
    if (!n) { Serial.println("EXPORT FAIL"); return; }
    Serial.println("IMPORT");        // the empty one commits
  } else if (line.startsWith("IMPORT")) {
    // IMPORT <hex>   append a chunk
    // IMPORT         commit what has been appended
    // Big enough for a full PC, so it lives in PSRAM and only once asked for.
    static uint8_t *in = nullptr;
    static size_t inN = 0;
    if (!in) in = (uint8_t *)ps_malloc(SAVE_IMPORT_MAX);
    if (!in) { Serial.println("IMPORT FULL"); return; }
    String hex = line.substring(6);
    hex.trim();
    if (hex.length()) {
      if (hex.length() & 1) { Serial.println("IMPORT ODD"); inN = 0; return; }
      for (size_t i = 0; i + 1 < (size_t)hex.length(); i += 2) {
        if (inN >= SAVE_IMPORT_MAX) { Serial.println("IMPORT FULL"); inN = 0; return; }
        auto nyb = [](char c) -> int {
          if (c >= '0' && c <= '9') return c - '0';
          if (c >= 'A' && c <= 'F') return c - 'A' + 10;
          if (c >= 'a' && c <= 'f') return c - 'a' + 10;
          return -1;
        };
        const char *hs = hex.c_str();
        int hi = nyb(hs[i]), lo = nyb(hs[i + 1]);
        if (hi < 0 || lo < 0) { Serial.println("IMPORT BAD"); inN = 0; return; }
        in[inN++] = (uint8_t)((hi << 4) | lo);
      }
      Serial.println("IMPORT MORE");
      return;                        // wait for the next chunk or commit
    }
    if (!inN) { Serial.println("IMPORT EMPTY"); return; }
    bool ok = saveImport(in, inN);
    Serial.println(ok ? "IMPORT OK" : "IMPORT REJECTED");
    inN = 0;
    if (ok) {
      // Same guard as WIPE, for the same reason: the restart runs the shutdown
      // handler, which flushes the creature still in RAM. Its checkpoint
      // generation is usually AHEAD of the backup's, so it won on the next boot
      // and the restore was silently undone. console_test reproduces it.
      saveInhibited = true;
      Serial.println("DONE");
      delay(100);
      ESP.restart();
    }
  } else if (line == "WIPE") {
    // Erases NVS and restarts into a new game (starter choice). A wipe that did
    // not happen must say so and leave the game running, not report DONE and
    // reboot into the save the player asked to be rid of.
    if (!pet.factoryReset()) {
      Serial.println("WIPE FAILED -- NVS would not clear; the save is untouched");
      return;
    }
    // Bill's PC is part of the save: a new game must not open on the old
    // collection. Its migration marker goes with it.
    if (pcAvailable() && !pcWipe()) Serial.println("WIPE: Bill's PC did not clear completely");
    // Set BEFORE the restart, because the restart runs the shutdown handler, and
    // that handler's whole job is to flush a pending save. Without this it would
    // write the creature that was just deleted straight back into the empty NVS.
    saveInhibited = true;
    Serial.println("DONE");
    delay(100);
    ESP.restart();
  } else if (line.startsWith("PARTY")) {
    // PARTY          list the party
    // PARTY <dex>    bank a level-50 specimen (fills slots up for testing)
    // PARTY CLEAR    empty it
    String arg = line.substring(5);
    arg.trim();
    if (arg == "CLEAR") {
      for (int i = 0; i < PARTY_SLOTS; i++) party.releaseAt(i);
    } else if (arg.length()) {
      int d = arg.toInt();
      if (d >= 1 && d <= DEX_COUNT) {
        PartyMon m;
        m.dex = d;
        m.level = 50;
        m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 20;
        m.trAtk = m.trDef = m.trSpe = 50;
        m.uid = pet.mintUid();
        Serial.println(party.add(m) ? "added" : "party full");
      }
    }
    Serial.printf("party %u/%u:", party.count(), PARTY_SLOTS);
    for (int i = 0; i < PARTY_SLOTS; i++) {
      const PartyMon &m = party.slots[i];
      if (m.empty()) Serial.print(" -");
      else Serial.printf(" %s%s(nv%u #%lu)", DEX_TBL[m.dex].name, m.shiny ? "*" : "", m.level,
                         (unsigned long)m.uid.serial);
    }
    Serial.println();
    Serial.println("DONE");
  } else if (line.startsWith("PC")) {
    // PC          what Bill's PC holds
    // PC <dex>    put a level-30 specimen in it (testing, and the golden backup)
    String arg = line.substring(2);
    arg.trim();
    if (arg.length()) {
      int d = arg.toInt();
      if (d >= 1 && d <= DEX_COUNT) {
        PartyMon m;
        m.dex = d;
        m.level = 30;
        m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 20;
        m.stateVersion = 1;
        m.ageMinutes = 29UL * MINUTES_PER_LEVEL;
        m.uid = pet.mintUid();
        int r = pcPut(m);
        Serial.println(r >= 0 ? "added" : r == PC_FULL ? "six already" : "PC unavailable");
      }
    }
    Serial.printf("pc %s: %u creatures, %u species\n", pcAvailable() ? "ok" : "UNAVAILABLE",
                  pcTotal(), pcSpeciesHeld());
    Serial.println("DONE");
  } else if (line == "REG") {
    Serial.printf("pokedex %u/%u:", pet.registeredCount(), DEX_COUNT);
    for (int i = 1; i <= DEX_COUNT; i++)
      if (pet.isRegistered(i)) Serial.printf(" %d", i);
    Serial.println();
    Serial.println("DONE");
  } else if (line == "HEALTH") {
    Serial.printf("up=%lus heap=%u min=%u sd=%d mon=%d\n",
                  (unsigned long)(millis() / 1000), ESP.getFreeHeap(),
                  ESP.getMinFreeHeap(), sdReady, pmd.loaded || mon.loaded);
    // PSRAM is where the sprites and the framebuffer live, so a memory problem
    // shows up here long before it shows up in the heap figure above.
    Serial.printf("psram=%u screen=%s btlspr=%d/%d\n", (unsigned)ESP.getFreePsram(),
                  SCREEN_NAME[uiCurrentScreen() % SCR_COUNT],
                  btlPmd[0].loaded ? 1 : 0, btlPmd[1].loaded ? 1 : 0);
    // The same two lines the periodic heartbeat prints. Typed on a board is when
    // you actually want them, and a console HEALTH that reported LESS than the
    // automatic one is § "A rule enforced in one path but not in its twin".
    Serial.printf("save=%s pending=%d\n", pet.saveHealthy() ? "ok" : "BROKEN",
                  pet.savePending() ? 1 : 0);
    nvsReport("health");
    Serial.println("DONE");
  } else if (line.startsWith("CODE ")) {       // developers: a secret code by name
    String nm = line.substring(5);
    nm.trim();
    int found = -1;
    for (int c = 0; c < CODE_COUNT; c++) if (nm == CODES[c].name) found = c;
    if (found < 0) Serial.println("CODE: unknown");
    else { codeApply((uint8_t)found); Serial.printf("CODE %s\n", CODES[found].name); }
  } else if (line == "STATS") {
    // A stable per-board label, for the web installer's backup history so two
    // devices' saves can be told apart. The efuse MAC is fixed in silicon and
    // needs no storage. It is NOT a secret and NOTHING is authorised by it --
    // which is why the installer keeps its history in the browser rather than
    // on a server keyed by this.
    Serial.printf("board=%012llX\n", ESP.getEfuseMac());
    // The live creature's identity and how many this save has minted.
    {
      char id[32];
      uidFormat(pet.uid, id, sizeof(id));
      Serial.printf("id=%s minted=%lu\n", id, (unsigned long)pet.uidSerial);
    }
    Serial.printf("spec=%d nv=%u com=%u fel=%u ene=%u lim=%u desc=%u sd=%d mon=%d bat=%d usb=%d rtc=%u\n",
                  pet.speciesId, pet.level(), pet.fullness, pet.joy, pet.energy,
                  pet.hygiene, pet.careMistakes, sdReady, mon.loaded,
                  batPercent(), usbPresent(), rtcEpoch());
    // weight is the raw meter; fit and kg are what the card shows for it
    Serial.printf("peso=%u fit=%u kg=%lu.%lu fue=%u def=%u vel=%u vit=%u baya=%d\n",
                  pet.weight, pet.fitness(), (unsigned long)(pet.weightHg() / 10),
                  (unsigned long)(pet.weightHg() % 10), pet.atkStat(), pet.defStat(), pet.speStat(),
                  pet.vitStat(), pet.berryKnown);
    Serial.printf("iv=%u/%u/%u/%u tr=%u/%u/%u topes=%u/%u/%u\n",
                  pet.ivAtk, pet.ivDef, pet.ivSpe, pet.ivHp,
                  pet.trAtk, pet.trDef, pet.trSpe,
                  pet.trMaxAtk(), pet.trMaxDef(), pet.trMaxSpe());
    Serial.printf("shiny=%d streak=%u/%u bond=%u medals=0x%X(%u) nick=%s\n",
                  pet.shiny, pet.streak, pet.bestStreak, pet.bond, pet.medals,
                  pet.totalMedals, pet.nick);
    Serial.println("DONE");
  }
}

// ---------- entrada tactil ----------

bool inPetZone(int16_t x, int16_t y) {
  return x > 110 && x < 356 && y > 95 && y < 310;
}

// el toque se resuelve al LEVANTAR el dedo para distinguir tap de deslizar
// Takes a reading as where the finger is, counting the step it made.
void touchAccept(int16_t x, int16_t y) {
  int ddx = x - tXl, ddy = y - tYl;
  if (ddx >= TOUCH_STEP_PX && tStepsR < 255) tStepsR++;
  if (ddx <= -TOUCH_STEP_PX && tStepsL < 255) tStepsL++;
  if (ddy >= TOUCH_STEP_PX && tStepsD < 255) tStepsD++;
  if (ddy <= -TOUCH_STEP_PX && tStepsU < 255) tStepsU++;
  tXl = x;
  tYl = y;
}

void handleTouch() {
  static uint32_t lastPoll = 0;
  if (millis() - lastPoll < 20) return;  // 50 Hz le sobra a un dedo
  lastPoll = millis();
  // solo tocamos el bus si el chip aviso por INT o si el dedo sigue abajo (hay
  // que detectar el levantamiento). Leer el CST9217 dormido se colgaba ~1s y
  // congelaba el loop entero; SensorLib no respeta el timeout de Wire.
  if (!gTouchIrq && !wasPressed) return;
  gTouchIrq = false;
  int16_t x, y;
  bool pressed = touch.getPoint(&x, &y, 1) > 0;

  // Surfing Pikachu: the board leans while a side is held (v3.67).
  if (exploreOpen && hallOpen && hallMode == HM_SURF) {
    surfHold(pressed, pressed && !wasPressed, x, y);
    wasPressed = pressed;
    return;
  }
  // Berry Catch: the basket follows the finger for as long as it is down; a
  // press in the top strip leaves, keeping what was caught (same as the bag).
  if (catchOpen) {
    if (pressed) {
      lastInteract = millis();
      if (!wasPressed && y < 72) leaveCatch();
      else catchTarget = x;
    }
    wasPressed = pressed;
    return;
  }

  // The hybrid games act on the touch-DOWN, so timing is the tap's own. The
  // top strip leaves, keeping what was earned. In Block! the top is also a
  // side to defend, so its strip is the thin band above where attacks start.
  if (miniGame) {
    if (pressed && !wasPressed) {
      lastInteract = millis();
      if (y < mgLeaveStripY()) leaveMini();
      else mgPress(x, y, millis());
    }
    wasPressed = pressed;
    return;
  }

  // saco de entrenamiento: cada toque cuenta al instante (aporrear rapido)
  if (sackOpen) {
    if (pressed && !wasPressed) {
      lastInteract = millis();
      if (y < 72) leaveSack();       // tocar arriba = salir, conservando lo ganado
      else sackTap();
    }
    wasPressed = pressed;
    return;
  }

  if (pressed && !wasPressed) {  // empieza el gesto
    tX0 = tXl = x;
    tY0 = tYl = y;
    tStart = millis();
    holdFired = false;
    tHeld = false;
    tStepsL = tStepsR = tStepsU = tStepsD = 0;
    tOnControl = uiOnControl(x, y);
    // A drag that STARTS on the rim is a scroll, not a swipe. Deciding it at
    // touch-down rather than on release is what keeps it unambiguous: the
    // finger never has to be told afterwards what it meant.
    rimActive = uiOnRim(x, y) && uiRimPages() > 1;
    rimA0 = uiRimAngle(x, y);
    rimR0 = uiRimRadius(x, y);
    rimSteps = 0;
    rimMoved = false;
    swallowGesture = (dimStage > 0) || screenOff;  // si estaba a oscuras, solo despierta
    if (screenOff) pet.setScreenOff(false);        // waking the screen wakes it
    screenOff = false;
    lastInteract = millis();
  } else if (pressed) {  // sigue apoyado
    if (tHeld) {                     // last poll's outlier: real, or noise?
      int32_t hx = x - tHeldX, hy = y - tHeldY, bx = x - tXl, by = y - tYl;
      if (hx * hx + hy * hy < bx * bx + by * by) touchAccept(tHeldX, tHeldY);
      tHeld = false;
    }
    bool took = true;
    if (abs(x - tXl) > TOUCH_JUMP_PX || abs(y - tYl) > TOUCH_JUMP_PX) {
      tHeld = true; tHeldX = x; tHeldY = y;
      took = false;
    } else {
      touchAccept(x, y);
    }
    // A drag that started on the rim but heads INTO the panel is a swipe, not
    // a scroll (v4.00). The whole ring is the rim, so a right-to-left swipe
    // begun near the right edge above or below the middle sweeps through the
    // angle a scroll would and paged the screen instead of moving a tile --
    // the Mart, which a finger reaches past its buttons from the right, was
    // the one players could not get past. A scroll runs ALONG the edge, so
    // its radius barely changes; once the finger has come RIM_LEAVE_PX in,
    // the pages it turned are put back and the gesture resolves as a swipe.
    if (took && rimActive && !swallowGesture && rimR0 - uiRimRadius(tXl, tYl) > RIM_LEAVE_PX) {
      while (rimSteps > 0) { onRim(-1); rimSteps--; }
      while (rimSteps < 0) { onRim(1); rimSteps++; }
      rimActive = false;
      rimMoved = false;
    }
    if (took && rimActive && !swallowGesture) {
      float d = uiRimAngle(tXl, tYl) - rimA0;
      while (d > 180.0f) d -= 360.0f;
      while (d < -180.0f) d += 360.0f;
      if (d > 6.0f || d < -6.0f) rimMoved = true;
      int want = (int)(d / RIM_STEP);
      while (rimSteps < want) { onRim(1); rimSteps++; }
      while (rimSteps > want) { onRim(-1); rimSteps--; }
    }
    // pulsacion larga sin moverse sobre el bicho -> dialogo de soltar
    //
    // Gated on the MAIN screen, not on a hand-maintained list of screens to
    // exclude. That list had gallery/card/keyboard/clock on it and nothing
    // else, so the hold still fired on the party, box, gym, battle, player and
    // menu screens -- every one of which draws something inside inPetZone.
    // On the party screen it was genuinely dangerous: the grid overlaps the
    // zone, so holding a party slot opened "release the live pet?", and that
    // dialog's YES box sits on top of party slot 4. Hold a slot, tap where you
    // think a creature is, lose the creature you are actually raising.
    // One question with one answer, so a new screen cannot be forgotten.
    if (!holdFired && !swallowGesture && uiCurrentScreen() == SCR_MAIN && millis() - tStart > 3000 &&
        abs(tXl - tX0) < 30 && abs(tYl - tY0) < 30 && inPetZone(tX0, tY0) &&
        !pet.isEgg() && !confirmUntil && !pet.ceremony) {
      confirmUntil = millis() + 10000;
      holdFired = true;
    }
  } else if (wasPressed) {  // levanta el dedo: resolver gesto
    lastInteract = millis();
    // A reading still held at lift-off was never confirmed by a next one. Off
    // a control it is kept, exactly as every reading always was -- polls slow
    // down while the panel draws, and the end of a quick swipe can arrive as
    // one far sample. ON a control it is kept only if the finger was already
    // travelling that way; otherwise it is the stray, and the gesture ends
    // where the finger really was.
    if (tHeld) {
      int32_t ax = tXl - tX0, ay = tYl - tY0, hx = tHeldX - tXl, hy = tHeldY - tYl;
      bool travelling = ax * ax + ay * ay >= (int32_t)TOUCH_MOVING_PX * TOUCH_MOVING_PX &&
                        ax * hx + ay * hy > 0;
      if (!tOnControl || travelling) touchAccept(tHeldX, tHeldY);
      tHeld = false;
    }
    int dx = tXl - tX0, dy = tYl - tY0;
    uint32_t dt = millis() - tStart;
    if (rimMoved) { rimActive = false; wasPressed = pressed; return; }   // it was a scroll
    if (!holdFired && !swallowGesture) {
      // Off a control, distance alone decides, as it always has. ON one, a
      // swipe must also have moved its own way for TOUCH_SWIPE_STEPS polls, and
      // whatever falls short is a tap on that control rather than nothing.
      bool hOk = !tOnControl || (dx > 0 ? tStepsR : tStepsL) >= TOUCH_SWIPE_STEPS;
      bool vOk = !tOnControl || (dy > 0 ? tStepsD : tStepsU) >= TOUCH_SWIPE_STEPS;
      if (abs(dx) > 80 && abs(dy) < 70 && dt < 800 && hOk) onSwipe(dx > 0 ? 1 : -1);
      else if (abs(dy) > 80 && abs(dx) < 70 && dt < 800 && vOk) onSwipeV(dy > 0 ? 1 : -1);
      else if (dt < 1500 && (tOnControl || (abs(dx) < 40 && abs(dy) < 40))) onTap(tX0, tY0);
    }
    rimActive = false;
  }
  wasPressed = pressed;
}

// deslizar vertical: DOWN is back, UP is deeper.
//
// One meaning per direction, on every screen. It used to be a per-screen
// grab-bag -- vertical closed some screens, changed region on others, and on
// the main screen down opened the player card while up opened the creature's.
// The player card is a tile now, so down is free to mean the one thing a round
// UI most needs and never had: a back gesture that works everywhere.

void openClock();  // prototipo

void onSwipeV(int dir) {
  if (pet.awaitingStarter()) return;  // bloqueado durante la eleccion de inicial
  if (blackoutOpen) { blackoutDismiss(); return; }
  if (menuOpen) { menuOpen = false; return; }   // any swipe closes the menu
  if (battleOpen || (!tradeOpen && partyTrimDue())) return;   // no swiping out of a fight or the trim
  const bool back = dir > 0;
  if (codesOpen) { if (back) codesOpen = false; return; }
  if (jumpOpen) { if (back) jumpOpen = false; return; }
  if (tradeOpen) {          // down backs out one level; a pending trade cannot be left
    if (!back) return;
    uint8_t l = tradeLayer();
    if (l == TL_SHEET) tradeSheetOpen = false;   // the card: back to where it was picked
    else if (l == TL_JUMP) jumpOpen = false;
    else if (l == TL_PC) pcBack();               // the PC's own levels, then the picker
    else if (tradePicking) tradePicking = false;
    else if (tradeAsk) tradeAsk = 0;
    else tradeLeave();
    return;
  }

  // Modals and sheets: down backs out, up has nowhere deeper to go.
  if (pickOpen)     { if (back) pickOpen = false; return; }
  if (lanOpen)      { if (back) { lanLeave(); lanOpen = false; } return; }
  if (trainOpen)    { if (back) trainOpen = false; return; }
  if (bagOpen)      { if (back) bagOpen = false; return; }
  if (movePickOpen) { if (back) movePickOpen = false; return; }
  if (pcOpen && partyOpen) { if (back) pcBack(); return; }
  if (boxOpen)      { if (back) { boxOpen = false; boxSel = 0; } return; }
  // Either minigame exits on a swipe, keeping what was earned. A swipe cannot
  // be confused with a ball hit -- the gesture resolver separates them -- which
  // the header tap no longer could once the ball became hittable up there.
  if (gameOpen) { leaveGame(); return; }
  if (sackOpen) { leaveSack(); return; }
  if (catchOpen) { leaveCatch(); return; }
  if (miniGame) { leaveMini(); return; }
  if (spdOpen)  { leaveSpeed(); return; }
  if (kbOpen || pet.ceremony) return;
  if (clockOpen) { if (back) clockOpen = false; return; }

  if (exploreOpen) {
    if (hallOpen) { if (back) hallBack(); return; }                  // a level up in the hall
    if (areaListOpen) { if (back) areaListOpen = false; return; }   // back to Explore
    if (back) uiTileGo(TILE_PET);
    return;
  }
  if (martOpen) {
    if (martConfirmItem || martConfirmTm) { if (back) { martConfirmItem = ITEM_NONE; martConfirmTm = 0; martConfirmSell = false; } return; }
    if (back) uiTileGo(TILE_PET);
    return;
  }

  // The two multi-region tiles are two levels deep: chooser, then ladder/grid.
  // DOWN walks back out of them one step at a time; UP keeps the region
  // shortcut, which is now a convenience rather than the only way in.
  if (bhallOpen) { if (back) { bhallOpen = false; bhallQuitArmed = false; } return; }
  if (zoneOpen) { if (back) zoneBack(); return; }
  if (plazaOpen) { if (back) uiTileGo(TILE_PET); return; }
  if (leagueOpen) { if (back) leagueLeave(); return; }   // down: the gym list; the run goes on
  if (gymOpen) {
    if (gymPick) { if (back) uiTileGo(TILE_PET); return; }
    if (back) { gymPick = true; rpickPage = 0; sfxPlay(SFX_TAP); return; }
    gymRegion = (uint8_t)((gymRegion + 1) % GYM_REGIONS);
    gymPage = 0;
    sfxPlay(SFX_TAP);
    return;
  }
  if (galleryOpen) {
    if (galleryDetail) {
      if (back) galleryBack();
      return;
    }
    if (galleryPick) { if (back) uiTileGo(TILE_PET); return; }
    if (back) { galleryBack(); return; }
    galleryRegion = (uint8_t)((galleryRegion + 1) % GAL_REGIONS);
    galleryPage = 0;
    galleryDirty = true;
    sfxPlay(SFX_TAP);
    return;
  }
  if (playerOpen) {
    if (avatarPickOpen) { if (back) avatarPickOpen = false; return; }   // back to the card
    if (back) uiTileGo(TILE_PET);
    return;
  }
  if (partyOpen) {
    if (partyDetail) { if (back) partyDetail = 0; return; }
    if (back) {
      if (partyPick) { partyPick = false; pet.clearEnded(); }
      uiTileGo(TILE_PET);
    }
    return;
  }
  if (cardOpen) { if (back) cardOpen = false; return; }

  // The pet tile itself. UP is its detail sheet; DOWN is already home.
  if (!back && !pet.isEgg() && !confirmUntil && !feedMenuUntil) {
    cardOpen = true;
    cardPage = 0;
  }
}

// party screen: pick a slot (when a newcomer is waiting) or just leave
// A banked creature's sheet: its moves above all, since typing alone does not
// tell you whether that Lapras still has ICE BEAM -- and in hard mode that is
// what decides the fight.
// The detail sheet, shared by the party and the box so the two cannot drift.
// `fromBox` picks which action the LEFT button offers; the right one is always
// RELEASE, which is irreversible and therefore always asks first.
// A creature a cheat changed says so on its sheet and its card (v3.60).
// And one that cleared the Battle Hall says that too, in gold, under it (v4.07).
static void drawCreatureMark(bool cheated, int y, bool hall = false) {
  gfx->setTextSize(1);
  if (cheated) {
    const char *t = T(S_CHEATED);
    gfx->setTextColor(UI_BAR_BAD);
    gfx->setCursor(CX - (int)strlen(t) * 3, y);
    gfx->print(t);
    y += 12;
  }
  if (hall) {
    const char *t = T(S_HALL_MARK);
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setCursor(CX - (int)strlen(t) * 3, y);
    gfx->print(t);
  }
}

// The gender symbol (v3.80), drawn: the font has no glyph for it (non-ASCII is
// banned). Blue mars, red venus, as in the games; centred on (cx, cy), r the
// ring's radius. Nothing for GENDER_NONE.
void drawGenderIcon(int cx, int cy, uint8_t g, int r) {
  if (g == GENDER_MALE) {
    const uint16_t c = 0x339C;   // (0x30, 0x70, 0xe0)
    gfx->drawCircle(cx - 1, cy + 1, r, c);
    gfx->drawCircle(cx - 1, cy + 1, r - 1, c);
    int ax = cx - 1 + r * 7 / 10, ay = cy + 1 - r * 7 / 10;   // the arrow, up and right
    gfx->drawLine(ax, ay, ax + r, ay - r, c);
    gfx->drawLine(ax + 1, ay, ax + r + 1, ay - r, c);
    gfx->drawFastHLine(ax + r - r / 2, ay - r, r / 2 + 2, c);
    gfx->drawFastVLine(ax + r + 1, ay - r, r / 2 + 1, c);
  } else if (g == GENDER_FEMALE) {
    const uint16_t c = 0xE20A;   // (0xe0, 0x40, 0x50)
    gfx->drawCircle(cx, cy - r / 2, r, c);
    gfx->drawCircle(cx, cy - r / 2, r - 1, c);
    gfx->fillRect(cx - 1, cy + r / 2, 2, r, c);                // the cross, below
    gfx->fillRect(cx - r / 2, cy + r, r, 2, c);
  }
}

void renderMonSheet(const PartyMon &m, bool fromBox, bool forTrade) {
  const DexEntry &d = DEX_TBL[m.dex];
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char head[36];
  snprintf(head, sizeof(head), "%s%s Lv.%u", m.shiny ? "*" : "",
           m.nick[0] ? m.nick : d.name, (unsigned)m.level);
  gfx->setTextColor(d.accent);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(head) * 6, 40);
  gfx->print(head);
  drawGenderIcon(CX + (int)strlen(head) * 6 + 10, 47, creatureGender(m.dex, m.uid), 5);
  char ty[24];
  if (d.type2 == T_NONE) snprintf(ty, sizeof(ty), "%s", typeName(d.type1));
  else snprintf(ty, sizeof(ty), "%s/%s", typeName(d.type1), typeName(d.type2));
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(ty) * 3, 64);
  gfx->print(ty);
  drawCreatureMark(m.flags & PMON_CHEATED, 28, m.flags & PMON_HALL);   // above the name: the moves start at 78

  for (int i = 0; i < MOVE_SLOTS; i++) {
    drawMoveRow(78 + i * 52, m.moves[i], false, m.dex);
    drawMovePp(78 + i * 52, m.uid, i, m.moves[i], m.reserved[1]);
  }

  char st[40];
  snprintf(st, sizeof(st), "ATK %u  DEF %u  SPD %u  HP %u",
           party.atkOf(m), party.defOf(m), party.speOf(m), party.vitOf(m));
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(st) * 3, 300);
  gfx->print(st);

  if (forTrade) {   // the trade card (v4.12): TRADE, or BACK without offering it
    const char *lb[2] = { T(S_TRADE_BTN), T(S_BACK) };
    for (int k = 0; k < 2; k++) {
      int bx = k ? TRSH_BACK_X : TRSH_TRADE_X;
      gfx->fillRoundRect(bx, PDET_BTN_Y, TRSH_W, PDET_BTN_H, 10, k ? UI_TRACK : UI_BAR_OK);
      gfx->drawRoundRect(bx, PDET_BTN_Y, TRSH_W, PDET_BTN_H, 10, UI_INK);
      gfx->setTextColor(k ? UI_INK : UI_BG_DAY);
      gfx->setTextSize(2);
      gfx->setCursor(bx + TRSH_W / 2 - (int)strlen(lb[k]) * 6, PDET_BTN_Y + PDET_BTN_H / 2 - 8);
      gfx->print(lb[k]);
    }
    gfx->flush();
    return;
  }

  // Which creature you are RAISING is now a choice you can make at any time.
  // It is a true exchange -- the one on the main screen takes the slot this one
  // vacates -- so unlike the old frozen BRING BACK it needs no free slot and no
  // "only while an egg waits" rule. Both keep their full care state, so nothing
  // is reset by swapping and swapping back.
  //
  // A box creature still goes to the party first: one rule per screen, and the
  // swap is then offered from the party sheet like any other member.
  bool leftOk = fromBox ? (party.firstFree() >= 0)
                        : (pet.ceremony == CER_NONE && !pet.awaitingStarter());
  const char *leftLbl = fromBox ? T(S_BOX_TAKE) : T(S_FOCUS);
  gfx->fillRoundRect(PDET_L_X, PDET_BTN_Y, PDET_L_W, PDET_BTN_H, 10,
                     leftOk ? UI_BAR_OK : UI_TRACK);
  gfx->drawRoundRect(PDET_L_X, PDET_BTN_Y, PDET_L_W, PDET_BTN_H, 10, UI_INK);
  gfx->setTextColor(leftOk ? UI_BG_DAY : 0x8410);
  gfx->setTextSize(2);
  gfx->setCursor(PDET_L_X + PDET_L_W / 2 - (int)strlen(leftLbl) * 6,
                 PDET_BTN_Y + PDET_BTN_H / 2 - 8);
  gfx->print(leftLbl);

  if (!fromBox) {                            // TO PC
    bool pcOk = !tradeLocked(m);
    gfx->fillRoundRect(PDET_P_X, PDET_BTN_Y, PDET_P_W, PDET_BTN_H, 10, pcOk ? UI_WHITE : UI_TRACK);
    gfx->drawRoundRect(PDET_P_X, PDET_BTN_Y, PDET_P_W, PDET_BTN_H, 10, UI_INK);
    gfx->setTextColor(pcOk ? UI_INK : 0x8410);
    gfx->setTextSize(1);
    gfx->setCursor(PDET_P_X + PDET_P_W / 2 - (int)strlen(T(S_TO_PC)) * 3, PDET_BTN_Y + PDET_BTN_H / 2 - 4);
    gfx->print(T(S_TO_PC));
  }
  gfx->fillRoundRect(PDET_R_X, PDET_BTN_Y, PDET_R_W, PDET_BTN_H, 10, UI_BAR_BAD);
  gfx->drawRoundRect(PDET_R_X, PDET_BTN_Y, PDET_R_W, PDET_BTN_H, 10, UI_INK);
  gfx->setTextColor(UI_WHITE);
  gfx->setTextSize(1);
  gfx->setCursor(PDET_R_X + PDET_R_W / 2 - (int)strlen(T(S_RELEASE_BTN)) * 3,
                 PDET_BTN_Y + PDET_BTN_H / 2 - 4);
  gfx->print(T(S_RELEASE_BTN));

  if (!leftOk) {
    const char *why = fromBox ? T(S_PARTY_FULL) : T(S_FOCUS_NOW);
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(why) * 3, PDET_BTN_Y - 14);
    gfx->print(why);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 404);
  gfx->print(T(S_BACK));

  // Asked before it happens, because nothing gets this creature back: it is not
  // a farewell, it does not join anything, and there is no undo.
  if (releaseConfirm) {
    char q[40];
    snprintf(q, sizeof(q), T(S_RELEASE_FMT), m.nick[0] ? m.nick : d.name);
    drawConfirmPanel(q, T(S_RELEASE_GONE), nullptr, UI_BAR_BAD,
                     T(S_YES), UI_BAR_BAD, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
  }
  gfx->flush();
}

void renderPartyDetail() {
  // An empty slot means the creature was just let go. Fall through to the grid
  // rather than returning: a bare return draws nothing AND never flushes, which
  // leaves the previous frame frozen on the panel -- the exact failure
  // flush_test exists to catch, and invisible to any screenshot.
  if (party.slots[partyDetail - 1].empty()) {
    partyDetail = 0;
    releaseConfirm = false;
    renderParty();
    return;
  }
  renderMonSheet(party.slots[partyDetail - 1], false, false);
}

void renderBoxDetail() {
  PartyMon m;
  if (!boxViewAt(boxDetail - 1, m)) {
    boxDetail = 0;
    releaseConfirm = false;
    renderBox();
    return;
  }
  renderMonSheet(m, true, false);
}

// The two buttons' hit areas, so a test can prove they do not overlap without
// copying the geometry -- a test that restates the numbers drifts from them.
// Every primary button's height, so a test can hold them all to UI_TAP_MIN
// instead of waiting for somebody to report the next one by hand.
void uiButtonHeights(int *out, int max, int *n) {
  // What a control is worth is what you can HIT, not what it draws: the home
  // icons are a 72 px graphic inside a 94 px disc.
  const int h[] = { PSLOT_HUB_R * 2, PSLOT_R * 2, PARTYCLOSE_H, PLAZA_H,
                    BTL_CELL_H + BTL_HIT_PAD * 2,
                    EXPLORE_BTN_H + EXPLORE_BTN_PAD * 2, BTN_HIT * 2 };
  int c = (int)(sizeof(h) / sizeof(h[0]));
  if (c > max) c = max;
  for (int i = 0; i < c; i++) out[i] = h[i];
  if (n) *n = c;
}

// The gym list's difficulty pill against its first leader row. Enlarging the
// pill to a real tap target once pushed it straight over that row -- the third
// overlap of this kind, after BOX/CLOSE and the battle grid against BACK.
// Which home icon is the only one live while the pet sleeps, and where it is.
// Exposed so a test can prove it is the LIGHT: removing an icon once shifted
// every index and quietly made the BATH button the wake-up button.
// Asleep, the LIGHT is the only live icon -- it is what wakes the pet. Both the
// draw path and the tap path ask THIS, so a greyed button can never still be
// tappable and the greying can never point at the wrong icon.
// Asleep, everything but the light is off; during a League run (v3.94) the
// light cannot put the creature to bed (no rest in the League), only wake it.
bool uiButtonDisabled(int i) {
  if (i == BTN_LIGHT) return !pet.sleeping && leagueActive();
  // Asleep, care waits, every sleep alike (owner, v4.16): waking it is a
  // deliberate choice, the light, then the action. v4.13 let the care buttons
  // wake a creature sleeping in at dawn, so they were live from 06:00 to 08:00
  // and greyed at every other sleep. Petting at dawn still wakes it.
  return pet.sleeping;
}

int uiSleepButton(int *cx, int *cy) {
  if (cx) *cx = buttons[BTN_LIGHT].cx;
  if (cy) *cy = buttons[BTN_LIGHT].cy;
  return BTN_LIGHT;
}

void uiButtonAt(int i, int *cx, int *cy, int *half) {
  if (i < 0 || i >= BTN_COUNT) return;
  if (cx) *cx = buttons[i].cx;
  if (cy) *cy = buttons[i].cy;
  if (half) *half = BTN_HALF;
}

void gymHeaderRects(int *pillTop, int *pillBot, int *rowTop) {
  if (pillTop) *pillTop = GYMDIF_Y;
  if (pillBot) *pillBot = GYMDIF_Y + GYMDIF_H;
  if (rowTop) *rowTop = GYM_ROW_Y(0);
}

void partyButtonRects(int *boxTop, int *boxBot, int *closeTop, int *closeBot) {
  if (boxTop) *boxTop = PSLOT_CY - PSLOT_HUB_R;
  if (boxBot) *boxBot = PSLOT_CY + PSLOT_HUB_R;
  if (closeTop) *closeTop = PARTYCLOSE_Y;
  if (closeBot) *closeBot = PARTYCLOSE_Y + PARTYCLOSE_H;
}

// Which of the detail sheet's two buttons a tap landed on. One answer for the
// party and the box, off the same PDET_* constants the sheet is DRAWN with, so
// the graphic and the hit area cannot drift apart.
bool monSheetBtn(int16_t x, int16_t y, bool left) {
  if (y < PDET_BTN_Y || y > PDET_BTN_Y + PDET_BTN_H) return false;
  int x0 = left ? PDET_L_X : PDET_R_X;
  int w = left ? PDET_L_W : PDET_R_W;
  return x >= x0 && x <= x0 + w;
}
// TO PC, the party sheet's third button (v3.96). The PC's own sheet has none.
bool monSheetPcBtn(int16_t x, int16_t y) {
  if (y < PDET_BTN_Y || y > PDET_BTN_Y + PDET_BTN_H) return false;
  return x >= PDET_P_X && x <= PDET_P_X + PDET_P_W;
}

// YES / NO on the release confirm. Returns true when the tap was consumed. The
// caller swallows everything else while it is up: a modal that leaks a miss
// through to what is drawn underneath is precisely how an irreversible action
// gets triggered by a fumbled tap, which is the shape CLAUDE.md section 4 keeps
// warning about.
bool monSheetConfirmTap(int16_t x, int16_t y, bool fromBox) {
  int c1t, c1b, c2t, c2b;
  uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
  if (x < CONFIRM_BTN_X || x > CONFIRM_BTN_X + CONFIRM_BTN_W) return false;
  if (y >= c1t && y <= c1b) {            // YES -- and it does not come back
    // Promised to a trade: never released out from under it.
    PartyMon gone;
    if (fromBox) boxViewAt(boxDetail - 1, gone); else gone = party.slots[partyDetail - 1];
    if (tradeLocked(gone)) { releaseConfirm = false; sfxPlay(SFX_DENY); return true; }
    if (fromBox) { boxViewRelease(boxDetail - 1); boxDetail = 0; }
    else { party.releaseAt(partyDetail - 1); partyDetail = 0; }
    // A half-finished swap named a slot that may now be empty, so disarm both
    // sides rather than leaving one pointing at a creature that is gone.
    boxSwapFrom = 0;
    boxSel = 0;
    releaseConfirm = false;
    sfxPlay(SFX_BYE);
    return true;
  }
  if (y >= c2t && y <= c2b) {            // NO
    releaseConfirm = false;
    sfxPlay(SFX_TAP);
    return true;
  }
  return false;
}

// The six party/box slots on a RING rather than a 2x3 grid; the geometry is
// declared with the other party layout constants above.
// ringSlotPos/ringSlotAt are the RAW ring, position 0-5: the old box's pages,
// a species' six in Bill's PC, and the overfull party's chooser use it as is.
void ringSlotPos(int r, int *cx, int *cy) {
  float a = (-120.0f + 60.0f * (float)r) * 0.01745329f;   // clockwise from top-left
  if (cx) *cx = CX + (int)(cosf(a) * PSLOT_RING);
  if (cy) *cy = PSLOT_CY + (int)(sinf(a) * PSLOT_RING);
}

// Which ring position a tap landed in, or -1. The draw path and every tap path
// ask this one function; the grid it replaced had its rectangle written out in
// three places, which is how the party screen's controls drifted apart before.
int ringSlotAt(int16_t x, int16_t y) {
  for (int r = 0; r < 6; r++) {
    int sx, sy;
    ringSlotPos(r, &sx, &sy);
    int dx = x - sx, dy = y - sy;
    if (dx * dx + dy * dy <= PSLOT_R * PSLOT_R) return r;
  }
  return -1;
}

// THE party ring (v4.15): position 0 is the creature being raised, positions
// 1-5 the banked party.slots[0..PARTY_BANKED-1]. partySlotPos/partySlotAt
// speak in PARTY INDICES, so every caller that stores into party.slots[i]
// keeps doing so; the live pet's position has its own pair.
void partySlotPos(int i, int *cx, int *cy) { ringSlotPos(i + 1, cx, cy); }
int partySlotAt(int16_t x, int16_t y) {
  int r = ringSlotAt(x, y);
  return (r >= 1 && r <= PARTY_BANKED) ? r - 1 : -1;
}
void partyPetSlotPos(int *cx, int *cy) { ringSlotPos(0, cx, cy); }
bool partyPetSlotAt(int16_t x, int16_t y) { return ringSlotAt(x, y) == 0; }

bool partyHubAt(int16_t x, int16_t y) {
  int dx = x - CX, dy = y - PSLOT_CY;
  return dx * dx + dy * dy <= PSLOT_HUB_R * PSLOT_HUB_R;
}

// Exposed so hit_test can hold every control to the finger floor without
// keeping its own copy of the number it is enforcing.
int uiTapFinger() { return UI_TAP_FINGER; }

// The home icons' TAP radius, which is larger than the graphic they draw.
int uiButtonHitR() { return BTN_HIT; }

void partyTap(int16_t x, int16_t y) {
  if (cordPick) { cordPickTap(x, y); return; }
  if (vitPick) { vitPickTap(x, y); return; }
  if (pcOpen) { pcTap(x, y); return; }
  if (boxOpen) { boxTap(x, y); return; }
  // The SHEET IS CHECKED FIRST, and that is not cosmetic ordering. It covers the
  // whole screen, and its RELEASE button (x240..370, y336..384) lands inside the
  // BOX button's hit area (x138..328, y312..372) below -- so with BOX tested
  // first, tapping RELEASE opened the box instead. Nothing behind a full-screen
  // sheet may answer a tap.
  if (partyDetail) {
    // The confirm is modal: while it is up nothing else on the sheet responds,
    // or a miss on YES would fall through to the move rows underneath it.
    if (releaseConfirm) { monSheetConfirmTap(x, y, false); return; }
    if (monSheetBtn(x, y, true)) {           // RAISE THIS ONE
      if (pet.ceremony != CER_NONE || pet.awaitingStarter()) { sfxPlay(SFX_DENY); return; }
      focusSwap((uint8_t)(partyDetail - 1));
      partyDetail = 0;
      boxSwapFrom = 0;
      partyOpen = false;
      sfxPlay(SFX_HATCH);
      return;
    }
    if (monSheetPcBtn(x, y)) {               // TO PC (v3.96)
      bool ok = pcDeposit((uint8_t)(partyDetail - 1));
      sfxPlay(ok ? SFX_MEDAL : SFX_DENY);
      if (ok) partyDetail = 0;
      return;
    }
    if (monSheetBtn(x, y, false)) {          // RELEASE -- ask first, always
      releaseConfirm = true;
      sfxPlay(SFX_TAP);
      return;
    }
    for (int i = 0; i < MOVE_SLOTS; i++) {   // tap a move to change it
      int ry = 78 + i * 52;
      if (x < 70 || x > 396 || y < ry || y > ry + 50) continue;
      movePickParty = partyDetail;
      movePickSlot = i;
      movePickPage = 0;
      movePickOpen = true;
      sfxPlay(SFX_TAP);
      return;
    }
    partyDetail = 0;
    releaseConfirm = false;
    sfxPlay(SFX_TAP);
    return;
  }
  if (partyHubAt(x, y) && (!partyPick || pcSeventhDue())) {
    if (partyPick) { pcOpenSeventh(); sfxPlay(SFX_TAP); return; }   // make room in the PC
    // The hub only ever OPENS the PC (v3.96). It used to deposit whichever
    // slot was armed -- and looking at a creature armed it, so a look and then
    // the hub put that creature in the PC unasked. TO PC on the sheet does it.
    boxSwapFrom = 0;
    // With the PC unavailable the hub is the old box again, so what it holds
    // (and the room a farewell can use) is never out of reach.
    if (!pcAvailable()) { boxOpen = true; boxPage = 0; boxDetail = 0; }
    else pcOpenFresh();
    sfxPlay(SFX_TAP);
    return;
  }
  // exit button, and the top band, both always work
  if ((y >= PARTYCLOSE_Y && y <= PARTYCLOSE_Y + PARTYCLOSE_H &&
       x >= PARTYCLOSE_X && x <= PARTYCLOSE_X + PARTYCLOSE_W) || y < 34) {
    if (partyPick) {                 // declined the swap: the pet is let go
      partyPick = false;
      pet.clearEnded();
    }
    partyOpen = false;
    sfxPlay(SFX_TAP);
    return;
  }
  if (partyPetSlotAt(x, y)) {        // the creature being raised (v4.15)
    // It cannot be swapped with the PC, take a newcomer's place, or step out
    // for a withdrawal; a look opens its card, as swiping up on it does.
    if (partyPick || boxSel || pet.isEgg() || pet.ceremony != CER_NONE) { sfxPlay(SFX_DENY); return; }
    uiTileGo(TILE_PET);
    cardOpen = true;
    cardPage = 0;
    sfxPlay(SFX_TAP);
    return;
  }
  for (int i = 0; i < PARTY_BANKED; i++) {
    if (partySlotAt(x, y) != i) continue;
    if (boxSel) {                    // a box creature is waiting for a slot
      boxViewSwap((uint8_t)i, boxSel - 1);
      boxSel = 0;
      sfxPlay(SFX_MEDAL);
      return;
    }
    if (!partyPick) {                // a look moves nothing (v3.96)
      if (party.slots[i].empty()) return;
      partyDetail = i + 1;
      sfxPlay(SFX_TAP);
      return;
    }
    if (tradeLocked(party.slots[i])) { sfxPlay(SFX_DENY); return; }   // promised to a trade
    party.replaceAt(i, pet.endedMon);
    snprintf(partyBannerName, sizeof(partyBannerName), "%s",
             pet.endedMon.nick[0] ? pet.endedMon.nick : DEX_TBL[pet.endedMon.dex].name);
    partyBannerUntil = millis() + 3500;
    pet.clearEnded();
    partyPick = false;
    partyOpen = false;
    sfxPlay(SFX_MEDAL);
    return;
  }
}

// deslizar: dir +1 = hacia la derecha
//
// HORIZONTAL IS THE TILE AXIS, and nothing else. Every screen used to keep its
// own opinion in here -- some paged, some closed, and several paged and THEN
// closed off the end, which is one gesture meaning two things and is exactly
// how the same paging bug shipped four times. Paging moved to the rim
// (onRim), which is what frees this axis to mean one thing.
void onSwipe(int dir) {
  // First boot has no axis yet -- nothing but the region chooser exists -- so
  // horizontal still pages it there. The rim is not a gesture anyone has been
  // taught on the first screen they ever see.
  if (pet.awaitingStarter()) { rpickSwipe(dir); return; }
  if (menuOpen) { menuOpen = false; return; }   // any swipe closes the menu
  if (blackoutOpen) { blackoutDismiss(); return; }
  if (battleOpen || tradeOpen || partyTrimDue()) return;   // no swiping out of a fight, a trade or the trim
  if (codesOpen) { codesOpen = false; return; }
  if (jumpOpen) { jumpOpen = false; return; }

  int t = uiTileIndex();
  if (t >= 0) {
    // A sheet drawn on top of a tile closes first; the axis is underneath it.
    if (galleryDetail) { galleryDetail = 0; galleryPmd.unload(); galleryDirty = true; return; }
    if (partyDetail) { partyDetail = 0; return; }
    if (partyPick) { partyPick = false; pet.clearEnded(); }
    if (pet.ceremony || confirmUntil || martConfirmItem || martConfirmTm) return;
    int n = t - dir;   // the content follows the finger
    // IT BUMPS. This is the whole point of the axis: a horizontal swipe can no
    // longer close anything, so it cannot be confused with paging.
    if (n < 0 || n >= TILE_COUNT) { sfxPlay(SFX_DENY); return; }
    uiTileGo(n);
    return;
  }

  // Off the axis are modals -- pickers, sheets, minigames. None of them page
  // any more, so here horizontal simply backs out.
  if (avatarPickOpen) { avatarPickOpen = false; return; }
  if (bhallOpen) { bhallOpen = false; bhallQuitArmed = false; return; }
  if (zoneOpen) { zoneBack(); return; }
  if (hallOpen) { hallBack(); return; }
  if (areaListOpen) { areaListOpen = false; return; }
  if (pickOpen) { pickOpen = false; return; }
  if (trainOpen) { trainOpen = false; return; }
  if (bagOpen) { bagOpen = false; return; }
  if (movePickOpen) { movePickOpen = false; return; }
  if (pcOpen && partyOpen) { pcBack(); return; }
  if (boxOpen) { boxOpen = false; boxSel = 0; return; }
  if (gameOpen) { leaveGame(); return; }   // swipe out, keeping what you earned
  if (spdOpen) { leaveSpeed(); return; }
  if (kbOpen || clockOpen) return;
  if (cardOpen) { cardOpen = false; return; }
}

void onTap(int16_t x, int16_t y) {
  if (pet.awaitingStarter()) {  // primera partida: region y luego inicial
    if (!starterRegionDone) {
      int r = regionPickTap(x, y, RPICK_FOR_START);
      if (r >= 0) {
        pet.setRegion((uint8_t)r);   // the region picked here is where eggs come from too
        starterRegionDone = true;
        sfxPlay(SFX_TAP);
      }
      return;
    }
    for (int i = 0; i < starterCountShown(pet.region); i++) {
      int ry = STARTER_ROW_Y + i * (STARTER_ROW_H + STARTER_ROW_GAP);
      if (x >= 70 && x <= 396 && y >= ry && y <= ry + STARTER_ROW_H) {
        pet.chooseStarter(starterOf(pet.region, (uint8_t)i));
        sfxPlay(SFX_TAP);
        break;
      }
    }
    return;
  }
  if (!tradeOpen && partyTrimDue()) { trimTap(x, y); return; }
  if (tradeOpen) {
    switch (tradeLayer()) {
      case TL_SHEET: tradeSheetTap(x, y); break;
      case TL_JUMP:  jumpTap(x, y); break;
      case TL_PC:    pcTap(x, y); break;
      default:       tradeTap(x, y); break;
    }
    return;
  }
  if (codesOpen) {
    codesTap(x, y);
    return;
  }
  if (jumpOpen) {
    jumpTap(x, y);
    return;
  }
  if (blackoutOpen) {
    blackoutDismiss();
    return;
  }
  if (battleOpen) {
    battleTap(x, y);
    return;
  }
  if (exploreOpen && wildAsk.due && !hallOpen && !areaListOpen) {   // modal: YES or NO
    int c1t, c1b, c2t, c2b;
    uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
    bool inX = (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W);
    if (inX && y >= c1t && y <= c1b) {
      wildAsk.due = false;
      if (wildAsk.cheated) cheatLegendNext = false;   // the cheat's meeting, taken now
      wildAskTake = true;
      bool started = startWildBattle(wildAsk.region, wildAsk.hard);
      wildAskTake = false;
      if (!started) { sfxPlay(SFX_DENY); return; }
      exploreOpen = false;
      sfxPlay(SFX_TAP);
    } else if (inX && y >= c2t && y <= c2b) {
      wildAsk.due = false;
      sfxPlay(SFX_TAP);
    }
    return;
  }
  if (exploreOpen) {
    if (hallOpen) { hallTap(x, y); return; }
    if (areaListOpen) { areaListTap(x, y); return; }
    int8_t regionStep = exploreRegionHit(x, y);
    if (regionStep) {
      exploreStepRegion(regionStep);
      sfxPlay(SFX_TAP);
      return;
    }
    int ax, ay, aw, ah;
    exploreAreaRect(&ax, &ay, &aw, &ah);
    if (x >= ax && x <= ax + aw && y >= ay && y <= ay + ah) {
      if (!wildRegionHasAreas(currentExploreRegion())) { sfxPlay(SFX_DENY); return; }
      openAreaList();
      sfxPlay(SFX_TAP);
      return;
    }
    if (y >= EXPLORE_DIF_Y && y <= EXPLORE_DIF_Y + EXPLORE_DIF_H) {
      exploreHard = !exploreHard;
      sfxPlay(SFX_TAP);
      return;
    }
    int bx, by, bw, bh;
    exploreBtnRect(&bx, &by, &bw, &bh);
    if (x >= bx - EXPLORE_BTN_PAD && x <= bx + bw + EXPLORE_BTN_PAD &&
        y >= by - EXPLORE_BTN_PAD && y <= by + bh + EXPLORE_BTN_PAD) {
      wildAsk.due = false;
      wildAskFirst = true;
      bool started = startWildBattle(currentExploreRegion(), exploreHard);
      wildAskFirst = false;
      if (!started) { sfxPlay(wildAsk.due ? SFX_TAP : SFX_DENY); return; }
      exploreOpen = false;
      sfxPlay(SFX_TAP);
    }
    return;
  }
  if (martOpen) {
    martTap(x, y);
    return;
  }
  if (bagOpen) {
    bagTap(x, y);
    return;
  }
  if (playerOpen) {
    if (avatarPickOpen) { avatarPickTap(x, y); return; }
    if (playerPage == 0 && y >= 32 && y < 68) {   // the name: rename yourself
      openKeyboardFor(KB_TRAINER);
      sfxPlay(SFX_TAP);
      return;
    }
    // the avatar is the only other live target; everything else backs out
    if (playerPage == 0 && x > CX - 40 && x < CX + 40 && y > 70 && y < 146) {
      avatarPickOpen = true;
      avatarPage = (uint8_t)((pet.avatar % AVATAR_COUNT) / AV_PER_PAGE);   // open on yours
      sfxPlay(SFX_TAP);
      return;
    }
    playerOpen = false;
    return;
  }
  if (pickOpen) {
    pickTap(x, y);
    return;
  }
  if (lanOpen) {
    lanTap(x, y);
    return;
  }
  if (leagueOpen) {
    leagueTap(x, y);
    return;
  }
  if (bhallOpen) {
    bhallTap(x, y);
    return;
  }
  if (zoneOpen) {
    zoneTap(x, y);
    return;
  }
  if (plazaOpen) {
    plazaTap(x, y);
    return;
  }
  if (gymOpen && gymPick) {
    int r = regionPickTap(x, y, RPICK_FOR_GYMS);
    if (r >= 0) {
      gymRegion = (uint8_t)r;
      gymPage = 0;
      gymPick = false;
      sfxPlay(SFX_TAP);
      return;
    }
    // Anything else is swallowed: there is no tap-to-leave here any more.
    return;
  }
  if (gymOpen) {
    if (y >= GYMDIF_Y && y <= GYMDIF_Y + GYMDIF_H) {   // the difficulty pill
      gymHardSet(!gymHard);
      sfxPlay(SFX_TAP);
      return;
    }
    for (int i = 0; i < GYM_ROWS; i++) {
      uint8_t idx = gymPage * GYM_ROWS + i;
      if (idx >= TRAINER_COUNT) break;
      int rx, ry, rw, rh;
      gymRowRect(i, &rx, &ry, &rw, &rh);
      if (x < rx || x > rx + rw || y < ry || y > ry + rh) continue;
      if (idx >= LEAGUE_FIRST && leagueActive()) {   // a run is on: its screen
        if (league.region != gymRegion % GYM_REGIONS || league.hard != gymHard) { sfxPlay(SFX_DENY); return; }
        sfxPlay(SFX_TAP);
        leagueOpen = true;
        leagueQuitArmed = false;
        return;
      }
      if (!gymSeatOpen(gymRegion % GYM_REGIONS, idx, gymHard)) { sfxPlay(SFX_DENY); return; }
      sfxPlay(SFX_TAP);
      gymOpen = false;
      pickTrainer = idx;
      pickHard = gymHard;
      pickRegion = gymRegion;     // BEFORE squadCap: it reads pickRegion now
      pickPage = 0;
      pickDefault(squadCap(idx, gymHard));
      pickOpen = true;
      return;
    }
    gymOpen = false;
    return;
  }
  if (uiCurrentScreen() == SCR_LEARN) {   // only when it is the screen drawn (v3.93)
    for (int i = 0; i < MOVE_SLOTS; i++) {
      int ry = LEARN_ROW_Y(i);
      if (x < 70 || x > 396 || y < ry || y > ry + 50) continue;
      sfxPlay(SFX_TAP);
      pet.acceptLearn(i);
      return;
    }
    if (x >= 70 && x <= 396 && y >= LEARN_SKIP_Y && y <= LEARN_SKIP_Y + 44) {
      sfxPlay(SFX_TAP);
      pet.declineLearn();
    }
    return;   // modal: nothing else on screen responds until it is answered
  }
  if (trainOpen) {
    trainTap(x, y);
    return;
  }
  // The menu is modal and has three independent ways out: the CLOSE row, a tap
  // anywhere on the dimmed area outside the panel, and any swipe (see onSwipe).
  // Deliberately no timeout: a menu that vanishes while you read it is worse
  // than one that lingers.
  if (menuOpen) {
    bool inPanel = (x >= MENU_X && x <= MENU_X + MENU_W &&
                    y >= MENU_Y && y <= MENU_Y + MENU_H);
    if (!inPanel) { menuOpen = false; return; }   // tap outside = back to the pet
    for (int i = 0; i < MENU_ROWS; i++) {
      int ry = MENU_ROW_Y(i);
      if (x < MENU_X + 18 || x > MENU_X + MENU_W - 18) continue;
      if (y < ry || y > ry + MENU_ROW_H) continue;
      sfxPlay(SFX_TAP);
      menuOpen = false;
      if (i == 0) { cardOpen = true; cardPage = 1; }   // straight to the stats page
      else if (i == 1) { bagOpen = true; bagPage = 0; }
      else if (i == 2) { galleryOpen = true; galleryPick = true; galleryPage = 0; rpickPage = 0; galleryDetail = 0; galleryDirty = true; }
      else if (i == 3) { openClock(); }
      else if (i == 4) {
        if (!pet.canRetireNow()) { sfxPlay(SFX_DENY); return; }
        choiceKind = 3; choiceUntil = millis() + 12000;
      }
      return;                                     // i == 5 is CLOSE: just shut
    }
    return;
  }
  if (movePickOpen) {
    uint8_t all[MOVE_PICK_MAX];
    uint8_t n = learnableList(all, sizeof(all));
    for (uint8_t i = 0; i < MOVE_PICK_PER_PAGE; i++) {
      uint8_t idx = movePickPage * MOVE_PICK_PER_PAGE + i;
      if (idx >= n) break;
      int ry = MOVE_PICK_Y(i);
      if (x < 70 || x > 396 || y < ry || y > ry + 50) continue;
      sfxPlay(SFX_TAP);
      // Swapping for a move already in another slot would silently duplicate
      // it, so trade the two slots instead of overwriting.
      uint8_t *tgt = pickTargetMoves();
      for (int s = 0; s < MOVE_SLOTS; s++)
        if (tgt[s] == all[idx] && s != movePickSlot) tgt[s] = tgt[movePickSlot];
      tgt[movePickSlot] = all[idx];
      PartyMon *pm = movePickParty ? &party.slots[movePickParty - 1] : nullptr;
      if (moveNeedsCheatedTm(pet, pickTargetDex(), pm ? (uint8_t)pm->level : pet.level(), all[idx])) {
        if (pm) pm->flags |= PMON_CHEATED; else pet.cheated = true;   // a cheat's TM marks it
      }
      if (movePickParty) party.save(); else pet.saveNow();
      movePickOpen = false;
      return;
    }
    movePickOpen = false;   // tap anywhere else = back to the moves page
    return;
  }
  if (partyOpen) {
    partyTap(x, y);
    return;
  }
  if (galleryOpen) {
    if (galleryPick) {
      int r = regionPickTap(x, y, RPICK_FOR_DEX);
      if (r >= 0) {
        galleryRegion = (uint8_t)r;
        galleryPage = 0;
        galleryDetail = 0;
        galleryDirty = true;
        galleryPick = false;
        sfxPlay(SFX_TAP);
      } else if (rpickBackHit(x, y, RPICK_FOR_DEX)) {
        galleryOpen = false;
      }
      return;
    }
    galleryTap(x, y);
    return;
  }
  if (kbOpen) {
    keyboardTap(x, y);
    return;
  }
  if (clockOpen) {
    clockTap(x, y);
    return;
  }
  if (pet.ceremony) return;  // durante la despedida no hay botones
  if (cardOpen) {
    if (cardPage == 0 && y < 84) openKeyboard();  // tocar el nombre = renombrar
    else if (cardPage == 2) {
      for (int i = 0; i < MOVE_SLOTS; i++) {   // tap a slot to change it
        int ry = MOVE_ROW_Y(i);
        if (x < 70 || x > 396 || y < ry || y > ry + 50) continue;
        sfxPlay(SFX_TAP);
        movePickParty = 0;      // the live pet
        movePickSlot = i;
        movePickPage = 0;
        movePickOpen = true;
        return;
      }
      cardOpen = false;            // anywhere else on the page still exits
    } else {
      cardOpen = false;
    }
    return;
  }
  if (spdOpen) {
    spdTap(x, y);
    return;
  }
  if (gameOpen) {
    gameTap(x, y);
    return;
  }
  if (choiceKind == 4) {     // Applin's and Charcadet's choice (v3.82)
    int16_t opts[4];
    uint8_t n = pet.evoChoices(opts);
    if (x < CONFIRM_BTN_X || x > CONFIRM_BTN_X + CONFIRM_BTN_W) return;
    for (uint8_t i = 0; i <= n; i++) {
      int t, b;
      evoPickRect(i, &t, &b);
      if (y < t || y > b) continue;
      if (i == n) pet.declineEvolve();
      else { int16_t old = pet.speciesId; if (pet.evolveChoice(opts[i])) evoPmd.load(old, pet.shiny); }
      choiceKind = 0;
      shedinjaCheck();
      return;
    }
    return;                  // between the buttons: nothing
  }
  if (choiceKind) {          // dialogo de decision: boton accion (arriba) / mantener (abajo)
    int c1t, c1b, c2t, c2b;
    uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
    const bool inX = (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W);
    bool b1 = inX && y >= c1t && y <= c1b;   // accion
    bool b2 = inX && y >= c2t && y <= c2b;   // mantener / quedaros
    if (choiceKind == 1) {                 // evolucion
      if (b1) { int16_t old = pet.speciesId; pet.evolve(); evoPmd.load(old, pet.shiny); shedinjaCheck(); }
      else if (b2) pet.declineEvolve();
    } else if (choiceKind == 3) {          // retirada a peticion
      if (b1) pet.startRetire();
      // b2 is simply "no": nothing to decline, the row is always there
    } else if (choiceKind == 2) {          // despedida
      if (b1) pet.startFarewell();
      else if (b2) pet.declineFarewell();
    }
    choiceKind = 0;
    return;
  }
  if (confirmUntil) {        // dialogo "soltar?": SI / NO
    if (timerRunning(millis(), confirmUntil) && x >= 118 && x <= 218 && y >= 252 && y <= 304) {
      pet.release();
    }
    confirmUntil = 0;
    return;
  }
  if (feedMenuUntil) {       // selector de comida
    if (timerRunning(millis(), feedMenuUntil) && y >= FEED_MENU_Y && y <= FEED_MENU_Y + FEED_MENU_H &&
        x >= FEED_MENU_X && x <= FEED_MENU_X + FEED_MENU_W) {
      int item = (x - FEED_MENU_X) / (FEED_MENU_W / 4);
      if (item > 3) item = 3;
      if (item == 3) pet.feedCandy();
      else pet.feedBerry(item);
      sfxPlay(SFX_EAT);
    }
    feedMenuUntil = 0;
    return;
  }
  if (pet.isEgg()) {
    // the region pill first, or choosing a region would also crack the egg --
    // and a near miss is swallowed rather than counted, since three taps hatch
    if (eggRegionTap(x, y)) return;
    pet.eggTap();
    sfxPlay(SFX_TAP);
    return;
  }
  // boton de evolucion: abre el dialogo evolucionar/mantener
  if (pet.wantEvolveButton() && x >= EVO_BTN_X && x <= EVO_BTN_X + EVO_BTN_W &&
      y >= EVO_BTN_Y && y <= EVO_BTN_Y + EVO_BTN_H) {
    int16_t opts[4];
    choiceKind = pet.evoChoices(opts) > 1 ? 4 : 1;   // Applin, Charcadet: pick (v3.82)
    choiceUntil = millis() + 12000;
    return;
  }
  // botones de final (mismo recuadro): escapada directa; despedida abre dialogo.
  //
  // The runaway does NOT ask, deliberately. A pet you have to authorise to
  // leave is not really at stake, and neglect having teeth is the whole premise.
  // What was actually wrong is that a night's sleep could reach this state at
  // all -- fixed where it belongs, in the drain and the sleep rules
  // (Pet::minuteStep(), passOutCheck()).
  if (x >= FAR_BTN_X && x <= FAR_BTN_X + FAR_BTN_W &&
      y >= FAR_BTN_Y && y <= FAR_BTN_Y + FAR_BTN_H) {
    if (pet.canRunawayNow()) { pet.startRunaway(); return; }
    if (pet.wantFarewellButton()) { choiceKind = 2; choiceUntil = millis() + 12000; return; }
  }
  for (int i = 0; i < BTN_COUNT; i++) {
    int dx = x - buttons[i].cx, dy = y - buttons[i].cy;
    if (dx * dx + dy * dy <= BTN_HIT * BTN_HIT) {
      if (uiButtonDisabled(i)) { sfxPlay(SFX_DENY); return; }
      sfxPlay(SFX_TAP);
      if (i == BTN_FOOD) feedMenuUntil = millis() + 6000;
      else if (i == BTN_LIGHT) pet.toggleLight();
      else if (i == BTN_BATH) startBath();
      else { trainOpen = true; trainPage = 0; }
      return;
    }
  }
  // tapping the name/status band opens the menu. This band was inert before,
  // and it sits clear of inPetZone (which starts at y 95).
  if (y >= 28 && y < 94) {
    menuOpen = true;
    sfxPlay(SFX_TAP);
    return;
  }
  // tocar al bicho = caricia
  if (inPetZone(x, y)) {
    pet.caress();
    if (!pet.sleeping) sfxPlay(SFX_HEART);
  }
}

// ---------- render ----------

bool gNight = false;  // noche real (por hora) o durmiendo: lo fija render()
uint16_t inkColor() { return gNight ? UI_INK_NIGHT : UI_INK; }

// ---------- escena de fondo: bioma del tipo + hora real del RTC ----------

#define C565(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define HORIZON 232  // linea donde el cielo se encuentra con el suelo

uint16_t lerp565(uint16_t a, uint16_t b, int i, int n) {
  if (n <= 0) return a;
  int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
  int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
  return (uint16_t)((((ar + (br - ar) * i / n) << 11)) |
                    (((ag + (bg - ag) * i / n) << 5)) | (ab + (bb - ab) * i / n));
}

// hora del dia 0-23 (de la hora real cacheada cada 30s; 13 si no hay reloj)
int sceneHour() {
  uint32_t e = pet.lastSeenEpoch;
  return e ? (int)((e / 3600) % 24) : 13;
}

// suelo de cada bioma de dia (de noche se mezcla hacia el azul nocturno)
static const uint16_t BIOME_SOIL[6] = {
  C565(0x7e, 0xc0, 0x7f),  // 0 pradera
  C565(0xdc, 0xca, 0x94),  // 1 playa (arena)
  C565(0x4f, 0x8a, 0x55),  // 2 bosque
  C565(0x8a, 0x55, 0x44),  // 3 volcan
  C565(0xa8, 0x90, 0x6a),  // 4 montana
  C565(0xe6, 0xee, 0xf5),  // 5 nieve
};

void drawClouds(uint32_t now, uint16_t col) {
  for (int k = 0; k < 2; k++) {
    int cx = (int)((now / 50 + k * 250) % 560) - 40;
    int cy = 70 + k * 34;
    gfx->fillCircle(cx, cy, 16, col);
    gfx->fillCircle(cx + 18, cy + 3, 13, col);
    gfx->fillCircle(cx - 15, cy + 4, 12, col);
  }
}

void drawScene(uint8_t biome, uint32_t now, bool night) {
  int h = sceneHour();
  uint16_t top, bot;
  if (night)            { top = C565(0x0c, 0x12, 0x24); bot = C565(0x1e, 0x26, 0x46); }
  else if (h < 8)       { top = C565(0xd1, 0x6a, 0x86); bot = C565(0xf3, 0xb8, 0x7c); }  // amanecer
  else if (h < 18)      { top = C565(0x8f, 0xc8, 0xea); bot = C565(0xdc, 0xee, 0xe6); }  // dia
  else                  { top = C565(0xc7, 0x5a, 0x4a); bot = C565(0xf0, 0xae, 0x64); }  // atardecer

  // cielo en bandas
  for (int y = 0; y < HORIZON; y += 8)
    gfx->fillRect(0, y, 466, 8, lerp565(top, bot, y, HORIZON));

  // sol o luna
  if (night) {
    gfx->fillCircle(360, 78, 24, C565(0xe8, 0xee, 0xf5));
    gfx->fillCircle(370, 72, 22, lerp565(top, bot, 78, HORIZON));  // creciente
    for (auto &st : STARS) gfx->fillRect(st[0], st[1], 4, 4, UI_WHITE);
  } else if (h < 18) {
    gfx->fillCircle(360, 84, 26, h < 8 ? C565(0xff, 0xd9, 0x8a) : C565(0xff, 0xe7, 0x9f));
    drawClouds(now, C565(0xff, 0xff, 0xff));
  } else {
    gfx->fillCircle(233, HORIZON - 6, 34, C565(0xff, 0xf1, 0xc8));  // sol poniente
  }

  // mar de la playa: una franja de agua sobre la arena
  uint16_t soil = BIOME_SOIL[biome < 6 ? biome : 0];
  if (night) soil = lerp565(soil, C565(0x16, 0x1c, 0x30), 9, 16);
  if (biome == 1) {
    uint16_t sea = night ? C565(0x1c, 0x34, 0x52) : C565(0x4f, 0x96, 0xc4);
    gfx->fillRect(0, HORIZON - 26, 466, 26, sea);
    for (int i = 0; i < 3; i++) {
      int wy = HORIZON - 22 + i * 7;
      uint16_t fc = night ? C565(0x3a, 0x58, 0x78) : C565(0xbf, 0xe6, 0xf5);
      gfx->fillRect(60 + ((now / 60 + i * 30) % 60), wy, 26, 2, fc);
      gfx->fillRect(300 - ((now / 60 + i * 20) % 60), wy, 26, 2, fc);
    }
  }

  // suelo
  gfx->fillRect(0, HORIZON, 466, 466 - HORIZON, soil);
  uint16_t hill = lerp565(soil, night ? C565(0x0c, 0x12, 0x24) : C565(0xff, 0xff, 0xff), 3, 16);
  gfx->fillRoundRect(-60, HORIZON - 14, 586, 60, 30, hill);

  // detalles del bioma
  uint16_t dk = lerp565(soil, C565(0x10, 0x18, 0x20), night ? 11 : 7, 16);
  if (biome == 2) {  // bosque: coniferas en silueta
    for (int tx : { 60, 150, 360, 416 }) {
      gfx->fillTriangle(tx, HORIZON - 46, tx - 16, HORIZON, tx + 16, HORIZON, dk);
      gfx->fillTriangle(tx, HORIZON - 60, tx - 12, HORIZON - 28, tx + 12, HORIZON - 28, dk);
    }
  } else if (biome == 3) {  // volcan: rocas y brasas
    gfx->fillTriangle(70, HORIZON, 40, HORIZON + 30, 100, HORIZON + 30, dk);
    gfx->fillTriangle(400, HORIZON + 4, 372, HORIZON + 30, 430, HORIZON + 30, dk);
    if (!night)
      for (int e = 0; e < 4; e++)
        gfx->fillRect(120 + e * 70, HORIZON + 8 + (e % 2) * 6, 4, 4, C565(0xff, 0x9b, 0x3a));
  } else if (biome == 4) {  // montana: cumbres al fondo
    gfx->fillTriangle(140, HORIZON - 50, 60, HORIZON, 220, HORIZON, dk);
    gfx->fillTriangle(330, HORIZON - 38, 250, HORIZON, 410, HORIZON, dk);
  } else if (biome == 5 && !night) {  // nieve: copos cayendo
    for (int f = 0; f < 10; f++) {
      int fx = (f * 53 + now / 40) % 466;
      int fy = (f * 90 + now / 18) % HORIZON;
      gfx->fillRect(fx, fy, 3, 3, UI_WHITE);
    }
  } else if (biome == 0) {  // pradera: matas de hierba
    for (int gx : { 80, 175, 300, 395 })
      for (int b = -1; b <= 1; b++)
        gfx->fillRect(gx + b * 5, HORIZON + 6, 2, 8 + (b == 0 ? 4 : 0), dk);
  }
}

// primera partida: elige inicial entre Bulbasaur / Charmander / Squirtle
void renderStarterSelect() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  const char *t = T(S_CHOOSE_STARTER);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(t) * 6, 68);
  gfx->print(t);
  for (int i = 0; i < starterCountShown(pet.region); i++) {
    int16_t d = starterOf(pet.region, i);
    const DexEntry &de = DEX_TBL[d];
    int ry = STARTER_ROW_Y + i * (STARTER_ROW_H + STARTER_ROW_GAP);
    gfx->fillRoundRect(70, ry, 326, STARTER_ROW_H, 14, lerp565(de.accent, UI_WHITE, 6, 8));
    gfx->drawRoundRect(70, ry, 326, STARTER_ROW_H, 14, de.accent);
    const uint8_t *th = thumbs.get(d);     // miniatura del inicial (si la SD esta lista)
    if (th) drawThumb(th, 76, ry - 5, 3, false);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(3);
    gfx->setCursor(178, ry + 24);
    gfx->print(de.name);
  }
  gfx->flush();
}

// ---------- crash breadcrumbs ----------
//
// "It has a mini crash" is not a bug report you can act on, because the board
// never says WHY it restarted. These three live in RTC memory, which survives
// a panic, a watchdog and a software reset -- everything except pulling the
// power -- so the next boot can say what the firmware was doing when it died.
//
// Written every frame. That is one word to RTC RAM per render, which costs
// nothing next to a full-screen redraw, and it means the crumb always names
// the screen that was actually on the panel rather than the last one opened.
#define CRUMB_MAGIC 0x7AABE10C
RTC_NOINIT_ATTR uint32_t gCrumbMagic;
RTC_NOINIT_ATTR uint32_t gCrumbScreen;
RTC_NOINIT_ATTR uint32_t gCrumbHeap;


// Which screen is on the panel RIGHT NOW, in the same order render() tests.
// onTap() asks it about the move offer (v3.93): the offer is drawn UNDER the
// screens render() tests before it and over the ones after, and a tap must
// go to what is drawn. The two orders disagreed (the offer above the games
// and training here, the card above the offer), and onTap() had a third, so
// a tap on the party ring could teach the pet a move from the hidden offer.
uint8_t uiCurrentScreen() {
  if (pet.awaitingStarter()) return starterRegionDone ? SCR_STARTER : SCR_REGION;
  if (tradeOpen) {   // the PC opened from a trade is the PC (v4.12): it pages on the rim
    uint8_t l = tradeLayer();
    if (l == TL_JUMP) return SCR_JUMP;
    if (l == TL_PC) return pcPick ? SCR_PCPICK : pcSpecies ? SCR_PCRING : SCR_PC;
    return SCR_TRADE;
  }
  if (partyTrimDue()) return SCR_TRIM;
  if (codesOpen) return SCR_CODES;
  if (jumpOpen) return SCR_JUMP;
  if (blackoutOpen) return SCR_BLACKOUT;
  if (galleryOpen) return galleryPick ? SCR_DEXPICK : SCR_GALLERY;
  if (movePickOpen) return SCR_MOVEPICK;
  if (partyOpen && pcOpen) return pcPick ? SCR_PCPICK : pcSpecies ? SCR_PCRING : SCR_PC;
  if (partyOpen) return boxOpen ? SCR_BOX : SCR_PARTY;
  if (gameOpen || sackOpen || spdOpen || catchOpen || miniGame) return SCR_GAME;
  if (bagOpen) return SCR_BAGSCR;
  if (trainOpen) return SCR_TRAIN;
  if (kbOpen) return SCR_KEYBOARD;
  if (clockOpen) return SCR_CLOCK;
  if (btlWinUntil) return SCR_WIN;
  if (battleOpen) return SCR_BATTLE;
  if (pickOpen) return SCR_PICK;
  if (lanOpen) return SCR_LAN;
  if (exploreOpen) return hallOpen ? SCR_HALL : areaListOpen ? SCR_AREA : SCR_EXPLORE;
  if (martOpen) return SCR_MART;
  if (leagueOpen) return SCR_LEAGUE;
  if (gymOpen) return gymPick ? SCR_GYMPICK : SCR_GYM;
  if (bhallOpen) return SCR_BHALL;
  if (zoneOpen) return SCR_ZONE;
  if (plazaOpen) return SCR_PLAZA;
  if (playerOpen) return avatarPickOpen ? SCR_AVATAR : SCR_PLAYER;
  if (pet.hasLearnOffer()) return SCR_LEARN;
  if (cardOpen) return SCR_CARD;
  if (menuOpen) return SCR_MENU;
  return SCR_MAIN;
}

// ---------------------------------------------------------------------------
// The tile axis and the rim.
//
// Two rules replace the pile of per-screen opinions that used to live in
// onSwipe(), and between them they close the bug this project shipped FOUR
// times -- a paged screen that CLOSED instead of paging:
//
//   HORIZONTAL is the tile axis. Six peer screens with the pet near the middle,
//   and it BUMPS at the ends. It can no longer close anything, so the gesture
//   that means "next page" and the gesture that means "exit" are different
//   gestures, which they never were before.
//
//   THE RIM is paging. A drag that starts outside RIM_R0 pages whatever is in
//   front of you, and CLAMPS at both ends. This is what frees the horizontal
//   axis -- A and C only work as a pair, and this is the joint.
//
// Vertical stays depth: up opens, down goes back.

// A tile's screen, and the chooser it opens on where it has one. Both belong to
// the same tile: the region choosers are not a level of depth, they ARE the gym
// and Pokedex tiles until a region is picked. One table, so uiTileIndex() and
// uiTileGo() cannot end up with different ideas of what is on the axis.
//
// PLAYER . DEX . MART . PARTY . [PET] . EXPLORE . GYM . PLAZA (owner, v4.01):
// the admin screens to the left of the pet, the battles to the right, and on
// each side the most used nearest home. The party (and Bill's PC behind its
// hub) is one step left, Explore one step right. The player card stays the
// leftmost stop. PLAZA holds the LAN fights, trading, and the Battle Hall and
// Zone to come; it took LAN off the gym screens, which now hold only ladders.
struct TileDef { uint8_t scr, alt; };
static const TileDef TILE[TILE_COUNT] = {
  { SCR_PLAYER, SCR_PLAYER }, { SCR_GALLERY, SCR_DEXPICK }, { SCR_MART, SCR_MART },
  { SCR_PARTY, SCR_PARTY }, { SCR_MAIN, SCR_MAIN }, { SCR_EXPLORE, SCR_EXPLORE },
  { SCR_GYM, SCR_GYMPICK }, { SCR_PLAZA, SCR_PLAZA },
};

// The tile a screen sits on, by its screen id: never a position typed out.
int uiTileOf(uint8_t scr) {
  for (int i = 0; i < TILE_COUNT; i++)
    if (TILE[i].scr == scr) return i;
  return TILE_PET;
}

int uiTileIndex() {
  uint8_t s = uiCurrentScreen();
  for (int i = 0; i < TILE_COUNT; i++)
    if (TILE[i].scr == s || TILE[i].alt == s) return i;
  return -1;   // not on the axis: a modal, a minigame, a fight
}

// Jump to tile i. Every stop on the axis is a top-level screen, so this closes
// the others rather than stacking on them.
void uiTileGo(int i) {
  if (i < 0) i = 0;
  if (i >= TILE_COUNT) i = TILE_COUNT - 1;
  exploreOpen = gymOpen = partyOpen = galleryOpen = playerOpen = false;
  plazaOpen = false;
  zoneOpen = false;
  bhallOpen = false;
  bhallQuitArmed = false;
  zoneMode = ZM_HOME;
  zoneConfirm = 0xFF;
  if (!zoneRun.active) zoneViaCode = false;
  leagueOpen = false;   // the run itself goes on
  avatarPickOpen = false;
  areaListOpen = false;
  hallOpen = 0;
  cordPick = false;
  vitPick = 0;
  ppUpWho = PPUP_NONE;
  boxOpen = false;
  boxDetail = partyDetail = 0;
  galleryDetail = 0;
  martOpen = false;
  martConfirmItem = ITEM_NONE;
  martConfirmTm = 0;
  martConfirmSell = false;
  martSelling = false;           // the Mart always opens on BUY
  switch (TILE[i].scr) {
    // The two multi-region screens land on their CHOOSER, never on whichever
    // region was last set. Opening straight into it is how Johto and Hoenn came
    // to be built, reachable, and completely invisible.
    case SCR_GYM: gymOpen = true; gymPick = true; gymPage = 0; rpickPage = 0; break;
    case SCR_EXPLORE: exploreOpen = true; wildAsk.due = false; break;
    case SCR_MART: martOpen = true; martPage = 0; break;
    case SCR_PARTY: partyOpen = true; break;
    case SCR_GALLERY:
      galleryOpen = true; galleryPick = true; galleryPage = 0; rpickPage = 0;
      galleryDirty = true;
      break;
    case SCR_PLAYER: playerOpen = true; playerPage = 0; break;
    case SCR_PLAZA: plazaOpen = true; break;
    default: break;   // the pet tile is everything else being shut
  }
  sfxPlay(SFX_TAP);
}

// ---------- the rim ----------

// The paged screens as ONE table: which variable holds the page, and how many
// there are. Three separate switches over the same list -- one to draw the
// scrollbar, one to page, one for the test -- is precisely the shape CLAUDE.md
// warns about, so draw, input and test all come through here.
static uint8_t *uiRimTarget(uint8_t *pages) {
  uint8_t n = 1;
  uint8_t *p = nullptr;
  switch (uiCurrentScreen()) {
    case SCR_GYM:     p = &gymPage;     n = (TRAINER_COUNT + GYM_ROWS - 1) / GYM_ROWS; break;
    case SCR_GALLERY: p = &galleryPage; n = (uint8_t)GAL_PAGES; break;
    case SCR_PLAYER:  p = &playerPage;  n = PLAYER_PAGES; break;
    case SCR_AVATAR:  p = &avatarPage;  n = avatarPages(); break;
    case SCR_AREA:    p = &areaPage;    n = areaPages(currentExploreRegion()); break;
    case SCR_CODES:   p = &codesPage;   n = codesPages(); break;
    case SCR_HALL:    if (hallMode == HM_PRIZES) { p = &hallPage; n = hallPrizePages(); } break;
    case SCR_BOX:     p = &boxPage;     n = (uint8_t)boxViewPages(); break;
    case SCR_PC:      p = &pcPage;      n = pcPages(); break;
    case SCR_BAGSCR:  p = &bagPage;     n = bagPages(); break;
    case SCR_MART:    p = &martPage;    n = martPages(); break;
    case SCR_ZONE:    if (zoneMode == ZM_PRIZES) { p = &zonePage; n = zonePrizePages(); } break;
    case SCR_CARD:    p = &cardPage;    n = CARD_PAGES; break;
    case SCR_TRAIN:   p = &trainPage;   n = trainPages(); break;
    case SCR_MOVEPICK: {
      uint8_t all[MOVE_PICK_MAX];
      uint8_t k = learnableList(all, sizeof(all));
      p = &movePickPage;
      n = k ? (uint8_t)((k + MOVE_PICK_PER_PAGE - 1) / MOVE_PICK_PER_PAGE) : 1;
      break;
    }
    case SCR_BATTLE:
      if (btlMenu == 3 && !btlMsgCount) {
        uint8_t k = btlBagCount();
        p = &btlBagPage;
        n = k ? (uint8_t)((k + BTL_BAG_PER_PAGE - 1) / BTL_BAG_PER_PAGE) : 1;
      }
      break;
    case SCR_PICK: {
      uint8_t k = pickCandidates();
      p = &pickPage;
      n = k ? (uint8_t)((k + PICK_PER_PAGE - 1) / PICK_PER_PAGE) : 1;
      break;
    }
    default: break;
  }
  if (pages) *pages = n ? n : 1;
  return p;
}

uint8_t uiRimPages() {
  uint8_t n = 1;
  if (rpickModeNow() != 0xFF) return rpickPageCount(rpickModeNow());
  uiRimTarget(&n);
  return n;
}

uint8_t uiRimPage() {
  if (rpickModeNow() != 0xFF) return rpickPage;
  uint8_t *p = uiRimTarget(nullptr);
  return p ? *p : 0;
}

// dir > 0 is clockwise, which is forwards.
void onRim(int dir) {
  if (!tradeOpen && partyTrimDue()) return;
  if (rpickSwipe(-dir)) return;   // the chooser pages itself, and WRAPS
  uint8_t n = 1;
  uint8_t *p = uiRimTarget(&n);
  if (!p || n < 2) return;
  int v = (int)(*p) + dir;
  if (v < 0) v = 0;
  if (v >= n) v = n - 1;          // CLAMPS: the rim can never close a screen
  if (v == (int)(*p)) return;
  *p = (uint8_t)v;
  if (uiCurrentScreen() == SCR_GALLERY) galleryDirty = true;
  sfxPlay(SFX_TAP);
}

bool uiOnRim(int16_t x, int16_t y) {
  int dx = x - CX, dy = y - CY;
  return dx * dx + dy * dy >= RIM_R0 * RIM_R0;
}

float uiRimRadius(int16_t x, int16_t y) {
  return sqrtf((float)((x - CX) * (x - CX) + (y - CY) * (y - CY)));
}

float uiRimAngle(int16_t x, int16_t y) {
  return atan2f((float)(y - CY), (float)(x - CX)) * 57.29578f;
}

// ---------- the chrome that makes both of the above visible ----------
#define TILE_DOT_Y 440

static inline uint16_t uiChromeInk() {
  return uiCurrentScreen() == SCR_MAIN ? inkColor() : UI_INK;
}

// The tile axis, drawn on every screen that is on it. Five bound gestures that
// nothing on the panel mentions is precisely how Johto and Hoenn came to be
// built, reachable and completely invisible; an axis nobody can see is that
// same mistake one level up.
// The axis dots belong on a tile's TOP screen only (v4.12): past a region
// chooser -- the Pokedex grid and a creature's page, a gym ladder -- they sat
// over the BACK pill and said nothing a level down. Swiping along the axis is
// unchanged; this is only what is drawn.
bool uiTileDotsShown() {
  int t = uiTileIndex();
  if (t < 0) return false;
  return TILE[t].alt == TILE[t].scr || uiCurrentScreen() == TILE[t].alt;
}

void uiDrawTileDots() {
  int t = uiTileIndex();
  if (t < 0 || !uiTileDotsShown()) return;
  uint16_t ink = uiChromeInk();
  if (t == TILE_PET) {
    char left[28], right[24];
    snprintf(left, sizeof(left), "< %s", T(S_PARTY));
    snprintf(right, sizeof(right), "%s >", T(S_EXPLORE));
    gfx->setTextColor(ink);
    gfx->setTextSize(2);
    gfx->setCursor(CX - 8 - (int)strlen(left) * 12, 408);
    gfx->print(left);
    gfx->setCursor(CX + 8, 408);
    gfx->print(right);
  }
  for (int i = 0; i < TILE_COUNT; i++) {
    int x = CX - (TILE_COUNT - 1) * 13 + i * 26;
    if (i == t) gfx->fillRoundRect(x - 9, TILE_DOT_Y - 3, 18, 7, 3, ink);
    else gfx->fillCircle(x, TILE_DOT_Y, 3, UI_TRACK);
  }
}

// The arc scrollbar, at 2-4 o'clock, replacing the dot rows the paged screens
// used to carry. A straight bar is at its thinnest exactly where a list is
// longest, and dots show position without showing extent. Both this and the
// rim drag read uiRimTarget(), so they cannot disagree about where you are.
void uiDrawRimBar() {
  uint8_t n = uiRimPages();
  if (n < 2) return;
  uint8_t p = uiRimPage();
  if (p >= n) p = n - 1;
  int span = RIM_BAR_A1 - RIM_BAR_A0;
  int thumb = span / n;
  if (thumb < 9) thumb = 9;
  int a0 = RIM_BAR_A0 + (span - thumb) * (int)p / (int)(n - 1);
  // Every other paged screen (GYM, GALLERY, BOX, BAG, PLAYER) keeps the
  // existing day-only UI_TRACK/uiChromeInk() bar -- untouched here on purpose.
  // The Mart is the one screen whose rim bar sits directly on the night scene
  // rather than assuming day, so it is the one that actually needs the
  // palette's UI_SCROLL_DAY/NIGHT pair -- already contrast-tested in
  // palette_test for exactly this track/thumb pairing, just never wired up.
  uint16_t track = UI_TRACK, thumbInk = uiChromeInk();
  if (uiCurrentScreen() == SCR_MART) {
    track = gNight ? UI_SCROLL_NIGHT : UI_SCROLL_DAY;
    thumbInk = gNight ? UI_INK_NIGHT : UI_INK;
  }
  uiArc(CX, CY, RIM_BAR_R, RIM_BAR_A0, RIM_BAR_A1, 7, track);
  uiArc(CX, CY, RIM_BAR_R, a0, a0 + thumb, 7, thumbInk);
}

// Called by every renderer that is on the axis or pages, immediately before it
// flushes. One call, so a screen either has the chrome or visibly does not.
void uiChrome() {
  uiDrawTileDots();
  uiDrawRimBar();
}

// Explore may rest on a region only if its pack is installed -- and, while
// EXPLORE_ALLOW_ALL is off, never on ALL. One answer for the selector, the
// default and startWildBattle(), so none of them can disagree.
bool exploreRegionAllowed(uint8_t r) {
  if (r >= REGION_COUNT || !regionAvailable(r)) return false;
  if (r == REGION_ALL && !EXPLORE_ALLOW_ALL && !settingOn(SET_EXPLORE_ALL)) return false;
  return true;
}

uint8_t currentExploreRegion() {
  if (exploreRegionAllowed(exploreRegion)) return exploreRegion;
  uint8_t base = pet.region % REGION_COUNT;
  for (uint8_t i = 0; i < REGION_COUNT; i++) {
    uint8_t r = (uint8_t)((base + i) % REGION_COUNT);
    if (exploreRegionAllowed(r)) { exploreRegion = r; return r; }
  }
  exploreRegion = base;   // nothing installed: the button stays greyed
  return exploreRegion;
}

int8_t exploreRegionHit(int16_t x, int16_t y) {
  if (y < EXPLORE_REGION_Y || y > EXPLORE_REGION_Y + EXPLORE_REGION_H ||
      x < EXPLORE_REGION_X || x > EXPLORE_REGION_X + EXPLORE_REGION_W) return 0;
  if (x <= EXPLORE_REGION_X + EXPLORE_REGION_ARROW_W) return -1;
  if (x >= EXPLORE_REGION_X + EXPLORE_REGION_W - EXPLORE_REGION_ARROW_W) return 1;
  return 0;
}

void exploreStepRegion(int8_t step) {
  int region = currentExploreRegion();
  for (uint8_t i = 0; i < REGION_COUNT; i++) {
    region += step < 0 ? -1 : 1;
    if (region < 0) region = REGION_COUNT - 1;
    else if (region >= REGION_COUNT) region = 0;
    if (exploreRegionAllowed((uint8_t)region)) {
      exploreRegion = (uint8_t)region;
      return;
    }
  }
}

// The hour for the encounter tables' morning/day/night slots, or -1 when the
// clock was never set (wildTimeBand() then counts it as day).
int exploreHour() {
  return pet.lastSeenEpoch ? (int)((pet.lastSeenEpoch / 3600) % 24) : -1;
}

// The area Explore will look in for a region, as a WILD_AREAS index, or
// WILD_NO_AREA for a region without areas. The player's choice when it is still open;
// otherwise the first area of the furthest gate they have reached, so a player
// with three badges does not open on Route 1.
uint16_t exploreAreaOf(uint8_t region) {
  uint8_t n = wildAreaCount(region);
  uint16_t first = wildAreaFirst(region);
  if (!n) return WILD_NO_AREA;
  uint16_t pick = region < REGION_COUNT ? exploreAreaPick[region] : 0;
  if (pick && pick - 1 >= first && pick - 1 < first + n &&
      wildAreaUnlocked((uint16_t)(pick - 1), pet))
    return (uint16_t)(pick - 1);
  // The furthest open area that has something to meet now; failing that, the
  // furthest open one (it will say why it is grey, never hide it).
  uint8_t when = wildTimeBand(exploreHour());
  uint16_t best = first, bestLive = WILD_NO_AREA;
  uint8_t bestGate = 0, bestLiveGate = 0;
  for (uint8_t i = 0; i < n; i++) {
    uint16_t a = (uint16_t)(first + i);
    if (!wildAreaUnlocked(a, pet)) continue;
    if (wildAreaGate(a) > bestGate) { best = a; bestGate = wildAreaGate(a); }
    if (wildAreaHasLive(a, when, pet) &&
        (bestLive == WILD_NO_AREA || wildAreaGate(a) > bestLiveGate)) {
      bestLive = a;
      bestLiveGate = wildAreaGate(a);
    }
  }
  return bestLive != WILD_NO_AREA ? bestLive : best;
}

// The Game Corners sit among their region's wild areas where the story puts
// them (hallListAfter()), but a hall is not a wild area: wildAreaCount(),
// exploreAreaOf() and wildAreaState() never see one. areaListEntry() is the
// ONE answer to what list row k holds -- the drawing, the tap and
// areaListPos() all ask it.
uint8_t areaHallCount(uint8_t region) {
  uint8_t h[HALL_COUNT];
  return hallsIn(region, pet, h);
}

// Row k of a region's list: a hall (*isHall, its HallId) or a wild area (its
// WILD_AREAS index). -1 past the end.
int areaListEntry(uint8_t region, int k, bool *isHall) {
  uint8_t h[HALL_COUNT];
  uint8_t nh = hallsIn(region, pet, h);
  uint16_t n = wildAreaCount(region), first = wildAreaFirst(region);
  int row = 0;
  for (uint16_t w = 0; w <= n; w++) {
    for (uint8_t i = 0; i < nh; i++) {
      if (hallListAfter(h[i]) != w) continue;
      if (row++ == k) { if (isHall) *isHall = true; return h[i]; }
    }
    if (w < n && row++ == k) { if (isHall) *isHall = false; return first + w; }
  }
  return -1;
}

uint8_t areaListRows(uint8_t region) {
  return (uint8_t)(areaHallCount(region) + wildAreaCount(region));
}

uint8_t areaPages(uint8_t region) {
  uint8_t n = areaListRows(region);
  return n ? (uint8_t)((n + AREA_ROWS - 1) / AREA_ROWS) : 1;
}

// Rows of the area list, each as wide as the glass allows at its own height --
// the same reason gymRowRect() exists. Drawing and tapping both ask this.
void areaRowRect(int i, int *x, int *y, int *w, int *h) {
  int ry = AREA_ROW_Y(i);
  int half = uiSafeHalfWidthFor(ry, ry + AREA_ROW_H) - GYM_ROW_INSET;
  if (x) *x = CX - half;
  if (y) *y = ry;
  if (w) *w = half * 2;
  if (h) *h = AREA_ROW_H;
}

// Where a wild area sits in its region's list: the page and the row on it. The
// halls come first, so this is the one answer to "which row is area a" -- a
// test that works it out for itself is a second copy of the layout.
void areaListPos(uint16_t area, uint8_t *page, uint8_t *row) {
  uint8_t region = wildAreaRegion(area);
  int k = 0;
  bool hall;
  for (int e; (e = areaListEntry(region, k, &hall)) >= 0; k++)
    if (!hall && e == area) break;
  if (page) *page = (uint8_t)(k / AREA_ROWS);
  if (row) *row = (uint8_t)(k % AREA_ROWS);
}

// The list row (hall or area, see areaHallCount) under a tap, or -1.
static int areaListRowAt(int16_t x, int16_t y) {
  uint8_t region = currentExploreRegion();
  for (int i = 0; i < AREA_ROWS; i++) {
    int rx, ry, rw, rh;
    areaRowRect(i, &rx, &ry, &rw, &rh);
    if (x < rx || x > rx + rw || y < ry || y > ry + rh) continue;
    int k = areaPage * AREA_ROWS + i;
    return k < areaListRows(region) ? k : -1;
  }
  return -1;
}

// The WILD_AREAS index under a tap on the list, or -1 (a hall, or nothing).
int areaRowAt(int16_t x, int16_t y) {
  uint8_t region = currentExploreRegion();
  int k = areaListRowAt(x, y);
  bool hall;
  int e = k < 0 ? -1 : areaListEntry(region, k, &hall);
  return (e >= 0 && !hall) ? e : -1;
}

// The hall under a tap on the list, or -1.
int areaHallAt(int16_t x, int16_t y) {
  uint8_t region = currentExploreRegion();
  int k = areaListRowAt(x, y);
  bool hall;
  int e = k < 0 ? -1 : areaListEntry(region, k, &hall);
  return (e >= 0 && hall) ? e : -1;
}

// The row on Explore's main screen that names the area and opens the list.
void exploreAreaRect(int *x, int *y, int *w, int *h) {
  if (x) *x = EXPLORE_REGION_X;
  if (y) *y = EXPLORE_AREA_Y;
  if (w) *w = EXPLORE_REGION_W;
  if (h) *h = EXPLORE_AREA_H;
}

// The big action, as wide as the glass allows at the bottom of the panel.
void exploreBtnRect(int *x, int *y, int *w, int *h) {
  int half = uiSafeHalfWidthFor(EXPLORE_BTN_Y, EXPLORE_BTN_Y + EXPLORE_BTN_H) - 14;
  if (x) *x = CX - half;
  if (y) *y = EXPLORE_BTN_Y;
  if (w) *w = half * 2;
  if (h) *h = EXPLORE_BTN_H;
}

// What a locked area or hall asks for: "REQUIRES BOULDER BADGE". The badge
// comes from BADGE_NAMES; a region whose names are not filled in yet names the
// leader instead, never a bare number. One answer for areas and halls.
void gateText(uint8_t rg, uint8_t gate, char *out, size_t n) {
  if (gate >= WILD_GATE_CHAMPION) { snprintf(out, n, "%s", T(S_AREA_REQ_CHAMP)); return; }
  uint8_t idx = (uint8_t)(gate - 1);
  const char *badge = (rg < GYM_REGIONS && idx < TRAINER_GYMS)
                          ? BADGE_NAMES[rg][idx] : nullptr;
  if (!badge && rg < GYM_REGIONS && idx < TRAINER_COUNT) badge = TRAINER_SETS[rg].list[idx].name;
  snprintf(out, n, T(S_AREA_REQUIRES), badge ? badge : "?");
}

void areaGateText(uint16_t area, char *out, size_t n) {
  gateText(wildAreaRegion(area), wildAreaGate(area), out, n);
}

// Centred text at size 2, dropping to size 1 only when it would not fit.
static void areaCentred(const char *t, int cx, int y, int maxW) {
  int size = (int)strlen(t) * 12 <= maxW ? 2 : 1;
  gfx->setTextSize(size);
  gfx->setCursor(cx - (int)strlen(t) * 3 * size, y);
  gfx->print(t);
}

// An area's name as its row shows it: "* NAME *" while a legendary's
// guaranteed meeting is due there, "! NAME !" while a fixed one-off's is
// (v3.77; the star wins if both are). A marker means a meeting for certain --
// once met, the creature falls back to the rare repeat and the marker goes.
// A locked area never gives either away.
const char *areaMarkedName(uint16_t area, bool open_) {
  static char t[24];
  const char *fmt = !open_ ? "%s"
                  : wildAreaLegendDue(area, pet) ? "* %s *"
                  : wildAreaFixedDue(area, pet) ? "! %s !" : "%s";
  snprintf(t, sizeof(t), fmt, wildAreaName(area));
  return t;
}

void areaCentredName(uint16_t area, bool open_, int cx, int y, int maxW) {
  char t[24];
  snprintf(t, sizeof(t), "%s", areaMarkedName(area, open_));
  areaCentred(t, cx, y, maxW);
}

void openAreaList() {
  uint8_t region = currentExploreRegion();
  if (!wildRegionHasAreas(region)) return;
  uint16_t a = exploreAreaOf(region);
  areaListPos(a, &areaPage, nullptr);   // open on yours
  areaListOpen = true;
}

// The second line of an area's row: its band when it can be explored, else
// why not -- the badge it needs, a missing pack, or no valid sprites (the
// catch-all, wildAreaState()). One answer for the list and the Explore row.
void areaStatusText(uint16_t a, char *buf, size_t n) {
  if (!wildAreaUnlocked(a, pet)) { areaGateText(a, buf, n); return; }
  switch (wildAreaState(a, wildTimeBand(exploreHour()), pet)) {
    case WILD_AREA_LIVE: {
      int len = snprintf(buf, n, T(S_AREA_LV_FMT), wildAreaLvMin(a), wildAreaLvMax(a));
      // A Galar Wild Area zone says today's weather: it decides who is out.
      int8_t wx = wildAreaWeather(a, pet);
      if (wx >= 0 && len > 0 && (size_t)len < n)
        len += snprintf(buf + len, n - len, " %s", T((StrId)(S_WX_CLEAR + wx)));
      // Today's swarm, after the weather (v3.78).
      if (wildSwarmAt(a, pet) >= 0 && len > 0 && (size_t)len < n)
        snprintf(buf + len, n - len, " %s", T(S_SWARM));
      break;
    }
    case WILD_AREA_NEEDS_PACK: snprintf(buf, n, "%s", T(S_NEED_PACK)); break;
    default:                   snprintf(buf, n, "%s", T(S_AREA_NO_SPRITES)); break;
  }
}

void areaListTap(int16_t x, int16_t y) {
  int h = areaHallAt(x, y);
  if (h >= 0) {
    if (!hallUnlocked((uint8_t)h, pet)) { sfxPlay(SFX_DENY); return; }
    openHall((uint8_t)h);
    sfxPlay(SFX_TAP);
    return;
  }
  int a = areaRowAt(x, y);
  if (a < 0) return;
  if (!wildAreaUnlocked((uint16_t)a, pet) ||
      wildAreaState((uint16_t)a, wildTimeBand(exploreHour()), pet) != WILD_AREA_LIVE) {
    sfxPlay(SFX_DENY);
    return;
  }
  exploreAreaPick[wildAreaRegion((uint16_t)a)] = (uint16_t)(a + 1);
  areaListOpen = false;   // back to Explore, with the area named on its row
  sfxPlay(SFX_TAP);
}

void renderAreaList() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  uint8_t region = currentExploreRegion();
  const char *title = REGIONS[region].name;
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(title) * 9, 52);
  gfx->print(title);
  uint8_t when = wildTimeBand(exploreHour());
  uint16_t chosen = exploreAreaOf(region);
  for (int i = 0; i < AREA_ROWS; i++) {
    int k = areaPage * AREA_ROWS + i;
    bool isHall;
    int e = areaListEntry(region, k, &isHall);
    if (e < 0) break;
    int rx, ry, rw, rh;
    areaRowRect(i, &rx, &ry, &rw, &rh);
    if (isHall) {          // a hall: its name, then the coins, its best or its gate
      uint8_t hl = (uint8_t)e;
      bool open_ = hallUnlocked(hl, pet);
      gfx->fillRoundRect(rx, ry, rw, rh, 12, UI_BG_DAY);
      gfx->drawRoundRect(rx, ry, rw, rh, 12, open_ ? UI_INK : UI_TRACK);
      gfx->setTextColor(open_ ? UI_INK : UI_INK_SOFT);
      areaCentred(hallName(hl), CX, ry + 22, rw - 16);
      char sub[40];
      if (hallIsBeach(hl)) snprintf(sub, sizeof(sub), T(S_SURF_BEST_FMT), pet.surfHi);
      else if (open_) snprintf(sub, sizeof(sub), T(S_GC_COINS_FMT), pet.coins);
      else gateText(hallRegion(hl), hallGate(hl), sub, sizeof(sub));
      areaCentred(sub, CX, ry + 56, rw - 16);
      continue;
    }
    uint16_t a = (uint16_t)e;
    bool open_ = wildAreaUnlocked(a, pet);
    bool live = open_ && wildAreaState(a, when, pet) == WILD_AREA_LIVE;
    gfx->fillRoundRect(rx, ry, rw, rh, 12, UI_BG_DAY);
    gfx->drawRoundRect(rx, ry, rw, rh, 12, live ? UI_INK : UI_TRACK);
    if (a == chosen && live) {   // the one EXPLORE will look in
      gfx->drawRoundRect(rx + 1, ry + 1, rw - 2, rh - 2, 11, UI_BAR_OK);
      gfx->drawRoundRect(rx + 2, ry + 2, rw - 4, rh - 4, 10, UI_BAR_OK);
    }
    gfx->setTextColor(live ? UI_INK : UI_INK_SOFT);
    areaCentredName(a, open_, CX, ry + 22, rw - 16);
    char sub[40];
    areaStatusText(a, sub, sizeof(sub));
    gfx->setTextColor(live ? UI_INK : UI_INK_SOFT);
    areaCentred(sub, CX, ry + 56, rw - 16);
  }
  uiChrome();
  gfx->flush();
}

// ---------- the hidden screens (v3.59, v3.60) ----------
// Opened only by a secret code (codes.h). SETTINGS is a rim-paged list of the
// rule toggles in settings.h, CHEATS of the cheats in cheats.h, both laid out
// like the area list (areaRowRect).
bool codesOpen = false;
bool codesCheats = false;   // which of the two lists is open
uint8_t codesPage = 0;
static_assert(S_SET_LAST - S_SET_FIRST + 1 == SET_COUNT, "a setting without its name, or a name without its setting");
static_assert(S_CHEAT_LAST - S_CHEAT_FIRST + 1 == CHEAT_COUNT, "a cheat without its name, or a name without its cheat");

// The settings the screen offers, as bit indices: every one but the retired
// (SET_RETIRED; their bits stay reserved, the list being saved append-only).
static uint8_t codesSetBit(uint8_t row) {
  for (uint8_t b = 0; b < SET_COUNT; b++)
    if (!(SET_RETIRED & (1u << b)) && row-- == 0) return b;
  return 0xFF;
}
static uint8_t codesRows() {
  if (codesCheats) return CHEAT_COUNT;
  uint8_t n = 0;
  for (uint8_t b = 0; b < SET_COUNT; b++) if (!(SET_RETIRED & (1u << b))) n++;
  return n;
}

// A cheat row's second line: a toggle says ON/OFF, a one-shot asks to be used.
static StrId cheatStatus(uint8_t id) {
  if (id == CHEAT_UNLIMITED_PP) return (cheatToggles & CT_UNLIMITED_PP) ? S_SET_ON : S_SET_OFF;
  if (id == CHEAT_ALL_AREAS) return (cheatToggles & CT_ALL_AREAS) ? S_SET_ON : S_SET_OFF;
  return S_CHEAT_USE;
}
uint8_t codesPages() { return (uint8_t)((codesRows() + AREA_ROWS - 1) / AREA_ROWS); }

void renderCodes() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  areaCentred(T(codesCheats ? S_CODE_CHEATS : S_CODE_SETTINGS), CX, 60, 300);
  for (int i = 0; i < AREA_ROWS; i++) {
    int k = codesPage * AREA_ROWS + i;
    if (k >= codesRows()) break;
    int rx, ry, rw, rh;
    areaRowRect(i, &rx, &ry, &rw, &rh);
    if (codesCheats) {
      StrId st = cheatStatus((uint8_t)k);
      gfx->fillRoundRect(rx, ry, rw, rh, 12, UI_BG_DAY);
      gfx->drawRoundRect(rx, ry, rw, rh, 12, st == S_SET_ON ? UI_BAR_OK : UI_INK);
      gfx->setTextColor(UI_INK);
      areaCentred(T((StrId)(S_CHEAT_FIRST + k)), CX, ry + 22, rw - 16);
      gfx->setTextColor(st == S_SET_ON ? UI_BAR_OK : UI_INK_SOFT);
      areaCentred(T(st), CX, ry + 56, rw - 16);
      continue;
    }
    uint8_t b = codesSetBit((uint8_t)k);
    bool on = gameSettings & (1u << b);
    gfx->fillRoundRect(rx, ry, rw, rh, 12, UI_BG_DAY);
    gfx->drawRoundRect(rx, ry, rw, rh, 12, on ? UI_BAR_OK : UI_INK);
    gfx->setTextColor(UI_INK);
    areaCentred(T((StrId)(S_SET_FIRST + b)), CX, ry + 22, rw - 16);
    gfx->setTextColor(on ? UI_BAR_OK : UI_INK_SOFT);
    areaCentred(T(on ? S_SET_ON : S_SET_OFF), CX, ry + 56, rw - 16);
  }
  uiChrome();
  gfx->flush();
}

// The row under a tap (a cheat's id; a setting's row, codesSetBit() gives its
// bit), or -1. Drawing and tapping both
// lay out through areaRowRect().
int codesRowAt(int16_t x, int16_t y) {
  for (int i = 0; i < AREA_ROWS; i++) {
    int rx, ry, rw, rh;
    areaRowRect(i, &rx, &ry, &rw, &rh);
    if (x < rx || x > rx + rw || y < ry || y > ry + rh) continue;
    int k = codesPage * AREA_ROWS + i;
    return k < codesRows() ? k : -1;
  }
  return -1;
}

// One cheat, used: THE one place a cheat acts (the screen and tests call it).
bool cheatApply(uint8_t id) {
  bool did;
  if (id == CHEAT_MASTERBALL) did = bag.add(IT_MASTERBALL, 1);
  else if (id == CHEAT_LEGEND) did = cheatLegendNext = true;
  else return pet.applyCheat(id);   // marks and saves itself
  if (did) { pet.noteCheat(id); pet.flushSave(); }
  return did;
}

void codesTap(int16_t x, int16_t y) {
  int k = codesRowAt(x, y);
  if (k < 0) return;
  if (codesCheats) {
    sfxPlay(cheatApply((uint8_t)k) ? SFX_MEDAL : SFX_DENY);
    return;
  }
  uint16_t bit = (uint16_t)(1u << codesSetBit((uint8_t)k));
  pet.setSetting(bit, !(gameSettings & bit));
  pet.flushSave();
  sfxPlay(SFX_TAP);
}

// THE one place a secret code does anything: the Memory game and `CODE <name>`
// on the console both land here. A hall opened this way is opened once, for
// this visit; the area list still asks hallsIn(), so it does not appear there.
void codeApply(uint8_t id) {
  switch (id) {
    case CODE_CELADON: case CODE_GOLDENROD: case CODE_SURF:
      miniGame = MG_NONE;
      trainOpen = false;
      uiTileGo(uiTileOf(SCR_EXPLORE));
      openHall(id == CODE_CELADON ? HALL_CELADON : id == CODE_GOLDENROD ? HALL_GOLDENROD : HALL_BEACH);
      break;
    case CODE_ZONE:            // the Battle Zone for this visit, no marks (v4.03)
      miniGame = MG_NONE;
      trainOpen = false;
      uiTileGo(uiTileOf(SCR_PLAZA));
      zoneViaCode = true;
      zoneOpen = true;
      zoneMode = ZM_HOME;
      break;
    case CODE_SETTINGS: case CODE_CHEATS:
      miniGame = MG_NONE;
      codesOpen = true;
      codesCheats = id == CODE_CHEATS;
      codesPage = 0;
      break;
    default: break;
  }
}

// ---------- the Game Corners (v3.53) ----------
// The rules are gamecorner.cpp's; this is the screen. A hall is opened from the
// top of its region's area list and backs out to it.

void openHall(uint8_t h) {
  hallOpen = (uint8_t)(h + 1);
  hallMode = HM_MENU;
  hallPage = 0;
  hallConfirm = 0;
  hallBuyConfirm = false;
  hallMsg[0] = 0;
  slotShown = SLOT_REELS;
  cardShown = -1;
  slotVisit(h);   // walking in: Red picks its lucky machine for the visit
  if (hallIsBeach(h)) surfStart();
}

// Down (or across) is one level up: a question first, then a game back to
// the hall's menu, then the hall back to the area list. A spin under way is
// settled first, so leaving can never lose a win.
void hallBack() {
  if (hallMode == HM_SURF) { surfPay(); hallOpen = 0; return; }   // leaving keeps what was earned
  if (hallConfirm || hallBuyConfirm) { hallConfirm = 0; hallBuyConfirm = false; return; }
  if (hallMode == HM_SLOTS && slotShown < SLOT_REELS) {
    slotShown = SLOT_REELS;
    if (slotRes.win) pet.addCoins(slotRes.win);
  }
  if (hallMode != HM_MENU) { hallMode = HM_MENU; hallMsg[0] = 0; return; }
  hallOpen = 0;
}

// The menu's buttons: SLOTS, CARD FLIP (Goldenrod only), PRIZES, BUY 50.
enum : uint8_t { HB_SLOTS, HB_CARDS, HB_PRIZES, HB_BUY, HB_COUNT };
static uint8_t hallButtons(uint8_t h, uint8_t *out) {   // out: HB_COUNT entries
  uint8_t n = 0;
  out[n++] = HB_SLOTS;
  if (hallHasCards(h)) out[n++] = HB_CARDS;
  out[n++] = HB_PRIZES;
  out[n++] = HB_BUY;
  return n;
}

// Four finger-sized cells in a 2x2 grid, inside the glass at every corner.
#define HALL_BTN_W 150
#define HALL_BTN_H UI_TAP_FINGER
void hallBtnRect(int i, int *x, int *y, int *w, int *h) {
  if (x) *x = (i & 1) ? CX + 6 : CX - 6 - HALL_BTN_W;
  if (y) *y = 176 + (i >> 1) * (HALL_BTN_H + 8);
  if (w) *w = HALL_BTN_W;
  if (h) *h = HALL_BTN_H;
}
static_assert(176 + 2 * (HALL_BTN_H + 8) - 8 <= 400, "hall buttons must stay above the tile dots");

static bool hallIn(int16_t x, int16_t y, int rx, int ry, int rw, int rh) {
  return x >= rx && x <= rx + rw && y >= ry && y <= ry + rh;
}

// One big action button at the bottom (SPIN/STOP, FLIP), and a bet/selector
// row above it -- the slots and the cards share the layout.
void hallActionRect(int *x, int *y, int *w, int *h) {
  if (x) *x = CX - 110;
  if (y) *y = 330;
  if (w) *w = 220;
  if (h) *h = 76;
}
void hallSelRect(int i, int *x, int *y, int *w, int *h) {   // 0 left, 1 right
  if (x) *x = i ? CX + 6 : CX - 6 - 150;
  if (y) *y = 232;
  if (w) *w = 150;
  if (h) *h = UI_TAP_FINGER;
}

// Prize rows reuse the area list's geometry: three finger-height rows a page.
uint8_t hallPrizePages() {
  uint8_t n = hallOpen ? hallPrizeCount((uint8_t)(hallOpen - 1)) : 0;
  return n ? (uint8_t)((n + AREA_ROWS - 1) / AREA_ROWS) : 1;
}

// Whether a prize can be had right now, and if not why: the ONE answer the
// list's colours, its tap and the YES button all ask.
enum : uint8_t { PZ_OK, PZ_DEAR, PZ_OWNED, PZ_NO_ROOM, PZ_NO_PACK };
uint8_t hallPrizeState(uint8_t h, uint8_t i) {
  const Prize &pz = hallPrize(h, i);
  if (pz.kind == PRIZE_TM) {
    if (pet.hasTm((uint8_t)pz.what)) return PZ_OWNED;
  } else {
    // a creature whose pack is missing would draw as a number forever
    if (!regionAvailable(regionOfDex((int16_t)pz.what)) || !speciesHasArt((int16_t)pz.what))
      return PZ_NO_PACK;
    if (!roomFor((int16_t)pz.what)) return PZ_NO_ROOM;
  }
  return pet.coins >= pz.price ? PZ_OK : PZ_DEAR;
}

static void prizeLabel(const Prize &pz, char *buf, size_t n) {
  if (pz.kind == PRIZE_TM) snprintf(buf, n, "TM %s", moveName((uint8_t)pz.what));
  else snprintf(buf, n, "%s Lv.%u", DEX_TBL[pz.what].name, pz.level);
}

static void hallTitle(const char *t) {
  gfx->fillRoundRect(58, 28, 350, 50, 14, UI_BG_DAY);
  gfx->drawRoundRect(58, 28, 350, 50, 14, UI_INK);
  gfx->setTextColor(UI_INK);
  int size = (int)strlen(t) * 12 <= 330 ? 2 : 1;
  gfx->setTextSize(size);
  gfx->setCursor(CX - (int)strlen(t) * 3 * size, 46);
  gfx->print(t);
}

static void hallButton(int x, int y, int w, int h, const char *t, bool live) {
  gfx->fillRoundRect(x, y, w, h, 14, live ? UI_BAR_OK : UI_TRACK);
  gfx->drawRoundRect(x, y, w, h, 14, UI_INK);
  gfx->setTextColor(live ? UI_BG_DAY : 0x8410);
  int size = (int)strlen(t) * 12 <= w - 12 ? 2 : 1;
  gfx->setTextSize(size);
  gfx->setCursor(x + w / 2 - (int)strlen(t) * 3 * size, y + h / 2 - 4 * size);
  gfx->print(t);
}

static void drawGcArt(const uint8_t *idx, const uint16_t *pal, int px, int x, int y, int sc) {
  for (int r = 0; r < px; r++)
    for (int c = 0; c < px; c++) {
      uint8_t v = idx[r * px + c];
      if (v == 0xFF) continue;
      gfx->fillRect(x + c * sc, y + r * sc, sc, sc, pal[v & 3]);
    }
}

static void hallCoinsLine(int y) {
  char t[48];
  snprintf(t, sizeof(t), T(S_GC_COINS_FMT), pet.coins);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(t) * 9, y);
  gfx->print(t);
}

static void hallMsgLine(int y) {
  if (!hallMsg[0]) return;
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(hallMsg) * 6, y);
  gfx->print(hallMsg);
}

// A reel's symbol, with the hall's own art and palette.
static void drawReelSymbol(uint8_t h, uint8_t sym, int x, int y) {
  if (h == HALL_CELADON) drawGcArt(GC_RED_REEL[sym % 6], GC_RED_PAL, GC_REEL_PX, x, y, 3);
  else drawGcArt(GC_GS_REEL[sym % 6], GC_GS_PAL, GC_REEL_PX, x, y, 3);
}

#define REEL_X(i) (CX - 82 + (i) * 58)   // 48 px symbols, 10 px apart
#define REEL_Y 88

// The machine's two buttons side by side under the reels, finger-sized:
// BET on the left, SPIN/STOP on the right.
void slotBtnRect(int i, int *x, int *y, int *w, int *h) {
  if (x) *x = i ? CX + 6 : CX - 6 - 150;
  if (y) *y = 262;
  if (w) *w = 150;
  if (h) *h = UI_TAP_FINGER;
}

static void renderHallSlots(uint8_t h) {
  const SlotMachine &m = slotMachine(h);
  uint32_t now = millis();
  for (int r = 0; r < SLOT_REELS; r++) {
    int x = REEL_X(r) - 4;
    gfx->fillRoundRect(x, REEL_Y - 4, 56, 3 * 48 + 8, 8, UI_WHITE);
    gfx->drawRoundRect(x, REEL_Y - 4, 56, 3 * 48 + 8, 8, UI_INK);
    // revealed reels show their stop; the rest roll
    uint8_t stop = (slotShown == SLOT_REELS || r < slotShown)
                       ? slotRes.stop[r]
                       : (uint8_t)((now / 90 + r * 5) % m.len);
    for (int row = -1; row <= 1; row++)
      drawReelSymbol(h, slotSymbol(m, (uint8_t)r, stop, (int8_t)row), REEL_X(r), REEL_Y + (row + 1) * 48);
  }
  // the middle line, and the outer lines a bigger bet adds
  gfx->drawFastHLine(REEL_X(0) - 10, REEL_Y + 72, 3 * 58 + 12, UI_BAR_BAD);
  if (slotBet >= 2) {
    gfx->drawFastHLine(REEL_X(0) - 10, REEL_Y + 24, 3 * 58 + 12, UI_BAR_WARN);
    gfx->drawFastHLine(REEL_X(0) - 10, REEL_Y + 120, 3 * 58 + 12, UI_BAR_WARN);
  }
  hallMsgLine(REEL_Y + 3 * 48 + 14);
  int x, y, w, hh;
  slotBtnRect(0, &x, &y, &w, &hh);
  char bt[24];
  snprintf(bt, sizeof(bt), T(S_GC_BET_FMT), slotBet);
  hallButton(x, y, w, hh, bt, slotShown == SLOT_REELS);
  slotBtnRect(1, &x, &y, &w, &hh);
  bool spinning = slotShown < SLOT_REELS;
  hallButton(x, y, w, hh, T(spinning ? S_GC_STOP : S_GC_SPIN), spinning || pet.coins >= slotBet);
}

static void slotsTap(uint8_t h, int16_t tx, int16_t ty) {
  int x, y, w, hh;
  slotBtnRect(1, &x, &y, &w, &hh);
  if (hallIn(tx, ty, x, y, w, hh)) {
    if (slotShown < SLOT_REELS) {          // STOP the next reel
      slotShown++;
      sfxPlay(SFX_TAP);
      if (slotShown == SLOT_REELS) {
        if (slotRes.win) {
          pet.addCoins(slotRes.win);
          snprintf(hallMsg, sizeof(hallMsg), T(S_GC_WIN_FMT), slotRes.win);
          sfxPlay(SFX_MEDAL);
        } else {
          snprintf(hallMsg, sizeof(hallMsg), "%s", T(S_GC_NOLUCK));
        }
      }
      return;
    }
    if (!pet.spendCoins(slotBet)) {         // SPIN
      sfxPlay(SFX_DENY);
      snprintf(hallMsg, sizeof(hallMsg), "%s", T(S_GC_NEED_COINS));
      return;
    }
    slotRes = slotSpin(slotSess, slotBet);
    slotShown = 0;
    hallMsg[0] = 0;
    sfxPlay(SFX_TAP);
    return;
  }
  slotBtnRect(0, &x, &y, &w, &hh);
  if (hallIn(tx, ty, x, y, w, hh) && slotShown == SLOT_REELS) {
    slotBet = (uint8_t)(slotBet % SLOT_MAX_BET + 1);
    sfxPlay(SFX_TAP);
  }
}

// Card flip's column above the guess boxes (v3.67): the card, the cards-left
// line, the result line. One answer, because v3.53 drew the result at y 246,
// UNDER the guess boxes that start at 232, so a win or a miss was never seen.
void hallCardsLayout(int *cardY, int *cardH, int *leftY, int *msgY) {
  if (cardY) *cardY = 84;
  if (cardH) *cardH = 106;
  if (leftY) *leftY = 84 + 106 + 4;
  if (msgY) *msgY = 84 + 106 + 4 + 8 + 6;
}

static void renderHallCards() {
  // the card just turned over, or the back of the deck
  int cy, ch, leftY, msgY;
  hallCardsLayout(&cy, &ch, &leftY, &msgY);
  int cx = CX - 54;
  gfx->fillRoundRect(cx, cy, 108, ch, 12, cardShown >= 0 ? UI_WHITE : UI_BAR_BAD);
  gfx->drawRoundRect(cx, cy, 108, ch, 12, UI_INK);
  if (cardShown >= 0) {
    drawGcArt(GC_CARD[cardCreature((uint8_t)cardShown)], GC_CARD_PAL, GC_CARD_PX, cx + 18, cy + 28, 3);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(3);
    gfx->setCursor(cx + 8, cy + 6);
    char num[4];   // a string, not print(int): the emulator's print() takes chars
    snprintf(num, sizeof(num), "%u", cardNumber((uint8_t)cardShown));
    gfx->print(num);
  }
  char left[32];
  snprintf(left, sizeof(left), T(S_GC_LEFT_FMT), cardDeck.left ? cardDeck.left : CARD_DECK);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(left) * 3, leftY);
  gfx->print(left);
  hallMsgLine(msgY);

  int x, y, w, hh;
  // the creature guess: ANY or a picture; the number guess: ANY or 1-6. Each
  // box says which it is: tapping one steps through its choices.
  static const StrId CAPTION[2] = { S_GC_PICK_MON, S_GC_PICK_NUM };
  for (int i = 0; i < 2; i++) {
    hallSelRect(i, &x, &y, &w, &hh);
    gfx->fillRoundRect(x, y, w, hh, 14, UI_BG_DAY);
    gfx->drawRoundRect(x, y, w, hh, 14, UI_INK);
    gfx->setTextColor(UI_INK_SOFT); gfx->setTextSize(1);
    gfx->setCursor(x + w / 2 - (int)strlen(T(CAPTION[i])) * 3, y + 6);
    gfx->print(T(CAPTION[i]));
  }
  hallSelRect(0, &x, &y, &w, &hh);
  if (cardGuessC == CARD_ANY) {
    gfx->setTextColor(UI_INK); gfx->setTextSize(2);
    gfx->setCursor(x + w / 2 - (int)strlen(T(S_GC_ANY)) * 6, y + hh / 2 - 4);
    gfx->print(T(S_GC_ANY));
  } else {
    drawGcArt(GC_CARD[cardGuessC], GC_CARD_PAL, GC_CARD_PX, x + w / 2 - 36, y + hh / 2 - 30, 3);
  }
  hallSelRect(1, &x, &y, &w, &hh);
  gfx->setTextColor(UI_INK);
  if (cardGuessN == CARD_ANY) {
    gfx->setTextSize(2);
    gfx->setCursor(x + w / 2 - (int)strlen(T(S_GC_ANY)) * 6, y + hh / 2 - 4);
    gfx->print(T(S_GC_ANY));
  } else {
    gfx->setTextSize(5);
    gfx->setCursor(x + w / 2 - 15, y + hh / 2 - 14);
    char num[4];
    snprintf(num, sizeof(num), "%d", cardGuessN);
    gfx->print(num);
  }
  // what the guess pays, on the button that makes it
  bool guess = cardGuessC != CARD_ANY || cardGuessN != CARD_ANY;
  char act[32];
  if (guess) {
    uint16_t pays = cardGuessC != CARD_ANY && cardGuessN != CARD_ANY ? 72 : cardGuessC != CARD_ANY ? 12 : 18;
    snprintf(act, sizeof(act), "%s  ", T(S_GC_FLIP));
    snprintf(act + strlen(act), sizeof(act) - strlen(act), T(S_GC_PAYS_FMT), pays);
  } else {
    snprintf(act, sizeof(act), "%s", T(S_GC_GUESS));
  }
  hallActionRect(&x, &y, &w, &hh);
  hallButton(x, y, w, hh, act, guess && pet.coins >= CARD_BET);
}

static void cardsTap(int16_t tx, int16_t ty) {
  int x, y, w, hh;
  hallSelRect(0, &x, &y, &w, &hh);
  if (hallIn(tx, ty, x, y, w, hh)) {        // ANY, then each creature in turn
    cardGuessC = cardGuessC >= 3 ? CARD_ANY : (int8_t)(cardGuessC + 1);
    sfxPlay(SFX_TAP);
    return;
  }
  hallSelRect(1, &x, &y, &w, &hh);
  if (hallIn(tx, ty, x, y, w, hh)) {        // ANY, then 1-6
    cardGuessN = cardGuessN == CARD_ANY ? 1 : cardGuessN >= 6 ? CARD_ANY : (int8_t)(cardGuessN + 1);
    sfxPlay(SFX_TAP);
    return;
  }
  hallActionRect(&x, &y, &w, &hh);
  if (!hallIn(tx, ty, x, y, w, hh)) return;
  if (cardGuessC == CARD_ANY && cardGuessN == CARD_ANY) { sfxPlay(SFX_DENY); return; }
  if (!pet.spendCoins(CARD_BET)) {
    sfxPlay(SFX_DENY);
    snprintf(hallMsg, sizeof(hallMsg), "%s", T(S_GC_NEED_COINS));
    return;
  }
  uint8_t c = cardDeck.draw();
  cardShown = (int8_t)c;
  uint16_t win = cardPayout(cardGuessC, cardGuessN, c);
  if (win) {
    pet.addCoins(win);
    snprintf(hallMsg, sizeof(hallMsg), T(S_GC_WIN_FMT), win);
    sfxPlay(SFX_MEDAL);
  } else {
    snprintf(hallMsg, sizeof(hallMsg), "%s", T(S_GC_NOLUCK));
    sfxPlay(SFX_TAP);
  }
}

static void renderHallPrizes(uint8_t h) {
  uint8_t n = hallPrizeCount(h);
  if (hallPage >= hallPrizePages()) hallPage = 0;
  for (int i = 0; i < AREA_ROWS; i++) {
    int k = hallPage * AREA_ROWS + i;
    if (k >= n) break;
    const Prize &pz = hallPrize(h, (uint8_t)k);
    uint8_t st = hallPrizeState(h, (uint8_t)k);
    int rx, ry, rw, rh;
    areaRowRect(i, &rx, &ry, &rw, &rh);
    gfx->fillRoundRect(rx, ry, rw, rh, 12, st == PZ_OK ? UI_BAR_OK : UI_BG_DAY);
    gfx->drawRoundRect(rx, ry, rw, rh, 12, st == PZ_OK ? UI_INK : UI_TRACK);
    gfx->setTextColor(st == PZ_OK ? UI_BG_DAY : UI_INK_SOFT);
    char t[40];
    prizeLabel(pz, t, sizeof(t));
    areaCentred(t, CX, ry + 22, rw - 16);
    switch (st) {
      case PZ_OWNED:   snprintf(t, sizeof(t), "%s", T(S_GC_OWNED)); break;
      case PZ_NO_ROOM: snprintf(t, sizeof(t), "%s", T(S_GC_NO_ROOM)); break;
      case PZ_NO_PACK: snprintf(t, sizeof(t), "%s", T(S_NEED_PACK)); break;
      default:         snprintf(t, sizeof(t), T(S_GC_PRICE_FMT), pz.price); break;
    }
    areaCentred(t, CX, ry + 56, rw - 16);
  }
}

static void prizesTap(uint8_t h, int16_t tx, int16_t ty) {
  for (int i = 0; i < AREA_ROWS; i++) {
    int rx, ry, rw, rh;
    areaRowRect(i, &rx, &ry, &rw, &rh);
    if (!hallIn(tx, ty, rx, ry, rw, rh)) continue;
    int k = hallPage * AREA_ROWS + i;
    if (k >= hallPrizeCount(h)) return;
    if (hallPrizeState(h, (uint8_t)k) != PZ_OK) { sfxPlay(SFX_DENY); return; }
    hallConfirm = (uint8_t)(k + 1);
    sfxPlay(SFX_TAP);
    return;
  }
}

// YES on a prize: asks hallPrizeState() again, since anything may have moved
// between the tap and the answer.
static void hallTakePrize(uint8_t h, uint8_t k) {
  if (hallPrizeState(h, k) != PZ_OK) { sfxPlay(SFX_DENY); return; }
  const Prize &pz = hallPrize(h, k);
  char t[40];
  prizeLabel(pz, t, sizeof(t));
  if (pz.kind == PRIZE_TM) {
    if (!pet.spendCoins(pz.price)) { sfxPlay(SFX_DENY); return; }
    pet.giveTm((uint8_t)pz.what);
  } else {
    PartyMon m = prizeToPartyMon(pz, pet);
    if (!storeNewCreature(m)) { sfxPlay(SFX_DENY); return; }
    pet.spendCoins(pz.price);
    snprintf(t, sizeof(t), "%s", DEX_TBL[pz.what].name);
  }
  snprintf(hallMsg, sizeof(hallMsg), T(S_GC_GOT_FMT), t);
  sfxPlay(SFX_MEDAL);
}

void hallTap(int16_t x, int16_t y) {
  uint8_t h = (uint8_t)(hallOpen - 1);
  if (hallConfirm || hallBuyConfirm) {
    int b1Top, b1Bot, b2Top, b2Bot;
    uiConfirmRects(&b1Top, &b1Bot, &b2Top, &b2Bot);
    bool inX = (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W);
    if (inX && y >= b1Top && y <= b1Bot) {           // YES
      if (hallBuyConfirm) {
        if (pet.coins + COINS_PER_BUY > COINS_CAP) {
          sfxPlay(SFX_DENY);
          snprintf(hallMsg, sizeof(hallMsg), "%s", T(S_GC_COIN_CAP));
        } else if (pet.spendWallet(COINS_BUY_PRICE)) {
          pet.addCoins(COINS_PER_BUY);
          sfxPlay(SFX_TAP);
          hallMsg[0] = 0;
        } else {
          sfxPlay(SFX_DENY);
        }
      } else {
        hallTakePrize(h, (uint8_t)(hallConfirm - 1));
      }
      hallConfirm = 0;
      hallBuyConfirm = false;
    } else if (inX && y >= b2Top && y <= b2Bot) {     // NO
      hallConfirm = 0;
      hallBuyConfirm = false;
    }
    return;
  }
  switch (hallMode) {
    case HM_SURF:   surfTap(x, y); return;
    case HM_SLOTS:  slotsTap(h, x, y); return;
    case HM_CARDS:  cardsTap(x, y); return;
    case HM_PRIZES: prizesTap(h, x, y); return;
    default: break;
  }
  uint8_t btn[HB_COUNT];
  uint8_t n = hallButtons(h, btn);
  for (uint8_t i = 0; i < n; i++) {
    int bx, by, bw, bh;
    hallBtnRect(i, &bx, &by, &bw, &bh);
    if (!hallIn(x, y, bx, by, bw, bh)) continue;
    sfxPlay(SFX_TAP);
    hallMsg[0] = 0;
    switch (btn[i]) {
      case HB_SLOTS:  hallMode = HM_SLOTS; slotShown = SLOT_REELS; slotSess = slotSit(h); break;
      case HB_CARDS:  hallMode = HM_CARDS; cardShown = -1; break;
      case HB_PRIZES: hallMode = HM_PRIZES; hallPage = 0; break;
      case HB_BUY:
        if (pet.wallet < COINS_BUY_PRICE) {
          sfxPlay(SFX_DENY);
          snprintf(hallMsg, sizeof(hallMsg), T(S_WALLET_FMT), (unsigned long)pet.wallet);
        } else {
          hallBuyConfirm = true;
        }
        break;
    }
    return;
  }
}

// ---------- Surfing Pikachu (v3.54) ----------
// The rules are surf.cpp's. The board is steered by tilt -- the same sensor,
// calibration and axis mapping (tiltToScreen) as Tilt Maze; without a sensor a
// tap on the left or right half leans the board for a moment instead.

void surfStart() {
  hallMode = HM_SURF;
  surfRun.start();
  surfLast = millis();
  surfPaid = surfNewBest = false;
  surfCoinsWon = 0;
  surfTouch = 0;
  surfTouchUntil = 0;
  surfSensor = tiltLevel(&surfTilt0x, &surfTilt0y);   // Tilt Maze's calibration: as held = level
}

// The board's input, -1..1, positive = nose up. Pikachu travels right to left
// (v3.67, as in Yellow), so the LEFT side is forward: holding it, or tilting
// the panel that way, puts the nose down. A held side wins over the sensor --
// on v3.54 a board with a sensor ignored every touch.
float surfInput(uint32_t now) {
  if (timerRunning(now, surfTouchUntil)) return surfTouch;
  if (surfSensor) {
    float ax, ay;
    if (tiltRead(surfTilt0x, surfTilt0y, &ax, &ay)) {
      float v = ax * 2.0f;
      return v > 1 ? 1 : v < -1 ? -1 : v;
    }
  }
  return 0;
}

// THE lean a touch at x gives: the left (forward) half nose down, the right
// half nose up. The held finger and the tap both ask this.
float surfLeanAt(int16_t x) { return x < CX ? -SURF_LEAN : SURF_LEAN; }
// Where the sea and Pikachu are drawn: the rules' "ahead" is to the LEFT.
int surfScreenX(float aheadPx) { return 465 - (int)aheadPx; }

// What the run earned, paid ONCE: at the Goal, or on leaving early (the
// training games' rule -- nothing earned is ever thrown away).
void surfPay() {
  if (surfPaid) return;
  surfPaid = true;
  uint32_t sc = surfRun.score;
  surfCoinsWon = surfCoins(sc);
  pet.addCoins(surfCoinsWon);
  if (sc > pet.surfHi) {
    pet.surfHi = (uint16_t)(sc > 0xFFFF ? 0xFFFF : sc);
    surfNewBest = sc > 0;
  }
  // joy and bond; it saves, and the coins and the best score ride in the same
  // player checkpoint (addCoins() has already marked it)
  pet.playJoyGame(surfJoyScore(sc));
}

// One frame of the ride, stepped by the real frame time.
void surfFrame(uint32_t now) {
  if (surfRun.over()) { surfPay(); return; }
  uint32_t dt = now - surfLast;
  surfLast = now;
  surfRun.step(dt, surfInput(now));
  if (surfRun.over()) { surfPay(); sfxPlay(SFX_MEDAL); }
}

void surfTap(int16_t x, int16_t) {
  if (surfRun.over()) { hallOpen = 0; return; }   // the result screen: back to the list
  surfTouch = surfLeanAt(x);
  surfTouchUntil = millis() + 400;
}

// The finger on the ride (v3.67), read every poll like Berry Catch's basket:
// held on a side, the board leans that way; a press in the top strip leaves,
// keeping what was earned; at the Goal any press goes back to the list.
void surfHold(bool pressed, bool fresh, int16_t x, int16_t y) {
  if (!pressed) return;
  lastInteract = millis();
  if (fresh && surfRun.over()) { hallOpen = 0; return; }
  if (fresh && y < 72) { hallBack(); return; }
  surfTouch = surfLeanAt(x);
  surfTouchUntil = millis() + 150;   // a poll every 20 ms keeps it held
}

static void renderSurf() {
  uint32_t now = millis();
  surfFrame(now);
  // sky, then the sea column by column from its surface down
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, 0x9EDF);
  for (int x = 0; x < 466; x += 2) {
    int sy = (int)(SURF_SEA_Y - surfHeight(surfRun.worldX + (465 - x)));
    if (sy < 0) sy = 0;
    gfx->fillRect(x, sy, 2, 466 - sy, 0x2B5F);
    gfx->fillRect(x, sy, 2, 3, UI_WHITE);           // the foam on the crest
  }
  // Pikachu: the frame by the board's angle, nose up (0) to nose down (4)
  int fr = 2 - (int)lroundf(surfRun.angle / 0.45f);
  if (fr < 0) fr = 0;
  if (fr > GC_SURF_FRAMES - 1) fr = GC_SURF_FRAMES - 1;
  int px = surfScreenX(SURF_PIKA_X) - 36, py = (int)surfRun.y - 60;
  drawGcArt(GC_SURF[fr], GC_SURF_PAL, GC_SURF_PX, px, py, 3);
  // the score and the clock in the title pill
  char t[40];
  uint32_t left = surfRun.elapsed >= SURF_RUN_MS ? 0 : (SURF_RUN_MS - surfRun.elapsed + 999) / 1000;
  snprintf(t, sizeof(t), T(S_SURF_SCORE_FMT), (unsigned)surfRun.score);
  hallTitle(t);
  char tm[24];
  snprintf(tm, sizeof(tm), T(S_SURF_TIME_FMT), (unsigned)left);
  gfx->setTextColor(UI_INK); gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(tm) * 6, 88);
  gfx->print(tm);
  const char *line = nullptr;
  char landed[40];
  if (surfRun.wipeUntil && surfRun.elapsed < surfRun.wipeUntil) line = T(S_SURF_OHNO);
  else if (surfRun.lastLandAt && surfRun.lastBank && surfRun.elapsed - surfRun.lastLandAt < 1500) {
    // what the landing banked, and its tricks: the feedback v3.54 never gave
    if (surfRun.lastTricks)
      snprintf(landed, sizeof(landed), T(S_SURF_TRICKS_FMT), (unsigned)surfRun.lastBank, (unsigned)surfRun.lastTricks);
    else
      snprintf(landed, sizeof(landed), T(S_SURF_PLUS_FMT), (unsigned)surfRun.lastBank);
    line = landed;
  } else if (surfRun.elapsed < 4000) line = T(S_SURF_TILT);
  if (line) {
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(line) * 6, 116);
    gfx->print(line);
  }
  if (surfRun.over()) {   // the Goal: what it paid
    gfx->fillRoundRect(CX - 140, 150, 280, 120, 16, UI_BG_DAY);
    gfx->drawRoundRect(CX - 140, 150, 280, 120, 16, UI_INK);
    gfx->setTextColor(UI_INK);
    const char *g = T(surfNewBest ? S_SURF_NEWBEST : S_SURF_GOAL);
    gfx->setTextSize(3);
    gfx->setCursor(CX - (int)strlen(g) * 9, 164);
    gfx->print(g);
    char b[32];
    snprintf(b, sizeof(b), T(S_SURF_BEST_FMT), pet.surfHi);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(b) * 6, 204);
    gfx->print(b);
    snprintf(b, sizeof(b), T(S_GC_WIN_FMT), surfCoinsWon);
    gfx->setCursor(CX - (int)strlen(b) * 6, 232);
    gfx->print(b);
  }
}

void renderHall() {
  uint8_t h = (uint8_t)(hallOpen - 1);
  if (hallMode == HM_SURF) {
    renderSurf();
    uiChrome();
    gfx->flush();
    return;
  }
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  // the games are titled with the coins: they are what the player watches
  char coinTitle[24];
  snprintf(coinTitle, sizeof(coinTitle), T(S_GC_COINS_FMT), pet.coins);
  if (hallMode == HM_SLOTS) {
    hallTitle(coinTitle);
    renderHallSlots(h);
  } else if (hallMode == HM_CARDS) {
    hallTitle(coinTitle);
    renderHallCards();
  } else if (hallMode == HM_PRIZES) {
    hallTitle(T(S_GC_PRIZES));
    char t[24];
    snprintf(t, sizeof(t), T(S_GC_COINS_FMT), pet.coins);
    gfx->setTextColor(UI_INK); gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(t) * 6, 86);
    gfx->print(t);
    renderHallPrizes(h);
  } else {
    hallTitle(hallName(h));
    hallCoinsLine(96);
    char wl[24];
    snprintf(wl, sizeof(wl), T(S_WALLET_FMT), (unsigned long)pet.wallet);
    gfx->setTextColor(UI_INK_SOFT); gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(wl) * 6, 132);
    gfx->print(wl);
    hallMsgLine(154);
    uint8_t btn[HB_COUNT];
    uint8_t n = hallButtons(h, btn);
    static const StrId LABEL[HB_COUNT] = { S_GC_SLOTS, S_GC_CARDS, S_GC_PRIZES, S_GC_BUY };
    for (uint8_t i = 0; i < n; i++) {
      int x, y, w, hh;
      hallBtnRect(i, &x, &y, &w, &hh);
      bool live = btn[i] != HB_BUY || pet.wallet >= COINS_BUY_PRICE;
      hallButton(x, y, w, hh, T(LABEL[btn[i]]), live);
    }
  }
  if (hallMsg[0] && hallMode == HM_PRIZES) hallMsgLine(410);
  if (hallBuyConfirm) {
    char cost[24];
    snprintf(cost, sizeof(cost), T(S_WALLET_FMT), (unsigned long)COINS_BUY_PRICE);
    drawConfirmPanel(T(S_GC_BUY_Q), cost, nullptr, UI_INK_SOFT,
                     T(S_YES), UI_BAR_OK, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
  } else if (hallConfirm) {
    const Prize &pz = hallPrize(h, (uint8_t)(hallConfirm - 1));
    char lab[32], q[48], cost[24];
    prizeLabel(pz, lab, sizeof(lab));
    snprintf(q, sizeof(q), T(S_GC_PRIZE_Q), lab);
    snprintf(cost, sizeof(cost), T(S_GC_PRICE_FMT), pz.price);
    drawConfirmPanel(q, cost, nullptr, UI_INK_SOFT,
                     T(S_YES), UI_BAR_OK, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
  }
  uiChrome();
  gfx->flush();
}

void renderExplore() {
  int h = sceneHour();
  gNight = pet.sleeping || h < 6 || h >= 20;
  drawScene(pet.isEgg() ? 0 : DEX_TBL[pet.speciesId].biome, millis(), gNight);

  gfx->fillRoundRect(78, 28, 310, 54, 14, UI_BG_DAY);
  gfx->drawRoundRect(78, 28, 310, 54, 14, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_EXPLORE)) * 9, 44);
  gfx->print(T(S_EXPLORE));

  uint8_t rg = currentExploreRegion();
  const char *region = REGIONS[rg].name;
  gfx->fillRoundRect(EXPLORE_REGION_X, EXPLORE_REGION_Y, EXPLORE_REGION_W,
                     EXPLORE_REGION_H, 16, UI_BG_DAY);
  gfx->drawRoundRect(EXPLORE_REGION_X, EXPLORE_REGION_Y, EXPLORE_REGION_W,
                     EXPLORE_REGION_H, 16, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(EXPLORE_REGION_X + 38, EXPLORE_REGION_Y + 35);
  gfx->print("<");
  gfx->setCursor(EXPLORE_REGION_X + EXPLORE_REGION_W - 56, EXPLORE_REGION_Y + 35);
  gfx->print(">");
  gfx->setTextSize(strlen(region) <= 10 ? 3 : 2);
  int regionCharHalf = strlen(region) <= 10 ? 9 : 6;
  gfx->setCursor(CX - (int)strlen(region) * regionCharHalf,
                 EXPLORE_REGION_Y + (strlen(region) <= 10 ? 35 : 41));
  gfx->print(region);

  // The area row: where EXPLORE will look, and the way into the list. A region
  // without areas yet still draws from its whole pool, and says so.
  uint16_t area = exploreAreaOf(rg);
  uint8_t when = wildTimeBand(exploreHour());
  bool areaLive = area == WILD_NO_AREA || wildAreaState(area, when, pet) == WILD_AREA_LIVE;
  int ax, ay, aw, ah;
  exploreAreaRect(&ax, &ay, &aw, &ah);
  gfx->fillRoundRect(ax, ay, aw, ah, 16, UI_BG_DAY);
  gfx->drawRoundRect(ax, ay, aw, ah, 16, area == WILD_NO_AREA ? UI_TRACK : UI_INK);
  if (area == WILD_NO_AREA) {
    gfx->setTextColor(UI_INK_SOFT);
    areaCentred(T(S_AREA_WHOLE), CX, ay + 39, aw - 24);
  } else {
    gfx->setTextColor(UI_INK);
    areaCentredName(area, true, CX, ay + 22, aw - 60);
    char sub[40];
    areaStatusText(area, sub, sizeof(sub));
    gfx->setTextColor(areaLive ? UI_INK : UI_INK_SOFT);
    areaCentred(sub, CX, ay + 56, aw - 60);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(3);
    gfx->setCursor(ax + aw - 40, ay + 35);
    gfx->print(">");
  }

  // Difficulty changes how the wild creature FIGHTS (the smart AI), not how
  // strong it is.
  const char *dif = T(exploreHard ? S_HARD : S_EASY);
  int dw = (int)strlen(dif) * 12 + 48;
  if (dw < 140) dw = 140;
  gfx->fillRoundRect(CX - dw / 2, EXPLORE_DIF_Y, dw, EXPLORE_DIF_H, 12,
                     exploreHard ? UI_BAR_BAD : UI_TRACK);
  gfx->setTextColor(exploreHard ? UI_BG_DAY : UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(dif) * 6, EXPLORE_DIF_Y + 14);
  gfx->print(dif);

  bool live = !pet.isEgg() && pet.ceremony == CER_NONE && areaLive &&
              exploreRegionAllowed(rg);
  int bx, by, bw, bh;
  exploreBtnRect(&bx, &by, &bw, &bh);
  gfx->fillRoundRect(bx, by, bw, bh, 16, live ? UI_BAR_OK : UI_TRACK);
  gfx->drawRoundRect(bx, by, bw, bh, 16, live ? UI_INK : UI_INK_SOFT);
  gfx->setTextColor(live ? UI_WHITE : UI_INK_SOFT);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_EXPLORE)) * 9, by + 22);
  gfx->print(T(S_EXPLORE));
  if (wildAsk.due) {
    char q[48];
    snprintf(q, sizeof(q), T(S_ONEOFF_Q), DEX_TBL[wildAsk.dex].name);
    drawConfirmPanel(q, nullptr, nullptr, UI_INK,
                     T(S_YES), UI_BAR_OK, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
  }
  uiChrome();
  gfx->flush();
}

static void crumbDrop() {
  gCrumbMagic = CRUMB_MAGIC;
  gCrumbScreen = uiCurrentScreen();
  gCrumbHeap = ESP.getFreeHeap();
}

static const char *resetReasonName(int r) {
  switch (r) {
    case ESP_RST_POWERON:  return "power on";
    case ESP_RST_EXT:      return "reset pin";
    case ESP_RST_SW:       return "software (our own restart)";
    case ESP_RST_PANIC:    return "PANIC -- a crash";
    case ESP_RST_INT_WDT:  return "INTERRUPT WATCHDOG";
    case ESP_RST_TASK_WDT: return "TASK WATCHDOG -- something blocked too long";
    case ESP_RST_WDT:      return "watchdog";
    case ESP_RST_BROWNOUT: return "BROWNOUT -- the supply sagged";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    default: return "unknown";
  }
}

// Printed once at boot. On a clean start it is one line; after a crash it says
// which screen was up and how much heap was left, which is the whole point.
void bootReport() {
  int r = (int)esp_reset_reason();
  bool bad = (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT ||
              r == ESP_RST_TASK_WDT || r == ESP_RST_WDT || r == ESP_RST_BROWNOUT);
  Serial.printf("boot: reset=%s heap=%u psram=%u\n", resetReasonName(r),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  if (bad && gCrumbMagic == CRUMB_MAGIC) {
    Serial.printf("CRASH: it died on the '%s' screen with heap=%u\n",
                  gCrumbScreen < SCR_COUNT ? SCREEN_NAME[gCrumbScreen] : "?",
                  (unsigned)gCrumbHeap);
  } else if (bad) {
    Serial.println("CRASH: no breadcrumb (RTC memory was lost too)");
  }
  gCrumbMagic = 0;   // one report per crash, not on every later boot
}

// The halls' music (v3.56) follows the screen rather than the code paths that
// open and close it: a hall is closed from the tile axis, both back gestures and
// the surf result's tap, and a music call at each of those is a rule kept in
// four places (CLAUDE.md trap 1). This asks one question a frame and acts only
// when the answer changes, so it never talks over a battle's music.
static void hallMusicSync() {
  static uint8_t was = MUS_NONE;
  uint8_t want = !hallOpen ? MUS_NONE : hallIsBeach(hallOpen - 1) ? MUS_SURF : MUS_GAMECORNER;
  if (want == was) return;
  audioMusic(want);
  was = want;
}

void render() {
  crumbDrop();   // so a crash can name the screen it happened on
  // The hidden settings never apply to a LAN battle (settings.h): one answer
  // a frame, rather than a switch at every way into and out of one.
  settingsSuspended = lanOpen || btlLink;
  hallMusicSync();
  if (pet.awaitingStarter()) {  // primera partida: region y luego inicial
    if (!starterRegionDone) renderRegionPick(RPICK_FOR_START);
    else renderStarterSelect();
    return;
  }
  // Modal, and above everything: a pending trade keeps the player here.
  if (tradeOpen) {
    switch (tradeLayer()) {
      case TL_SHEET: renderMonSheet(tradeSheetMon, false, true); break;
      case TL_JUMP:  renderJump(); break;
      case TL_PC:    renderPc(); break;
      default:       renderTrade(); break;
    }
    return;
  }
  // Modal too (v4.15): a party of seven from an older save sends one to the PC
  // before anything else can happen. It is asked of the party itself, not a
  // flag, so however a seventh arrives the screen comes.
  if (partyTrimDue()) { renderTrim(); return; }
  if (codesOpen) {
    renderCodes();
    return;
  }
  if (jumpOpen) {
    renderJump();
    return;
  }
  if (blackoutOpen) {
    renderBlackout();
    return;
  }
  if (galleryOpen) {
    if (galleryPick) { renderRegionPick(RPICK_FOR_DEX); return; }
    renderGallery();
    return;
  }
  if (movePickOpen) {
    renderMovePick();
    return;
  }
  if (partyOpen) {
    if (pcOpen) renderPc();
    else if (boxOpen) {
      if (boxDetail) renderBoxDetail();
      else renderBox();
    } else if (partyDetail) renderPartyDetail();
    else renderParty();
    return;
  }
  if (gameOpen) {
    renderGame();
    return;
  }
  if (bagOpen) {
    renderBag();
    return;
  }
  if (sackOpen) {
    renderSack();
    return;
  }
  if (catchOpen) {
    renderCatch();
    return;
  }
  if (miniGame) {
    renderMini();
    return;
  }
  if (spdOpen) {
    renderSpeed();
    return;
  }
  if (trainOpen) {
    renderTrain();
    return;
  }
  if (kbOpen) {
    renderKeyboard();
    return;
  }
  if (clockOpen) {
    renderClock();
    return;
  }
  if (battleOpen) {
    btlLinkPoll();
    renderBattle();
    return;
  }
  if (pickOpen) {
    renderPick();
    return;
  }
  if (lanOpen) {
    renderLan();
    return;
  }
  if (exploreOpen) {
    if (hallOpen) renderHall();
    else if (areaListOpen) renderAreaList();
    else renderExplore();
    return;
  }
  if (martOpen) {
    renderMart();
    return;
  }
  if (leagueOpen) {          // under the bag (opened from it), over the gym list
    renderLeague();
    return;
  }
  if (gymOpen) {
    if (gymPick) renderRegionPick(RPICK_FOR_GYMS);
    else renderGyms();
    return;
  }
  if (bhallOpen) {
    renderBHall();
    return;
  }
  if (zoneOpen) {
    renderZone();
    return;
  }
  if (plazaOpen) {
    renderPlaza();
    return;
  }
  if (playerOpen) {
    if (avatarPickOpen) renderAvatarPick();
    else renderPlayer();
    return;
  }
  if (pet.hasLearnOffer()) {
    renderLearn();
    return;
  }
  if (cardOpen) {
    renderCard();
    return;
  }
  int h = sceneHour();
  gNight = pet.sleeping || h < 6 || h >= 20;
  // drawScene cubre los 466x466 completos: sin fillScreen(NEGRO) previo para
  // que un flush DMA solapado nunca capture negro a medias (anti-parpadeo)
  drawScene(pet.isEgg() ? 0 : DEX_TBL[pet.speciesId].biome, millis(), gNight);

  if (pet.ceremony) {
    // A runaway that started while nobody was looking plays its ten seconds
    // now that the pet screen is on a lit panel (v4.14).
    if (!screenOff && dimStage == 0) pet.ceremonySeen();
    const DexEntry &d = DEX_TBL[pet.speciesId];
    const char *msg = (pet.ceremony == CER_FAREWELL) ? T(S_FAREWELL)
                      : (pet.ceremony == CER_RUNAWAY) ? T(S_RUNAWAY)
                                                      : T(S_GOODBYE);
    drawHeader(d.name, d.accent, msg);
    drawCeremony();
    gfx->flush();
    return;
  }

  if (pet.isEgg()) {
    drawHeader(T(S_EGG_HDR), inkColor(), eggMsg());
    int s = 5, x = CX - 16 * s, y = PET_CY - 16 * s;
    drawMap(SPR_EGG, SPRITE_H, x, y, s, false);
    if (pet.eggCracks() >= 1)
      for (auto &c : CRACK1) gfx->fillRect(x + c[0] * s, y + c[1] * s, s, s, INK_K);
    if (pet.eggCracks() >= 2)
      for (auto &c : CRACK2) gfx->fillRect(x + c[0] * s, y + c[1] * s, s, s, INK_K);
    if (pet.eggRarity() >= R_RARO) {
      const char *rar = (pet.eggRarity() == R_LEGENDARIO) ? T(S_EGG_LEGEND) : T(S_EGG_RARE);
      gfx->setTextColor(pet.eggRarity() == R_LEGENDARIO ? UI_BAR_WARN : 0x4C98);
      gfx->setTextSize(2);
      gfx->setCursor(CX - strlen(rar) * 6, 316);
      gfx->print(rar);
    }
    char reg[24];
    snprintf(reg, sizeof(reg), T(S_POKEDEX_FMT), pet.registeredCount(), DEX_COUNT);
    gfx->fillRect(0, 312, 466, 154, gNight ? UI_BG_NIGHT : UI_BG_DAY);
    gfx->setTextColor(inkColor());
    gfx->setTextSize(2);
    gfx->setCursor(CX - strlen(reg) * 6, 344);
    gfx->print(reg);

    // Which generation this egg comes from. It lives HERE rather than in the
    // settings screen because this is the only moment it does anything: the
    // species is decided when the egg appears, so choosing the region is
    // something you do to the egg in front of you.
    drawEggRegion();
  } else {
    const DexEntry &d = DEX_TBL[pet.speciesId];
    char name[28];
    const char *base = pet.nick[0] ? pet.nick : d.name;
    snprintf(name, sizeof(name), T(S_NAME_FMT), pet.shiny ? "*" : "", base, pet.level());
    drawHeader(name, gNight ? UI_INK_NIGHT : d.accent, statusMsg());
    drawStreakBadge();
    drawPet();
    drawBath();
    drawPoops();
    // panel inferior: base limpia para barras y botones sobre el paisaje
    gfx->fillRect(0, 312, 466, 154, gNight ? UI_BG_NIGHT : UI_BG_DAY);
    drawBars();
    drawButtons();
    drawCelebration();
    if (pet.wantEvolveButton()) drawEvolveButton();        // CTA rojo: evolucionar
    else if (pet.canRunawayNow()) drawRunawayButton();     // CTA sombrio: escapada (abandono)
    else if (pet.wantFarewellButton()) drawFarewellButton();  // CTA dorado: despedida
  }

  if (pet.sleeping) {
    gfx->setTextColor(UI_INK_NIGHT);
    gfx->setTextSize(3);
    gfx->setCursor(320, 130);
    gfx->print("Zz");
  }

  // selector de comida
  if (feedMenuUntil) {
    if (!timerRunning(millis(), feedMenuUntil)) {
      feedMenuUntil = 0;
    } else {
      gfx->fillRoundRect(FEED_MENU_X, FEED_MENU_Y, FEED_MENU_W, FEED_MENU_H, 14, UI_WHITE);
      gfx->drawRoundRect(FEED_MENU_X, FEED_MENU_Y, FEED_MENU_W, FEED_MENU_H, 14, inkColor());
      drawMap(SPR_ICON_FOOD, 16, FEED_MENU_X + 9, FEED_MENU_Y + 8, 3, false);
      drawMap(SPR_ICON_BERRY_B, 16, FEED_MENU_X + 75, FEED_MENU_Y + 8, 3, false);
      drawMap(SPR_ICON_BERRY_G, 16, FEED_MENU_X + 141, FEED_MENU_Y + 8, 3, false);
      drawMap(SPR_ICON_CANDY, 16, FEED_MENU_X + 207, FEED_MENU_Y + 8, 3, false);
    }
  }

  // dialogo "soltar?" (pulsacion larga sobre el bicho)
  if (confirmUntil) {
    if (!timerRunning(millis(), confirmUntil)) {
      confirmUntil = 0;
    } else {
      gfx->fillRoundRect(94, 168, 278, 152, 16, UI_WHITE);
      gfx->drawRoundRect(94, 168, 278, 152, 16, UI_INK);
      char q[28];
      snprintf(q, sizeof(q), T(S_RELEASE_FMT), DEX_TBL[pet.speciesId].name);
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - strlen(q) * 6, 196);
      gfx->print(q);
      gfx->fillRoundRect(118, 252, 100, 52, 12, UI_BAR_OK);
      gfx->setTextColor(UI_WHITE);
      gfx->setCursor(118 + (100 - (int)strlen(T(S_YES)) * 12) / 2, 270);
      gfx->print(T(S_YES));
      gfx->fillRoundRect(248, 252, 100, 52, 12, UI_BAR_BAD);
      gfx->setCursor(248 + (100 - (int)strlen(T(S_NO)) * 12) / 2, 270);
      gfx->print(T(S_NO));
    }
  }

  // dialogo de decision (evolucionar/mantener, despedirse/quedaros)
  if (choiceKind) {
    if (!timerRunning(millis(), choiceUntil)) choiceKind = 0;
    else drawChoiceDialog();
  }

  // "<name> joined the party!" after a farewell or release
  if (partyBannerUntil) {
    if (!timerRunning(millis(), partyBannerUntil)) {
      partyBannerUntil = 0;
    } else {
      char b[40];
      snprintf(b, sizeof(b), T(S_PARTY_JOINED), partyBannerName);
      gfx->fillRoundRect(53, 176, 360, 74, 16, UI_BAR_OK);
      gfx->drawRoundRect(53, 176, 360, 74, 16, UI_INK);
      gfx->setTextColor(UI_WHITE);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(b) * 6, 206);
      gfx->print(b);
    }
  }

  uiChrome();
  if (menuOpen) drawMenu();

  gfx->flush();
}

// ---------- minijuego: toques con la pokeball ----------

void startGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  gameOpen = true;
  gameOverUntil = 0;
  gameUntil = millis() + GAME_MS;
  gameScore = 0;
  gameMisses = 0;
  gameNewHi = false;
  hitTime = 0;
  gamePetX = 233;
  respawnBall();
}

void respawnBall() {
  ballX = 150 + random(166);
  ballY = 96;
  float sp = 1.6f + gameScore * 0.05f;  // mas viva segun avanzas
  if (sp > 4.0f) sp = 4.0f;
  ballVX = random(2) ? sp : -sp;
  ballVY = 0;
}

// Leaving a minigame early banks what was actually earned rather than voiding
// it. Quitting used to forfeit everything, which mattered little when the ball
// game trained a stat you could grind back -- but it is now purely about
// happiness, and a pet that just played should be happier for it. The
// gameOver/over guards stop a swipe during the results screen paying twice.
void leaveGame() {
  if (!gameOverUntil) pet.playResult(gameScore);
  gameOpen = false;
}
void leaveSack() {
  if (!sackOverUntil) pet.trainStrength(sackHits);
  sackOpen = false;
}
void leaveSpeed() {
  if (!spdOverUntil) pet.trainSpeed(spdHits);
  spdOpen = false;
}

void gameTap(int16_t x, int16_t y) {
  if (gameOverUntil) return;
  // The ball is checked BEFORE the quit strip. The ball bounces inside a circle
  // of radius 205 about the centre, so it reaches y=28 -- well inside the y<72
  // header. Reaching up to hit a high ball used to abandon the game instead,
  // silently forfeiting the score, the speed training and the record.
  float dx = ballX - x, dy = ballY - y;
  bool onBall = (dx * dx + dy * dy < 74 * 74);
  if (!onBall && y < 72) {  // tocar la cabecera = salir, conservando lo ganado
    leaveGame();
    return;
  }
  if (onBall) {  // toque a la bola!
    gameScore++;
    sfxPlay(SFX_PLAY);
    // golpe mas suave: impulso moderado que crece poco a poco con la puntuacion
    float lift = 6.6f + (gameScore > 16 ? 3.5f : gameScore * 0.22f);
    ballVY = -lift;
    ballVX += dx * 0.12f;
    if (ballVX > 6.5f) ballVX = 6.5f;
    if (ballVX < -6.5f) ballVX = -6.5f;
    hitX = ballX;
    hitY = ballY;
    hitTime = millis();
  }
}

void stepGame() {
  float grav = 0.40f + gameScore * 0.013f;  // cae un poco mas rapido cada vez
  if (grav > 0.80f) grav = 0.80f;
  ballVY += grav;
  ballX += ballVX;
  ballY += ballVY;
  // rebote en la pared circular
  float dx = ballX - CX, dy = ballY - CY;
  float d = sqrtf(dx * dx + dy * dy);
  if (d > 205) {
    float nx = dx / d, ny = dy / d;
    float dot = ballVX * nx + ballVY * ny;
    if (dot > 0) {
      ballVX = (ballVX - 2 * dot * nx) * 0.85f;
      ballVY = (ballVY - 2 * dot * ny) * 0.85f;
    }
    ballX = CX + nx * 205;
    ballY = CY + ny * 205;
  }
  // the clock, or three misses, whichever lands first
  if (gameUntil && timeReached(millis(), gameUntil) && !gameOverUntil) {
    gameNewHi = (gameScore > pet.gameHi);
    resultPay(0, gameScore);
    sfxPlay(gameNewHi && gameScore > 0 ? SFX_MEDAL : SFX_LEVEL);
    gameOverUntil = millis() + 4000;
    return;
  }
  if (ballY > 384) {  // al suelo
    if (++gameMisses >= 3) {
      gameNewHi = (gameScore > pet.gameHi);
      resultPay(0, gameScore);    // actualiza el record y da felicidad
      sfxPlay(gameNewHi && gameScore > 0 ? SFX_MEDAL : SFX_LEVEL);
      gameOverUntil = millis() + 4000;
    } else {
      respawnBall();
    }
  }
  // el bicho la sigue por abajo
  float chase = (ballX - gamePetX) * 0.12f;
  if (chase > 7) chase = 7;
  if (chase < -7) chase = -7;
  gamePetX += chase;
}

// ---------- saco de entrenamiento (entrena la fuerza) ----------

void startSack() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  sackOpen = true;
  sackUntil = millis() + 10000;
  sackOverUntil = 0;
  sackHits = 0;
  sackShake = 0;
  sackNewHi = false;
}

void sackTap() {
  if (!timerRunning(millis(), sackUntil)) return;  // ya termino el tiempo
  sackHits++;
  sackShake = 16;  // sacude el saco
}

void drawGameScene();  // prototipo (definida mas abajo)

void renderSack() {
  uint32_t now = millis();
  drawGameScene();  // fondo del habitat
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  uint16_t ink = night ? UI_INK_NIGHT : UI_INK;

  // pantalla de resultado
  if (sackOverUntil) {
    if (!timerRunning(now, sackOverUntil)) { sackOpen = false; return; }
    char b[20];
    snprintf(b, sizeof(b), T(S_HITS_FMT), sackHits);
    gfx->setTextColor(ink);
    gfx->setTextSize(4);
    gfx->setCursor(CX - strlen(b) * 12, 150);
    gfx->print(b);
    drawResultGains(206, TR_STR, ink);
    gfx->setTextSize(2);
    if (sackNewHi && sackHits > 0) {
      gfx->setTextColor(UI_BAR_WARN);
      gfx->setCursor(CX - strlen(T(S_NEW_RECORD)) * 6, 292);
      gfx->print(T(S_NEW_RECORD));
    } else {
      char r[18];
      snprintf(r, sizeof(r), T(S_RECORD_FMT), pet.strHi);
      gfx->setTextColor(ink);
      gfx->setCursor(CX - strlen(r) * 6, 292);
      gfx->print(r);
    }
    gfx->flush();
    return;
  }

  // se acabaron los 10 s: aplicar entrenamiento
  if (!timerRunning(now, sackUntil)) {
    sackNewHi = (sackHits > pet.strHi);
    resultPay(1, sackHits);
    sfxPlay(sackNewHi ? SFX_MEDAL : SFX_PLAY);
    sackOverUntil = now + 3500;
    gfx->flush();
    return;
  }

  // aporreo activo
  sackShake *= 0.84f;
  int off = (int)(sackShake * sinf(now * 0.05f));
  int sx = CX + off, top = 86, sy = 150;
  gfx->fillRect(CX - 3, 56, 6, top - 56, ink);          // gancho/cuerda
  gfx->fillRect(sx - 4, top - 30, 8, 34, ink);          // cadena
  gfx->fillRoundRect(sx - 42, top, 84, 150, 26, C565(0xb5, 0x3a, 0x3a));  // saco
  gfx->fillRoundRect(sx - 42, top, 84, 22, 18, C565(0x7e, 0x28, 0x28));   // tapa
  gfx->drawRoundRect(sx - 42, top, 84, 150, 26, ink);
  gfx->fillRect(sx - 42, top + 70, 84, 4, C565(0x7e, 0x28, 0x28));        // costura

  // contador de golpes
  char buf[8];
  snprintf(buf, sizeof(buf), "%u", sackHits);
  gfx->setTextColor(ink);
  gfx->setTextSize(6);
  gfx->setCursor(CX - strlen(buf) * 18, 268);
  gfx->print(buf);

  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_HIT_FAST)) * 6, 322);
  gfx->print(T(S_HIT_FAST));

  // barra de tiempo
  uint32_t left = sackUntil - now;
  int bw = 280, fw = (int)((uint32_t)bw * left / 10000);
  gfx->fillRoundRect(CX - bw / 2, 350, bw, 16, 5, UI_TRACK);
  if (fw > 2) gfx->fillRoundRect(CX - bw / 2, 350, fw, 16, 5, UI_BAR_OK);

  gfx->flush();
}

// fondo del minijuego: hatibat del bicho (cielo por hora + suelo del bioma)
void drawGameScene() {
  int hh = sceneHour();
  bool night = hh < 6 || hh >= 20;
  uint16_t top, bot;
  if (night)       { top = C565(0x0c, 0x12, 0x24); bot = C565(0x1e, 0x26, 0x46); }
  else if (hh < 8) { top = C565(0xd1, 0x6a, 0x86); bot = C565(0xf3, 0xb8, 0x7c); }
  else if (hh < 18){ top = C565(0x8f, 0xc8, 0xea); bot = C565(0xdc, 0xee, 0xe6); }
  else             { top = C565(0xc7, 0x5a, 0x4a); bot = C565(0xf0, 0xae, 0x64); }
  int hor = 376;
  for (int y = 0; y < hor; y += 8)
    gfx->fillRect(0, y, 466, 8, lerp565(top, bot, y, hor));
  if (night)
    for (auto &st : STARS) gfx->fillRect(st[0], st[1], 4, 4, UI_WHITE);
  uint8_t bio = pet.isEgg() ? 0 : DEX_TBL[pet.speciesId].biome;
  uint16_t soil = BIOME_SOIL[bio < 6 ? bio : 0];
  if (night) soil = lerp565(soil, C565(0x16, 0x1c, 0x30), 9, 16);
  gfx->fillRect(0, hor, 466, 466 - hor, soil);
}

void renderGame() {
  // sin fillScreen(NEGRO): drawGameScene cubre los 466x466 completos. Si el
  // DMA del flush anterior aun lee el buffer, vera contenido valido (no negro
  // a medio pintar), que era el parpadeo a 25 fps.
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  uint16_t ink = night ? UI_INK_NIGHT : UI_INK;

  if (gameOverUntil) {
    drawGameScene();
    if (!timerRunning(millis(), gameOverUntil)) {
      gameOpen = false;
      return;
    }
    char buf[22];
    snprintf(buf, sizeof(buf), T(S_SCORE_FMT), gameScore);
    gfx->setTextColor(ink);
    gfx->setTextSize(4);
    gfx->setCursor(CX - strlen(buf) * 12, 160);
    gfx->print(buf);
    gfx->setTextSize(2);
    if (gameNewHi && gameScore > 0) {
      gfx->setTextColor(UI_BAR_WARN);
      gfx->setCursor(CX - strlen(T(S_NEW_RECORD)) * 6, 214);
      gfx->print(T(S_NEW_RECORD));
    } else {
      char rec[20];
      snprintf(rec, sizeof(rec), T(S_RECORD_FMT), pet.gameHi);
      gfx->setTextColor(ink);
      gfx->setCursor(CX - strlen(rec) * 6, 214);
      gfx->print(rec);
    }
    drawResultGains(246, TR_DEF, ink);   // it never said the DEF it paid (v3.96)
    gfx->flush();
    return;
  }

  drawGameScene();
  stepGame();

  // marcador, record y vidas
  char buf[8];
  snprintf(buf, sizeof(buf), "%u", gameScore);
  gfx->setTextColor(ink);
  gfx->setTextSize(4);
  gfx->setCursor(CX - strlen(buf) * 12, 30);
  gfx->print(buf);
  char rec[12];
  snprintf(rec, sizeof(rec), T(S_REC_FMT), pet.gameHi);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(rec) * 6, 76);
  gfx->print(rec);
  for (int i = 0; i < 3; i++) {
    if (i < 3 - gameMisses) gfx->fillCircle(180 + i * 28, 104, 6, UI_BAR_BAD);
    else gfx->drawCircle(180 + i * 28, 104, 6, UI_TRACK);
  }
  // The clock, drawn like the bag's and the reaction test's so all three games
  // read the same way. Thin and near the rim: the middle belongs to the ball.
  if (!gameOverUntil) {
    uint32_t now2 = millis();
    uint32_t left = timeLeft(now2, gameUntil);
    int bw = 200, fw = (int)((uint32_t)bw * left / GAME_MS);
    gfx->fillRoundRect(CX - bw / 2, 124, bw, 10, 4, UI_TRACK);
    if (fw > 2)
      gfx->fillRoundRect(CX - bw / 2, 124, fw, 10, 4,
                         left < 5000 ? UI_BAR_WARN : UI_BAR_OK);
  }

  if (pmd.loaded) {
    uint8_t act = (ballX > gamePetX + 4) ? PMD_WALKR : (ballX < gamePetX - 4) ? PMD_WALKL : PMD_IDLE;
    if (!pmd.has(act)) act = PMD_IDLE;
    drawPmdAct(act, (int)gamePetX, 394, millis(), true, false, 3);
  } else if (mon.loaded) {
    int s = (mon.h * 2 > 130) ? 1 : 2;
    int w = mon.w * s, h = mon.h * s;
    uint16_t fm = mon.frameMs ? mon.frameMs : 100;
    uint16_t fi = (millis() / fm) % mon.frames;
    const uint8_t *fr = mon.data + (uint32_t)fi * mon.w * mon.h;
    int px = (int)gamePetX - w / 2, py = 394 - h;
    for (int r = 0; r < mon.h; r++)
      for (int c = 0; c < mon.w; c++) {
        uint8_t idx = fr[r * mon.w + c];
        if (idx == 0xFF) continue;
        gfx->fillRect(px + c * s, py + r * s, s, s, mon.pal[idx]);
      }
  }

  // anillo de impacto que se expande y desvanece (feedback suave del golpe)
  uint32_t ht = millis() - hitTime;
  if (hitTime && ht < 260) {
    int rad = 22 + (int)(ht / 6);
    gfx->drawCircle((int)hitX, (int)hitY, rad, C565(0xff, 0xe7, 0x9f));
    gfx->drawCircle((int)hitX, (int)hitY, rad - 2, C565(0xff, 0xd9, 0x8a));
  }

  // la pokeball
  drawMap(SPR_ICON_PLAY, 16, (int)ballX - 24, (int)ballY - 24, 3, false);

  gfx->flush();
}

// ---------- ficha del bicho (deslizar vertical) ----------

// una fila de la ficha: etiqueta, barra, valor y (si iv != IV_NONE) el valor
// individual que fija el techo de ese stat
// (sin argumento por defecto: el generador de prototipos de Arduino los
// descarta y las llamadas que lo omitan no compilarian)
#define IV_NONE 0xFF
void drawCardStat(int y, const char *label, uint16_t val, uint16_t maxBar,
                  uint16_t color, uint8_t iv) {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(70, y);
  gfx->print(label);
  // The bar used to start at 112, which leaves 42px for a label drawn at size 2
  // -- three characters. BOND (EN), LIEN (FR) and LACO (PT) are four, so the
  // label ran under the bar. 132 fits five, with the bar narrowed to keep the
  // number clear of it.
  int bw = 130;
  int fw = (int)val * bw / maxBar;
  if (fw > bw) fw = bw;
  gfx->fillRoundRect(132, y + 2, bw, 11, 3, UI_TRACK);
  if (fw > 2) gfx->fillRoundRect(132, y + 2, fw, 11, 3, color);
  char num[8];
  snprintf(num, sizeof(num), "%u", val);
  gfx->setCursor(272, y);
  gfx->print(num);
  if (iv != IV_NONE) {
    char b[10];
    snprintf(b, sizeof(b), T(S_IV_FMT), iv);
    // un IV perfecto se resalta: es el golpe de suerte que el jugador busca
    gfx->setTextColor(iv >= 31 ? UI_BAR_WARN : UI_TRACK);
    gfx->setCursor(344, y);
    gfx->print(b);
  }
}

// ---------- ajuste de hora en pantalla (deslizar abajo) ----------
// El usuario pone su hora LOCAL a ojo; el firmware la usa tal cual, asi que
// no hay que gestionar zona horaria. Preserva el dia (no rompe racha/edad).

void openClock() {
  uint32_t e = pet.lastSeenEpoch ? pet.lastSeenEpoch : rtcEpoch();
  clockH = (e / 3600) % 24;
  clockM = (e / 60) % 60;
  clockWd = Pet::weekdayOfDay(e / 86400);
  clockOpen = true;
}

void applyClock() {
  uint32_t base = pet.lastSeenEpoch ? pet.lastSeenEpoch : rtcEpoch();
  // the weekday moves the date to the NEAREST day that is that weekday (three
  // days either way), so setting it changes the date as little as it can
  uint32_t day = base / 86400;
  int shift = ((int)clockWd - (int)Pet::weekdayOfDay(day) + 7) % 7;
  if (shift > 3) shift -= 7;
  day = (uint32_t)((int32_t)day + shift);
  uint32_t e = day * 86400 + (uint32_t)clockH * 3600 + (uint32_t)clockM * 60;
  rtcSetEpoch(e);
  pet.setClock(e);
  clockOpen = false;
}

void drawClockBtn(int x, int y, const char *l) {
  gfx->fillRoundRect(x, y, 58, 58, 12, UI_WHITE);
  gfx->drawRoundRect(x, y, 58, 58, 12, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(4);
  gfx->setCursor(x + 17, y + 15);
  gfx->print(l);
}

// pildoras de idioma centradas en y; rellena la activa
#define LANG_PILL_Y 296
#define LANG_PILL_H 30
#define LANG_PILL_X 336          // pildora de idioma (cicla los 6 al tocar)
#define LANG_PILL_W 96
// the volume mixer sits in the gap between the sound switch and the language
// pill: minus, the level, plus
#define VOL_MINUS_X 146
#define VOL_PLUS_X 276
#define VOL_BTN_W 48
static const char *const LANG_CODES[LANG_COUNT] = { "ES", "EN", "FR", "DE", "IT", "PT" };
// The weekday pill (v4.12), between the title and the time.
#define CLOCK_DAY_X 123
#define CLOCK_DAY_Y 62
#define CLOCK_DAY_W 220
#define CLOCK_DAY_H 48
void clockDayRect(int *x, int *y, int *w, int *h) { *x = CLOCK_DAY_X; *y = CLOCK_DAY_Y; *w = CLOCK_DAY_W; *h = CLOCK_DAY_H; }

void renderClock() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_SET_TIME)) * 9, 28);
  gfx->print(T(S_SET_TIME));

  // the weekday (v4.12): the left half steps back, the right half on
  {
    static const StrId WD[7] = { S_WD_SUN, S_WD_MON, S_WD_TUE, S_WD_WED, S_WD_THU, S_WD_FRI, S_WD_SAT };
    gfx->fillRoundRect(CLOCK_DAY_X, CLOCK_DAY_Y, CLOCK_DAY_W, CLOCK_DAY_H, 12, UI_WHITE);
    gfx->drawRoundRect(CLOCK_DAY_X, CLOCK_DAY_Y, CLOCK_DAY_W, CLOCK_DAY_H, 12, UI_INK);
    char dl[24];
    snprintf(dl, sizeof(dl), "%s %s", T(S_DAY), T(WD[clockWd % 7]));
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(dl) * 6, CLOCK_DAY_Y + CLOCK_DAY_H / 2 - 8);
    gfx->print(dl);
    gfx->setCursor(CLOCK_DAY_X + 12, CLOCK_DAY_Y + CLOCK_DAY_H / 2 - 8);
    gfx->print("<");
    gfx->setCursor(CLOCK_DAY_X + CLOCK_DAY_W - 24, CLOCK_DAY_Y + CLOCK_DAY_H / 2 - 8);
    gfx->print(">");
  }

  char t[8];
  snprintf(t, sizeof(t), "%02d:%02d", clockH, clockM);
  gfx->setTextSize(7);
  gfx->setCursor(CX - 105, 122);
  gfx->print(t);

  drawClockBtn(104, 190, "-");  // hora -
  drawClockBtn(170, 190, "+");  // hora +
  drawClockBtn(252, 190, "-");  // min -
  drawClockBtn(318, 190, "+");  // min +
  gfx->setTextSize(2);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setCursor(120, 256);
  gfx->print(T(S_HOUR));
  gfx->setCursor(276, 256);
  gfx->print(T(S_MIN));

  // interruptor de sonido (izquierda de la fila de idioma)
  bool snd = audioEnabled();
  const char *sl = snd ? T(S_SND_ON) : T(S_SND_OFF);
  gfx->fillRoundRect(34, LANG_PILL_Y, 96, LANG_PILL_H, 8, snd ? UI_BAR_OK : UI_WHITE);
  gfx->drawRoundRect(34, LANG_PILL_Y, 96, LANG_PILL_H, 8, UI_INK);
  gfx->setTextColor(snd ? UI_BG_DAY : UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(34 + (96 - (int)strlen(sl) * 12) / 2, LANG_PILL_Y + 8);
  gfx->print(sl);

  // volume: a level, not a toggle. The sound switch beside it is still the
  // master -- this is how loud it is when it is on, and 0 is silent.
  {
    uint8_t v = audioVolume();
    for (int i = 0; i < 2; i++) {
      int bx = i ? VOL_PLUS_X : VOL_MINUS_X;
      bool live = i ? (v < 10) : (v > 0);
      gfx->fillRoundRect(bx, LANG_PILL_Y, VOL_BTN_W, LANG_PILL_H, 8,
                         live ? UI_WHITE : UI_TRACK);
      gfx->drawRoundRect(bx, LANG_PILL_Y, VOL_BTN_W, LANG_PILL_H, 8, UI_INK);
      gfx->setTextColor(live ? UI_INK : 0x8410);
      gfx->setTextSize(2);
      gfx->setCursor(bx + VOL_BTN_W / 2 - 6, LANG_PILL_Y + 8);
      gfx->print(i ? "+" : "-");
    }
    char vl[12];
    snprintf(vl, sizeof(vl), T(S_VOL_FMT), v);
    gfx->setTextColor(v ? UI_INK : UI_TRACK);
    gfx->setTextSize(1);
    gfx->setCursor(210 + (56 - (int)strlen(vl) * 6) / 2, LANG_PILL_Y + 4);
    gfx->print(vl);
    // a small bar under the number, so the level reads at a glance
    gfx->fillRoundRect(210, LANG_PILL_Y + 18, 56, 8, 3, UI_TRACK);
    if (v) gfx->fillRoundRect(210, LANG_PILL_Y + 18, 56 * v / 10, 8, 3, UI_BAR_OK);
  }

  // selector de idioma: una pildora que cicla los 6 idiomas al tocar
  gfx->fillRoundRect(LANG_PILL_X, LANG_PILL_Y, LANG_PILL_W, LANG_PILL_H, 8, UI_WHITE);
  gfx->drawRoundRect(LANG_PILL_X, LANG_PILL_Y, LANG_PILL_W, LANG_PILL_H, 8, UI_INK);
  char lp[10];
  snprintf(lp, sizeof(lp), "%s >", LANG_CODES[gLang]);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(LANG_PILL_X + (LANG_PILL_W - (int)strlen(lp) * 12) / 2, LANG_PILL_Y + 8);
  gfx->print(lp);

  gfx->fillRoundRect(133, 340, 200, 48, 14, UI_BAR_OK);
  gfx->setTextColor(UI_BG_DAY);
  gfx->setTextSize(3);
  gfx->setCursor(CX - 18, 352);
  gfx->print("OK");

  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_CLOCK_CANCEL)) * 6, 410);
  gfx->print(T(S_CLOCK_CANCEL));

  // version del firmware (discreta, abajo del todo)
  char ver[20];
  snprintf(ver, sizeof(ver), "TamaPoke v%s", FW_VERSION);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(ver) * 3, 436);
  gfx->print(ver);
  gfx->flush();
}

void clockTap(int16_t x, int16_t y) {
  if (y >= CLOCK_DAY_Y && y < CLOCK_DAY_Y + CLOCK_DAY_H && x >= CLOCK_DAY_X && x < CLOCK_DAY_X + CLOCK_DAY_W) {
    clockWd = (uint8_t)((clockWd + (x < CX ? 6 : 1)) % 7);   // left back, right on
    sfxPlay(SFX_TAP);
    return;
  }
  if (y >= 190 && y <= 248) {  // fila de botones +/-
    if (x >= 104 && x < 162) clockH = (clockH + 23) % 24;
    else if (x >= 170 && x < 228) clockH = (clockH + 1) % 24;
    else if (x >= 252 && x < 310) clockM = (clockM + 59) % 60;
    else if (x >= 318 && x < 376) clockM = (clockM + 1) % 60;
    return;
  }
  if (y >= LANG_PILL_Y && y <= LANG_PILL_Y + LANG_PILL_H) {
    if (x >= 34 && x < 130) {                  // interruptor de sonido
      audioSetEnabled(!audioEnabled());
      if (audioEnabled()) sfxPlay(SFX_TAP);    // confirma al encender
      return;
    }
    if (x >= VOL_MINUS_X && x < VOL_MINUS_X + VOL_BTN_W) {
      if (audioVolume() > 0) audioSetVolume(audioVolume() - 1);
      sfxPlay(SFX_TAP);                        // so the new level is audible
      return;
    }
    if (x >= VOL_PLUS_X && x < VOL_PLUS_X + VOL_BTN_W) {
      if (audioVolume() < 10) audioSetVolume(audioVolume() + 1);
      sfxPlay(SFX_TAP);
      return;
    }
    if (x >= LANG_PILL_X && x < LANG_PILL_X + LANG_PILL_W) {  // cicla idioma
      setLang((Lang)((gLang + 1) % LANG_COUNT));
      sfxPlay(SFX_TAP);
      return;
    }
  }
  if (y >= 340 && y <= 388 && x >= 133 && x <= 333) { applyClock(); return; }
}

// llama + numero de racha arriba a la izquierda
void drawStreakBadge() {
  if (pet.streak < 1) return;
  int x = 26, y = 16;
  gfx->fillTriangle(x + 8, y, x + 1, y + 17, x + 15, y + 17, UI_BAR_BAD);
  gfx->fillTriangle(x + 8, y + 7, x + 4, y + 17, x + 12, y + 17, UI_BAR_WARN);
  char s[6];
  snprintf(s, sizeof(s), "%u", pet.streak);
  gfx->setTextColor(inkColor());
  gfx->setTextSize(2);
  gfx->setCursor(x + 22, y + 2);
  gfx->print(s);
}

// banner temporal: medalla nueva o hito de racha
void drawCelebration() {
  const char *l1 = nullptr, *l2 = nullptr;
  char buf[20];
  if (pet.showMedal()) {
    for (int i = 0; i < MED_COUNT; i++)
      if (pet.newMedal & (1 << i)) { l2 = medalName(i); break; }
    l1 = T(S_MEDAL_BANNER);
  } else if (pet.showMilestone()) {
    snprintf(buf, sizeof(buf), T(S_STREAK_DAYS_FMT), pet.streak);
    l1 = T(S_GREAT);
    l2 = buf;
  }
  if (!l1) return;
  gfx->fillRoundRect(73, 150, 320, 96, 16, UI_BAR_WARN);
  gfx->drawRoundRect(73, 150, 320, 96, 16, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(l1) * 9, 176);
  gfx->print(l1);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(l2) * 6, 212);
  gfx->print(l2);
}

// medallas en la ficha: badge con etiqueta, color si conseguida
void drawMedalBadge(int x, int y, int i) {
  bool got = pet.hasMedal(1 << i);
  gfx->fillRoundRect(x, y, 100, 24, 6, got ? UI_BAR_OK : UI_TRACK);
  if (!got) gfx->drawRoundRect(x, y, 100, 24, 6, UI_TRACK);
  gfx->setTextColor(got ? UI_BG_DAY : 0x9492);
  gfx->setTextSize(2);
  gfx->setCursor(x + (100 - (int)strlen(medalLabel(i)) * 12) / 2, y + 5);
  gfx->print(medalLabel(i));
}

// pagina 0: perfil (retrato grande, identidad, racha, vinculo, baya)
void renderCardProfile() {
  const DexEntry &d = DEX_TBL[pet.speciesId];
  const char *nm = pet.nick[0] ? pet.nick : d.name;
  char head[26];
  snprintf(head, sizeof(head), T(S_NAME_FMT), pet.shiny ? "*" : "", nm, pet.level());
  gfx->setTextColor(d.accent);
  // auto-encoge: a tamano 3 los nombres largos no caben en la franja estrecha de
  // arriba de la pantalla redonda, asi que se cortaban por el borde
  int hlen = strlen(head);
  int hts = (hlen <= 11) ? 3 : 2;
  gfx->setTextSize(hts);
  gfx->setCursor(CX - hlen * (hts == 3 ? 9 : 6), hts == 3 ? 34 : 40);
  gfx->print(head);
  // the gender (v3.80), just after the name
  drawGenderIcon(CX + hlen * (hts == 3 ? 9 : 6) + (hts == 3 ? 12 : 10), hts == 3 ? 45 : 47,
                 pet.gender(), hts == 3 ? 6 : 5);
  if (pet.nick[0]) {  // especie real bajo el apodo
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (strlen(d.name) + 2) * 6, 64);
    gfx->printf("(%s)", d.name);
  }

  // retrato grande animado
  if (pmd.loaded) drawPmdAct(PMD_IDLE, CX, 206, millis(), true, false, 4);

  // racha con llama
  int sx = 138, sy = 224;
  gfx->fillTriangle(sx + 8, sy, sx + 1, sy + 18, sx + 15, sy + 18, UI_BAR_BAD);
  gfx->fillTriangle(sx + 8, sy + 7, sx + 4, sy + 18, sx + 12, sy + 18, UI_BAR_WARN);
  char rl[30];
  snprintf(rl, sizeof(rl), T(S_STREAK_FMT), pet.streak, pet.bestStreak);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(sx + 24, sy + 2);
  gfx->print(rl);

  drawCardStat(258, T(S_VIN), pet.bond, 100, C565(0xd4, 0x52, 0x7e), IV_NONE);

  const char *berry = !pet.berryKnown ? T(S_BERRY_UNK)
                      : pet.lovesBerry(0) ? T(S_BERRY_RED)
                      : pet.lovesBerry(1) ? T(S_BERRY_BLUE)
                                          : T(S_BERRY_GREEN);
  char info[40];
  snprintf(info, sizeof(info), T(S_INFO_FMT), berry,
           (unsigned long)(pet.ageMinutes / 1440));
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(info) * 6, 296);
  gfx->print(info);

  gfx->setTextColor(UI_INK_SOFT);
  gfx->setCursor(CX - strlen(T(S_RENAME_HINT)) * 6, 332);
  gfx->print(T(S_RENAME_HINT));
}

// pagina 1: combate (4 barras + boton de entrenar)
void renderCardStats() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_BATTLE)) * 9, 44);
  gfx->print(T(S_BATTLE));

  // typing, in the accent colour of the species (English in every language,
  // same as the species names themselves)
  const DexEntry &de = DEX_TBL[pet.speciesId];
  char ty[24];
  if (de.type2 == T_NONE) snprintf(ty, sizeof(ty), "%s", typeName(de.type1));
  else snprintf(ty, sizeof(ty), "%s/%s", typeName(de.type1), typeName(de.type2));
  gfx->setTextColor(de.accent);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(ty) * 6, 76);
  gfx->print(ty);
  drawCreatureMark(pet.cheated, 94, pet.hallMark);

  // 360 de tope de barra: a nivel 73 (fin de ciclo) el stat mas alto de toda
  // la dex es la vitalidad de CHANSEY (355). El 260 anterior ya se desbordaba.
  drawCardStat(104, T(S_STAT_ATK), pet.atkStat(), 360, UI_BAR_BAD, pet.ivAtk);
  drawCardStat(144, T(S_STAT_DEF), pet.defStat(), 360, 0x4C98, pet.ivDef);
  drawCardStat(184, T(S_STAT_SPE), pet.speStat(), 360, UI_BAR_WARN, pet.ivSpe);
  drawCardStat(224, T(S_STAT_VIT), pet.vitStat(), 360, UI_BAR_OK, pet.ivHp);
  // Fitness is the weight meter read the other way up, so a fuller bar is the
  // healthier one; the kg beside it is the species' own Pokedex weight scaled
  // by that meter (Pet::weightHg()). It sits where the other rows show an IV.
  drawCardStat(264, T(S_STAT_FIT), pet.fitness(), 100, 0xB3C8, IV_NONE);
  {
    uint32_t hg = pet.weightHg();
    char kg[16];
    snprintf(kg, sizeof(kg), "%lu.%lukg", (unsigned long)(hg / 10), (unsigned long)(hg % 10));
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(2);
    gfx->setCursor(320, 264);
    gfx->print(kg);
  }

}

// Draws one move as a row: name, its type in the type's own colour, and either
// power or a STATUS marker. Shared by the moves page and the picker so a move
// looks the same wherever you meet it.
// A filled chip in the type's own colour, label in whichever of black/white
// reads on it. Returns its width so a caller can lay out beside it.
int drawTypeChip(int x, int y, uint8_t type) {
  const char *nm = typeName(type);
  int w = (int)strlen(nm) * 6 + 10;
  gfx->fillRoundRect(x, y, w, 15, 4, typeColor(type));
  gfx->setTextSize(1);
  gfx->setTextColor(typeColorIsLight(type) ? UI_INK : UI_WHITE);
  gfx->setCursor(x + 5, y + 4);
  gfx->print(nm);
  return w;
}

void drawMoveRow(int y, uint8_t mv, bool highlight, int16_t dex) {
  gfx->fillRoundRect(70, y, 326, 50, 12, highlight ? UI_BAR_WARN : UI_BG_DAY);
  gfx->drawRoundRect(70, y, 326, 50, 12, UI_INK);
  if (!mv) {
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(T(S_MOVE_EMPTY)) * 6, y + 17);
    gfx->print(T(S_MOVE_EMPTY));
    return;
  }
  const MoveEntry &m = MOVE_TBL[mv];
  const char *name = moveName(mv);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(82, y + 8);
  gfx->print(name);
  // There is no per-type palette (DexEntry.accent is per species), and inventing
  // one by hand would duplicate what gen_dex.py generates. Colouring same-type
  // moves in the species accent is more useful anyway: STAB is a 1.5x damage
  // bonus, so this marks the moves that actually hit hardest for this creature.
  // The chip carries the TYPE; STAB moved onto the power figure, where it
  // belongs -- STAB is a damage bonus, so saying it next to the damage reads
  // straight, and it leaves the type free to be its own colour.
  bool stab = hasStab(dex, m.type) && m.cat != MC_STATUS;
  int cw = drawTypeChip(82, y + 29, m.type);
  if (stab) {
    gfx->setTextColor(DEX_TBL[dex].accent);
    gfx->setTextSize(1);
    gfx->setCursor(82 + cw + 6, y + 33);
    gfx->print("STAB");
  }
  char pw[16];
  if (m.cat == MC_STATUS) snprintf(pw, sizeof(pw), "%s", T(S_MOVE_STATUS));
  else snprintf(pw, sizeof(pw), T(S_MOVE_PWR), m.power);
  gfx->setTextColor(stab ? DEX_TBL[dex].accent : UI_INK);
  gfx->setTextSize(1);
  gfx->setCursor(384 - (int)strlen(pw) * 6, y + 33);
  gfx->print(pw);
}

// PP left on one of a creature's moves, top right of its drawMoveRow() row.
// Red at zero. Read from the PP book, so it is what the next fight starts with.
void drawMovePp(int y, const CreatureUid &uid, uint8_t slot, uint8_t mv, uint8_t ups) {
  if (!mv || mv >= MOVE_COUNT) return;
  uint8_t u = ppUpsAt(ups, slot);
  uint8_t left = ppLeftSlot(uid, slot, mv, u);
  char pp[12];
  snprintf(pp, sizeof(pp), "%s %u/%u", T(S_PP), left, ppMaxFor(mv, u));
  gfx->setTextSize(1);
  gfx->setTextColor(left ? UI_INK : UI_BAR_BAD);
  gfx->setCursor(384 - (int)strlen(pp) * 6, y + 12);
  gfx->print(pp);
}

// card page 4: the four known moves. Tapping a slot opens the picker.
void renderCardMoves() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_MOVES)) * 9, 44);
  gfx->print(T(S_MOVES));
  for (int i = 0; i < MOVE_SLOTS; i++) {
    drawMoveRow(MOVE_ROW_Y(i), pet.moves[i], false, pet.speciesId);
    drawMovePp(MOVE_ROW_Y(i), pet.uid, i, pet.moves[i], pet.ppUps);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(T(S_MOVE_TAP)) * 3, 340);
  gfx->print(T(S_MOVE_TAP));
}

// Every move the species can learn by this level, so a slot can be swapped for
// anything legal -- not just the handful a level-up would have offered.
uint8_t learnableFor(int16_t dex, uint8_t lvl, uint8_t *out, uint8_t max) {
  if (dex < 1 || dex > DEX_COUNT) return 0;
  uint8_t n = learnCount(dex), w = 0;
  for (uint8_t i = 0; i < n && w < max; i++) {
    // moveUnlockLevel(), NOT learnLevel(): a TM is stored as level 0 and would
    // otherwise clear this check at level 1. That is how a level 22 Charmeleon
    // came to be offered FIRE BLAST -- the same class of bug as the level 1
    // Squirtle with SURF, in the one path that fix did not reach.
    // ...and moveUnlockLevelFor(), not the opponents' rule: since v3.51 a TM
    // move is the player's only once they own that TM (and then at any level).
    if (moveUnlockLevelFor(pet, dex, i) > lvl) continue;
    uint8_t mv = learnMove(dex, i);
    if (!mv || mv >= MOVE_COUNT) continue;
    bool dup = false;
    for (uint8_t j = 0; j < w; j++)
      if (out[j] == mv) { dup = true; break; }
    if (!dup) out[w++] = mv;
  }
  return w;
}

// The picker targets either the live pet or a banked member. A banked one keeps
// its frozen level, so it can only relearn what it could have known back then.
uint8_t learnableList(uint8_t *out, uint8_t max) {
  if (movePickParty) {
    const PartyMon &m = party.slots[movePickParty - 1];
    return learnableFor(m.dex, (uint8_t)m.level, out, max);
  }
  return pet.isEgg() ? 0 : learnableFor(pet.speciesId, pet.level(), out, max);
}

// Where the picker's row i sits, for a test to aim at (not a number to retype).
int movePickRowY(int i) { return MOVE_PICK_Y(i); }

uint8_t *pickTargetMoves() {
  return movePickParty ? party.slots[movePickParty - 1].moves : pet.moves;
}
const CreatureUid &pickTargetUid() {
  return movePickParty ? party.slots[movePickParty - 1].uid : pet.uid;
}
uint8_t pickTargetUps() {
  return movePickParty ? party.slots[movePickParty - 1].reserved[1] : pet.ppUps;
}
int16_t pickTargetDex() {
  return movePickParty ? party.slots[movePickParty - 1].dex : pet.speciesId;
}

void renderMovePick() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_MOVE_PICK)) * 6, 40);
  gfx->print(T(S_MOVE_PICK));

  uint8_t all[MOVE_PICK_MAX];
  uint8_t n = learnableList(all, sizeof(all));
  uint8_t pages = n ? (n + MOVE_PICK_PER_PAGE - 1) / MOVE_PICK_PER_PAGE : 1;
  if (movePickPage >= pages) movePickPage = 0;
  for (uint8_t i = 0; i < MOVE_PICK_PER_PAGE; i++) {
    uint8_t idx = movePickPage * MOVE_PICK_PER_PAGE + i;
    if (idx >= n) break;
    // the move already in this slot is highlighted, so replacing like for like
    // is obvious rather than a guess
    uint8_t mv = all[idx];
    drawMoveRow(MOVE_PICK_Y(i), mv, mv == pickTargetMoves()[movePickSlot], pickTargetDex());
    // Its PP, as it would be in this slot: the move already here reads what it
    // has left (the Moves card's figure); any other comes in full, with the
    // slot's PP Ups (they belong to the slot, so a move placed there gets them).
    if (mv == pickTargetMoves()[movePickSlot]) {
      drawMovePp(MOVE_PICK_Y(i), pickTargetUid(), movePickSlot, mv, pickTargetUps());
    } else {
      char pp[12];
      snprintf(pp, sizeof(pp), "%s %u", T(S_PP), (unsigned)ppMaxFor(mv, ppUpsAt(pickTargetUps(), movePickSlot)));
      gfx->setTextSize(1);
      gfx->setTextColor(UI_INK);
      gfx->setCursor(384 - (int)strlen(pp) * 6, MOVE_PICK_Y(i) + 12);
      gfx->print(pp);
    }
  }
  if (pages > 9) {   // dots stop fitting the panel: a page number instead
    char pg[12];
    snprintf(pg, sizeof(pg), "%u/%u", (unsigned)(movePickPage + 1), (unsigned)pages);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(pg) * 6, 372);
    gfx->print(pg);
  }
  for (uint8_t i = 0; i < pages && pages > 1 && pages <= 9; i++) {
    if (i == movePickPage) gfx->fillCircle(CX - (pages - 1) * 13 + i * 26, 380, 5, UI_INK);
    else gfx->drawCircle(CX - (pages - 1) * 13 + i * 26, 380, 4, UI_INK);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 402);
  gfx->print(T(S_BACK));
  gfx->flush();
}

// ---------- battle ----------

// Draws a battle backdrop scaled 2x. Emitted as runs of identical indices
// rather than a write per pixel: this is flat pixel art with long horizontal
// runs, and 240x112 at 2x would otherwise be 26,880 fillRect calls a frame.
// The round bezel crops the overhang physically, so nothing is clipped here.
static void drawBack(const BackScene &b, int y0) {
  const int SC = 2;
  int x0 = CX - (b.w * SC) / 2;
  for (int r = 0; r < b.h; r++) {
    const uint8_t *row = b.idx + (uint32_t)r * b.w;
    int c = 0;
    while (c < b.w) {
      uint8_t v = row[c];
      int run = 1;
      while (c + run < b.w && row[c + run] == v) run++;
      uint16_t col = b.pal[v];
      gfx->fillRect(x0 + c * SC, y0 + r * SC, run * SC, SC, col);
      c += run;
    }
  }
}

// Which scene: the opponent's biome, since a battle happens where it lives, and
// the same day/night split the main screen already uses. Fixed for the whole
// fight by btlFixScene(): a trainer's second creature does not move the fight.
static void drawBattleBack() {
  if (btlSceneIndoor >= 0 && btlSceneIndoor < INDOOR_COUNT) {   // lit at any hour
    // Drawn higher than an outdoor scene, so the foe stands on Emerald's
    // platform; the floor's last row fills down to the lower band.
    const BackScene &b = INDOOR_BACKS[btlSceneIndoor];
    drawBack(b, BTL_INDOOR_Y);
    const uint8_t *row = b.idx + (uint32_t)(b.h - 1) * b.w;
    int x0 = CX - b.w, y = BTL_INDOOR_Y + 2 * b.h;
    for (int c = 0; c < b.w;) {
      int run = 1;
      while (c + run < b.w && row[c + run] == row[c]) run++;
      gfx->fillRect(x0 + 2 * c, y, 2 * run, 254 - y, b.pal[row[c]]);
      c += run;
    }
    return;
  }
  int16_t dex = btlSceneDex;
  if (dex < 1 || dex > DEX_COUNT) { gfx->fillCircle(CX, CY, 231, UI_BG_DAY); return; }
  uint8_t bi = DEX_TBL[dex].biome;
  if (bi >= BACK_BIOMES) bi = 0;
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  drawBack(BACKS[bi][night ? 1 : 0], 30);
}

// Every battle start calls this once, just before it opens the screen: the
// lead opponent's biome, and in a LAN fight the HOST's lead on both boards, so
// the two players see the same place.
// THE answer for which fights are indoors, as Emerald stages them: a gym leader
// in the gym, each Elite Four seat in its own room, the champion in his, and a
// LAN fight in the Battle Frontier. Wild and one-off fights stay outdoors.
int8_t btlIndoorScene() {
  if (btlLink || btlZone) return INDOOR_FRONTIER;
  if (btlTrainer < 0) return -1;
  if (btlTrainer < TRAINER_GYMS) return INDOOR_LEADER;
  if (btlTrainer < TRAINER_GYMS + TRAINER_ELITE4) return INDOOR_SIDNEY + (btlTrainer - TRAINER_GYMS);
  return INDOOR_CHAMPION;
}
static_assert(INDOOR_DRAKE - INDOOR_SIDNEY + 1 == TRAINER_ELITE4 &&
              TRAINER_COUNT == TRAINER_GYMS + TRAINER_ELITE4 + 1,
              "one indoor room per Elite Four seat, then the champion");

static void btlFixScene() {
  btlSceneIndoor = btlIndoorScene();
  if (btlLink) btlSceneDex = btlLinkHost ? btlSquad[0].dex : btlFoeSquad[0].dex;
  else btlSceneDex = btlFoe.dex;
}

// Streams a side's sprite if it is not already the one loaded. Called whenever
// a creature steps in, never per frame.
static void btlSyncSprite(uint8_t who, const Combatant &c) {
  int16_t key = c.dex * (c.shiny ? -1 : 1);
  btlShowDex[who] = key;
  if (btlPmdDex[who] == key && btlPmd[who].loaded) return;
  btlPmd[who].unload();
  btlPmdDex[who] = 0;
  if (c.dex < 1 || c.dex > DEX_COUNT) return;
  if (btlPmd[who].load(c.dex, c.shiny)) btlPmdDex[who] = key;   // NOT (uint8_t): Hoenn runs past 255
}

static void btlFreeSprites() {
  for (int i = 0; i < 2; i++) { btlPmd[i].unload(); btlPmdDex[i] = 0; }
}

static void btlSay(const char *fmt, ...) {
  if (btlMsgCount >= sizeof(btlMsg) / sizeof(btlMsg[0])) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(btlMsg[btlMsgCount], sizeof(btlMsg[0]), fmt, ap);
  va_end(ap);
  btlMsgHp[btlMsgCount][0] = btlYou.hp;
  btlMsgHp[btlMsgCount][1] = btlFoe.hp;
  btlMsgAt[btlMsgCount][0] = btlSquadAt;
  btlMsgAt[btlMsgCount][1] = btlFoeAt;
  btlMsgFaint[btlMsgCount] = 0;
  btlMsgCount++;
}

static inline uint8_t btlSideOf(const Combatant &c) { return &c == &btlYou ? 0 : 1; }

// "X fainted!", marked so its sprite drops with it.
static void btlSayFaint(const Combatant &c) {
  uint8_t n = btlMsgCount;
  btlSay(T(S_BTL_FAINT), c.name);
  if (btlMsgCount > n) btlMsgFaint[n] |= (uint8_t)(1 << btlSideOf(c));
}

// THE one way a faint is staged: the drop waits for the side's faint line,
// saying one if the turn's narration did not (a recoil faint), and starts on
// the spot only if the queue was too full to hold it.
static void btlFaintArm(uint8_t who) {
  uint8_t bit = (uint8_t)(1 << who);
  for (uint8_t i = 0; i < btlMsgCount; i++)
    if (btlMsgFaint[i] & bit) return;
  btlSayFaint(who == 0 ? btlYou : btlFoe);
  for (uint8_t i = 0; i < btlMsgCount; i++)
    if (btlMsgFaint[i] & bit) return;
  btlFaintUntil[who] = millis() + BTL_FAINT_MS;
}

// The line on screen announces a faint: start that drop (once -- the bit is
// spent). Called every frame and after every dismiss.
// A two-turn move's sprite leaving (`out`) or coming back (v4.12). The kind
// is read off the creature's wound-up move when it leaves.
void btlHideStart(uint8_t who, bool out) {
  const Combatant &c = who == 0 ? btlYou : btlFoe;
  if (out) {
    uint8_t k = battleHidden(c);
    if (!k && c.charging < MOVE_COUNT && MOVE_TBL[c.charging].effect == EF_CHARGE)
      k = (uint8_t)MOVE_TBL[c.charging].param;
    if (!k) return;
    btlHideKind[who] = btlHideShown[who] = k;
  } else {
    if (!btlHideKind[who]) return;
    btlHideKind[who] = 0;
  }
  btlHideAt[who] = millis();
}
// A creature coming on, or a fight starting, is in plain sight.
static void btlHideReset(uint8_t who) { btlHideKind[who] = btlHideShown[who] = 0; btlHideAt[who] = 0; }

void btlFaintFromHead() {
  if (!btlMsgCount || !btlMsgFaint[0]) return;
  for (uint8_t who = 0; who < 2; who++) {
    if (btlMsgFaint[0] & (1 << who)) btlFaintUntil[who] = millis() + BTL_FAINT_MS;
    // A TRANSFORM line: the sprite becomes what it copied (v3.98). The name
    // stays the creature's own, as in the games ("DITTO used TACKLE").
    if (btlMsgFaint[0] & BTL_MSG_XFORM(who)) btlSyncSprite(who, who == 0 ? btlYou : btlFoe);
    if (btlMsgFaint[0] & BTL_MSG_HIDE(who)) btlHideStart(who, true);
    if (btlMsgFaint[0] & BTL_MSG_SHOW(who)) btlHideStart(who, false);
  }
  btlMsgFaint[0] = 0;
}

// Turns a TurnLog into narration. Everything here was already decided by the
// engine -- nothing is recomputed, so the text can never disagree with the maths.
// Picks the cue for an action from the TurnLog, so the sound can never
// disagree with what actually happened.
static void btlSfxFor(const TurnLog &lg) {
  if (lg.targetFainted) { sfxPlay(SFX_FAINT); return; }
  if (lg.inflicted) { sfxPlay(SFX_STATUS); return; }
  if (lg.damage && lg.effPct > 100) { sfxPlay(SFX_SUPER); return; }
  if (lg.damage) {
    sfxPlay(lg.move && MOVE_TBL[lg.move].cat == MC_SPEC ? SFX_BEAM : SFX_HIT);
    return;
  }
  if (lg.move && MOVE_TBL[lg.move].cat == MC_STATUS && !lg.missed) sfxPlay(SFX_STATUS);
}

static void btlNarrate(const Combatant &actor, const Combatant &target, const TurnLog &lg) {
  if (lg.skipped) return;
  btlSfxFor(lg);
  if (lg.hurtSelf) { btlSay(T(S_BTL_HURTSELF)); return; }
  if (lg.charged) {   // the wind-up, in the games' words, and the sprite leaves (v4.12)
    uint8_t who = btlSideOf(actor);
    uint8_t hide = lg.move < MOVE_COUNT ? (uint8_t)MOVE_TBL[lg.move].param : 0;
    static const StrId CHG[5] = { S_CHG_SUN, S_CHG_DIG, S_CHG_FLY, S_CHG_DIVE, S_CHG_VANISH };
    StrId line = hide < 5 ? CHG[hide] : S_CHG_SUN;
    if (lg.move == MV_BOUNCE) line = S_CHG_BOUNCE;
    uint8_t n = btlMsgCount;
    btlSay(T(line), actor.name);
    if (hide) {
      if (btlMsgCount > n) btlMsgFaint[n] |= BTL_MSG_HIDE(who);
      else btlHideStart(who, true);   // no room for the line: now
    }
    return;
  }
  if (lg.move) {
    uint8_t n = btlMsgCount;
    btlSay(T(S_BTL_USED), actor.name, moveName(lg.move));
    // the strike of a hiding move: it comes back with its line (v4.12)
    if (lg.move < MOVE_COUNT && MOVE_TBL[lg.move].effect == EF_CHARGE && MOVE_TBL[lg.move].param > 0) {
      uint8_t who = btlSideOf(actor);
      if (btlMsgCount > n) btlMsgFaint[n] |= BTL_MSG_SHOW(who);
      else btlHideStart(who, false);
    }
  }
  if (lg.evaded) { btlSay(T(S_BTL_AVOIDED), target.name); return; }
  if (lg.missed) { btlSay(T(S_BTL_MISS), actor.name); return; }
  if (lg.failed) { btlSay(T(S_BTL_FAILED)); return; }
  if (lg.transformed) {
    uint8_t n = btlMsgCount, who = btlSideOf(actor);
    btlSay(T(S_BTL_TRANSFORM_FMT), actor.name, DEX_TBL[target.dex].name);
    if (btlMsgCount > n) btlMsgFaint[n] |= BTL_MSG_XFORM(who);
    else btlSyncSprite(who, actor);   // no room for the line: change it now
    return;
  }
  if (lg.sketched) { btlSay(T(S_BTL_SKETCHED), actor.name, moveName(lg.sketched)); return; }
  if (lg.immune) { btlSay(T(S_BTL_IMMUNE)); return; }
  if (lg.crit) btlSay(T(S_BTL_CRIT));
  if (lg.damage && lg.effPct > 100) btlSay(T(S_BTL_SUPER));
  else if (lg.damage && lg.effPct < 100) btlSay(T(S_BTL_WEAK));
  if (lg.inflicted) {
    static const StrId AIL_STR[] = { S_AIL_PARA, S_AIL_PARA, S_AIL_BURN, S_AIL_POISON,
                                     S_AIL_SLEEP, S_AIL_FREEZE, S_AIL_CONFUSE };
    if (lg.inflicted < 7) btlSay(T(S_BTL_STATUS), target.name, T(AIL_STR[lg.inflicted]));
  }
  // A stat stage that moved: a status move's (Growl, Swords Dance) or the one a
  // damaging move carries (Bubble Beam, Close Combat). One stat is named; a
  // move touching several (Dragon Dance, Ancient Power) says STATS.
  if (lg.stageMask && lg.stageDelta) {
    static const uint8_t BIT[5] = { ST_ATK, ST_DEF, ST_SPA, ST_SPD, ST_SPE };
    static const StrId NAME[5] = { S_ST_ATTACK, S_ST_DEFENSE, S_ST_SPATK, S_ST_SPDEF, S_ST_SPEED };
    StrId stat = S_ST_STATS;
    for (int k = 0; k < 5; k++)
      if (lg.stageMask == BIT[k]) stat = NAME[k];
    bool big = lg.stageDelta >= 2 || lg.stageDelta <= -2;
    StrId fmt = lg.stageDelta > 0 ? (big ? S_BTL_STAT_UP2 : S_BTL_STAT_UP)
                                  : (big ? S_BTL_STAT_DOWN2 : S_BTL_STAT_DOWN);
    const Combatant &who = lg.stageOnUser ? actor : target;
    if (!who.fainted()) btlSay(T(fmt), who.name, T(stat));
  }
  if (lg.targetFainted) btlSayFaint(target);
}

// An end-of-turn tick: poison or a burn, with its own line so the bar's drop
// reads as the status and not as the last attack (v3.64).
static void btlNarrateTick(const Combatant &c, const TurnLog &lg) {
  if (!lg.damage) return;
  btlSay(T(lg.inflicted == AIL_BURN ? S_BTL_HURT_BRN : S_BTL_HURT_PSN), c.name);
  if (lg.targetFainted) btlSayFaint(c);
}

static_assert(1 + sizeof(LinkResult) <= LINK_MAX_PAYLOAD, "a turn's result must fit one packet");

// The host's record of this turn's beats, shipped in the LinkResult (v3.64).
LinkBeat btlBeats[LINK_BEATS];
uint8_t btlBeatN = 0;
static void btlBeat(bool hostActed, uint8_t kind, const TurnLog &lg) {
  if (!btlLink || btlBeatN >= LINK_BEATS || lg.skipped) return;
  LinkBeat &b = btlBeats[btlBeatN++];
  b.who = hostActed ? 0 : 1;
  b.kind = kind;
  b.move = lg.move;
  b.flags = (lg.missed ? LB_MISSED : 0) | (lg.crit ? LB_CRIT : 0) | (lg.immune ? LB_IMMUNE : 0) |
            (lg.hurtSelf ? LB_HURTSELF : 0) | (lg.charged ? LB_CHARGED : 0) |
            (lg.targetFainted ? LB_FAINTED : 0) | (lg.stageOnUser ? LB_STAGE_USER : 0);
  b.eff = lg.evaded ? LB_EFF_EVADED : !lg.damage ? 0 : lg.effPct > 100 ? 1 : lg.effPct < 100 ? 2 : 3;
  b.inflicted = lg.inflicted;
  b.stageMask = lg.stageMask;
  b.stageDelta = lg.stageDelta;
  // the field also carries TRANSFORM's outcome (v3.96): 1 = it took
  b.sketch = lg.failed ? LB_SKETCH_FAILED : lg.transformed ? 1 : lg.sketched;
  b.hostHp = btlYou.hp;      // only the host records: its side is btlYou
  b.guestHp = btlFoe.hp;
}

// A beat back into a TurnLog, for the guest's narration -- the same function
// the host used, so the two boards cannot word a turn differently.
static TurnLog btlBeatLog(const LinkBeat &b) {
  TurnLog lg;
  lg.move = b.move;
  lg.missed = b.flags & LB_MISSED;
  lg.crit = b.flags & LB_CRIT;
  lg.immune = b.flags & LB_IMMUNE;
  lg.hurtSelf = b.flags & LB_HURTSELF;
  lg.charged = b.flags & LB_CHARGED;
  lg.targetFainted = b.flags & LB_FAINTED;
  lg.stageOnUser = b.flags & LB_STAGE_USER;
  lg.effPct = b.eff == 1 ? 200 : b.eff == 2 ? 50 : 100;
  lg.evaded = b.eff == LB_EFF_EVADED;
  lg.damage = (b.eff && !lg.evaded) ? 1 : 0;
  lg.inflicted = b.inflicted < 7 ? b.inflicted : 0;
  lg.stageMask = b.stageMask;
  lg.stageDelta = b.stageDelta;
  if (b.sketch == LB_SKETCH_FAILED) lg.failed = true;
  else if (b.move == MV_TRANSFORM) lg.transformed = b.sketch == 1;
  else if (b.sketch < MOVE_COUNT) lg.sketched = b.sketch;
  return lg;
}

// Builds one LEADER's creature through Pet, so it gets the same stat formula
// and the same learnset-driven moveset the player's creatures do. The ONE
// answer for a leader's IVs and training (v3.58): easy is the games' story
// leaders (no training, IV 16), hard their post-game facilities (full
// training, IV 31). Training scales with level like the player's.
static void foeFromSpecies(Combatant &c, int16_t dex, uint8_t lvl, bool hard, uint8_t region, uint8_t seat) {
  Pet foe;
  foe.dbgHatchAs(dex, false);
  uint8_t iv = hard ? HARD_IV : EASY_IV;
  foe.ivAtk = foe.ivDef = foe.ivSpe = foe.ivHp = iv;
  // hard: the ladder's tuned training (trainers.h, v3.95), never past the IV's cap
  uint8_t tr = hard ? hardTraining(region, seat) : 0;
  if (tr > Pet::trMaxFor(iv)) tr = Pet::trMaxFor(iv);
  foe.trAtk = foe.trDef = foe.trSpe = tr;
  foe.ageMinutes = (uint32_t)(lvl ? lvl - 1 : 0) * MINUTES_PER_LEVEL;
  foe.relearnFromLevel();
  combatantFromPet(c, foe);
}

// Your creatures carry their PP from fight to fight (pp.h); an opponent's
// stays full.
static void btlLoadPp(Combatant &c) {
  for (int i = 0; i < MOVE_SLOTS; i++)
    c.pp[i] = ppLeftSlot(c.uid, (uint8_t)i, c.moves[i], ppUpsAt(c.ppUps, i));
}

// THE one way a fight changes a creature's moves (v3.69): SKETCH turned slot
// `slot` into `to`, and that is for good, as in the games -- saved on the spot,
// so no way a fight ends (or the power going) can lose it. Found by ID among
// the live pet and the party, and only over a slot that still holds SKETCH, so
// it can neither change some other creature nor be applied twice. A creature
// that is nobody's (a wild foe, a LAN rival on this board) has no ID here.
bool sketchKeep(const CreatureUid &uid, uint8_t slot, uint8_t to) {
  if (!uid.valid() || slot >= MOVE_SLOTS || !to || to >= MOVE_COUNT ||
      to == MV_SKETCH || to == MV_STRUGGLE) return false;
  if (!pet.isEgg() && pet.uid == uid) {
    if (pet.moves[slot] != MV_SKETCH) return false;
    pet.moves[slot] = to;
    pet.saveNow();
    return true;
  }
  for (int i = 0; i < PARTY_SLOTS; i++) {
    PartyMon &m = party.slots[i];
    if (m.empty() || !(m.uid == uid)) continue;
    if (m.moves[slot] != MV_SKETCH) return false;
    m.moves[slot] = to;
    return party.save();
  }
  return false;
}

// After an action: a SKETCH by our side is kept on the creature, and in a LAN
// fight the squads exchanged at pairing learn it too, since a rematch is built
// from them (the host keeps the guest's copy in step; the guest its own, in
// btlApplyResult()).
static void btlSketched(bool ours, const TurnLog &lg) {
  if (!lg.sketched || lg.sketchSlot < 0) return;
  uint8_t s = (uint8_t)lg.sketchSlot;
  if (ours && !btlZone) sketchKeep(btlYou.uid, s, lg.sketched);   // not kept from the zone
  if (!btlLink) return;
  if (ours && btlSquadAt < lan.mineN) lan.mine[btlSquadAt].moves[s] = lg.sketched;
  if (!ours && btlFoeAt < lan.theirsN) lan.theirs[btlFoeAt].moves[s] = lg.sketched;
}

// What the fight has left of your active creature's PP, into the book. Every
// turn, so no way a fight ends can lose it; RAM only until loop() flushes.
static void btlRecordPp() {
  if (btlLink || btlZone || !btlYou.ppOn) return;   // the zone keeps its own ledger
  Combatant real = battleStored(btlYou);       // a TRANSFORM's borrowed moves are not its own
  ppRecord(real.uid, real.moves, real.pp, real.ppUps);
}

// Your side: the live pet first, then the banked party.
//
// Both ladders cap your LEVEL to the leader's best, so a gym is always fought
// on its own terms and grinding is never the answer -- the type chart, the
// movesets and the choices are. Hard additionally caps your team SIZE to the
// leader's, so Brock is two-on-two. The caps are applied while BUILDING the
// combatants, so nothing is ever written back to the stored creature, exactly
// like ailments.
static void buildSquadFrom(uint8_t maxLvl, uint8_t maxCount, const uint8_t *seq, uint8_t seqN);
static void buildSquad(uint8_t maxLvl, uint8_t maxCount, uint16_t mask) {
  uint8_t seq[PARTY_SLOTS + 1];
  uint8_t seqN = squadSequence(mask, seq);   // in the order picked: the first leads
  buildSquadFrom(maxLvl, maxCount, seq, seqN);
}

// THE Explore team (v4.15, owner): the whole party, the creature being raised
// first, then the banked in slot order -- never the last team picked for a gym,
// which Explore used to inherit without showing it.
static void buildWildSquad() {
  uint8_t seq[PARTY_SLOTS + 1];
  uint8_t k = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++)
    if (pickExists(n)) seq[k++] = n;
  buildSquadFrom(0, TRAINER_TEAM_MAX, seq, k);
}

static void buildSquadFrom(uint8_t maxLvl, uint8_t maxCount, const uint8_t *seq, uint8_t seqN) {
  btlSquadN = 0;
  btlSquadAt = 0;
  btlPetIn = false;
  if (maxCount > TRAINER_TEAM_MAX) maxCount = TRAINER_TEAM_MAX;
  for (uint8_t k = 0; k < seqN && btlSquadN < maxCount; k++) {
    uint8_t n = seq[k];
    if (n == 0) {
      Pet tmp = pet;                       // a copy: the real pet is untouched
      if (maxLvl && tmp.level() > maxLvl)
        tmp.ageMinutes = (uint32_t)(maxLvl - 1) * MINUTES_PER_LEVEL;
      combatantFromPet(btlSquad[btlSquadN], tmp);
      btlSquad[btlSquadN].ppOn = !cheatOn(CT_UNLIMITED_PP);
      btlLoadPp(btlSquad[btlSquadN++]);
      btlPetIn = true;      // the training reward goes to whoever fought for it
      continue;
    }
    int i = n - 1;
    PartyMon m = party.slots[i];
    if (maxLvl && m.level > maxLvl) m.level = maxLvl;
    combatantFromParty(btlSquad[btlSquadN], m);
    btlSquad[btlSquadN].ppOn = !cheatOn(CT_UNLIMITED_PP);   // the cheat; never LAN (suspended)
    btlLoadPp(btlSquad[btlSquadN++]);
  }
  if (btlSquadN) btlYou = btlSquad[0];
}

// How many you may bring: the leader's own count in hard mode, six otherwise.
// PICK_TRAINERS, not TRAINERS -- this answers for the fight being set up, so it
// must read the region the picker was opened for.
// THE team-size rule: the leader's own count on hard, unless the hidden
// setting lifts it. squadCap() (the picker) and startTrainerBattle() both ask.
static uint8_t teamCapFor(const Trainer &t, bool hard) {
  return hard && !settingOn(SET_NO_TEAM_CAP) ? t.count : TRAINER_TEAM_MAX;
}

uint8_t squadCap(uint8_t idx, bool hard) {
  if (idx == PICK_ZONE)                                 // the gauntlet: its rules' size; the tournament: up to six
    return pickZoneKind == ZONE_TOURNAMENT ? TRAINER_TEAM_MAX : gauntPending.size;
  if (idx >= TRAINER_COUNT) return TRAINER_TEAM_MAX;   // PICK_LAN: uncapped six
  return teamCapFor(PICK_TRAINERS[idx], hard);
}

// THE level cap: the leader's best, on both ladders (0 = none, with the
// hidden setting).
static uint8_t gymLevelCap(const Trainer &t) {
  if (settingOn(SET_NO_LEVEL_CAP)) return 0;
  uint8_t top = 0;
  for (int k = 0; k < t.count; k++)
    if (t.team[k].level > top) top = t.team[k].level;
  return top;
}

// A fight against another device. The squads are already exchanged; the host
// owns resolution and the guest renders what it is sent.
void startLinkBattle() {
  if (!lan.mineN || !lan.theirsN) return;
  // Rebuilt from lan.mine, NOT from squadMask. What we fight with has to be
  // exactly what the peer was told we have -- rebuilding from the party would
  // silently diverge if anything changed between offering and starting.
  btlSquadN = 0;
  btlSquadAt = 0;
  for (uint8_t i = 0; i < lan.mineN && i < TRAINER_TEAM_MAX; i++) {
    linkMonTo(btlSquad[btlSquadN], lan.mine[i]);
    battleFullPp(btlSquad[btlSquadN]);   // LAN counts PP from full, never the saved book
    // whose it is, so a SKETCH can be kept (sketchKeep()); btlRecordPp() never
    // writes the book in a LAN fight, so the ID touches nothing else here
    btlSquad[btlSquadN++].uid = lanMineUid[i];
  }
  if (!btlSquadN) return;
  btlYou = btlSquad[0];
  btlLink = true;
  btlZone = false;
  btlHall = false;
  btlLinkHost = lan.isHost;
  btlWild = false;
  btlSafari = false;
  btlTrainer = -1;
  btlHard = false;
  btlFoeAt = 0;
  btlFoeSent = 1;
  btlFoeSquadN = 0;
  for (uint8_t i = 0; i < lan.theirsN && i < TRAINER_TEAM_MAX; i++) {
    linkMonTo(btlFoeSquad[btlFoeSquadN], lan.theirs[i]);
    battleFullPp(btlFoeSquad[btlFoeSquadN++]);
  }
  btlFoe = btlFoeSquad[0];
  btlMyAct = 0;
  btlLinkPick = false;
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlWinUntil = 0;
  btlWinPending = false;
  btlLost = false;
  btlSwapDue = 0;
  lanWaitSince = 0;      // a rematch reuses this screen; the old wait is over
  lanQuitConfirm = false;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHideReset(0); btlHideReset(1);
  btlRunAsk = false;
  btlMasterAsk = false;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(btlMusic(false));
  btlFixScene();
  battleOpen = true;
}

void startTrainerBattle(uint8_t idx, bool hard) {
  if (idx >= TRAINER_COUNT || pet.isEgg() || pet.ceremony != CER_NONE) return;
  uint8_t region = gymRegion % GYM_REGIONS;
  // The League is fought as one run (v3.94): its first seat starts one, the rest
  // only as the run's next fight. Every way into a trainer fight comes here.
  bool startsRun = idx >= LEAGUE_FIRST && !leagueActive();
  if (idx >= LEAGUE_FIRST && !gymSeatOpen(region, idx, hard)) return;
  const Trainer &tr = TRAINER_SETS[region].list[idx];
  // BOTH ladders cap your level to the leader's best. Without it a L73 team
  // walks every trainer at 100% and the type chart never matters. Hard adds the
  // size cap on top, plus a smarter AI and better opposing IVs.
  buildSquad(gymLevelCap(tr), teamCapFor(tr, hard), squadMask);
  if (!btlSquadN) return;
  if (startsRun) leagueBegin(region, hard);
  btlTrainer = (int8_t)idx;
  btlRegion = region;
  btlHard = hard;
  btlWild = false;
  btlSafari = false;
  btlLink = false;   // never a leftover from a LAN fight that closed some other way
  btlZone = false;
  btlHall = false;
  btlFoeAt = 0;
  btlFoeSent = 1;
  foeFromSpecies(btlFoe, tr.team[0].dex, tr.team[0].level, hard, region, idx);
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlWinUntil = 0;
  btlWinPending = false;
  btlLost = false;
  btlSwapDue = 0;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHideReset(0); btlHideReset(1);
  btlRunAsk = false;
  btlMasterAsk = false;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(btlMusic(false));
  btlLungeUntil[0] = btlLungeUntil[1] = 0;
  btlHitUntil[0] = btlHitUntil[1] = 0;
  btlFixScene();
  battleOpen = true;
}

void startBattle(int16_t dex, uint8_t lvl) {
  if (pet.isEgg() || pet.ceremony != CER_NONE) return;
  if (dex < 1 || dex > DEX_COUNT) return;
  buildSquad(0, TRAINER_TEAM_MAX, 0xFFFF);
  if (!btlSquadN) return;
  // The opponent is built through Pet so it gets the same stat formula and the
  // same learnset-driven moveset the player's creature does -- no special-cased
  // "enemy" maths that could quietly diverge.
  Pet foe;
  foe.dbgHatchAs(dex, false);
  foe.ivAtk = foe.ivDef = foe.ivSpe = foe.ivHp = 20;
  foe.ageMinutes = (uint32_t)(lvl ? lvl - 1 : 0) * MINUTES_PER_LEVEL;
  foe.relearnFromLevel();
  combatantFromPet(btlFoe, foe);
  btlWild = false;
  btlSafari = false;
  btlLink = false;   // never a leftover from a LAN fight that closed some other way
  btlZone = false;
  btlHall = false;
  btlTrainer = -1;   // a one-off: never the last gym's leader, badge and all
  btlHard = false;
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlWinUntil = 0;
  btlWinPending = false;
  btlLost = false;
  btlSwapDue = 0;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHideReset(0); btlHideReset(1);
  btlRunAsk = false;
  btlMasterAsk = false;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(btlMusic(false));
  btlLungeUntil[0] = btlLungeUntil[1] = 0;
  btlHitUntil[0] = btlHitUntil[1] = 0;
  btlFixScene();
  battleOpen = true;
}

// The guest's whole turn: copy in what the host resolved and play the same
// animations the host is playing. It runs no battle logic at all -- that is the
// entire point of one side being authoritative (see link.h).
static void btlApplyResult() {
  if (lan.resultN < sizeof(LinkResult)) { lan.resultNew = false; return; }
  LinkResult r;
  memcpy(&r, lan.result, sizeof(r));
  lan.resultNew = false;

  // The wire says "host"/"guest"; here we are always the guest, so their fields
  // are the foe's and ours are ours.
  uint32_t now = millis();
  btlMsgCount = 0;
  // A result only comes once this board has acted, which is after it brought on
  // anything due -- or, on a pick turn (v4.02), is exactly what brings them on.
  btlSwapDue = 0;
  // Who is out. A switch the host made for either side this turn shows up here
  // as an index change, and is announced the way the host announces it.
  bool youIn = false, foeIn = false;
  if (r.guestIdx < btlSquadN && r.guestIdx != btlSquadAt) {
    btlSquad[btlSquadAt] = battleStored(btlYou);
    btlSquadAt = r.guestIdx;
    btlYou = btlSquad[btlSquadAt];
    btlSyncSprite(0, btlYou);
    btlLungeUntil[0] = btlHitUntil[0] = btlFaintUntil[0] = 0;
    btlEnterUntil[0] = now + BTL_ENTER_MS; btlHideReset(0);
    youIn = true;
  }
  if (r.hostIdx < btlFoeSquadN && r.hostIdx != btlFoeAt) {
    // the same live squad the host keeps, not a fresh copy off lan.theirs: a
    // creature that comes back keeps its PP and anything this board knew
    btlFoeSquad[btlFoeAt] = battleStored(btlFoe);
    btlFoeAt = r.hostIdx;
    btlFoe = btlFoeSquad[btlFoeAt];
    btlSyncSprite(1, btlFoe);
    btlLungeUntil[1] = btlHitUntil[1] = btlFaintUntil[1] = 0;
    btlEnterUntil[1] = now + BTL_ENTER_MS; btlHideReset(1);
    foeIn = true;
  }
  btlYou.hp = r.guestHp > btlYou.maxHp ? btlYou.maxHp : r.guestHp;
  btlFoe.hp = r.hostHp > btlFoe.maxHp ? btlFoe.maxHp : r.hostHp;
  // said once the HP is the host's, so the line carries the newcomer's real HP (v4.12)
  if (youIn) btlSay(T(S_BTL_GO), btlYou.name);
  if (foeIn) btlSay(T(S_BTL_SENDS), lan.peerName, btlFoe.name);
  btlYou.ailment = r.guestAil;
  btlFoe.ailment = r.hostAil;
  // A SKETCH the host resolved for us: kept, over a SKETCH slot only (v3.69).
  for (int i = 0; i < MOVE_SLOTS; i++) {
    uint8_t to = r.guestMoves[i];
    if (btlYou.moves[i] != MV_SKETCH || to == MV_SKETCH || !to || to >= MOVE_COUNT ||
        to == MV_STRUGGLE) continue;
    btlYou.moves[i] = to;
    sketchKeep(btlYou.uid, (uint8_t)i, to);
    if (btlSquadAt < lan.mineN) lan.mine[btlSquadAt].moves[i] = to;   // for a rematch
  }
  if (youIn) btlHpShown[0] = btlYou.hp;
  if (foeIn) btlHpShown[1] = btlFoe.hp;

  // The turn, beat by beat, through the host's own narration: each line is
  // said with the HP the host had right after that beat, so the bars drain
  // line by line here too. The absolute state is put back after.
  const uint16_t finalYou = btlYou.hp, finalFoe = btlFoe.hp;
  uint8_t n = r.beatN > LINK_BEATS ? LINK_BEATS : r.beatN;
  for (uint8_t k = 0; k < n; k++) {
    const LinkBeat &b = r.beats[k];
    btlYou.hp = b.guestHp > btlYou.maxHp ? btlYou.maxHp : b.guestHp;
    btlFoe.hp = b.hostHp > btlFoe.maxHp ? btlFoe.maxHp : b.hostHp;
    TurnLog lg = btlBeatLog(b);
    Combatant &actor = b.who == 0 ? btlFoe : btlYou;
    Combatant &target = b.who == 0 ? btlYou : btlFoe;
    // TRANSFORM: this board copies the host's decision from the squads both
    // boards already hold (the moves came with the pairing), before the line
    // that names it
    if (lg.transformed) battleTransform(actor, target);
    // a two-turn move: this board's copy winds up and strikes with the host's,
    // so the sprite leaves and the menu locks the same way (v4.12)
    if (b.kind == 0 && lg.move) actor.charging = lg.charged ? lg.move : 0;
    if (b.kind == 1) btlNarrateTick(actor, lg);
    else btlNarrate(actor, target, lg);
  }
  btlYou.hp = finalYou;
  btlFoe.hp = finalFoe;
  // the host spends PP; we show it -- after the beats, so a TRANSFORM this turn
  // is clamped against the moves it borrowed (v3.96)
  for (int i = 0; i < MOVE_SLOTS; i++) {
    uint8_t mx = btlYou.trueDex ? MOVE_TBL[btlYou.moves[i]].pp : ppMaxFor(btlYou.moves[i], ppUpsAt(btlYou.ppUps, i));
    btlYou.pp[i] = r.guestPp[i] > mx ? mx : r.guestPp[i];
  }
  if (r.guestDmg) btlHitUntil[0] = now + BTL_HIT_MS;
  if (r.hostDmg) btlHitUntil[1] = now + BTL_HIT_MS;
  // A faint is normally a beat's own line; one the beats did not carry is still
  // said, since dismissing that line is what brings the replacement on.
  if (btlYou.fainted()) btlFaintArm(0);
  if (btlFoe.fainted()) btlFaintArm(1);
  // Who comes on for a fainted side: the host's decision, never this board's.
  // btlDoSwap() brings them on when the faint message is dismissed -- and until
  // then the guest cannot act, so its next move is always chosen from the
  // creature the host will resolve it for.
  btlLinkPick = false;
  if (btlYou.fainted() && r.guestNext == LINK_PICK) { btlSwapDue |= 1; btlNextAt[0] = LINK_PICK; }
  if (btlFoe.fainted() && r.hostNext == LINK_PICK) { btlSwapDue |= 2; btlNextAt[1] = LINK_PICK; }
  if (btlYou.fainted() && r.guestNext < btlSquadN) {
    btlSwapDue |= 1;
    btlNextAt[0] = r.guestNext;
    btlNextHp[0] = r.guestNextHp;
    btlNextAil[0] = r.guestNextAil;
  }
  if (btlFoe.fainted() && r.hostNext < btlFoeSquadN) {
    btlSwapDue |= 2;
    btlNextAt[1] = r.hostNext;
    btlNextHp[1] = r.hostNextHp;
    btlNextAil[1] = r.hostNextAil;
  }
  // A side down with nobody left is the end, and the result already says so.
  // The host's END is sent once and never resent (tick() stops at LINK_DONE),
  // so a lost END used to leave this board waiting until the link timed out
  // and reported the rival gone instead of the result. The END, if it does
  // land, says the same thing.
  bool guestOut = btlYou.fainted() && r.guestNext == LINK_NO_NEXT;
  bool hostOut = btlFoe.fainted() && r.hostNext == LINK_NO_NEXT;
  if ((guestOut || hostOut) && lan.state != LINK_DONE) {
    lan.youWon = hostOut;      // the host's side empty -- both at once: the host's win
    if (guestOut && hostOut) lan.youWon = false;
    lan.state = LINK_DONE;     // btlLinkPoll() narrates it right after this
  }
}

// Radio packets land on another task, so the guest picks them up here, once a
// frame, rather than rendering from inside an interrupt.
static void btlLinkPoll() {
  if (!btlLink) return;

  // A peer that stopped answering. Ending the fight is the only honest thing to
  // do -- there is no result coming, and pretending otherwise is the hang this
  // whole layer exists to remove.
  if (!lan.live() && !btlOver) {
    btlOver = true;
    btlWon = false;
    audioMusic(MUS_NONE);
    btlMsgCount = 0;
    btlSay("%s", T(S_LAN_GONE));
    return;
  }

  if (btlLinkHost) {
    if (btlLinkPick && btlMyAct && lan.hasPeerAct() && !btlOver && !btlMsgCount) {
      btlResolvePick();
      return;
    }
    // Our own action was latched when it was tapped; theirs arrives whenever
    // the radio manages it. Whichever is second sets the turn going.
    if (btlMyAct && lan.hasPeerAct() && !btlOver && !btlMsgCount &&
        !btlSwapDue) {
      uint8_t act = btlMyAct;
      btlMyAct = 0;
      if (LINK_ACT_IS_SWITCH(act)) btlSwitchTo(LINK_ACT_SLOT(act));
      else btlResolve(battleMoveForSlot(btlYou, LINK_ACT_SLOT(act)));
    }
    return;
  }

  if (lan.resultNew) btlApplyResult();
  if (lan.state == LINK_DONE && !btlOver) {
    btlOver = true;
    btlWon = lan.youWon;
    audioMusic(btlWon ? btlMusic(true) : MUS_NONE);
    if (btlWon) sfxPlay(SFX_VICTORY);
    if (lan.peerForfeit) btlSay(T(S_LAN_FORFEIT), lan.peerName);   // the rival ran (v4.12)
    btlSay("%s", btlWon ? T(S_BTL_WIN) : T(S_BTL_LOSE));
    const uint8_t *rivalMac = linkNowPeerMac();
    if (rivalMac) pet.recordRivalResult(rivalMac, lan.peerName, btlWon);
  }
}

// Packs the outcome for the guest. Only the host ever calls this.
static void btlShipResult(uint8_t yourMove, uint8_t theirMove,
                          uint16_t hp0You, uint16_t hp0Foe, int8_t nYou, int8_t nFoe,
                          bool pickYou = false, bool pickFoe = false) {
  LinkResult r = {};
  r.hostHp = btlYou.hp;   r.guestHp = btlFoe.hp;
  r.hostAil = btlYou.ailment; r.guestAil = btlFoe.ailment;
  r.hostMove = yourMove;  r.guestMove = theirMove;
  r.hostDmg = (hp0You > btlYou.hp) ? hp0You - btlYou.hp : 0;
  r.guestDmg = (hp0Foe > btlFoe.hp) ? hp0Foe - btlFoe.hp : 0;
  r.hostIdx = btlSquadAt; r.guestIdx = btlFoeAt;
  if (btlYou.fainted() || btlFoe.fainted()) r.flags |= 0x04;
  for (int i = 0; i < MOVE_SLOTS; i++) r.guestPp[i] = btlFoe.pp[i];
  for (int i = 0; i < MOVE_SLOTS; i++) r.guestMoves[i] = btlFoe.moves[i];
  r.beatN = btlBeatN;
  memcpy(r.beats, btlBeats, sizeof(LinkBeat) * btlBeatN);
  r.hostNext = nYou < 0 ? LINK_NO_NEXT : (uint8_t)nYou;
  r.guestNext = nFoe < 0 ? LINK_NO_NEXT : (uint8_t)nFoe;
  if (nYou >= 0) { r.hostNextHp = btlSquad[nYou].hp; r.hostNextAil = btlSquad[nYou].ailment; }
  if (nFoe >= 0) { r.guestNextHp = btlFoeSquad[nFoe].hp; r.guestNextAil = btlFoeSquad[nFoe].ailment; }
  if (pickYou) r.hostNext = LINK_PICK;     // its player chooses (v4.02)
  if (pickFoe) r.guestNext = LINK_PICK;
  lan.sendResult((const uint8_t *)&r, (uint8_t)sizeof(r));
}

// ---------- wild battle actions ----------

// What beating a wild creature is worth. Each draw EXCLUDES every earlier one,
// so a settlement can never list the same item twice -- which would read as a
// bug rather than as luck, the same reasoning that stops rewardTraining()
// picking a stat with no headroom.
void wildGrantDrops() {   // not static: tm_test drives it
  wildDropN = 0;
  uint8_t n = wildDropCount(btlHard, (uint8_t)random(100));
  for (uint8_t i = 0; i < n && i < 4; i++) {
    uint32_t total = bag.weightTotal(wildDrops, wildDropN);
    if (!total) break;
    ItemKey k = bag.weightedDrop((uint32_t)random(total), wildDrops, wildDropN);
    if (!k) break;
    bag.add(k);
    wildDrops[wildDropN++] = k;
    btlSay(T(S_FOUND_ITEM), itemEntry(k).name);
  }
  // An evolution stone, only where the games leave one (v3.84, one roll a win
  // since v3.85). A catch is a win too, so a Safari area's stones come with a
  // catch -- the only way a Safari encounter is won.
  int stone = wildStoneFind(wildAreaNow, (uint8_t)random(100), (uint32_t)random(65536));
  if (stone >= 0 && wildDropN < 4) {
    ItemKey k = (ItemKey)(IT_FIRESTONE + stone);
    bag.add(k);
    wildDrops[wildDropN++] = k;
    btlSay(T(S_FOUND_ITEM), itemEntry(k).name);
  }
  // And now and then a TM the player does not own yet (v3.51). TMs are
  // reusable, so one already owned is never dropped twice.
  if ((uint32_t)random(100) < (btlHard ? TM_DROP_PCT_HARD : TM_DROP_PCT_EASY)) {
    uint8_t mv = tmRandomUnowned(pet, (uint32_t)random(0x7FFFFFFF));
    if (mv && pet.giveTm(mv)) {
      char tl[32];
      snprintf(tl, sizeof(tl), "TM %s", moveName(mv));
      btlSay(T(S_FOUND_ITEM), tl);
    }
  }
}

// Where a caught creature goes. It reuses the SAME slot-finding path a farewell
// uses -- party, then box, then ask -- rather than growing a second copy of it.
// CLAUDE.md's most repeated bug is a rule enforced in one path but not its
// twin, and "which slot does a creature take" is exactly that shape.
// A new creature into the party, else Bill's PC. False when neither has room
// (a full party and six of its species, or no PC at all). The
// Game Corner's prize creatures come in this way too.
// Has this board ever had a working PC (v3.66)? Until it has, nothing of ours
// can be on the partition, so pcBegin() may format leftovers of other firmware
// rather than refuse to mount them. Set on every good mount; in SAVE_FIELDS.
bool pcEverHeld() {
  Preferences p;
  if (!p.begin("tamapoke", true)) return false;
  bool held = p.getUChar("pcok", 0) != 0;
  p.end();
  return held;
}
void pcMarkHeld() {
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  if (!p.getUChar("pcok", 0) && !p.putUChar("pcok", 1)) logKeyFailure("pc", "pcok");
  p.end();
}

// Into the old box (party.box[]), the store while the PC is unavailable. The
// RAM slot is put back if the write does not land, as the trade board needs.
bool boxStore(const PartyMon &m) {
  int i = party.boxFirstFree();
  if (i < 0) return false;
  party.box[i] = m;
  if (party.boxSave()) return true;
  party.box[i] = PartyMon();
  return false;
}

// THE answer to "is there room for a new creature of this species" (v3.66): a
// free party slot, else the PC below six of it -- or, while the PC is
// unavailable, the old box. storeNewCreature(), the prize counter, trades and
// the trade board all ask this or store by the same order.
bool roomFor(int16_t dex) {
  if (party.firstFree() >= 0) return true;
  if (pcAvailable()) return pcCount(dex) < PC_PER_SPECIES;
  return party.boxFirstFree() >= 0;
}

bool storeNewCreature(const PartyMon &m) {
  // NOT registered in the Pokedex here. Registration means "you raised this",
  // and switchTo() does it when the creature actually becomes the one you are
  // raising -- so catching one and leaving it in the box does not fill the dex.
  if (party.add(m)) return true;
  return pcAvailable() ? pcPut(m) >= 0 : boxStore(m);
}

static void wildStoreCaught() {
  PartyMon m = wildToPartyMon();
  if (storeNewCreature(m)) return;
  // Both full: hand it to the chooser the endings already own. endedKind is
  // only ever tested against CER_NONE by that flow, so this is the intended
  // handover and not a borrowed meaning. Through setEnded() so it is written to
  // the pet checkpoint as well -- a creature you just caught and have not yet
  // found a slot for must not evaporate on a power cut either.
  pet.setEnded(m, CER_RELEASE);
}

static void btlWildCaught();
static void btlSafariAct(uint8_t a);

// A Safari line about the foe (wild.h's SAFARI_* lines).
static void btlSafariSays(uint8_t what) {
  switch (what) {
    case SAFARI_EATING:    btlSay(T(S_SAFARI_EATING), btlFoe.name); break;
    case SAFARI_ANGRY:     btlSay(T(S_SAFARI_ANGRY), btlFoe.name); break;
    case SAFARI_CURIOUS:   btlSay(T(S_SAFARI_CURIOUS), btlFoe.name); break;
    case SAFARI_CLOSER:    btlSay(T(S_SAFARI_CLOSER), pet.trainerName); break;
    case SAFARI_NO_CLOSER: btlSay("%s", T(S_SAFARI_NO_CLOSER)); break;
    case SAFARI_WATCHING:  btlSay(T(S_SAFARI_WATCHING), btlFoe.name); break;
    default: break;
  }
}

// The battle's main menu, cell i: its label and whether it can be used. THE
// list renderBattle() draws and battleTap() reads (v3.75) -- a Safari fight
// offers its game's four in the same cells: BALL / BAIT / ROCK / RUN (Kanto),
// BALL / POKEBLOCK / GO NEAR / RUN (Hoenn), BALL / BAIT / MUD / RUN (Sinnoh).
const char *btlMainOpt(uint8_t i, bool *live) {
  static char ballLabel[16];
  *live = true;
  if (btlSafari) {
    switch (i) {
      case 0:
        snprintf(ballLabel, sizeof(ballLabel), T(S_SAFARI_BALL_FMT), btlSafariSt.balls);
        *live = btlSafariSt.balls > 0;
        return ballLabel;
      case 1: return T(btlSafariSt.rules == SAFARI_EMERALD ? S_SAFARI_BLOCK : S_SAFARI_BAIT);
      case 2: return T(btlSafariSt.rules == SAFARI_EMERALD ? S_SAFARI_GO_NEAR
                       : btlSafariSt.rules == SAFARI_PLATINUM ? S_SAFARI_MUD : S_SAFARI_ROCK);
      default: return T(S_BTL_RUN);
    }
  }
  static const StrId OPT[4] = { S_FIGHT, S_BAG, S_BTL_SWITCH, S_BTL_RUN };
  // The bag is dead in a link fight: an item the peer was never told about
  // would desync the two devices, and the host is authoritative.
  if (i == 1 && (btlLink || btlZone || btlHall)) *live = false;   // no items in the zone or the Hall either
  return T(OPT[i & 3]);
}

// Throwing a ball. Spends the turn either way: a free capture attempt every
// round would make weakening the target pointless.
static void btlThrowBall(ItemKey k) {
  if (!bag.consume(k)) { sfxPlay(SFX_DENY); return; }
  btlMenu = 0;
  btlSay(T(S_THREW), itemEntry(k).name);
  uint8_t chance = wildCaptureChance(DEX_TBL[btlFoe.dex].rarity, btlFoe.hp,
                                     btlFoe.maxHp, btlFoe.ailment != AIL_NONE,
                                     itemEntry(k).param);
  if (random(100) < chance) {
    btlWildCaught();
    return;
  }
  sfxPlay(SFX_DENY);
  btlSay("%s", T(S_BROKE_FREE));
  btlResolve(0);   // move 0 = no attack, so only the foe acts
}

// A wild creature is caught: stored (party, PC, box), saved, narrated and its
// drops granted. The ONE catch path -- the bag's balls and the Safari ball both
// end here.
static void btlWildCaught() {
  {
    wildCaught = true;
    btlOver = true;
    btlWon = true;
    // A legendary with a home is caught for good: it stops appearing in
    // Explore. Saved by the saveNow() below, with the creature itself.
    if (wildLegend >= 0) pet.setLegendCaught((uint8_t)wildLegend);
    if (wildFixed >= 0) pet.setFixedCaught((uint8_t)wildFixed);   // the same for a one-off
    wildStoreCaught();
    // wildStoreCaught() saves the PARTY (or the pet checkpoint, via
    // setEnded(), only in the both-full fallback) -- but the common case
    // never re-saves the live pet's OWN checkpoint here. That left it
    // several actions stale by the time anything else finally saved it,
    // which is the moment real hardware chose to have a transient NVS write
    // failure -- discovered only then, with a party-screen swap already in
    // flight, instead of here where nothing is at risk either way.
    pet.saveNow();
    audioMusic(btlMusic(true));
    sfxPlay(SFX_VICTORY);
    btlSay(T(S_CAUGHT), btlFoe.name);
    wildGrantDrops();
  }
}

// One Safari turn (v3.75, v3.76): the foe decides whether it will flee as the
// turn starts (every game's AI chooses before the player's action lands), then
// the player's action, then the foe flees or stays. a: 0 BALL, 1 BAIT /
// POKEBLOCK, 2 ROCK / MUD / GO NEAR, 3 RUN. The game is btlSafariSt.rules.
static void btlSafariAct(uint8_t a) {
  btlMenu = 0;
  bool flee = safariFlees(btlSafariSt, (uint16_t)random(65536));
  if (a == 3) {                       // running always works in the Safari
    sfxPlay(SFX_TAP);
    btlOver = true;
    btlWon = false;
    audioMusic(MUS_NONE);
    btlSay("%s", T(S_GOT_AWAY));
    return;
  }
  uint8_t said = SAFARI_SAID_NOTHING;
  if (a == 0) {
    if (!btlSafariSt.balls) { sfxPlay(SFX_DENY); return; }
    btlSafariSt.balls--;
    btlSay(T(S_THREW), T(S_SAFARI_BALL));
    uint16_t rolls[4];
    for (uint16_t &r : rolls) r = (uint16_t)random(65536);
    if (safariBallShakes(btlSafariSt, rolls) >= 4) {
      btlWildCaught();
      return;
    }
    sfxPlay(SFX_DENY);
    btlSay("%s", T(S_BROKE_FREE));
    if (!btlSafariSt.balls) {         // the games' "out of Safari Balls"
      btlOver = true;
      btlWon = false;
      audioMusic(MUS_NONE);
      btlSay("%s", T(S_SAFARI_OUT));
      return;
    }
  } else {
    sfxPlay(SFX_TAP);
    uint8_t g = btlSafariSt.rules;
    if (a == 1) {
      said = safariBait(btlSafariSt, (uint8_t)random(g == SAFARI_PLATINUM ? 10 : 5));
      btlSay(T(g == SAFARI_EMERALD ? S_SAFARI_THREW_BLOCK : S_SAFARI_THREW_BAIT), pet.trainerName);
    } else {
      said = safariRock(btlSafariSt, (uint8_t)random(g == SAFARI_PLATINUM ? 10 : 5));
      if (g != SAFARI_EMERALD)
        btlSay(T(g == SAFARI_PLATINUM ? S_SAFARI_THREW_MUD : S_SAFARI_THREW_ROCK), pet.trainerName);
    }
  }
  if (said != SAFARI_SAID_NOTHING) btlSafariSays(said);
  if (flee) {
    btlOver = true;
    btlWon = false;
    audioMusic(MUS_NONE);
    btlSay(T(S_WILD_FLED), btlFoe.name);
    return;
  }
  btlSafariSays(safariWatch(btlSafariSt));
}

// A potion or a full heal, on whichever creature is out. It works on the
// Combatant, so like every ailment it is battle-only and is never written back.
static uint8_t btlBagCount() {
  uint8_t n = 0, d = bag.distinctCount();
  for (uint8_t idx = 0; idx < d; idx++)
    if (itemUsableInBattle(bag.keyAt(idx))) n++;
  return n;
}

// The i-th usable item, in bag order. False past the end.
static bool btlBagAt(uint8_t i, ItemKey *out) {
  uint8_t d = bag.distinctCount();
  for (uint8_t idx = 0; idx < d; idx++) {
    ItemKey k = bag.keyAt(idx);
    if (!itemUsableInBattle(k)) continue;
    if (!i--) { *out = k; return true; }
  }
  return false;
}

// A move slot's PP ceiling in this fight: a TRANSFORM's borrowed move has the
// table's PP (battleTransform()), the creature's own has its slot's PP Ups.
// The FIGHT grid and the ETHER pick both draw it.
static uint8_t btlPpMaxAt(uint8_t i) {
  uint8_t mv = btlYou.moves[i];
  if (!mv || mv >= MOVE_COUNT) return 0;
  return btlYou.trueDex ? MOVE_TBL[mv].pp : ppMaxFor(mv, ppUpsAt(btlYou.ppUps, i));
}
// THE rule for an ETHER on slot i in a fight: a real move with PP to give
// back, in a fight that counts PP. The pick's drawing and its tap both ask it.
static bool btlEtherCan(uint8_t i) {
  if (i >= MOVE_SLOTS || !btlYou.ppOn) return false;
  uint8_t mv = btlYou.moves[i];
  if (!mv || mv >= MOVE_COUNT || mv == MV_STRUGGLE) return false;
  return btlYou.pp[i] < btlPpMaxAt(i);
}
static bool btlEtherAny() {
  for (uint8_t i = 0; i < MOVE_SLOTS; i++) if (btlEtherCan(i)) return true;
  return false;
}
// The PP slot i would have after the ETHER.
static uint8_t btlEtherTo(uint8_t i) {
  uint16_t to = (uint16_t)btlYou.pp[i] + (uint16_t)itemEntry((ItemKey)btlEtherItem).param;
  uint8_t mx = btlPpMaxAt(i);
  return to > mx ? mx : (uint8_t)to;
}
// Uses the ETHER on slot i: the item is spent, the PP comes back, the turn
// is used (as in the games). The fight's PP reaches the PP book at its end
// (btlRecordPp), as PP spent does.
static void btlEtherOn(uint8_t i) {
  if (!btlEtherCan(i)) { sfxPlay(SFX_DENY); return; }
  ItemKey k = (ItemKey)btlEtherItem;
  if (!bag.consume(k)) { sfxPlay(SFX_DENY); btlMenu = 0; return; }
  btlYou.pp[i] = btlEtherTo(i);
  btlMenu = 0;
  sfxPlay(SFX_TAP);
  btlSay(T(S_ITEM_USED), itemEntry(k).name);
  btlSay(T(S_BTL_PP_BACK_FMT), moveName(btlYou.moves[i]));
  btlResolve(0);
}

static void btlUseItem(ItemKey k) {
  const ItemEntry &e = itemEntry(k);
  bool useful = (e.category == IC_HEAL) ? btlYou.hp < btlYou.maxHp
              : (e.category == IC_CURE) ? btlYou.ailment != AIL_NONE
              : (e.category == IC_XSTAT) ? e.param < SI_COUNT && btlYou.stage[e.param] < 6
              : false;
  if (!useful) { sfxPlay(SFX_DENY); btlSay("%s", T(S_ITEM_NOUSE)); btlMenu = 0; return; }
  if (!bag.consume(k)) { sfxPlay(SFX_DENY); return; }
  int8_t rose = 0;   // an X item's stages, after the cap
  if (e.category == IC_HEAL) {
    uint32_t hp = (uint32_t)btlYou.hp + (uint16_t)e.param;
    btlYou.hp = hp > btlYou.maxHp ? btlYou.maxHp : (uint16_t)hp;
  } else if (e.category == IC_XSTAT) {
    // the same -6..+6 stages a move raises; they last while it stays in
    int8_t to = (int8_t)(btlYou.stage[e.param] + e.amount);
    if (to > 6) to = 6;
    rose = (int8_t)(to - btlYou.stage[e.param]);
    btlYou.stage[e.param] = to;
  } else {
    btlYou.ailment = AIL_NONE;
    btlYou.ailTurns = 0;
    btlYou.confuseTurns = 0;
  }
  btlMenu = 0;
  sfxPlay(SFX_TAP);
  btlSay(T(S_ITEM_USED), e.name);
  if (rose) btlSay(T(rose >= 2 ? S_BTL_STAT_UP2 : S_BTL_STAT_UP), btlYou.name,
                   T((StrId)(S_ST_ATTACK + e.param)));   // S_ST_* follow SI_* (asserted below)
  btlResolve(0);   // using an item costs the turn, as it does in the real games
}

// One exchange: both sides act in speed order, then burn/poison chip.
// Who a trainer sends next (v4.02), or -1 with nobody left. On easy, the team
// in order, as the games' story trainers do. On hard, by matchup against the
// creature it will face: the best of its own types against that creature's,
// less the worst that creature's types do back -- the shape of the smart AI's
// move scoring, judged on typing because the next creature is not built yet.
// A zone opponent's next (v4.03): by matchup, among its standing ones, as a
// hard trainer picks.
static int8_t btlZoneNext() {
  int8_t best = -1;
  int bestScore = -100000;
  for (uint8_t k = 0; k < btlFoeSquadN; k++) {
    if (k == btlFoeAt || btlFoeSquad[k].fainted()) continue;
    int score = battleMatchScore(btlFoeSquad[k].dex, btlYou.dex) * 8 + btlFoeSquad[k].level;
    if (score > bestScore) { bestScore = score; best = (int8_t)k; }
  }
  return best;
}

int8_t btlTrainerNext() {
  const Trainer &t = BTL_TRAINERS[btlTrainer];
  int8_t best = -1;
  int bestScore = -100000;
  for (uint8_t k = 0; k < t.count; k++) {
    if (btlFoeSent & (1 << k)) continue;
    if (!btlHard) return (int8_t)k;
    int score = battleMatchScore(t.team[k].dex, btlYou.dex) * 8 + t.team[k].level;   // a level breaks a tie
    if (score > bestScore) { bestScore = score; best = (int8_t)k; }
  }
  return best;
}

// The foe sends `to` in, spending its turn (a LAN rival's switch, a zone AI's).
static void btlFoeSwitchIn(uint8_t to, const char *who) {
  btlFoeSquad[btlFoeAt] = battleStored(btlFoe);     // remember how battered it was
  btlFoeAt = to;
  btlFoe = btlFoeSquad[to];
  btlHpShown[1] = btlFoe.hp;
  btlSyncSprite(1, btlFoe);
  btlLungeUntil[1] = btlHitUntil[1] = btlFaintUntil[1] = 0;
  btlEnterUntil[1] = millis() + BTL_ENTER_MS; btlHideReset(1);
  btlSay(T(S_BTL_SENDS), who, btlFoe.name);
}

// Whether a zone opponent switches this turn (v4.05), and to whom; -1 stays.
// Only where its format turns switching on, never in the first
// AI_SWITCH_COOLDOWN turns of a creature's stay, never mid charge or recharge.
static int8_t btlZoneSwitch() {
  if (!btlZone || !zoneFoe.switching || btlFoeCool < AI_SWITCH_COOLDOWN) return -1;
  if (btlFoe.charging || btlFoe.recharge) return -1;
  return aiSwitchTarget(btlFoeSquad, btlFoeSquadN, btlFoeAt, btlYou);
}

static void btlResolve(uint8_t yourMove) {
  TurnLog lg;
  btlBeatN = 0;
  // Against another device the opponent's move comes off the wire, never from
  // the AI -- and the host is the only side that runs this at all.
  uint8_t foeMove;
  bool foeSwitched = false;
  uint32_t now = millis();
  if (btlLink) {
    // Off the wire, never from the AI. A switch is carried in the same message
    // as a move, and like our own switch it costs the turn: they change, we act.
    uint8_t act = lan.pendingAct;
    if (LINK_ACT_IS_SWITCH(act)) {
      uint8_t to = LINK_ACT_SLOT(act);
      if (to < btlFoeSquadN && to != btlFoeAt && !btlFoeSquad[to].fainted()) {
        btlFoeSwitchIn(to, lan.peerName);
        foeSwitched = true;
      }
      foeMove = 0;
    } else {
      foeMove = battleMoveForSlot(btlFoe, LINK_ACT_SLOT(act));   // STRUGGLE if nothing can be chosen
    }
    lan.pendingAct = 0;
  } else {
    if (btlFoeCoolAt != btlFoeAt) { btlFoeCoolAt = btlFoeAt; btlFoeCool = 0; }   // a creature came in
    int8_t sw = btlZoneSwitch();
    if (sw >= 0) {
      btlFoeSwitchIn((uint8_t)sw, zoneFoe.name);   // the switch is its turn
      btlFoeCoolAt = btlFoeAt;
      btlFoeCool = 0;
      foeSwitched = true;
      foeMove = 0;
    } else {
      foeMove = aiChooseMove(btlFoe, btlYou, btlHard);
      if (btlFoeCool < 255) btlFoeCool++;
    }
    // A wild creature can leave. It spends its ACTION doing so rather than
    // fleeing and attacking in the same turn, so the fight simply ends -- with
    // no drops, which is what makes weakening it worth doing before it goes.
    if (btlWild && random(100) < wildFoeEscapeChance(btlFoe.hp, btlFoe.maxHp)) {
      btlOver = true;
      btlWon = false;
      audioMusic(MUS_NONE);
      btlSay(T(S_WILD_FLED), btlFoe.name);
      return;
    }
  }
  (void)foeSwitched;

  bool youFirst = battleMovesFirst(btlYou, yourMove, btlFoe, foeMove);
  Combatant *a = youFirst ? &btlYou : &btlFoe;
  Combatant *b = youFirst ? &btlFoe : &btlYou;
  uint8_t ma = youFirst ? yourMove : foeMove;
  uint8_t mb = youFirst ? foeMove : yourMove;

  uint16_t hp0You = btlYou.hp, hp0Foe = btlFoe.hp;
  battleAct(*a, *b, ma, lg);
  btlSketched(a == &btlYou, lg);
  // what was really used (an empty move becomes STRUGGLE), for the guest
  uint8_t usedYou = yourMove, usedFoe = foeMove;
  if (a == &btlYou) usedYou = lg.move; else usedFoe = lg.move;
  btlNarrate(*a, *b, lg);
  btlBeat(a == &btlYou, 0, lg);
  if (lg.damage && !lg.hurtSelf) btlLungeUntil[a == &btlYou ? 0 : 1] = now + BTL_LUNGE_MS;
  if (!b->fainted()) {
    battleAct(*b, *a, mb, lg);
    btlSketched(b == &btlYou, lg);
    if (b == &btlYou) usedYou = lg.move; else usedFoe = lg.move;
    btlNarrate(*b, *a, lg);
    btlBeat(b == &btlYou, 0, lg);
    if (lg.damage && !lg.hurtSelf)
      btlLungeUntil[b == &btlYou ? 0 : 1] = now + BTL_LUNGE_MS + BTL_LUNGE_MS;
  }
  // whoever actually lost health flinches, whichever side dealt it
  if (btlYou.hp < hp0You) btlHitUntil[0] = now + BTL_HIT_MS;
  if (btlFoe.hp < hp0Foe) btlHitUntil[1] = now + BTL_HIT_MS;
  btlRecordPp();
  if (!btlYou.fainted() && !btlFoe.fainted()) {
    battleEndTurn(btlYou, lg);
    if (lg.damage) { btlNarrateTick(btlYou, lg); btlBeat(true, 1, lg); }
    battleEndTurn(btlFoe, lg);
    if (lg.damage) { btlNarrateTick(btlFoe, lg); btlBeat(false, 1, lg); }
  }
  // Who comes on for whoever went down -- decided NOW, once, for both sides,
  // and shipped with the turn. By standing, not by index: after a switch the
  // next index may already have fainted while an earlier one has not.
  int8_t nYou = btlYou.fainted() ? battleNextStanding(btlSquad, btlSquadN, btlSquadAt) : -1;
  int8_t nFoe = -1;
  if (btlFoe.fainted()) {
    if (btlLink) nFoe = battleNextStanding(btlFoeSquad, btlFoeSquadN, btlFoeAt);
    else if (btlZone) nFoe = btlZoneNext();
    else if (btlTrainer >= 0) nFoe = btlTrainerNext();
  }
  // AFTER the end of the turn: a poison or burn tick is part of the turn, and
  // shipping before it left the guest a turn behind -- and a creature that
  // fainted to the tick never fainted on the guest's screen.
  // LAN (v4.02): a side with more than one that could follow is the PLAYER's
  // choice, made on the next turn; with only one, it simply comes on.
  bool pickYou = btlLink && btlYou.fainted() && nYou >= 0 && btlStandingOthers() > 1;
  bool pickFoe = btlLink && btlFoe.fainted() && nFoe >= 0 && btlFoeStandingOthers() > 1;
  if (btlLink && btlLinkHost) btlShipResult(usedYou, usedFoe, hp0You, hp0Foe, nYou, nFoe, pickYou, pickFoe);
  // Someone went down. The replacement is NOT swapped in here -- that made the
  // change instant and read as a jump cut. Flag it, let the sprite drop out of
  // frame, and swap when the player dismisses the message. A side with nobody
  // left ends the fight below instead.
  bool youOut = btlYou.fainted() && nYou < 0, foeOut = btlFoe.fainted() && nFoe < 0;
  if (!youOut && !foeOut && (nYou >= 0 || nFoe >= 0)) {
    if (nFoe >= 0) {
      btlSwapDue |= 2;
      btlNextAt[1] = pickFoe ? LINK_PICK : (uint8_t)nFoe;
      btlNextHp[1] = (btlLink || btlZone) ? btlFoeSquad[nFoe].hp : 0;
      btlNextAil[1] = (btlLink || btlZone) ? btlFoeSquad[nFoe].ailment : 0;
      btlFaintArm(1);
    }
    if (nYou >= 0) {
      btlSwapDue |= 1;
      btlNextAt[0] = pickYou ? LINK_PICK : (uint8_t)nYou;
      btlNextHp[0] = btlSquad[nYou].hp;
      btlNextAil[0] = btlSquad[nYou].ailment;
      btlFaintArm(0);
    }
    return;
  }
  if (youOut || foeOut) {
    btlOver = true;
    btlWon = foeOut;   // their side has nobody left (both empty at once: yours)
    // the last one down drops out of frame like every other, rather than the
    // fight cutting away with it still standing
    if (btlFoe.fainted()) btlFaintArm(1);
    if (btlYou.fainted()) btlFaintArm(0);
    btlNewBadge = false;
    btlTrainGain = 0;
    btlPrize = 0;
    if (btlWon && btlTrainer >= 0 && !btlLink) {
      // The prize (v3.79): full on the first win of this leader on this
      // difficulty, which is exactly when the badge is new; asked BEFORE the
      // badge is written.
      btlPrize = trainerPrize(btlRegion, (uint8_t)btlTrainer, btlHard,
                              !pet.hasBadge(btlRegion, btlTrainer, btlHard));
      pet.earnMoney(btlPrize);
    }
    if (btlWon && btlTrainer >= 0 && !pet.hasBadge(btlRegion, btlTrainer, btlHard)) {
      pet.winBadge(btlRegion, btlTrainer, btlHard);
      btlNewBadge = true;
    }
    // A badge and nothing else made the ladder a one-way checklist. A win now
    // trains the creature that fought for it -- so a leader you can already
    // beat is worth returning to. It goes to the LIVE pet only: banked members
    // are frozen at the level and training they were banked with, and battling
    // already costs the live pet energy, which is what rate-limits the grind
    // without needing a cooldown.
    if (btlWon && btlTrainer >= 0 && btlPetIn) {
      // Later leaders are worth more, and hard mode is worth roughly double.
      uint8_t amt = (btlHard ? 6 + random(5) : 3 + random(3)) + btlTrainer / 3;
      btlTrainGain = pet.rewardTraining(amt, btlTrainWhich);
    }
    // Every ending shares this point before branching into wild/trainer/LAN
    // narration below (all of which `return` after it), so one call here
    // covers all of them rather than needing one per branch -- a badge win
    // already saves via winBadge()/rewardTraining(), but a wild win with no
    // catch, a loss, and a LAN result (the GUEST side especially: only the
    // host's branch below writes a rival record) had nothing else that
    // saved the live pet's own checkpoint here at all. Same reasoning as the
    // wild-catch save above: cheap and safe to do now, while nothing is at
    // risk, rather than leaving it to whatever the player does next.
    pet.saveNow();
    if (btlTrainer >= 0 && !btlLink && btlTrainer >= LEAGUE_FIRST)
      leagueAfterFight((uint8_t)btlTrainer, btlWon);
    audioMusic(btlWon ? btlMusic(true) : MUS_NONE);
    if (btlWon) sfxPlay(SFX_VICTORY);
    // Tell the peer before anything else: if we stop here without sending, the
    // other device sits on a battle that will never take another turn.
    if (btlLink && btlLinkHost) {
      lan.sendEnd(btlWon);
      const uint8_t *rivalMac = linkNowPeerMac();
      if (rivalMac) pet.recordRivalResult(rivalMac, lan.peerName, btlWon);
    }
    if (btlLink) { btlSay("%s", btlWon ? T(S_BTL_WIN) : T(S_BTL_LOSE)); return; }
    // A zone fight never blacks out: the run ends and the zone takes over
    // (zoneAfterFight(), when the last line is dismissed).
    if (btlZone) { btlSay("%s", btlWon ? T(S_BTL_WIN) : T(S_BTL_LOSE)); return; }
    // A Hall fight pays its rung's money on the spot, and never blacks out:
    // the Hall takes over when the last line is dismissed (bhallAfterFight()).
    if (btlHall) {
      btlSay("%s", btlWon ? T(S_BTL_WIN) : T(S_BTL_LOSE));
      if (btlWon) {
        uint32_t prize = bhallPrize(bhall.rung, btlFoe.level);
        pet.earnMoney(prize);
        btlSay(T(S_WIN_PRIZE_FMT), (unsigned long)prize);
      }
      return;
    }
    // A wild win reports its drops as narration rather than on the win screen:
    // that screen is the badge ceremony, and it has no badge to show.
    if (btlWon && btlWild) { btlSay("%s", T(S_BTL_WIN)); wildGrantDrops(); return; }
    if (btlWon && btlTrainer >= 0) {
      if (btlMsgCount) btlWinPending = true;     // after the last turn is read
      else btlWinUntil = millis() + 60000;
      return;
    }
    btlLost = !btlWon;   // a LAN fight returned above: only gyms and the wild black out
    btlSay("%s", T(S_BTL_LOSE));
  }
}

static void btlHpBar(int x, int y, int w, const Combatant &c, uint16_t shown) {
  int fw = c.maxHp ? (w - 4) * shown / c.maxHp : 0;
  uint16_t col = (shown * 2 > c.maxHp) ? UI_BAR_OK
                 : (shown * 4 > c.maxHp) ? UI_BAR_WARN : UI_BAR_BAD;
  gfx->fillRoundRect(x, y, w, 14, 4, UI_TRACK);
  if (fw > 0) gfx->fillRoundRect(x + 2, y + 2, fw, 10, 3, col);
  gfx->drawRoundRect(x, y, w, 14, 4, UI_INK);
}

// The wild creature's CAUGHT mark (v3.64): you own one of its species right
// now (ownedCount(): the PC, the party, the leftovers or the live pet). Wild
// fights only, as in the games; a trainer's creature is never yours to catch.
bool btlFoeCaught() { return btlWild && !btlLink && ownedCount(btlFoe.dex) > 0; }

// A tiny ball: red over white, ink rim and band -- the games' "caught" icon.
static void drawCaughtBall(int cx, int cy) {
  for (int dy = -5; dy <= 5; dy++)
    for (int dx = -5; dx <= 5; dx++) {
      int d = dx * dx + dy * dy;
      if (d > 25) continue;
      uint16_t col = (d > 16 || dy == 0 || d <= 1) ? UI_INK : dy < 0 ? UI_BAR_BAD : UI_WHITE;
      gfx->fillRect(cx + dx, cy + dy, 1, 1, col);
    }
}

static void btlSide(int tx, int ty, int sx, int sy, const Combatant &c, uint8_t who) {
  // the scenes are busy, so the name and bar sit on their own plate rather
  // than fighting the artwork for contrast
  int ph = (who == 0) ? 54 : 40;
  gfx->fillRoundRect(tx - 8, ty - 8, 158, ph, 8, UI_BG_DAY);
  gfx->drawRoundRect(tx - 8, ty - 8, 158, ph, 8, UI_INK);
  char l[28];
  snprintf(l, sizeof(l), "%s Lv.%u", c.name, c.level);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(1);
  gfx->setCursor(tx, ty);
  gfx->print(l);
  if (who == 1 && btlFoeCaught()) {   // CAUGHT (v3.64): you own one already
    drawCaughtBall(tx + 128, ty + 3);
  }
  if (c.cheated) {                // the creature mark (v3.60): a cheat changed it
    gfx->setTextColor(UI_BAR_BAD);
    gfx->setCursor(tx + 138, ty);
    gfx->print("!");
  }
  if (c.hall) {                   // cleared the Battle Hall (v4.07)
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setCursor(tx + 146, ty);
    gfx->print("*");
  }
  gfx->setTextColor(UI_BAR_WARN);
  gfx->setCursor(tx, ty + 14);
  gfx->print("HP");
  btlHpBar(tx + 18, ty + 12, 122, c, btlHpShown[who]);
  if (who == 0) {                 // your own numbers, as the games do
    char hp[16];
    snprintf(hp, sizeof(hp), "%u/%u", btlHpShown[who], c.maxHp);
    gfx->setTextColor(UI_INK);
    gfx->setCursor(tx + 140 - (int)strlen(hp) * 6, ty + 28);
    gfx->print(hp);
  }
  if (c.ailment != AIL_NONE) {   // a status is the thing you most need to see
    static const StrId AIL_STR[] = { S_AIL_PARA, S_AIL_PARA, S_AIL_BURN, S_AIL_POISON,
                                     S_AIL_SLEEP, S_AIL_FREEZE, S_AIL_CONFUSE };
    gfx->setTextColor(UI_BAR_BAD);
    gfx->setCursor(tx + 18, ty + 28);
    gfx->print(T(AIL_STR[c.ailment]));
  }
  // a platform under each creature, so they stand in the scene rather than
  // floating over it
  uint32_t now = millis();
  int ox = 0, oy = 0;
  bool flash = false;
  // A two-turn move (v4.12): up and off the panel into the sky, down into the
  // ground or the water, or blinking out -- and back the same way to strike.
  if (btlHideShown[who]) {
    uint32_t t = now - btlHideAt[who];
    bool out = btlHideKind[who] != 0;
    if (t >= BTL_HIDE_MS) {
      if (out) return;                     // gone until it strikes
      btlHideShown[who] = 0;
    } else {
      int p = (int)(t * 100 / BTL_HIDE_MS);
      if (!out) p = 100 - p;               // 0 on the field, 100 gone
      switch (btlHideShown[who]) {
        case HIDE_SKY:        oy -= p * 320 / 100; break;
        case HIDE_UNDERGROUND:
        case HIDE_UNDERWATER: oy += p * 70 / 100; break;
        default:              if ((t / 60) % 2) return; break;   // HIDE_VANISHED: blinks
      }
    }
  }
  if (timerRunning(now, btlFaintUntil[who])) {          // sinks out of frame as it faints
    uint32_t left = btlFaintUntil[who] - now;
    oy += (int)((BTL_FAINT_MS - left) * 70 / BTL_FAINT_MS);
  } else if (c.fainted() && btlFaintUntil[who]) {
    return;                                // dropped out: gone until replaced
  }
  if (timerRunning(now, btlEnterUntil[who])) {          // and the next one rises into place
    uint32_t left = btlEnterUntil[who] - now;
    oy += (int)(left * 70 / BTL_ENTER_MS);
  }
  if (timerRunning(now, btlLungeUntil[who])) {          // lean in, then back out
    uint32_t left = btlLungeUntil[who] - now;
    int amt = (int)(left > BTL_LUNGE_MS / 2 ? BTL_LUNGE_MS - left : left) * 22 / (BTL_LUNGE_MS / 2);
    ox = who == 0 ? amt : -amt;            // you lunge right, the foe lunges left
    oy = who == 0 ? -amt / 2 : amt / 2;
  }
  if (timerRunning(now, btlHitUntil[who])) {
    uint32_t left = btlHitUntil[who] - now;
    ox += ((left / 50) % 2) ? 5 : -5;      // jitter
  }

  // Real PMD playback when the sprite streamed: attack while lunging, hurt
  // while flinching, idle otherwise. `has()` guards every one, because not
  // every species ships every action -- falling through to idle, and to the
  // flat thumbnail if the sprite is missing entirely (no SD).
  if (btlPmd[who].loaded) {
    uint8_t act = PMD_IDLE;
    bool loop = true;
    uint32_t t = now;
    if (timerRunning(now, btlHitUntil[who]) && btlPmd[who].has(PMD_HURT)) {
      act = PMD_HURT; loop = false; t = now - (btlHitUntil[who] - BTL_HIT_MS);
    } else if (timerRunning(now, btlLungeUntil[who]) && btlPmd[who].has(PMD_ATTACK)) {
      act = PMD_ATTACK; loop = false; t = now - (btlLungeUntil[who] - BTL_LUNGE_MS);
    }
    drawPmdActM(btlPmd[who], act, sx + 24 + ox, sy + 78 + oy, t, loop, false, 4);
    return;
  }
  const uint8_t *th = thumbs.get(c.dex);
  if (!th) return;
  if (timerRunning(now, btlHitUntil[who])) flash = ((btlHitUntil[who] - now) / 60) % 2 == 0;
  drawThumb(th, sx + ox, sy + oy, 3, flash);
}

// Your side in a Safari encounter (v3.75): no creature fights, so the trainer
// stands there, with the Safari Balls left on the plate.
static void btlSafariSide(int tx, int ty, int sx, int sy) {
  gfx->fillRoundRect(tx - 8, ty - 8, 158, 40, 8, UI_BG_DAY);
  gfx->drawRoundRect(tx - 8, ty - 8, 158, 40, 8, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(1);
  gfx->setCursor(tx, ty);
  gfx->print(pet.trainerName);
  char l[24];
  snprintf(l, sizeof(l), T(S_SAFARI_LEFT_FMT), btlSafariSt.balls);
  gfx->setCursor(tx, ty + 14);
  gfx->print(l);
  drawAvatar(pet.avatar, sx, sy, 6);
}

// Bars drain rather than snap: a hit that removes half your health should be
// visible as it happens, not as a value that was already different.
static void btlEaseBars() {
  // the HP as of the line on screen, else the real thing (btlMsgHp) -- and the
  // line's HP only if it was said about the creature out now (btlMsgAt)
  uint16_t real[2] = { btlYou.hp, btlFoe.hp };
  if (btlMsgCount) {
    if (btlMsgAt[0][0] == btlSquadAt)
      real[0] = btlMsgHp[0][0] > btlYou.maxHp ? btlYou.maxHp : btlMsgHp[0][0];
    if (btlMsgAt[0][1] == btlFoeAt)
      real[1] = btlMsgHp[0][1] > btlFoe.maxHp ? btlFoe.maxHp : btlMsgHp[0][1];
  }
  for (int i = 0; i < 2; i++) {
    int diff = (int)real[i] - (int)btlHpShown[i];
    if (!diff) continue;
    int step = diff / 5;
    if (!step) step = diff > 0 ? 1 : -1;
    btlHpShown[i] = (uint16_t)((int)btlHpShown[i] + step);
  }
}

// The moment the ladder builds toward. It used to be one more line in the same
// message box as "It's super effective!", with the badge awarded silently.
void renderWin() {
  const Trainer &t = BTL_TRAINERS[btlTrainer];
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);

  gfx->setTextColor(UI_BAR_WARN);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_BTL_WIN)) * 9, 54);
  gfx->print(T(S_BTL_WIN));

  char l[40];
  snprintf(l, sizeof(l), T(S_BTL_BEAT), t.name);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(l) * 6, 96);
  gfx->print(l);

  // the badge, large, with the hard-mode halo if that is how it was won
  if (btlTrainer < TRAINER_GYMS) {
    int by = 190;
    if (btlHard) {
      for (int r = 62; r >= 56; r--) gfx->drawCircle(CX, by, r, r % 2 ? 0xFEA0 : 0xFF60);
    }
    const BadgeArt *a = badgeArtFor(btlRegion, btlTrainer);
    if (a) {
      for (int r = 0; r < BADGE_PX; r++)
        for (int c = 0; c < BADGE_PX; c++) {
          uint8_t v = a->idx[r * BADGE_PX + c];
          if (v == 0xFF) continue;
          // 3x, so it reads as a prize rather than a list entry
          gfx->fillRect(CX - BADGE_PX * 3 / 2 + c * 3, by - BADGE_PX * 3 / 2 + r * 3,
                        3, 3, a->pal[v]);
        }
    } else {
      // This region has no badge art. Say so with a plain medal in the leader's
      // type colour rather than borrowing another region's badge.
      const Trainer &tr = TRAINER_SETS[btlRegion % GYM_REGIONS].list[btlTrainer];
      gfx->fillCircle(CX, by, 26, typeColor(tr.type));
      gfx->drawCircle(CX, by, 26, UI_INK);
      char n[4];
      snprintf(n, sizeof(n), "%u", (unsigned)(btlTrainer + 1));
      gfx->setTextSize(3);
      gfx->setTextColor(typeColorIsLight(tr.type) ? UI_INK : UI_WHITE);
      gfx->setCursor(CX - (int)strlen(n) * 9, by - 11);
      gfx->print(n);
    }
    if (btlNewBadge) {
      gfx->setTextColor(UI_BAR_OK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - strlen(T(S_BTL_NEWBADGE)) * 6, 286);
      gfx->print(T(S_BTL_NEWBADGE));
    }
  }
  if (btlPrize) {
    snprintf(l, sizeof(l), T(S_WIN_PRIZE_FMT), (unsigned long)btlPrize);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(l) * 6, 256);
    gfx->print(l);
  }
  snprintf(l, sizeof(l), T(S_BADGES_FMT), pet.badgeCountIn(btlRegion, btlHard));
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(l) * 6, 316);
  gfx->print(l);

  // what the win was worth beyond the badge
  if (btlTrainGain) {
    static const StrId NAMES[3] = { S_TR_ATK, S_TR_DEF, S_TR_SPE };
    snprintf(l, sizeof(l), T(S_WIN_TRAIN_FMT),
             T(NAMES[btlTrainWhich % 3]), btlTrainGain);
    gfx->setTextColor(UI_BAR_OK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(l) * 6, 344);
    gfx->print(l);
  } else if (btlPetIn && btlTrainer >= 0) {
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(T(S_WIN_MAXED)) * 3, 348);
    gfx->print(T(S_WIN_MAXED));
  }

  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 380);
  gfx->print(T(S_BACK));
  gfx->flush();
}

void renderBattle() {
  if (btlWinUntil) { renderWin(); return; }
  btlFaintFromHead();
  btlEaseBars();
  gfx->fillScreen(RGB565_BLACK);
  drawBattleBack();
  // the lower band stays flat so the move grid and the HP text keep their
  // contrast against it
  gfx->fillRect(0, 254, 466, 212, UI_BG_DAY);

  // x=82 not 58: at y=60 the round bezel starts around x=77, and a longer
  // name like BLASTOISE was losing its first characters off the edge
  btlSide(82, 82, 300, 40, btlFoe, 1);    // foe reads top-left, sprite top-right
  if (btlSafari) btlSafariSide(250, 190, 76, 168);
  else btlSide(250, 190, 76, 168, btlYou, 0);  // you read bottom-right, sprite bottom-left

  // Waiting on the other device. Without this the screen is identical to the
  // one where it is your turn, so a tap that has been sent and a tap that was
  // never registered look exactly the same.
  bool lanWait = lanIsWaiting();
  if (lanWait) {
    if (!lanWaitSince) lanWaitSince = millis();
  } else {
    lanWaitSince = 0;
    lanQuitConfirm = false;   // the dialog cannot outlive the wait it belongs to
  }
  if (lanWait && !btlMsgCount) {
    gfx->fillRoundRect(BTL_GRID_X, BTL_GRID_Y, 328, BTL_GRID_H, 12, UI_WHITE);
    gfx->drawRoundRect(BTL_GRID_X, BTL_GRID_Y, 328, BTL_GRID_H, 12, UI_INK);
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(2);
    const char *w = T(S_LAN_WAITFOE);
    gfx->setCursor(CX - (int)strlen(w) * 6, BTL_GRID_Y + 48);
    gfx->print(w);
    // BTL_BACK_X/Y is unused space at this menu level (drawBtlBack() is only
    // called from the OTHER btlMenu branches below) -- reused here rather than
    // claiming new geometry for a button that only appears sometimes.
    if (millis() - lanWaitSince >= LAN_QUIT_AFTER_MS) {
      gfx->fillRoundRect(BTL_BACK_X, BTL_BACK_Y, BTL_BACK_W, BTL_BACK_H, 11, UI_BAR_WARN);
      gfx->drawRoundRect(BTL_BACK_X, BTL_BACK_Y, BTL_BACK_W, BTL_BACK_H, 11, UI_INK);
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      const char *qb = T(S_LAN_QUIT);
      gfx->setCursor(CX - (int)strlen(qb) * 6, BTL_BACK_Y + 14);
      gfx->print(qb);
    }
    if (lanQuitConfirm) {
      drawConfirmPanel(T(S_LAN_QUIT_Q), nullptr, nullptr, UI_BAR_BAD,
                        T(S_YES), UI_BAR_BAD, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
    }
  } else if (btlMsgCount) {            // narration takes over the menu area
    gfx->fillRoundRect(BTL_GRID_X, BTL_GRID_Y, 328, BTL_GRID_H, 12, UI_WHITE);
    gfx->drawRoundRect(BTL_GRID_X, BTL_GRID_Y, 328, BTL_GRID_H, 12, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    char lines[3][25] = {{0}};
    const char *p = btlMsg[0];
    uint8_t lineCount = 0;
    while (*p && lineCount < 3) {
      while (*p == ' ') p++;
      int take = (int)strlen(p);
      if (take > 24) take = 24;
      if (p[take] && p[take] != ' ') {
        int word = take;
        while (word > 0 && p[word] != ' ') word--;
        if (word > 0) take = word;
      }
      memcpy(lines[lineCount], p, take);
      lines[lineCount][take] = 0;
      p += take;
      lineCount++;
    }
    int firstY = BTL_GRID_Y + 18 + (3 - lineCount) * 10;
    for (uint8_t i = 0; i < lineCount; i++) {
      gfx->setCursor(CX - (int)strlen(lines[i]) * 6, firstY + i * 24);
      gfx->print(lines[i]);
    }
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(1);
    gfx->setCursor(CX - 18, BTL_GRID_Y + BTL_GRID_H - 14);
    gfx->print("tap...");
  } else if (btlMenu == 0) {
    // Four options on the 2x2 grid: FIGHT and BAG on top, POKEMON and RUN
    // below. FIGHT used to be a full-width row, which left nowhere for the bag;
    // all four now reuse the move grid's cells and so inherit its padded hit
    // areas -- the same padding that fixed POKEMON being hard to press.
    for (int i = 0; i < 4; i++) {
      int x = BTL_CELL_X(i), y = BTL_CELL_Y(i);
      bool live;
      const char *label = btlMainOpt((uint8_t)i, &live);
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, live ? UI_BG_DAY : UI_TRACK);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, live ? UI_INK : 0x8410);
      gfx->setTextColor(live ? UI_INK : 0x8410);
      gfx->setTextSize(2);
      gfx->setCursor(x + (BTL_CELL_W - (int)strlen(label) * 12) / 2, y + 19);
      gfx->print(label);
    }
  } else if (btlMenu == 3) {
    drawBtlBack();
    // The battle bag: balls and medicine, never vitamins -- training is
    // permanent and belongs to the care sim.
    uint8_t shown = 0;
    for (uint8_t cell = 0; cell < BTL_BAG_PER_PAGE; cell++) {
      ItemKey k;
      if (!btlBagAt(btlBagPage * BTL_BAG_PER_PAGE + cell, &k)) break;
      int x = BTL_CELL_X(cell), y = BTL_CELL_Y(cell);
      bool live = !itemIsBall(k) || btlWild;   // a ball needs a wild target
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, live ? UI_BG_DAY : UI_TRACK);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, live ? UI_INK : 0x8410);
      gfx->setTextColor(live ? UI_INK : 0x8410);
      gfx->setTextSize(strlen(itemEntry(k).name) <= 11 ? 2 : 1);
      gfx->setCursor(x + 10, y + 8);
      gfx->print(itemEntry(k).name);
      gfx->setTextSize(1);
      char cnt[8];
      snprintf(cnt, sizeof(cnt), "x%u", bag.count(k));
      gfx->setCursor(x + 10, y + 28);
      gfx->print(cnt);
      shown++;
    }
    uiDrawRimBar();
    if (!shown) {
      gfx->setTextColor(UI_INK_SOFT);
      gfx->setTextSize(1);
      gfx->setCursor(CX - (int)strlen(T(S_BAG_EMPTY)) * 3, BTL_GRID_Y + 40);
      gfx->print(T(S_BAG_EMPTY));
    }
  } else if (btlMenu == BTL_MENU_ETHER) {
    // An ETHER's move (v4.23): each of the four with "PP left/max -> after";
    // a move with nothing to give back is greyed and reads only its PP.
    drawBtlBack();
    for (uint8_t i = 0; i < MOVE_SLOTS; i++) {
      int x = BTL_CELL_X(i), y = BTL_CELL_Y(i);
      uint8_t mv = btlYou.moves[i];
      bool can = btlEtherCan(i);
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, can ? UI_BG_DAY : UI_TRACK);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, can ? UI_INK : 0x8410);
      if (!mv || mv >= MOVE_COUNT) continue;
      const char *name = moveName(mv);
      gfx->setTextColor(can ? UI_INK : 0x8410);
      gfx->setTextSize(strlen(name) <= 11 ? 2 : 1);
      gfx->setCursor(x + 10, y + 7);
      gfx->print(name);
      char pp[24];
      if (can) snprintf(pp, sizeof(pp), "%s %u/%u -> %u", T(S_PP), btlYou.pp[i], btlPpMaxAt(i), btlEtherTo(i));
      else snprintf(pp, sizeof(pp), "%s %u/%u", T(S_PP), btlYou.pp[i], btlPpMaxAt(i));
      gfx->setTextSize(1);
      gfx->setCursor(x + 10, y + 34);
      gfx->print(pp);
    }
  } else if (btlMenu == BTL_MENU_SHIFT_Q) {
    // "LEADER is about to use NAME. Change POKEMON?" over YES / NO, in the
    // grid's bottom row (the top row's band holds the question)
    const Trainer &t = BTL_TRAINERS[btlTrainer];
    char q[48];
    snprintf(q, sizeof(q), T(S_BTL_SHIFT_FMT), t.name, DEX_TBL[t.team[btlNextAt[1]].dex].name);
    bool big = strlen(q) * 12 <= 320;
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(big ? 2 : 1);
    gfx->setCursor(CX - (int)strlen(q) * (big ? 6 : 3), BTL_CELL_Y(0) + 8);
    gfx->print(q);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(T(S_BTL_SHIFT_Q)) * 6, BTL_CELL_Y(0) + 32);
    gfx->print(T(S_BTL_SHIFT_Q));
    const char *lab[2] = { T(S_YES), T(S_NO) };
    for (int c = 0; c < 2; c++) {
      int x = BTL_CELL_X(2 + c), y = BTL_CELL_Y(2 + c);
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, UI_BG_DAY);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, UI_INK);
      gfx->setCursor(x + (BTL_CELL_W - (int)strlen(lab[c]) * 12) / 2, y + 19);
      gfx->print(lab[c]);
    }
  } else if (btlMenu == 2 || btlMenu == BTL_MENU_PICK || btlMenu == BTL_MENU_SHIFT) {
    if (btlMenu == BTL_MENU_PICK) {          // no way back: say what is asked instead
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(T(S_BTL_PICK_NEXT)) * 6, BTL_BACK_Y + 14);
      gfx->print(T(S_BTL_PICK_NEXT));
    } else {
      drawBtlBack();
    }
    // who to bring on instead: everyone but the one out (btlSwitchOpts()),
    // anything fainted inert
    uint8_t opt[TRAINER_TEAM_MAX];
    uint8_t nOpt = btlSwitchOpts(opt);
    for (uint8_t k = 0; k < nOpt; k++) {
      int x, y;
      btlSwitchCell(k, &x, &y);
      const Combatant &m = btlSquad[opt[k]];
      bool usable = !m.fainted();
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, usable ? UI_BG_DAY : UI_TRACK);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, usable ? UI_INK : 0x8410);
      gfx->setTextColor(usable ? UI_INK : 0x8410);
      gfx->setTextSize(strlen(m.name) <= 11 ? 2 : 1);
      gfx->setCursor(x + 10, y + 8);
      gfx->print(m.name);
      gfx->setTextSize(1);
      char hp[20];
      snprintf(hp, sizeof(hp), "%u/%u", m.hp, m.maxHp);
      gfx->setCursor(x + 10, y + 28);
      gfx->print(hp);
    }
  } else {
    drawBtlBack();
    for (int i = 0; i < MOVE_SLOTS; i++) {
      int x = BTL_CELL_X(i), y = BTL_CELL_Y(i);
      uint8_t mv = btlYou.moves[i];
      // knows no move at all: the first cell offers STRUGGLE, which is what any
      // cell does now (battleTap)
      bool strugCell = !mv && i == 0 && battleMustStruggle(btlYou);
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, (mv || strugCell) ? UI_BG_DAY : UI_TRACK);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, UI_INK);
      if (strugCell) {
        gfx->setTextColor(UI_INK);
        gfx->setTextSize(2);
        gfx->setCursor(x + 10, y + 7);
        gfx->print(moveName(MV_STRUGGLE));
        drawTypeChip(x + 10, y + 34, MOVE_TBL[MV_STRUGGLE].type);
        continue;
      }
      if (!mv) continue;
      const char *name = moveName(mv);
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(strlen(name) <= 11 ? 2 : 1);
      gfx->setCursor(x + 10, y + 7);
      gfx->print(name);
      // Same chip as the move list: in a fight the type IS the decision, and
      // grey 6px text was the least visible thing on the busiest screen.
      int cw = drawTypeChip(x + 10, y + 34, MOVE_TBL[mv].type);
      if (hasStab(btlYou.dex, MOVE_TBL[mv].type) &&
          MOVE_TBL[mv].cat != MC_STATUS) {
        gfx->setTextSize(1);
        gfx->setTextColor(DEX_TBL[btlYou.dex].accent);
        gfx->setCursor(x + 10 + cw + 4, y + 38);
        gfx->print("+");
      }
      // PP left, right-aligned beside the chip; red at zero, where tapping
      // the move is refused (battleTap asks the same battleSlotReady()).
      if (btlYou.ppOn) {
        char pp[12];
        snprintf(pp, sizeof(pp), "%s %u/%u", T(S_PP), btlYou.pp[i], btlPpMaxAt((uint8_t)i));
        gfx->setTextSize(1);
        gfx->setTextColor(battleSlotReady(btlYou, i) ? UI_INK : UI_BAR_BAD);
        gfx->setCursor(x + BTL_CELL_W - 8 - (int)strlen(pp) * 6, y + 38);
        gfx->print(pp);
      }
    }
  }
  if (btlOver) btlRunAsk = false;   // the fight ended under the question (the rival ran, the link dropped)
  if (btlOver) btlMasterAsk = false;
  if (btlRunAsk)   // RUN from a trainer, the zone, the Hall or a rival: a loss (v4.12)
    drawConfirmPanel(T(S_RUN_Q), nullptr, nullptr, UI_BAR_BAD,
                     T(S_YES), UI_BAR_BAD, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
  if (btlMasterAsk)
    drawConfirmPanel(T(S_MASTER_Q), nullptr, nullptr, UI_INK,
                     T(S_YES), UI_BAR_OK, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
  gfx->flush();
}

// Brings on the flagged replacements and starts their entrances. WHO comes on
// was decided when the turn resolved (btlNextAt), on the host, and travelled to
// the guest in the result -- this only shows it. The HP and ailment it comes on
// with are applied here too, so the guest, whose copy of a benched creature has
// not seen what happened to it, shows the same numbers as the host.
static void btlDoSwap() {
  uint32_t now = millis();
  if (btlSwapDue & 2) {
    if (btlLink || btlZone) {   // a squad held as combatants (LAN, the zone)
      btlFoeSquad[btlFoeAt] = battleStored(btlFoe);            // remember how battered it was
      btlFoeAt = btlNextAt[1];
      btlFoe = btlFoeSquad[btlFoeAt];
      btlFoe.hp = btlNextHp[1] > btlFoe.maxHp ? btlFoe.maxHp : btlNextHp[1];
      btlFoe.ailment = btlNextAil[1];
      btlSay(T(S_BTL_SENDS), btlLink ? lan.peerName : zoneFoe.name, btlFoe.name);
    } else {
      const Trainer &t = BTL_TRAINERS[btlTrainer];
      btlFoeAt = btlNextAt[1];
      btlFoeSent |= (uint8_t)(1 << btlFoeAt);
      foeFromSpecies(btlFoe, t.team[btlFoeAt].dex, t.team[btlFoeAt].level, btlHard, btlRegion, (uint8_t)btlTrainer);
      btlSay(T(S_BTL_SENDS), t.name, btlFoe.name);
    }
    btlHpShown[1] = btlFoe.hp;
    btlSyncSprite(1, btlFoe);
    btlLungeUntil[1] = btlHitUntil[1] = btlFaintUntil[1] = 0;
    btlEnterUntil[1] = now + BTL_ENTER_MS; btlHideReset(1);
  }
  if (btlSwapDue & 1) {
    btlSquad[btlSquadAt] = battleStored(btlYou);               // remember how battered it was
    btlSquadAt = btlNextAt[0];
    btlYou = btlSquad[btlSquadAt];
    btlYou.hp = btlNextHp[0] > btlYou.maxHp ? btlYou.maxHp : btlNextHp[0];
    btlYou.ailment = btlNextAil[0];
    btlHpShown[0] = btlYou.hp;
    btlSyncSprite(0, btlYou);
    btlLungeUntil[0] = btlHitUntil[0] = btlFaintUntil[0] = 0;
    btlEnterUntil[0] = now + BTL_ENTER_MS; btlHideReset(0);
    btlSay(T(S_BTL_GO), btlYou.name);
  }
  btlSwapDue = 0;
}

// Switching spends your turn: the opponent still acts. That is what stops it
// being a free look at the matchup every round.
static void btlBringOn(uint8_t i) {
  btlSquad[btlSquadAt] = battleStored(btlYou);
  btlSquadAt = i;
  btlYou = btlSquad[i];
  btlHpShown[0] = btlYou.hp;
  btlSyncSprite(0, btlYou);
  btlLungeUntil[0] = btlHitUntil[0] = btlFaintUntil[0] = 0;
  btlEnterUntil[0] = millis() + BTL_ENTER_MS; btlHideReset(0);
  btlMenu = 0;
  btlSay(T(S_BTL_GO), btlYou.name);
}
static void btlSwitchTo(uint8_t i) {
  if (i >= btlSquadN || i == btlSquadAt) return;
  btlBringOn(i);
  btlResolve(0);          // move 0 = no attack, so only the foe acts
}

// THE battle style (v4.02, postgame-plan § 1): SHIFT -- when the foe's
// creature faints, you are told what comes next and may switch for free first
// -- everywhere but a LAN fight, which is SET, as the games' link battles are
// (the Battle Zone will be SET too). A fixed rule, not a setting.
bool battleStyleShift() { return !btlLink && !btlZone; }

// How many of yours could come on now: standing, and not the one out.
static uint8_t btlStandingOthers() {
  uint8_t n = 0;
  for (uint8_t i = 0; i < btlSquadN; i++)
    if (i != btlSquadAt && !btlSquad[i].fainted()) n++;
  return n;
}

static uint8_t btlFoeStandingOthers() {
  uint8_t n = 0;
  for (uint8_t i = 0; i < btlFoeSquadN; i++)
    if (i != btlFoeAt && !btlFoeSquad[i].fainted()) n++;
  return n;
}

// A board's part in a LAN pick turn: the host latches it, the guest sends it.
static void btlLinkPickSend(uint8_t act) {
  if (btlLinkHost) btlMyAct = act;
  else lan.sendAct(act);
}

// The pick a board sent, if it is one it may make; else the next standing.
static uint8_t btlPickedOr(uint8_t act, const Combatant *sq, uint8_t n, uint8_t at) {
  uint8_t i = LINK_ACT_SLOT(act);
  if (LINK_ACT_IS_SWITCH(act) && i < n && i != at && !sq[i].fainted()) return i;
  int8_t k = battleNextStanding(sq, n, at);
  return k < 0 ? at : (uint8_t)k;
}

// The host, once both boards' parts of a pick turn are in: bring both on and
// tell the guest who is out. Nothing attacks: the result has no beats.
static void btlResolvePick() {
  uint8_t mine = btlMyAct, theirs = lan.pendingAct;
  btlMyAct = 0;
  if ((btlSwapDue & 1) && btlNextAt[0] == LINK_PICK) {
    uint8_t i = btlPickedOr(mine, btlSquad, btlSquadN, btlSquadAt);
    btlNextAt[0] = i; btlNextHp[0] = btlSquad[i].hp; btlNextAil[0] = btlSquad[i].ailment;
  }
  if ((btlSwapDue & 2) && btlNextAt[1] == LINK_PICK) {
    uint8_t j = btlPickedOr(theirs, btlFoeSquad, btlFoeSquadN, btlFoeAt);
    btlNextAt[1] = j; btlNextHp[1] = btlFoeSquad[j].hp; btlNextAil[1] = btlFoeSquad[j].ailment;
  }
  btlLinkPick = false;
  btlDoSwap();
  btlBeatN = 0;
  btlShipResult(0, 0, btlYou.hp, btlFoe.hp, -1, -1);
}

// What happens once a faint's last line is read (v4.02). Yours went down and
// more than one could follow: YOU choose (BTL_MENU_PICK), in every fight but
// LAN, whose host still decides (step 1b of the plan). The foe's went down and
// the style is SHIFT: ask whether to switch before it comes on. Otherwise both
// come straight on, as they always did.
static void btlAfterFaint() {
  if (btlLink) {   // LAN: a pick turn if either side is the player's to choose
    bool mine = (btlSwapDue & 1) && btlNextAt[0] == LINK_PICK;
    bool theirs = (btlSwapDue & 2) && btlNextAt[1] == LINK_PICK;
    if (!mine && !theirs) { btlDoSwap(); return; }
    btlLinkPick = true;
    if (mine) { btlMenu = BTL_MENU_PICK; return; }
    btlLinkPickSend(LINK_ACT_READY);     // nothing to choose here: say so
    return;
  }
  if ((btlSwapDue & 1) && btlStandingOthers() > 1) { btlMenu = BTL_MENU_PICK; return; }
  if (btlSwapDue == 2 && battleStyleShift() && btlTrainer >= 0 && !btlYou.fainted() &&
      btlStandingOthers() > 0) { btlMenu = BTL_MENU_SHIFT_Q; return; }
  btlDoSwap();
}
uint8_t btlMenuNow() { return btlMenu; }   // for tests
void btlCellCenter(int i, int *x, int *y) { *x = BTL_CELL_X(i) + BTL_CELL_W / 2; *y = BTL_CELL_Y(i) + BTL_CELL_H / 2; }   // for tests

// The POKEMON screen. Up to six come to a fight and one is already out, so
// there are up to five to choose from: every squad member but the active one,
// in squad order. Options 0-3 sit on the move grid; a fifth sits centred just
// above it (owner's layout, 2026-10-24). It used to show the grid's four cells
// only -- the active creature taking one of them -- so the last two of a full
// squad could never be switched to.
uint8_t btlSwitchOpts(uint8_t out[TRAINER_TEAM_MAX]) {
  uint8_t n = 0;
  for (uint8_t i = 0; i < btlSquadN && n < TRAINER_TEAM_MAX; i++)
    if (i != btlSquadAt) out[n++] = i;
  return n;
}
void btlSwitchCell(uint8_t k, int *x, int *y) {
  if (k < 4) { *x = BTL_CELL_X(k); *y = BTL_CELL_Y(k); return; }
  *x = CX - BTL_CELL_W / 2;
  *y = BTL_GRID_Y - BTL_CELL_H - 8;
}
// Which option a tap lands on, or -1. The grid's four keep their padded hit
// areas; the fifth gets the same padding except at its foot, which stops short
// of the grid's own padding so no pixel answers for two cells.
int btlSwitchAt(int16_t x, int16_t y) {
  uint8_t opt[TRAINER_TEAM_MAX];
  uint8_t n = btlSwitchOpts(opt);
  for (uint8_t k = 0; k < n && k < 4; k++)
    if (btlCellHit(k, x, y)) return k;
  if (n > 4) {
    int cx, cy;
    btlSwitchCell(4, &cx, &cy);
    if (x >= cx - BTL_HIT_PAD && x <= cx + BTL_CELL_W + BTL_HIT_PAD - 1 &&
        y >= cy - BTL_HIT_PAD && y < BTL_GRID_Y - BTL_HIT_PAD) return 4;
  }
  return -1;
}

int btlCellIndexAt(int16_t x, int16_t y) {
  for (int i = 0; i < 4; i++)
    if (btlCellHit(i, x, y)) return i;
  return -1;
}

// The way out of the move and switch screens. Without it the only exits were
// choosing something or leaving the fight entirely.
static void drawBtlBack() {
  gfx->fillRoundRect(BTL_BACK_X, BTL_BACK_Y, BTL_BACK_W, BTL_BACK_H, 11, UI_TRACK);
  gfx->drawRoundRect(BTL_BACK_X, BTL_BACK_Y, BTL_BACK_W, BTL_BACK_H, 11, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_BACK)) * 6, BTL_BACK_Y + 14);
  gfx->print(T(S_BACK));
}

static bool btlBackTap(int16_t x, int16_t y) {
  if (x < BTL_BACK_X || x > BTL_BACK_X + BTL_BACK_W ||
      y < BTL_BACK_Y || y > BTL_BACK_Y + BTL_BACK_H) return false;
  btlMenu = 0;
  sfxPlay(SFX_TAP);
  return true;
}

// Running. A gym leader keeps their badge and the fight simply ends; against
// another device the peer is told, so it does not sit waiting for a move that
// will never come.
//
// A WILD fight is the exception: getting away is a roll, and failing it costs
// the turn. That is what stops a ball being risk-free -- you cannot throw one,
// see it fail and simply leave.
static void btlRun() {
  if (btlWild && !btlOver) {
    btlMenu = 0;
    if (random(100) >= wildEscapeChance(btlYou.level, btlFoe.level)) {
      sfxPlay(SFX_DENY);
      btlSay("%s", T(S_NO_ESCAPE));
      btlResolve(0);   // move 0 = no attack, so only the foe acts
      return;
    }
    // Narrated and left OVER rather than closed here, so the message is
    // actually seen: battleTap() dismisses a finished fight, and closing on the
    // same beat would flash the line for one frame.
    sfxPlay(SFX_TAP);
    btlOver = true;
    btlWon = false;
    audioMusic(MUS_NONE);
    btlSay("%s", T(S_GOT_AWAY));
    return;
  }
  sfxPlay(SFX_DENY);
  btlFreeSprites();
  audioMusic(MUS_NONE);
  if (btlLink) { lanLeave(); btlLink = false; lanOpen = true; }
  if (btlZone) { btlZone = false; zoneAfterFight(false); }   // running from the zone forfeits
  if (btlHall) { btlHall = false; bhallAfterFight(false); }  // and from the Hall
  battleOpen = false;
  btlWild = false;
  btlSafari = false;
  btlMenu = 0;
}

// The move in slot i is chosen: resolved here, latched by a LAN host, or sent
// by a LAN guest. The one place a move choice leaves the menu.
static void btlCommitSlot(uint8_t i) {
  sfxPlay(SFX_TAP);
  btlMenu = 0;
  if (btlLink && !btlLinkHost) {
    lan.sendAct(LINK_ACT_MOVE(i));   // the guest asks; the host decides
    return;
  }
  if (btlLink) {
    // Latched, not discarded. The host used to throw the tap away when the
    // rival had not chosen yet, so you had to keep jabbing at the move until
    // the timing happened to line up.
    btlMyAct = LINK_ACT_MOVE(i);
    if (!lan.hasPeerAct()) return;   // resolved by btlLinkPoll when it lands
    btlMyAct = 0;
  }
  btlResolve(battleMoveForSlot(btlYou, i));
}

// Wound up for a two-turn move (v4.12): FIGHT strikes with it, and the bag and
// switching wait, as in the games -- the engine fires the wound-up move
// whatever is chosen, so a switch would have stored a creature mid-air.
static int8_t btlChargingSlot() {
  if (!btlYou.charging) return -1;
  for (uint8_t i = 0; i < MOVE_SLOTS; i++) if (btlYou.moves[i] == btlYou.charging) return (int8_t)i;
  return 0;
}

// Running from anything but a wild creature (v4.12, owner): a loss. The fight
// is over at once, said as one line; dismissing it ends the fight the way a
// loss does -- the zone's run and the Hall's end, a trainer's blacks out, the
// League run ends -- and in LAN the rival is told, so both boards record it.
static void btlForfeit() {
  btlRunAsk = false;
  btlMasterAsk = false;
  btlMenu = 0;
  btlOver = true;
  btlWon = false;
  btlWinPending = false;
  btlMsgCount = 0;
  sfxPlay(SFX_DENY);
  audioMusic(MUS_NONE);
  if (btlLink) {
    const uint8_t *rivalMac = linkNowPeerMac();
    if (rivalMac) pet.recordRivalResult(rivalMac, lan.peerName, false);
    lan.sendForfeit();
  } else if (!btlZone && !btlHall) {
    if (btlTrainer >= 0 && btlTrainer >= LEAGUE_FIRST) leagueAfterFight((uint8_t)btlTrainer, false);
    btlLost = true;    // Mom's blackout, as for any trainer loss
  }
  pet.saveNow();
  btlSay("%s", T(S_BTL_FORFEIT));
}

void battleTap(int16_t x, int16_t y) {
  if (btlWinUntil) {          // dismiss the win screen and leave the fight
    btlWinUntil = 0;
  btlWinPending = false;
    btlFreeSprites();
    audioMusic(MUS_NONE);
    battleOpen = false;
    btlWild = false;
    btlSafari = false;
    if (leagueActive()) { leagueOpen = true; leagueQuitArmed = false; }   // between League fights
    // lanLeave() tears down the radio (ESP-NOW + WiFi off) and resets
    // lan.state to LINK_OFF. btlRun()'s own exit does this; this one and the
    // one below did not, which left the radio running and lan.state stuck
    // wherever the fight left it every time a link battle was dismissed from
    // here instead -- see lanLeave()'s own comment.
    if (btlLink) { lanLeave(); btlLink = false; lanOpen = true; }
    return;
  }
  if (btlMsgCount) {          // one readable event per tap; never skip queued text
    for (uint8_t i = 1; i < btlMsgCount; i++) {
      memcpy(btlMsg[i - 1], btlMsg[i], sizeof(btlMsg[0]));
      btlMsgHp[i - 1][0] = btlMsgHp[i][0];
      btlMsgHp[i - 1][1] = btlMsgHp[i][1];
      btlMsgAt[i - 1][0] = btlMsgAt[i][0];
      btlMsgAt[i - 1][1] = btlMsgAt[i][1];
      btlMsgFaint[i - 1] = btlMsgFaint[i];
    }
    btlMsgCount--;
    btlFaintFromHead();
    if (btlMsgCount) return;
    if (btlOver && btlWinPending) {        // the last turn has been read: the badge
      btlWinPending = false;
      btlWinUntil = millis() + 60000;
      return;
    }
    if (btlOver) {
      btlFreeSprites();
      // A wild win or catch never sets btlWinUntil (that is trainer-only, see
      // below), so it never passes through that dismiss's own audioMusic(MUS_NONE)
      // either -- the win's jingle from the catch/win above was otherwise left running
      // straight into the main screen and whatever came after it.
      audioMusic(MUS_NONE);
      battleOpen = false;
      btlWild = false;
      btlSafari = false;
      if (btlZone) {               // back to the zone, the run settled (v4.03)
        btlZone = false;
        zoneAfterFight(btlWon);
      }
      if (btlHall) {               // back to the Hall (v4.07); its loss never set btlLost
        btlHall = false;
        bhallAfterFight(btlWon);
      }
      if (btlLost && !btlLink) {   // out of creatures: black out, Mom takes over
        btlLost = false;
        blackoutOpen = true;
        blackoutAt = millis();
      }
      // Back to the LAN screen rather than all the way out: that is where a
      // rematch is offered, and re-pairing for every fight would be tedious.
      // lanLeave() matters here specifically: this is the path a mid-battle
      // disconnect dismisses through (see btlLinkPoll()'s S_LAN_GONE), and
      // without it the radio was left running -- fully initialised, never
      // torn down -- while lan.state stayed at LINK_LOST instead of
      // LINK_OFF, going straight to a LAN screen that expects neither.
      if (btlLink) { lanLeave(); btlLink = false; lanOpen = true; }
      return;
    }
    if (btlSwapDue) btlAfterFaint();    // a choice first, or straight on (v4.02)
    return;
  }
  if (btlMasterAsk) {   // modal: YES throws it, NO goes back to the bag
    int c1t, c1b, c2t, c2b;
    uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
    bool inX = (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W);
    if (inX && y >= c1t && y <= c1b) { btlMasterAsk = false; btlThrowBall(IT_MASTERBALL); return; }
    if (inX && y >= c2t && y <= c2b) { btlMasterAsk = false; sfxPlay(SFX_TAP); }
    return;
  }
  if (btlRunAsk) {   // modal: only its two buttons answer
    int c1t, c1b, c2t, c2b;
    uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
    bool inX = (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W);
    if (inX && y >= c1t && y <= c1b) { btlForfeit(); return; }
    if (inX && y >= c2t && y <= c2b) { btlRunAsk = false; sfxPlay(SFX_TAP); }
    return;
  }
  if (lanQuitConfirm) {
    int c1t, c1b, c2t, c2b;
    uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
    bool inX = (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W);
    if (inX && y >= c1t && y <= c1b) {      // YES -- leave for good
      lanQuitConfirm = false;
      btlRun();      // a link fight is never wild, so this IS the LAN exit path
      return;
    }
    if (inX && y >= c2t && y <= c2b) {      // NO
      lanQuitConfirm = false;
      sfxPlay(SFX_TAP);
    }
    return;   // modal: a miss must not fall through to whatever is underneath
  }
  if (lanIsWaiting()) {
    // Nothing else on this screen may respond while purely waiting on the
    // rival -- the four cells underneath the wait panel are still hit-tested
    // otherwise, invisible but tappable, which is exactly the "modal that
    // leaks a miss through" shape CLAUDE.md section 4 warns about.
    if (millis() - lanWaitSince >= LAN_QUIT_AFTER_MS &&
        x >= BTL_BACK_X && x <= BTL_BACK_X + BTL_BACK_W &&
        y >= BTL_BACK_Y && y <= BTL_BACK_Y + BTL_BACK_H) {
      sfxPlay(SFX_TAP);
      lanQuitConfirm = true;
    }
    return;
  }
  if (btlMenu == 0 && btlSafari) {
    for (uint8_t i = 0; i < 4; i++) {
      if (!btlCellHit(i, x, y)) continue;
      bool live;
      btlMainOpt(i, &live);
      if (!live) { sfxPlay(SFX_DENY); return; }
      btlSafariAct(i);
      return;
    }
    return;
  }
  if (btlMenu == 0) {
    int8_t chg = btlChargingSlot();
    if (chg >= 0 && btlCellHit(0, x, y)) { btlCommitSlot((uint8_t)chg); return; }   // FIGHT: it strikes
    if (chg >= 0 && (btlCellHit(1, x, y) || btlCellHit(2, x, y))) { sfxPlay(SFX_DENY); return; }
    if (btlCellHit(0, x, y)) { sfxPlay(SFX_TAP); btlMenu = 1; return; }   // FIGHT
    if (btlCellHit(1, x, y)) {
      if (btlLink || btlZone || btlHall) { sfxPlay(SFX_DENY); return; }   // see btlMainOpt
      sfxPlay(SFX_TAP); btlMenu = 3; btlBagPage = 0; return;
    }
    if (btlCellHit(2, x, y)) { sfxPlay(SFX_TAP); btlMenu = 2; return; }
    if (btlCellHit(3, x, y)) {
      if (btlWild) { btlRun(); return; }    // a wild creature: the escape roll
      sfxPlay(SFX_TAP);
      btlRunAsk = true;                     // anything else is a loss: ask first
      return;
    }
    return;
  }
  if (btlMenu == 3) {
    if (btlBackTap(x, y)) return;
    for (uint8_t cell = 0; cell < BTL_BAG_PER_PAGE; cell++) {
      ItemKey k;
      if (!btlBagAt(btlBagPage * BTL_BAG_PER_PAGE + cell, &k)) break;
      if (!btlCellHit(cell, x, y)) continue;
      // ONE predicate decides whether a ball may be thrown, and the draw above
      // asks the same one -- a greyed cell that still worked is the exact fault
      // uiButtonDisabled() exists to prevent on the home row.
      if (itemIsBall(k)) {
        if (!btlWild) { sfxPlay(SFX_DENY); return; }
        if (k == IT_MASTERBALL) { btlMasterAsk = true; sfxPlay(SFX_TAP); return; }
        btlThrowBall(k);
      } else if (itemEntry(k).category == IC_ETHER) {
        // which move: only if one has PP to give back (in a fight that counts PP)
        if (!btlEtherAny()) { sfxPlay(SFX_DENY); btlSay("%s", T(S_ITEM_NOUSE)); btlMenu = 0; return; }
        btlEtherItem = (uint8_t)k;
        btlMenu = BTL_MENU_ETHER;
        sfxPlay(SFX_TAP);
      } else {
        btlUseItem(k);
      }
      return;
    }
    btlMenu = 0;      // anywhere else backs out
    return;
  }
  if (btlMenu == BTL_MENU_ETHER) {
    if (btlBackTap(x, y)) { btlMenu = 3; return; }   // back to the bag, the item kept
    for (uint8_t i = 0; i < MOVE_SLOTS; i++) {
      if (!btlCellHit(i, x, y)) continue;
      btlEtherOn(i);   // refuses (and keeps it) on a move with nothing to give back
      return;
    }
    btlMenu = 3;      // anywhere else: back to the bag, the item kept
    return;
  }
  if (btlMenu == BTL_MENU_SHIFT_Q) {
    if (btlCellHit(2, x, y)) { sfxPlay(SFX_TAP); btlMenu = BTL_MENU_SHIFT; return; }   // YES
    if (btlCellHit(3, x, y)) { sfxPlay(SFX_TAP); btlMenu = 0; btlDoSwap(); return; }  // NO
    return;   // it waits for an answer
  }
  if (btlMenu == BTL_MENU_PICK || btlMenu == BTL_MENU_SHIFT) {
    if (btlMenu == BTL_MENU_SHIFT && btlBackTap(x, y)) { btlDoSwap(); return; }   // keep the one out
    uint8_t opt[TRAINER_TEAM_MAX];
    uint8_t nOpt = btlSwitchOpts(opt);
    int k = btlSwitchAt(x, y);
    if (k < 0 || k >= nOpt) return;          // nothing to back out to
    uint8_t i = opt[k];
    if (btlSquad[i].fainted()) { sfxPlay(SFX_DENY); return; }
    sfxPlay(SFX_TAP);
    if (btlMenu == BTL_MENU_PICK && btlLink) {   // LAN: this board's part of the pick turn
      btlMenu = 0;
      btlLinkPickSend(LINK_ACT_SWITCH_TO(i));
      return;
    }
    if (btlMenu == BTL_MENU_PICK) {          // the replacement, costing no turn
      btlNextAt[0] = i;
      btlNextHp[0] = btlSquad[i].hp;
      btlNextAil[0] = btlSquad[i].ailment;
    } else {
      btlBringOn(i);                         // the free switch, then the foe
    }
    btlMenu = 0;
    btlDoSwap();
    return;
  }
  if (btlMenu == 2) {
    if (btlBackTap(x, y)) return;
    uint8_t opt[TRAINER_TEAM_MAX];
    uint8_t nOpt = btlSwitchOpts(opt);
    int k = btlSwitchAt(x, y);
    if (k >= 0 && k < nOpt) {
      uint8_t i = opt[k];
      if (btlSquad[i].fainted()) { sfxPlay(SFX_DENY); return; }
      sfxPlay(SFX_TAP);
      if (btlLink && !btlLinkHost) {
        // The guest asks; it never switches on its own. A switch rides the same
        // message as a move, so the host spends the turn on it exactly as it
        // would for us.
        lan.sendAct(LINK_ACT_SWITCH_TO(i));
        btlMenu = 0;
        return;
      }
      if (btlLink) {            // host: latched like a move, see btlLinkPoll
        btlMyAct = LINK_ACT_SWITCH_TO(i);
        btlMenu = 0;
        if (!lan.hasPeerAct()) return;
        btlMyAct = 0;
      }
      btlSwitchTo(i);
      return;
    }
    btlMenu = 0;      // anywhere else backs out
    return;
  }
  if (btlBackTap(x, y)) return;
  // A creature that can choose nothing -- every move out of PP, or none known
  // at all, like an Abra -- still has STRUGGLE, from any cell (as in the
  // games). It used to have no tappable cell at all, so the fight could not go on.
  bool struggle = battleMustStruggle(btlYou);
  for (int i = 0; i < MOVE_SLOTS; i++) {
    if (!btlYou.moves[i] && !struggle) continue;
    if (!btlCellHit(i, x, y)) continue;
    if (!battleSlotReady(btlYou, i)) {
      if (!battleMustStruggle(btlYou)) {    // another move still has PP
        sfxPlay(SFX_DENY);
        btlSay("%s", T(S_BTL_NO_PP));
        return;
      }
      // nothing left anywhere: any move tapped is STRUGGLE, as in the games.
      btlSay(T(S_BTL_STRUGGLE), btlYou.name);
      if (!btlLink) {
        sfxPlay(SFX_TAP);
        btlMenu = 0;
        btlResolve(MV_STRUGGLE);
        return;
      }
      // In a link fight the move goes over the wire as usual: the host's
      // battleAct() turns an empty move into STRUGGLE, the one rule for both.
    }
    btlCommitSlot((uint8_t)i);
    return;
  }
  btlMenu = 0;        // a tap off the grid goes back to FIGHT/POKEMON
}

// ---------- player card (swipe down) ----------
// Everything here is player-wide and outlives the creature: badges, the daily
// streak, the Pokedex and the party. No player sprite yet -- the SD carries
// PMD creature sprites only, so a trainer portrait needs new art.
// Page 1: who you are -- avatar, badges, totals. Tap the avatar to cycle it;
// the four sprites are hand-drawn (see species.h) because SpriteCollab has no
// trainer art and ripped sprites would be unlicensed.
// The trainer's permanent marks (v3.59): the hidden settings were ever used.
// Shown above the name on the player card; they never come off.
// The same marks for a rival over LAN (LINK_MARK_*), on the pairing screen.
static void drawMarks(uint8_t marks, int y) {
  char m[48] = "";
  if (marks & LINK_MARK_RULES) snprintf(m, sizeof(m), "%s", T(S_RULES_MARK));
  if (marks & LINK_MARK_CHEATS)
    snprintf(m + strlen(m), sizeof(m) - strlen(m), "%s%s", m[0] ? " / " : "", T(S_CHEATS_MARK));
  if (!m[0]) return;
  gfx->setTextSize(1);
  gfx->setTextColor(marks & LINK_MARK_CHEATS ? UI_BAR_BAD : UI_BAR_WARN);
  gfx->setCursor(CX - (int)strlen(m) * 3, y);
  gfx->print(m);
}
static void drawTrainerMarks(int y) {
  drawMarks((pet.rulesUsed ? LINK_MARK_RULES : 0) | (pet.cheatsUsed ? LINK_MARK_CHEATS : 0), y);
}

static void renderPlayerBadges() {
  // the player's name if they have set one, the generic title if not; either
  // way tapping it opens the keyboard
  const char *tn = pet.trainerName[0] ? pet.trainerName : T(S_TRAINER);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(tn) * 9, 40);
  gfx->print(tn);
  drawTrainerMarks(26);

  // Pages 1 and 2 are the other regions' ladders: name them, and drop the
  // avatar so the badges have the room. Only page 0 is "you".
  if (playerBadgeRegion != 0) {
    const char *rn = TRAINER_SETS[playerBadgeRegion].region;
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(rn) * 6, 120);
    gfx->print(rn);
  } else if (gShowAllAvatars) {          // emulator only: every avatar at once
    for (uint8_t i = 0; i < AVATAR_COUNT; i++)
      drawAvatar(i, 60 + (i % 4) * 88, 60 + (i / 4) * 60, 3);
  } else {
    drawAvatar(pet.avatar, CX - AVATAR_PX * 2, 72, 4);
    // the sprite alone is not always obvious at 16x16, so it is named
    const char *an = AVATARS[pet.avatar % AVATAR_COUNT].name;
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(an) * 3, 143);
    gfx->print(an);
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setCursor(CX - (int)strlen(T(S_AVATAR_HINT)) * 3, 154);
    gfx->print(T(S_AVATAR_HINT));
  }

  // The real badges, 2x4. Unearned ones draw as a faint outline so the shape
  // of what is missing is still visible.
  for (int i = 0; i < TRAINER_GYMS; i++) {
    int bx = 140 + (i % 4) * 62, by = 188 + (i / 4) * 62;
    bool got = pet.hasBadge(playerBadgeRegion, i, false);
    bool hard = pet.hasBadge(playerBadgeRegion, i, true);
    if (hard) {
      // Beaten on hard: a golden halo. Concentric rings, not a filled disc --
      // a disc sat behind the art and read as a gold coin rather than a glow.
      gfx->drawCircle(bx, by, 25, 0xFDE0);
      gfx->drawCircle(bx, by, 24, 0xFEA0);
      gfx->drawCircle(bx, by, 23, 0xFF60);
      gfx->drawCircle(bx, by, 22, 0xFEA0);
      gfx->drawCircle(bx, by, 21, 0xFDE0);
    }
    if (!got) {
      gfx->drawCircle(bx, by, 20, UI_TRACK);
      continue;
    }
    const BadgeArt *a = badgeArtFor(playerBadgeRegion, i);
    if (!a) {                 // no art for this region: a filled disc, won is won
      gfx->fillCircle(bx, by, 14, typeColor(TRAINER_SETS[playerBadgeRegion % GYM_REGIONS].list[i].type));
      gfx->drawCircle(bx, by, 14, UI_INK);
      continue;
    }
    for (int r = 0; r < BADGE_PX; r++)
      for (int c = 0; c < BADGE_PX; c++) {
        uint8_t v = a->idx[r * BADGE_PX + c];
        if (v == 0xFF) continue;
        gfx->fillRect(bx - BADGE_PX / 2 + c, by - BADGE_PX / 2 + r, 1, 1, a->pal[v]);
      }
  }
  char l[32];
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  snprintf(l, sizeof(l), T(S_STREAK_FMT), pet.streak, pet.bestStreak);
  gfx->setCursor(CX - (int)strlen(l) * 6, 286);
  gfx->print(l);
  snprintf(l, sizeof(l), T(S_POKEDEX_FMT), pet.registeredCount(), DEX_COUNT);
  gfx->setCursor(CX - (int)strlen(l) * 6, 312);
  gfx->print(l);
  snprintf(l, sizeof(l), T(S_PARTY_FMT), party.count() + 1);   // the live pet is one of the six (v4.15)
  gfx->setCursor(CX - (int)strlen(l) * 6, 338);
  gfx->print(l);
}

// Page 2: the medals. They used to sit on the creature's card; they belong with
// the player, since totalMedals accumulates across every pet you raise.
static void renderPlayerMedals() {
  int got = 0;
  for (int i = 0; i < MED_COUNT; i++)
    if (pet.hasMedal(1 << i)) got++;
  char head[24];
  snprintf(head, sizeof(head), T(S_MEDALS_FMT), got, MED_COUNT);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(head) * 9, 44);
  gfx->print(head);

  for (int i = 0; i < MED_COUNT; i++) {
    int x = 46 + (i % 2) * 190, y = 96 + (i / 2) * 58;
    bool g = pet.hasMedal(1 << i);
    gfx->fillRoundRect(x, y, 180, 48, 10, g ? UI_BAR_OK : UI_TRACK);
    gfx->drawRoundRect(x, y, 180, 48, 10, UI_INK);
    gfx->setTextColor(g ? UI_BG_DAY : UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(x + (180 - (int)strlen(medalLabel(i)) * 12) / 2, y + 6);
    gfx->print(medalLabel(i));
    gfx->setTextSize(1);
    gfx->setCursor(x + (180 - (int)strlen(medalDesc(i)) * 6) / 2, y + 30);
    gfx->print(medalDesc(i));
  }
  char tot[28];
  snprintf(tot, sizeof(tot), T(S_MEDALS_TOTAL_FMT), pet.totalMedals);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(tot) * 3, 334);
  gfx->print(tot);
  drawZoneSymbols(352);
}

// The Battle Zone's symbols (v4.08, cosmetic): earned ones in their colour,
// the rest as grey outlines so a player can see what there is to win.
void drawZoneSymbols(int y) {
  static const StrId LBL[3] = { S_SYM_TOUR, S_SYM_SILVER, S_SYM_GOLD };
  static const uint8_t BIT[3] = { ZSYM_TOUR, ZSYM_SILVER, ZSYM_GOLD };
  const uint16_t COL[3] = { UI_BAR_WARN, C565(0xc0, 0xc8, 0xd0), C565(0xe8, 0xb8, 0x30) };
  uint8_t m = zoneSymbols(pet.zoneTourWins, pet.zoneBestStreak);
  for (int i = 0; i < 3; i++) {
    int cx = CX + (i - 1) * 110;
    bool got = (m & BIT[i]) != 0;
    // a diamond, the Frontier's symbol shape
    if (got) {
      gfx->fillTriangle(cx, y, cx - 9, y + 9, cx + 9, y + 9, COL[i]);
      gfx->fillTriangle(cx, y + 18, cx - 9, y + 9, cx + 9, y + 9, COL[i]);
    }
    gfx->drawLine(cx, y, cx - 9, y + 9, got ? UI_INK : UI_TRACK);
    gfx->drawLine(cx - 9, y + 9, cx, y + 18, got ? UI_INK : UI_TRACK);
    gfx->drawLine(cx, y + 18, cx + 9, y + 9, got ? UI_INK : UI_TRACK);
    gfx->drawLine(cx + 9, y + 9, cx, y, got ? UI_INK : UI_TRACK);
    gfx->setTextSize(1);
    gfx->setTextColor(got ? UI_INK : UI_TRACK);
    const char *t = T(LBL[i]);
    gfx->setCursor(cx - (int)strlen(t) * 3, y + 24);
    gfx->print(t);
  }
}

void renderPlayer() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  if (playerPage < GYM_REGIONS) renderPlayerBadges();
  else renderPlayerMedals();

  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 392);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

// ---------- the avatar picker (v3.38) ----------
// Every trainer class is playable now, which is too many to step through by
// tapping the avatar. The grid's geometry is answered by functions, so a test
// taps where the firmware draws rather than re-typing the numbers.
uint8_t avatarPages() { return (AVATAR_COUNT + AV_PER_PAGE - 1) / AV_PER_PAGE; }

// The top-left corner of grid cell `slot` (0..AV_PER_PAGE-1) on any page.
void avatarCellPos(uint8_t slot, int *x, int *y) {
  *x = CX - AV_COLS * AV_CELL / 2 + (slot % AV_COLS) * AV_CELL;
  *y = AV_GRID_Y + (slot / AV_COLS) * AV_CELL;
}

// Which avatar is under (x, y) on the current page, or -1.
int avatarAt(int16_t x, int16_t y) {
  for (uint8_t slot = 0; slot < AV_PER_PAGE; slot++) {
    int i = avatarPage * AV_PER_PAGE + slot;
    if (i >= AVATAR_COUNT) break;
    int cx, cy;
    avatarCellPos(slot, &cx, &cy);
    if (x >= cx && x < cx + AV_CELL && y >= cy && y < cy + AV_CELL) return i;
  }
  return -1;
}

void avatarPickTap(int16_t x, int16_t y) {
  int i = avatarAt(x, y);
  if (i < 0) return;                 // between cells or past the last: nothing
  pet.avatar = (uint8_t)i;
  pet.saveNow();
  avatarPickOpen = false;            // back to the card, wearing it
  sfxPlay(SFX_TAP);
}

void renderAvatarPick() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_AVATAR_PICK)) * 6, 62);
  gfx->print(T(S_AVATAR_PICK));
  for (uint8_t slot = 0; slot < AV_PER_PAGE; slot++) {
    int i = avatarPage * AV_PER_PAGE + slot;
    if (i >= AVATAR_COUNT) break;
    int cx, cy;
    avatarCellPos(slot, &cx, &cy);
    if (i == pet.avatar % AVATAR_COUNT) {   // the one you are wearing
      gfx->fillRoundRect(cx + 3, cy + 3, AV_CELL - 6, AV_CELL - 6, 10, UI_TRACK);
      gfx->drawRoundRect(cx + 3, cy + 3, AV_CELL - 6, AV_CELL - 6, 10, UI_INK);
    }
    drawAvatar((uint8_t)i, cx + (AV_CELL - AVATAR_PX * 4) / 2, cy + 6, 4);
    const char *an = AVATARS[i].name;
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(cx + AV_CELL / 2 - (int)strlen(an) * 3, cy + 76);
    gfx->print(an);
  }
  uiChrome();
  gfx->flush();
}

// ---------- the blackout (v3.38) ----------
// Losing a gym or wild fight used to end on one more line of battle text. Now
// the screen goes dark, as it does in the games, and Mom is waiting at home.
// Nothing is taken from the player -- no money, no training; it is a moment,
// not a penalty.
#define BLACKOUT_MIN_MS 700   // a quick double tap on the last message must not skip her

void blackoutDismiss() {
  if (millis() - blackoutAt < BLACKOUT_MIN_MS) return;
  blackoutOpen = false;
  uiTileGo(TILE_PET);                // you wake up at home
}

void renderBlackout() {
  gfx->fillScreen(RGB565_BLACK);
  char l[48];
  const char *tn = pet.trainerName[0] ? pet.trainerName : T(S_TRAINER);
  snprintf(l, sizeof(l), T(S_BLACKOUT_FMT), tn);
  gfx->setTextColor(UI_WHITE);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(l) * 6, 76);
  gfx->print(l);
  gfx->setTextColor(UI_TRACK);
  gfx->setCursor(CX - (int)strlen(T(S_BLACKOUT_SUB)) * 6, 106);
  gfx->print(T(S_BLACKOUT_SUB));
  // Home: a warm card with Mom on it.
  gfx->fillRoundRect(CX - 160, 146, 320, 226, 24, UI_BG_DAY);
  drawArt(NPC_ART[NPC_MOM], CX - AVATAR_PX * 3, 160, 6);
  gfx->setTextColor(UI_INK);
  gfx->setCursor(CX - (int)strlen(T(S_MOM_1)) * 6, 280);
  gfx->print(T(S_MOM_1));
  gfx->setCursor(CX - (int)strlen(T(S_MOM_2)) * 6, 310);
  gfx->print(T(S_MOM_2));
  gfx->setTextColor(UI_TRACK);
  gfx->setCursor(CX - (int)strlen(T(S_BACK)) * 6, 392);
  gfx->print(T(S_BACK));
  gfx->flush();
}

// ---------- reaction test (trains SPEED) ----------
// The third training verb. The bag is a masher and the ball is a juggler, so
// this one is a reaction: a target appears somewhere on the panel and you tap
// it before it expires. The window shrinks as you go, which is what makes it
// read as speed rather than as endurance.
#define SPD_MS 15000UL       // session length
#define SPD_LIFE0 1100       // first target's window, ms
#define SPD_LIFE_MIN 380
#define SPD_R 46             // target radius

void spdSpawn() {
  // Keep the whole target inside the bezel: pick an angle and a radius that
  // leave SPD_R of margin, rather than a square that clips at the corners.
  int ang = random(360);
  int rad = random(150);
  float a = ang * 3.14159f / 180.0f;
  spdX = CX + (int)(cosf(a) * rad);
  spdY = CY + (int)(sinf(a) * rad);
  spdBorn = millis();
}

void startSpeedGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  spdOpen = true;
  spdUntil = millis() + SPD_MS;
  spdOverUntil = 0;
  spdHits = 0;
  spdMisses = 0;
  spdGain = 0;
  spdNewHi = false;
  spdSpawn();
}

static uint16_t spdLife() {
  int life = SPD_LIFE0 - spdHits * 32;
  return life < SPD_LIFE_MIN ? SPD_LIFE_MIN : life;
}

void spdTap(int16_t x, int16_t y) {
  if (spdOverUntil) return;
  int dx = x - spdX, dy = y - spdY;
  if (dx * dx + dy * dy <= (SPD_R + 14) * (SPD_R + 14)) {
    spdHits++;
    sfxPlay(SFX_TAP);
    spdSpawn();
  }
}

void renderSpeed() {
  uint32_t now = millis();
  drawGameScene();
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  uint16_t ink = night ? UI_INK_NIGHT : UI_INK;

  if (spdOverUntil) {
    if (!timerRunning(now, spdOverUntil)) { spdOpen = false; return; }
    char b[24];
    snprintf(b, sizeof(b), T(S_SCORE_FMT), spdHits);
    gfx->setTextColor(ink);
    gfx->setTextSize(4);
    gfx->setCursor(CX - strlen(b) * 12, 150);
    gfx->print(b);
    drawResultGains(206, TR_SPE, ink);
    gfx->setTextSize(2);
    if (spdNewHi && spdHits > 0) {
      gfx->setTextColor(UI_BAR_WARN);
      gfx->setCursor(CX - strlen(T(S_NEW_RECORD)) * 6, 292);
      gfx->print(T(S_NEW_RECORD));
    } else {
      char r[20];
      snprintf(r, sizeof(r), T(S_RECORD_FMT), pet.spdHi);
      gfx->setTextColor(ink);
      gfx->setCursor(CX - strlen(r) * 6, 292);
      gfx->print(r);
    }
    gfx->flush();
    return;
  }

  // session over?
  if (!timerRunning(now, spdUntil)) {
    spdNewHi = (spdHits > pet.spdHi);
    resultPay(2, spdHits);
    sfxPlay(spdNewHi ? SFX_MEDAL : SFX_PLAY);
    spdOverUntil = now + 3500;
    gfx->flush();
    return;
  }
  // target expired?
  if (now - spdBorn > spdLife()) {
    spdMisses++;
    spdSpawn();
  }

  // the target, shrinking as its window runs out so the urgency is visible
  uint32_t age = now - spdBorn;
  int life = spdLife();
  int r = SPD_R - (int)((uint32_t)SPD_R * age / (life ? life : 1) / 2);
  if (r < 8) r = 8;
  gfx->fillCircle(spdX, spdY, r, UI_BAR_BAD);
  gfx->fillCircle(spdX, spdY, r * 2 / 3, UI_WHITE);
  gfx->fillCircle(spdX, spdY, r / 3, UI_BAR_BAD);

  char b[12];
  snprintf(b, sizeof(b), "%u", spdHits);
  gfx->setTextColor(ink);
  gfx->setTextSize(4);
  gfx->setCursor(CX - strlen(b) * 12, 30);
  gfx->print(b);
  // seconds left
  uint32_t left = (timeLeft(now, spdUntil) + 999) / 1000;
  snprintf(b, sizeof(b), "%us", (unsigned)left);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(b) * 6, 76);
  gfx->print(b);
  gfx->flush();
}

// ---------- team select ----------
// Which creatures come to this fight. It exists because hard mode caps your
// team to the leader's size, so the difference between a sweep and a wipe is
// bringing the right type -- and the squad used to be simply whoever sat first
// in the party.

// candidate n: 0 = the live pet, 1..PARTY_SLOTS = banked members
bool pickExists(uint8_t n) {
  if (n == 0) return !pet.isEgg();
  return n <= PARTY_SLOTS && !party.slots[n - 1].empty();
}
uint8_t pickChosen() {
  uint8_t c = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++)
    if (pickExists(n) && (squadMask & (1 << n))) c++;
  return c;
}
uint8_t pickCandidates() {
  uint8_t c = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++)
    if (pickExists(n)) c++;
  return c;
}
// THE battle order (v3.70): the candidates in `mask`, those the player picked
// first in the order they picked them, then any others in pool order (a mask
// set with no order behind it). Returns how many; the first leads.
uint8_t squadSequence(uint16_t mask, uint8_t *out) {
  uint8_t k = 0;
  uint16_t done = 0;
  for (uint8_t i = 0; i < squadOrderN; i++) {
    uint8_t n = squadOrder[i];
    if (n > PARTY_SLOTS || !(mask & (1 << n)) || (done & (1 << n)) || !pickExists(n)) continue;
    out[k++] = n; done |= (uint16_t)(1 << n);
  }
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++)
    if ((mask & (1 << n)) && !(done & (1 << n)) && pickExists(n)) { out[k++] = n; done |= (uint16_t)(1 << n); }
  return k;
}

static CreatureUid pickUid(uint8_t n) {
  return n == 0 ? pet.uid : party.slots[n - 1].uid;
}

// Where a candidate sits in the battle order, 1 = the lead; 0 = not picked.
uint8_t pickPosition(uint8_t n) {
  uint8_t seq[PARTY_SLOTS + 1];
  uint8_t k = squadSequence(squadMask, seq);
  for (uint8_t i = 0; i < k; i++) if (seq[i] == n) return (uint8_t)(i + 1);
  return 0;
}

// Where the picker draws its i-th cell on the page, and its FIGHT button, for a
// test to aim at (not numbers to retype).
void pickCellPos(uint8_t i, int *x, int *y) { *x = PICK_X(i); *y = PICK_Y(i); }
void pickGoPos(int *x, int *y) { *x = PICK_GO_X + PICK_BTN_W / 2; *y = PICK_GO_Y + PICK_BTN_H / 2; }

// A tap on a candidate: in at the back of the order, or out of it.
void pickToggle(uint8_t n) {
  if (!pickExists(n)) return;
  if (pickTrainer == PICK_ZONE && pickZoneKind == ZONE_GAUNTLET && !(squadMask & (1 << n)) && !gauntPickEligible(n)) { sfxPlay(SFX_DENY); return; }
  uint8_t seq[PARTY_SLOTS + 1];
  uint8_t k = squadSequence(squadMask, seq);   // the order as shown, made explicit
  squadOrderN = 0;
  bool was = (squadMask & (1 << n)) != 0;
  for (uint8_t i = 0; i < k; i++) if (seq[i] != n) squadOrder[squadOrderN++] = seq[i];
  if (!was) squadOrder[squadOrderN++] = n;
  squadMask ^= (uint16_t)(1 << n);
}

// Kept for the next time the picker opens: the team just sent into a fight,
// in its order, by creature ID.
void pickRemember() {
  uint8_t seq[PARTY_SLOTS + 1];
  uint8_t k = squadSequence(squadMask, seq);
  pickMemoryN = 0;
  for (uint8_t i = 0; i < k && pickMemoryN < TRAINER_TEAM_MAX; i++)
    pickMemory[pickMemoryN++] = pickUid(seq[i]);
}

// What the picker opens with: the last team picked, in its order, as far as
// those creatures are still here and the cap allows; else the first `cap`
// candidates. The default used to be "everything", which with a live pet plus
// six banked is seven against a cap of six -- so the screen opened invalid.
void pickDefault(uint8_t cap) {
  squadMask = 0;
  squadOrderN = 0;
  for (uint8_t i = 0; i < pickMemoryN && squadOrderN < cap; i++)
    for (uint8_t n = 0; n <= PARTY_SLOTS; n++)
      if (pickExists(n) && !(squadMask & (1 << n)) && pickUid(n).valid() && pickUid(n) == pickMemory[i]) {
        squadMask |= (uint16_t)(1 << n);
        squadOrder[squadOrderN++] = n;
        break;
      }
  if (squadOrderN) return;
  for (uint8_t n = 0; n <= PARTY_SLOTS && squadOrderN < cap; n++)
    if (pickExists(n)) { squadMask |= (uint16_t)(1 << n); squadOrder[squadOrderN++] = n; }
}

static void drawPickCell(uint8_t n, int x, int y, uint8_t capLvl) {
  bool on = (squadMask & (1 << n)) != 0;
  int16_t dex; uint16_t lvl; const char *nm; bool shiny;
  if (n == 0) {
    dex = pet.speciesId; lvl = pet.level(); shiny = pet.shiny;
    nm = pet.nick[0] ? pet.nick : DEX_TBL[dex].name;
  } else {
    const PartyMon &m = party.slots[n - 1];
    dex = m.dex; lvl = m.level; shiny = m.shiny;
    nm = m.nick[0] ? m.nick : DEX_TBL[dex].name;
  }
  if (capLvl && lvl > capLvl) lvl = capLvl;   // show the level it will FIGHT at
  gfx->fillRoundRect(x, y, PICK_CELL_W, PICK_CELL_H, 10, on ? UI_BG_DAY : UI_TRACK);
  gfx->drawRoundRect(x, y, PICK_CELL_W, PICK_CELL_H, 10, on ? UI_INK : 0x8410);
  const uint8_t *th = thumbs.get(dex);
  if (th) drawThumb(th, x - 12, y - 6, 2, !on);
  gfx->setTextColor(on ? UI_INK : 0x8410);
  gfx->setTextSize(1);
  gfx->setCursor(x + 54, y + 14);
  gfx->print(nm);
  char l[16];
  snprintf(l, sizeof(l), "Lv.%u%s", (unsigned)lvl, shiny ? " *" : "");
  gfx->setCursor(x + 54, y + 30);
  gfx->print(l);
  // its typing is the whole reason you are on this screen
  const DexEntry &d = DEX_TBL[dex];
  gfx->setTextColor(on ? d.accent : 0x8410);
  gfx->setCursor(x + 54, y + 48);
  gfx->print(typeName(d.type1));
  if (d.type2 != T_NONE) {
    gfx->setCursor(x + 54, y + 60);
    gfx->print(typeName(d.type2));
  }
  if (on) {   // its place in the battle order: 1 leads
    char ord[4];
    snprintf(ord, sizeof(ord), "%u", (unsigned)pickPosition(n));
    gfx->fillCircle(x + PICK_CELL_W - 16, y + 16, 11, UI_BAR_OK);
    gfx->setTextColor(UI_BG_DAY);
    gfx->setTextSize(2);
    gfx->setCursor(x + PICK_CELL_W - 21, y + 9);
    gfx->print(ord);
    gfx->setTextSize(1);
  }
}

void renderPick() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  uint8_t cap = squadCap(pickTrainer, pickHard);
  uint8_t top = 0;          // the level cap shown on each cell; 0 = uncapped
  char head[40];
  if (pickTrainer == PICK_LAN) {
    // "HOST BATTLE" / "JOIN BATTLE" already say what this is; no "LAN: " prefix.
    snprintf(head, sizeof(head), "%s", lanWantHost ? T(S_LAN_HOST) : T(S_LAN_JOIN));
  } else if (pickTrainer == PICK_ZONE) {
    bool tr = pickZoneKind == ZONE_TOURNAMENT;
    snprintf(head, sizeof(head), "%s", T(tr ? S_ZONE_TOUR : S_ZONE_GAUNT));
    top = tr ? 0 : gauntPending.levelCap;
  } else {
    const Trainer &t = PICK_TRAINERS[pickTrainer];
    for (int k = 0; k < t.count; k++)
      if (t.team[k].level > top) top = t.team[k].level;
    snprintf(head, sizeof(head), "%s  Lv.%u x%u", t.name, top, t.count);
  }
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(head) * 6, 44);
  gfx->print(head);
  char sub[28];
  snprintf(sub, sizeof(sub), T(S_PICK_FMT), pickChosen(), cap);
  gfx->setTextSize(1);
  gfx->setTextColor(pickChosen() > cap ? UI_BAR_BAD : UI_TRACK);
  gfx->setCursor(CX - (int)strlen(sub) * 3, 68);
  gfx->print(sub);

  uint8_t seen = 0, drawn = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++) {
    if (!pickExists(n)) continue;
    if (seen++ < pickPage * PICK_PER_PAGE) continue;
    if (drawn >= PICK_PER_PAGE) break;
    drawPickCell(n, PICK_X(drawn), PICK_Y(drawn), top);
    drawn++;
  }
  uint8_t pages = (pickCandidates() + PICK_PER_PAGE - 1) / PICK_PER_PAGE;
  if (!pages) pages = 1;
  for (uint8_t i = 0; i < pages && pages > 1; i++) {
    int dx = CX - (pages - 1) * 13 + i * 26;
    if (i == pickPage) gfx->fillCircle(dx, 332, 5, UI_INK);
    else gfx->drawCircle(dx, 332, 4, UI_INK);
  }

  bool ok = pickChosen() > 0 && pickChosen() <= cap;
  gfx->fillRoundRect(PICK_BACK_X, PICK_GO_Y, PICK_BTN_W, PICK_BTN_H, 12, UI_TRACK);
  gfx->drawRoundRect(PICK_BACK_X, PICK_GO_Y, PICK_BTN_W, PICK_BTN_H, 12, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(PICK_BACK_X + (PICK_BTN_W - (int)strlen(T(S_BACK)) * 12) / 2,
                 PICK_GO_Y + 14);
  gfx->print(T(S_BACK));
  gfx->fillRoundRect(PICK_GO_X, PICK_GO_Y, PICK_BTN_W, PICK_BTN_H, 12,
                     ok ? UI_BAR_OK : UI_TRACK);
  gfx->drawRoundRect(PICK_GO_X, PICK_GO_Y, PICK_BTN_W, PICK_BTN_H, 12, UI_INK);
  gfx->setTextColor(ok ? UI_BG_DAY : 0x8410);
  gfx->setTextSize(2);
  gfx->setCursor(PICK_GO_X + (PICK_BTN_W - (int)strlen(T(S_FIGHT)) * 12) / 2,
                 PICK_GO_Y + 14);
  gfx->print(T(S_FIGHT));
  uiChrome();   // the rim scrollbar, like every paged screen (v3.70)
  gfx->flush();
}

void pickTap(int16_t x, int16_t y) {
  if (y >= PICK_GO_Y && y <= PICK_GO_Y + PICK_BTN_H &&
      x >= PICK_BACK_X && x <= PICK_BACK_X + PICK_BTN_W) {   // BACK
    sfxPlay(SFX_TAP);
    pickOpen = false;
    if (pickTrainer == PICK_LAN) { lanOpen = true; }
    else if (pickTrainer == PICK_ZONE) { zoneOpen = true; }   // the zone is beneath
    else { gymOpen = true; }
    return;
  }
  if (y >= PICK_GO_Y && y <= PICK_GO_Y + PICK_BTN_H &&
      x >= PICK_GO_X && x <= PICK_GO_X + PICK_BTN_W) {
    uint8_t cap = squadCap(pickTrainer, pickHard);
    if (pickChosen() == 0 || pickChosen() > cap) return;   // GO stays inert
    if (pickTrainer == PICK_ZONE && pickZoneKind == ZONE_TOURNAMENT) {   // the tournament: any team
      if (!tourBegin(squadMask)) { sfxPlay(SFX_DENY); return; }
      sfxPlay(SFX_TAP);
      pickOpen = false;
      pickRemember();
      tourNextFight();
      return;
    }
    if (pickTrainer == PICK_ZONE) {         // the gauntlet: the exact size, then the run
      if (pickChosen() != cap || !gauntletBegin(gauntPending, gauntPendingDaily, squadMask)) {
        sfxPlay(SFX_DENY);
        return;
      }
      sfxPlay(SFX_TAP);
      pickOpen = false;
      pickRemember();
      gauntletNextFight();
      return;
    }
    sfxPlay(SFX_TAP);
    pickOpen = false;
    pickRemember();
    if (pickTrainer == PICK_LAN) {
      // The squad is chosen BEFORE the radio comes up, so what gets offered to
      // the peer is what the player picked -- lanOffer() builds lan.mine from
      // squadMask, and the fight is then rebuilt from lan.mine rather than from
      // the party (see startLinkBattle).
      lanOffer(lanWantHost);
      lanOpen = true;
      return;
    }
    // The fight has to be the one the picker just showed you. startTrainerBattle()
    // snapshots gymRegion into btlRegion, so handing the picker's own region back
    // to the chooser here is what keeps the cap you were shown, the leader you
    // were shown and the ladder the badge lands on all the same region -- without
    // giving the function a second source of truth to disagree with.
    gymRegion = pickRegion;
    startTrainerBattle(pickTrainer, pickHard);
    return;
  }
  uint8_t seen = 0, drawn = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++) {
    if (!pickExists(n)) continue;
    if (seen++ < pickPage * PICK_PER_PAGE) continue;
    if (drawn >= PICK_PER_PAGE) break;
    int cx0 = PICK_X(drawn), cy0 = PICK_Y(drawn);
    drawn++;
    if (x < cx0 || x > cx0 + PICK_CELL_W || y < cy0 || y > cy0 + PICK_CELL_H) continue;
    pickToggle(n);
    sfxPlay(SFX_TAP);
    return;
  }
}

// ---------- LAN battle ----------
// Pairing on a touch-only screen: one device hosts, the other joins, and the
// protocol does the rest. There is no MAC entry because there is no keyboard
// worth typing one on.
void renderLan() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_LAN)) * 6, 44);
  gfx->print(T(S_LAN));

  const char *msg = T(S_LAN_PICK);
  switch (lan.state) {
    case LINK_HANDSHAKE:
    case LINK_LISTENING: msg = T(S_LAN_WAIT); break;
    case LINK_SQUADS:    msg = T(S_LAN_WAIT); break;
    case LINK_READY:     msg = T(S_LAN_READY); break;
    case LINK_REFUSED:   msg = T(S_LAN_REFUSED); break;
    case LINK_LOST:      msg = T(S_LAN_GONE); break;
    case LINK_DONE:      msg = lan.youWon ? T(S_BTL_WIN) : T(S_BTL_LOSE); break;
    default: break;
  }
  gfx->setTextColor((lan.state == LINK_REFUSED || lan.state == LINK_LOST)
                      ? UI_BAR_BAD : UI_TRACK);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(msg) * 3, 76);
  gfx->print(msg);

  if (lan.state == LINK_OFF || lan.state == LINK_REFUSED ||
      lan.state == LINK_LOST) {
    const char *lab[2] = { T(S_LAN_HOST), T(S_LAN_JOIN) };
    for (int i = 0; i < 2; i++) {
      int y = 120 + i * 70;
      gfx->fillRoundRect(90, y, 286, 56, 12, UI_BG_DAY);
      gfx->drawRoundRect(90, y, 286, 56, 12, UI_INK);
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(lab[i]) * 6, y + 20);
      gfx->print(lab[i]);
    }
  } else if (lan.state == LINK_READY) {
    char l[40];
    if (lan.peerName[0]) {
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(lan.peerName) * 6, 130);
      gfx->print(lan.peerName);
      drawMarks(lan.peerMarks, 118);   // the rival's marks, as they would see their own
    }
    snprintf(l, sizeof(l), T(S_LAN_VS), lan.theirsN);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(l) * 6, 150);
    gfx->print(l);

    // Remembered by the peer's MAC (recordRivalResult()), not by name -- a
    // rival who renames themselves between fights keeps their score.
    {
      const uint8_t *rivalMac = linkNowPeerMac();
      const RivalRecord *riv = rivalMac ? pet.findRival(rivalMac) : nullptr;
      uint16_t wins = riv ? riv->wins : 0, losses = riv ? riv->losses : 0;
      gfx->setTextSize(2);
      snprintf(l, sizeof(l), T(wins == 1 ? S_LAN_DEFEATED_1 : S_LAN_DEFEATED_N), wins);
      gfx->setTextColor(UI_BAR_OK);
      gfx->setCursor(CX - (int)strlen(l) * 6, 170);
      gfx->print(l);
      snprintf(l, sizeof(l), T(losses == 1 ? S_LAN_LOST_1 : S_LAN_LOST_N), losses);
      gfx->setTextColor(UI_BAR_BAD);
      gfx->setCursor(CX - (int)strlen(l) * 6, 190);
      gfx->print(l);
    }

    gfx->fillRoundRect(120, 220, 226, 56, 12, UI_BAR_OK);
    gfx->drawRoundRect(120, 220, 226, 56, 12, UI_INK);
    gfx->setTextColor(UI_BG_DAY);
    gfx->setCursor(CX - strlen(T(S_FIGHT)) * 6, 240);
    gfx->print(T(S_FIGHT));
  } else if (lan.state == LINK_DONE) {
    // Both squads are still in hand on both devices, so going again costs one
    // packet -- there is nothing to re-exchange.
    if (lan.peerName[0]) {
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(lan.peerName) * 6, 140);
      gfx->print(lan.peerName);
    }
    gfx->fillRoundRect(120, 220, 226, 56, 12, UI_BG_DAY);
    gfx->drawRoundRect(120, 220, 226, 56, 12, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - strlen(T(S_LAN_REMATCH)) * 6, 240);
    gfx->print(T(S_LAN_REMATCH));
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 392);
  gfx->print(T(S_BACK));
  gfx->flush();
}

// Hands our chosen squad to the link, then announces.
// Leaving deliberately: tell the peer so it reports at once instead of sitting
// out the timeout, then free the radio -- it costs real current.
void lanLeave() {
  if (lan.live()) lan.sendBye();
  linkNowEnd();
  lan.state = LINK_OFF;
}

static void lanOffer(bool host) {
  // The squad is built BEFORE the radio is touched. What we advertise has to be
  // exactly what the player just chose in the picker, and that does not depend
  // on whether the radio comes up -- doing it the other way round meant a
  // failed radio skipped the squad entirely and left nothing to inspect.
  lan.begin(host, pet.trainerName);
  lan.myMarks = (pet.rulesUsed ? LINK_MARK_RULES : 0) | (pet.cheatsUsed ? LINK_MARK_CHEATS : 0);
  settingsSuspended = true;   // what goes on the wire is built by the shared rules
  buildSquad(0, TRAINER_TEAM_MAX, squadMask);
  for (uint8_t i = 0; i < btlSquadN; i++) {
    LinkMon m;
    linkMonFrom(m, btlSquad[i]);
    lan.addMon(m);
    lanMineUid[i] = btlSquad[i].uid;   // this board's own; never on the wire
  }
  if (!linkNowBegin(&lan)) {          // no radio: say so rather than hanging
    lan.state = LINK_REFUSED;
    return;
  }
  // BOTH sides announce. Which of them ends up hosting is settled by id inside
  // the hello, so the buttons are only a preference -- two players who both tap
  // HOST still get a working fight instead of two authorities, and two who both
  // tap JOIN still get one instead of mutual silence.
  lan.start();
}

void lanTap(int16_t x, int16_t y) {
  if (lan.state == LINK_OFF || lan.state == LINK_REFUSED ||
      lan.state == LINK_LOST) {
    for (int i = 0; i < 2; i++) {
      int by = 120 + i * 70;
      if (x < 90 || x > 376 || y < by || y > by + 56) continue;
      sfxPlay(SFX_TAP);
      lanWantHost = (i == 0);
      lanOpen = false;
      pickTrainer = PICK_LAN;
      pickHard = false;
      pickRegion = gymRegion;   // no ladder in a LAN fight; kept in step anyway
      pickPage = 0;
      pickDefault(squadCap(PICK_LAN, false));
      pickOpen = true;
      return;
    }
  } else if (lan.state == LINK_READY) {
    if (x >= 120 && x <= 346 && y >= 220 && y <= 276) {
      sfxPlay(SFX_TAP);
      lanOpen = false;
      startLinkBattle();
      return;
    }
  } else if (lan.state == LINK_DONE) {
    if (x >= 120 && x <= 346 && y >= 220 && y <= 276) {
      sfxPlay(SFX_TAP);
      lan.sendRematch();      // both sides go back to READY and tap FIGHT
      return;
    }
  }
  if (y > 370) { lanLeave(); lanOpen = false; }   // back
}

// ---------- the PLAZA (v4.01) ----------
// The tile right of the gyms: the two LAN screens, and the Battle Hall and the
// post-game Battle Zone to come (docs/postgame-plan.md). LAN and trading open
// OVER it, so leaving either one comes back here.
void plazaBtnRect(uint8_t i, int *x, int *y, int *w, int *h) {
  *w = PLAZA_W;
  *h = PLAZA_H;
  *x = CX - PLAZA_W - PLAZA_GAP / 2 + (i % 2) * (PLAZA_W + PLAZA_GAP);
  *y = PLAZA_Y0 + (i / 2) * (PLAZA_H + PLAZA_GAP);
}

int plazaBtnAt(int16_t x, int16_t y) {
  for (uint8_t i = 0; i < PLAZA_COUNT; i++) {
    int bx, by, bw, bh;
    plazaBtnRect(i, &bx, &by, &bw, &bh);
    if (x >= bx && x <= bx + bw && y >= by && y <= by + bh) return i;
  }
  return -1;
}

bool lanBtnHit(int16_t x, int16_t y) { return plazaBtnAt(x, y) == PLAZA_LAN; }
bool plazaTradeHit(int16_t x, int16_t y) { return plazaBtnAt(x, y) == PLAZA_TRADE; }

// The Battle Zone's gate (postgame-plan § 1): every region's champion beaten,
// on either difficulty. THE answer the PLAZA asks today and the zone will ask.
bool zoneUnlocked() {
  for (uint8_t r = 0; r < GYM_REGIONS; r++)
    if (!pet.hasBadge(r, TRAINER_COUNT - 1, false) && !pet.hasBadge(r, TRAINER_COUNT - 1, true)) return false;
  return true;
}

// A label centred in a cell: one line at size 2 if it fits, else split at the
// space nearest the middle.
static void plazaLabel(const char *s, int x, int y, int w, int cy) {
  int n = (int)strlen(s);
  gfx->setTextSize(2);
  if (n * 12 <= w - 12) {
    gfx->setCursor(x + (w - n * 12) / 2, cy - 8);
    gfx->print(s);
    return;
  }
  int cut = -1;
  for (int i = 0; i < n; i++)
    if (s[i] == ' ' && (cut < 0 || abs(i - n / 2) < abs(cut - n / 2))) cut = i;
  if (cut < 0) {   // one long word: the small size
    gfx->setTextSize(1);
    gfx->setCursor(x + (w - n * 6) / 2, cy - 4);
    gfx->print(s);
    return;
  }
  char a[24], b[24];
  snprintf(a, sizeof(a), "%.*s", cut, s);
  snprintf(b, sizeof(b), "%s", s + cut + 1);
  gfx->setCursor(x + (w - (int)strlen(a) * 12) / 2, cy - 18);
  gfx->print(a);
  gfx->setCursor(x + (w - (int)strlen(b) * 12) / 2, cy + 2);
  gfx->print(b);
}

void renderPlaza() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_PLAZA)) * 9, 62);
  gfx->print(T(S_PLAZA));
  static const StrId NAME[PLAZA_COUNT] = { S_PLZ_LAN_BATTLE, S_PLZ_LAN_TRADE, S_PLZ_HALL, S_PLZ_ZONE };
  for (uint8_t i = 0; i < PLAZA_COUNT; i++) {
    int x, y, w, h;
    plazaBtnRect(i, &x, &y, &w, &h);
    bool live = (i == PLAZA_LAN || i == PLAZA_TRADE || i == PLAZA_HALL || (i == PLAZA_ZONE && zoneUnlocked()));
    gfx->fillRoundRect(x, y, w, h, 12, UI_BG_DAY);   // every cell alike (v4.11: TRADE was yellow)
    gfx->drawRoundRect(x, y, w, h, 12, live ? UI_INK : UI_TRACK);
    gfx->setTextColor(live ? UI_INK : UI_TRACK);
    plazaLabel(T(NAME[i]), x, y, w, live ? y + h / 2 : y + h / 2 - 8);
    if (!live) {   // what it waits for, small, under its name
      const char *why = i == PLAZA_ZONE ? T(S_PLZ_NEEDS_CHAMPS) : T(S_PLZ_SOON);
      gfx->setTextSize(1);
      gfx->setCursor(x + (w - (int)strlen(why) * 6) / 2, y + h - 18);
      gfx->print(why);
    }
  }
  uiChrome();
  gfx->flush();
}

void plazaTap(int16_t x, int16_t y) {
  int b = plazaBtnAt(x, y);
  if (b == PLAZA_LAN) {
    sfxPlay(SFX_TAP);
    lan.state = LINK_OFF;
    lanOpen = true;          // over the PLAZA, which stays open beneath it
    return;
  }
  if (b == PLAZA_TRADE) {
    sfxPlay(SFX_TAP);
    tradeOpenScreen();
    return;
  }
  if (b == PLAZA_ZONE && zoneUnlocked()) {
    sfxPlay(SFX_TAP);
    zoneOpen = true;       // over the PLAZA
    zoneMode = ZM_HOME;
    return;
  }
  if (b == PLAZA_HALL) {
    sfxPlay(SFX_TAP);
    bhallOpen = true;      // over the PLAZA
    bhallQuitArmed = false;
    return;
  }
  if (b >= 0) sfxPlay(SFX_DENY);   // the Zone is locked
}

// ---------- the Battle Zone (v4.03) ----------
// The post-game (docs/postgame-plan.md). Step 2 of its build is this shell: the
// gate and the code, the landing page, BP, the prize counter, the records, and
// the zone FIGHT with its own PP ledger. The formats (the gauntlet, the
// tournament) arrive in steps 4-5 and drive the run API below.

// THE way in: every champion beaten (zoneUnlocked()), or the code this visit.
bool zoneAccessible() { return zoneUnlocked() || zoneViaCode; }

// Starts a run: the fee paid, the team copied as it is now, every move at full
// PP (PP Ups counted). Nothing is written to the creatures or the PP book.
// Refused without access, with a run already on, with no team, or short of the
// fee (nothing is charged then).
bool zoneRunBegin(uint8_t kind, uint16_t mask) {
  if (kind >= ZONE_KINDS || !zoneAccessible() || zoneRun.active) return false;
  if (pet.isEgg() || pet.ceremony != CER_NONE) return false;
  buildSquad(0, TRAINER_TEAM_MAX, mask);        // no level cap: the player brings what they raised
  if (!btlSquadN) return false;
  if (!pet.spendWallet(ZONE_FEE[kind])) return false;
  zoneRun.active = true;
  zoneRun.kind = kind;
  zoneRun.n = btlSquadN;
  zoneRun.wins = 0;
  for (uint8_t i = 0; i < btlSquadN; i++) {
    zoneRun.team[i] = btlSquad[i];
    battleFullPp(zoneRun.team[i]);
    memcpy(zoneRun.pp[i], zoneRun.team[i].pp, sizeof(zoneRun.pp[i]));
  }
  return true;
}

// The end of a run, won or lost: the records it set, and nothing else to undo
// -- the creatures and the PP book were never touched.
void zoneRunEnd() {
  if (!zoneRun.active) return;
  if (zoneRun.kind == ZONE_GAUNTLET && zoneRun.wins > pet.zoneBestStreak) pet.zoneBestStreak = zoneRun.wins;
  zoneRun.active = false;
  pet.saveNow();
}

// A zone opponent's creature: the leader's builder, with the format's IVs and
// training rather than a ladder seat's.
static void zoneFoeMon(Combatant &c, int16_t dex, uint8_t lvl, uint8_t iv, uint8_t tr) {
  Pet foe;
  foe.dbgHatchAs(dex, false);
  if (iv > 31) iv = 31;
  foe.ivAtk = foe.ivDef = foe.ivSpe = foe.ivHp = iv;
  if (tr > Pet::trMaxFor(iv)) tr = Pet::trMaxFor(iv);
  foe.trAtk = foe.trDef = foe.trSpe = tr;
  foe.ageMinutes = (uint32_t)(lvl ? lvl - 1 : 0) * MINUTES_PER_LEVEL;
  foe.relearnFromLevel();
  combatantFromPet(c, foe);
}

// One fight of the run: the run's team at full HP with the PP it has left,
// against `f`. SET style, the smart AI, no bag, the Battle Frontier.
bool zoneStartFight(const ZoneFoe &f) {
  if (!zoneRun.active || !f.count || f.count > TRAINER_TEAM_MAX) return false;
  zoneFoe = f;
  btlSquadN = zoneRun.n;
  btlSquadAt = 0;
  btlPetIn = false;      // no training reward from the zone
  for (uint8_t i = 0; i < btlSquadN; i++) {
    btlSquad[i] = zoneRun.team[i];             // fresh: full HP, no ailment, no stages
    memcpy(btlSquad[i].pp, zoneRun.pp[i], sizeof(zoneRun.pp[i]));
  }
  btlYou = btlSquad[0];
  btlFoeSquadN = 0;
  for (uint8_t k = 0; k < f.count; k++) zoneFoeMon(btlFoeSquad[btlFoeSquadN++], f.dex[k], f.level[k], f.iv, f.tr);
  btlFoeAt = 0;
  btlFoeSent = 1;
  btlFoe = btlFoeSquad[0];
  btlFoeCoolAt = 0xFF;      // the lead's stay starts on the first turn
  btlTrainer = -1;
  btlHard = f.smart != 0;   // the format decides (the gauntlet's later rounds)
  btlWild = false;
  btlSafari = false;
  btlLink = false;
  btlZone = true;
  btlHall = false;
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlWinUntil = 0;
  btlWinPending = false;
  btlLost = false;
  btlSwapDue = 0;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHideReset(0); btlHideReset(1);
  btlRunAsk = false;
  btlMasterAsk = false;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(btlMusic(false));
  btlLungeUntil[0] = btlLungeUntil[1] = 0;
  btlHitUntil[0] = btlHitUntil[1] = 0;
  btlFixScene();
  zoneOpen = false;
  battleOpen = true;
  return true;
}

// A zone fight is over (its last line read, or run from): the PP it used goes
// into the run's ledger, a win pays BP, a loss ends the run. Back to the zone.
void zoneAfterFight(bool won) {
  if (zoneRun.active) {
    btlSquad[btlSquadAt] = battleStored(btlYou);
    for (uint8_t i = 0; i < zoneRun.n && i < btlSquadN; i++)
      memcpy(zoneRun.pp[i], btlSquad[i].pp, sizeof(zoneRun.pp[i]));
    uint8_t kind = zoneRun.kind;
    if (won) {
      uint8_t bp = kind == ZONE_GAUNTLET ? gauntWinBp() : ZONE_BP_WIN[kind];
      zoneRun.wins++;
      pet.addBp(bp);
      pet.saveNow();
    }
    if (kind == ZONE_GAUNTLET) gauntAfterFight(won);
    if (kind == ZONE_TOURNAMENT) tourAfterFight(won);
    if (!won) zoneRunEnd();
    zoneMode = kind == ZONE_GAUNTLET ? ZM_GAUNT : ZM_TOUR;
  } else {
    zoneMode = ZM_HOME;
  }
  zoneOpen = true;
}

// --- the tournament (v4.06, postgame-plan § 2) ---
// Sixteen contestants, single elimination, saved between rounds in its own
// NVS key like the gauntlet. The team is held by creature ID and rebuilt
// before every match. Each match caps the player's levels at the opponent's
// best (the hard ladder's rule), so a raised team still has to fight; the
// other matches of the round are fought in the background by the real engine.

static void tourSave() {
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putBytes("tour", &tour, sizeof(tour));
  p.end();
}

// The run is over: how it ended (the page says so), and the record.
static void tourEnd(uint8_t result) {
  if (result == TOUR_RES_CHAMPION) {
    if (pet.zoneTourWins < 0xFFFF) pet.zoneTourWins++;
    pet.addBp(ZONE_TOUR_CHAMP_BP);   // v4.09: the title pays on top of the final's win
  }
  tour.result = result;
  tour.resultRound = tour.round;
  tour.active = 0;
  tour.fighting = 0;
  zoneRun.active = false;
  tourSave();
  pet.saveNow();
}

void tourLoad() {
  Preferences p;
  TourSave t;
  if (p.begin("tamapoke", true)) {
    if (p.getBytesLength("tour") == sizeof(t)) p.getBytes("tour", &t, sizeof(t));
    p.end();
  }
  if (t.magic != TOUR_SAVE_MAGIC) t = TourSave();
  tour = t;
  if (tour.active && tour.fighting) tourEnd(TOUR_RES_OUT);   // the power went mid-battle: the loss
}

// A run member by ID, its level capped at `cap` (0: none), as it is now.
static bool tourMember(const CreatureUid &u, uint8_t cap, Combatant &out) {
  if (!u.valid()) return false;
  if (!pet.isEgg() && pet.uid == u) {
    Pet tmp = pet;
    if (cap && tmp.level() > cap) tmp.ageMinutes = (uint32_t)(cap - 1) * MINUTES_PER_LEVEL;
    combatantFromPet(out, tmp);
  } else {
    int at = -1;
    for (int i = 0; i < PARTY_SLOTS; i++) if (!party.slots[i].empty() && party.slots[i].uid == u) at = i;
    if (at < 0) return false;
    PartyMon m = party.slots[at];
    if (cap && m.level > cap) m.level = cap;
    combatantFromParty(out, m);
  }
  out.ppOn = !cheatOn(CT_UNLIMITED_PP);
  return true;
}

// A contestant's team as Combatants, its PP as it has used it.
static uint8_t tourTeam(uint8_t at, uint8_t round, Combatant *team, ZoneFoe *as) {
  ZoneFoe f;
  if (!tourFoe(tour.bracket[at], round, tour.seed, AVATAR_COUNT, f)) return 0;
  if (!(tour.bracket[at] & TOUR_GEN) && f.name[0] == 0) return 0;
  if (tour.bracket[at] & TOUR_GEN) snprintf(f.name, sizeof(f.name), "%s", AVATARS[f.avatar % AVATAR_COUNT].name);
  for (uint8_t k = 0; k < f.count; k++) {
    zoneFoeMon(team[k], f.dex[k], f.level[k], f.iv, f.tr);
    battleFullPp(team[k]);
    for (uint8_t m = 0; m < MOVE_SLOTS; m++)
      team[k].pp[m] = tour.oppUsed[at][k][m] >= team[k].pp[m] ? 0 : (uint8_t)(team[k].pp[m] - tour.oppUsed[at][k][m]);
  }
  if (as) *as = f;
  return f.count;
}

static void tourKeepPp(uint8_t at, const Combatant *team, uint8_t n) {
  for (uint8_t k = 0; k < n && k < 6; k++) {
    Combatant full = battleStored(team[k]);
    Combatant mx = full;
    battleFullPp(mx);
    for (uint8_t m = 0; m < MOVE_SLOTS; m++)
      tour.oppUsed[at][k][m] = mx.pp[m] > full.pp[m] ? (uint8_t)(mx.pp[m] - full.pp[m]) : 0;
  }
}

// Every other match of this round, AI against AI, by the real engine.
static void tourPlayRound() {
  uint8_t idx[TOUR_SIZE], n = 0;
  for (uint8_t i = 0; i < TOUR_SIZE; i++) if (tour.alive & (1u << i)) idx[n++] = i;
  for (uint8_t p = 0; p + 1 < n; p += 2) {
    uint8_t a = idx[p], b = idx[p + 1];
    if (tour.bracket[a] == TOUR_PLAYER || tour.bracket[b] == TOUR_PLAYER) continue;
    static Combatant ta[TRAINER_TEAM_MAX], tb[TRAINER_TEAM_MAX];
    uint8_t na = tourTeam(a, tour.round, ta, nullptr), nb = tourTeam(b, tour.round, tb, nullptr);
    uint8_t loser;
    if (!na || !nb) loser = na ? b : a;
    else {
      bool sw = tourSwitches(tour.round);
      loser = battleSimulate(ta, na, tb, nb, true, sw, sw) == 0 ? b : a;
      if (loser == b) tourKeepPp(a, ta, na); else tourKeepPp(b, tb, nb);
    }
    tour.alive &= (uint16_t)~(1u << loser);
  }
}

// Enters: any team of one to six (the fee through zoneRunBegin()), and the draw.
bool tourBegin(uint16_t mask) {
  if (tour.active || zoneRun.active) return false;
  if (!zoneRunBegin(ZONE_TOURNAMENT, mask)) return false;
  tour = TourSave();
  tour.active = 1;
  tour.seed = (uint32_t)random(1, 0x7FFFFFFF);
  tourDraw(tour.seed, tour.bracket);
  tour.alive = 0xFFFF;
  tour.n = zoneRun.n;
  for (uint8_t i = 0; i < zoneRun.n && i < 6; i++) {
    tour.uid[i] = zoneRun.team[i].uid;
    memcpy(tour.pp[i], zoneRun.pp[i], sizeof(tour.pp[i]));
  }
  tourQuitArmed = false;
  tourSave();
  return true;
}

// The player's next match: the team rebuilt at the opponent's best level,
// the PP the run has left; `fighting` saved before the battle opens.
bool tourNextFight() {
  if (!tour.active) return false;
  int8_t opp = tourPlayerOpponent(tour);
  if (opp < 0) { tourEnd(TOUR_RES_OUT); return false; }
  static Combatant foeTeam[TRAINER_TEAM_MAX];
  ZoneFoe f;
  uint8_t nf = tourTeam((uint8_t)opp, tour.round, foeTeam, &f);
  if (!nf) { tourEnd(TOUR_RES_OUT); return false; }
  if (f.count > tour.n) f.count = tour.n;   // v4.10: they bring as many as you
  if (nf > f.count) nf = f.count;
  uint8_t cap = 1;
  for (uint8_t k = 0; k < f.count; k++) if (f.level[k] > cap) cap = f.level[k];
  zoneRun.n = 0;
  for (uint8_t i = 0; i < tour.n; i++) {
    Combatant c;
    if (!tourMember(tour.uid[i], cap, c)) { tourEnd(TOUR_RES_BROKEN); return false; }
    battleFullPp(c);
    for (int k = 0; k < MOVE_SLOTS; k++) if (tour.pp[i][k] < c.pp[k]) c.pp[k] = tour.pp[i][k];
    zoneRun.team[zoneRun.n] = c;
    memcpy(zoneRun.pp[zoneRun.n], c.pp, sizeof(c.pp));
    zoneRun.n++;
  }
  zoneRun.active = true;
  zoneRun.kind = ZONE_TOURNAMENT;
  tour.fighting = 1;
  tourSave();
  if (!zoneStartFight(f)) return false;
  for (uint8_t k = 0; k < btlFoeSquadN && k < nf; k++) memcpy(btlFoeSquad[k].pp, foeTeam[k].pp, sizeof(foeTeam[k].pp));
  btlFoe = btlFoeSquad[0];
  return true;
}

static void tourAfterFight(bool won) {
  if (!tour.active) return;
  tour.fighting = 0;
  if (!won) { tourEnd(TOUR_RES_OUT); return; }
  for (uint8_t i = 0; i < zoneRun.n && i < 6; i++) memcpy(tour.pp[i], zoneRun.pp[i], sizeof(tour.pp[i]));
  int8_t opp = tourPlayerOpponent(tour);
  tourPlayRound();                         // pairs the round as it stood, so before...
  if (opp > 0) tour.alive &= (uint16_t)~(1u << opp);   // ...the player's opponent goes
  if (tour.round + 1 >= TOUR_ROUNDS) { tourEnd(TOUR_RES_CHAMPION); return; }
  tour.round++;
  tourQuitArmed = false;
  tourSave();
}

void tourQuit() {
  if (!tour.active) return;
  tourEnd(TOUR_RES_OUT);
}

static void tourOpenPicker() {
  pickTrainer = PICK_ZONE;
  pickZoneKind = ZONE_TOURNAMENT;
  pickHard = false;
  pickPage = 0;
  pickDefault(TRAINER_TEAM_MAX);
  pickOpen = true;
}

// --- the gauntlet (v4.04, postgame-plan § 3) ---
// One run at a time, saved between battles in its own NVS key; the team is
// held by creature ID and rebuilt from the creatures as they are before every
// fight (capped at the rules' level, with the PP the run has left).

static void gauntSave() {
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putBytes("gnt", &gaunt, sizeof(gaunt));
  p.end();
}

// The day's best daily streak, the record the gauntlet page shows.
static void gauntNoteBest() {
  if (!gaunt.daily) return;
  if (gaunt.bestDay != gaunt.startDay) { gaunt.bestDay = gaunt.startDay; gaunt.bestToday = 0; }
  if (gaunt.wins > gaunt.bestToday) gaunt.bestToday = gaunt.wins;
}

// The run is over (lost, quit, a reboot mid-battle, a team that broke the
// rules): its streak goes into the records, and the save keeps only the day's.
static void gauntEnd() {
  if (gaunt.active && gaunt.wins > pet.zoneBestStreak) pet.zoneBestStreak = gaunt.wins;
  gauntNoteBest();
  gaunt.active = 0;
  gaunt.fighting = 0;
  zoneRun.active = false;
  gauntSave();
  pet.saveNow();
}

void gauntLoad() {
  Preferences p;
  GauntletSave g;
  if (p.begin("tamapoke", true)) {
    size_t n = p.getBytesLength("gnt");
    if (n == sizeof(g)) p.getBytes("gnt", &g, sizeof(g));
    p.end();
  }
  if (g.magic != GAUNT_SAVE_MAGIC) g = GauntletSave();
  gaunt = g;
  if (gaunt.active && gaunt.fighting) gauntEnd();   // the power went mid-battle: the loss
}

// Can candidate n (0 the live pet, 1.. the party) enter under the pending rules?
bool gauntPickEligible(uint8_t n) {
  if (!pickExists(n)) return false;
  int16_t dex = n == 0 ? pet.speciesId : party.slots[n - 1].dex;
  uint8_t lvl = n == 0 ? pet.level() : party.slots[n - 1].level;
  return gauntletSpeciesFits(gauntPending, dex) && gauntletLevelFits(gauntPending, lvl);
}

// A team member by ID, as it is now: the live pet or a party member. False if
// it is no longer held there.
static bool gauntMember(const CreatureUid &u, Combatant &out) {
  if (!u.valid()) return false;
  if (!pet.isEgg() && pet.uid == u) {
    combatantFromPet(out, pet);
  } else {
    int at = -1;
    for (int i = 0; i < PARTY_SLOTS; i++) if (!party.slots[i].empty() && party.slots[i].uid == u) at = i;
    if (at < 0) return false;
    combatantFromParty(out, party.slots[at]);
  }
  out.ppOn = !cheatOn(CT_UNLIMITED_PP);
  return true;
}

// The run's team, rebuilt into zoneRun before a fight. False -- and the run
// ends -- if a member is gone or no longer fits the rules (it evolved past its
// tier, or the live pet aged past the level cap).
static bool gauntRebuild() {
  zoneRun.n = 0;
  for (uint8_t i = 0; i < gaunt.n && i < TRAINER_TEAM_MAX; i++) {
    Combatant c;
    if (!gauntMember(gaunt.uid[i], c) || !gauntletSpeciesFits(gaunt.rules, c.dex) ||
        !gauntletLevelFits(gaunt.rules, c.level)) return false;
    battleFullPp(c);
    for (int k = 0; k < MOVE_SLOTS; k++) if (gaunt.pp[i][k] < c.pp[k]) c.pp[k] = gaunt.pp[i][k];
    zoneRun.team[zoneRun.n] = c;
    memcpy(zoneRun.pp[zoneRun.n], c.pp, sizeof(c.pp));
    zoneRun.n++;
  }
  zoneRun.active = zoneRun.n > 0;
  zoneRun.kind = ZONE_GAUNTLET;
  zoneRun.wins = gaunt.wins;
  return zoneRun.active;
}

// Enters a run: the rules' exact team size, every member fitting them, the
// fee paid (zoneRunBegin()). A daily run takes the day it started.
bool gauntletBegin(const GauntletRules &r, bool daily, uint16_t mask) {
  if (gaunt.active || zoneRun.active) return false;
  buildSquad(0, TRAINER_TEAM_MAX, mask);
  if (btlSquadN != r.size) return false;
  for (uint8_t i = 0; i < btlSquadN; i++)
    if (!gauntletSpeciesFits(r, btlSquad[i].dex) || !gauntletLevelFits(r, btlSquad[i].level)) return false;
  if (!zoneRunBegin(ZONE_GAUNTLET, mask)) return false;
  int32_t keepClaim = gaunt.claimDay, keepBestDay = gaunt.bestDay;
  uint16_t keepBest = gaunt.bestToday;
  gaunt = GauntletSave();
  gaunt.claimDay = keepClaim; gaunt.bestDay = keepBestDay; gaunt.bestToday = keepBest;
  gaunt.active = 1;
  gaunt.rules = r;
  gaunt.daily = daily ? 1 : 0;
  gaunt.startDay = pet.today();
  gaunt.seed = (uint32_t)random(1, 0x7FFFFFFF);
  gaunt.n = zoneRun.n;
  for (uint8_t i = 0; i < zoneRun.n; i++) {
    gaunt.uid[i] = zoneRun.team[i].uid;
    memcpy(gaunt.pp[i], zoneRun.pp[i], sizeof(gaunt.pp[i]));
  }
  gauntBroken = false;
  gauntSave();
  return true;
}

// The next challenger. The team is rebuilt first; a broken team ends the run.
// `fighting` is saved before the battle opens, so a reboot inside it is the loss.
bool gauntletNextFight() {
  if (!gaunt.active) return false;
  if (!gauntRebuild()) { gauntEnd(); gauntBroken = true; return false; }
  uint8_t lvl = 1;
  for (uint8_t i = 0; i < zoneRun.n; i++) if (zoneRun.team[i].level > lvl) lvl = zoneRun.team[i].level;
  ZoneFoe f;
  if (!gauntletChallenger(gaunt.rules, gaunt.wins, gaunt.seed, lvl, AVATAR_COUNT, f)) { gauntEnd(); return false; }
  snprintf(f.name, sizeof(f.name), "%s", AVATARS[f.avatar % AVATAR_COUNT].name);
  gaunt.fighting = 1;
  gauntSave();
  return zoneStartFight(f);
}

// BP for the win about to be counted. The day's first daily run to beat a
// challenger claims its 2x, for the whole run (plan § 3).
static uint8_t gauntWinBp() {
  if (gaunt.active && gaunt.daily && !gaunt.doubled && gaunt.claimDay != gaunt.startDay) {
    gaunt.doubled = 1;
    gaunt.claimDay = gaunt.startDay;
  }
  return gauntletBp(zoneRun.wins, gaunt.active && gaunt.doubled);
}

static void gauntAfterFight(bool won) {
  if (!gaunt.active) return;
  gaunt.fighting = 0;
  if (!won) { gauntEnd(); return; }
  gaunt.wins = zoneRun.wins;
  for (uint8_t i = 0; i < zoneRun.n && i < 6; i++) memcpy(gaunt.pp[i], zoneRun.pp[i], sizeof(gaunt.pp[i]));
  gauntNoteBest();
  gauntSave();
}

void gauntletQuit() {
  if (!gaunt.active) return;
  gauntEnd();
}

// "FIRE  LV 50  FINAL  3 ON 3"
static void gauntRulesText(const GauntletRules &r, char *out, size_t cap) {
  char cp[16], sz[16];
  if (r.levelCap) snprintf(cp, sizeof(cp), T(S_GT_CAP_FMT), r.levelCap);
  else snprintf(cp, sizeof(cp), "%s", T(S_GT_NOCAP));
  snprintf(sz, sizeof(sz), T(S_GT_SIZE_FMT), r.size, r.size);
  snprintf(out, cap, "%s/%s/%s/%s",   // v4.09: tight, so the line fits at text size 2
           r.type == GAUNTLET_TYPE_ANY ? T(S_GT_ANYTYPE) : typeName(r.type), cp,
           T((StrId)(S_GT_TIER0 + (r.tier < GT_COUNT ? r.tier : 0))), sz);
}

// Opens the team picker for a run under `r`.
static void gauntOpenPicker(const GauntletRules &r, bool daily) {
  gauntPending = r;
  gauntPendingDaily = daily;
  pickTrainer = PICK_ZONE;
  pickZoneKind = ZONE_GAUNTLET;
  pickHard = false;
  pickPage = 0;
  pickDefault(r.size);
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++)          // the remembered team, less who cannot enter
    if ((squadMask & (1 << n)) && !gauntPickEligible(n)) pickToggle(n);
  pickOpen = true;
}

// --- the screens ---
#define ZONE_ROWS 3
// v4.09: the rows moved up and lost 8 px each so the band under them is a
// BACK button (owner, from a board: the screens had no way back but a swipe).
#define ZONE_ROW_Y0 140
#define ZONE_ROW_H 72
#define ZONE_ROW_GAP 6
#define ZONE_BACK_Y 378
static_assert(ZONE_ROW_Y0 + ZONE_ROWS * ZONE_ROW_H + (ZONE_ROWS - 1) * ZONE_ROW_GAP + ZONE_ROW_GAP / 2 < ZONE_BACK_Y - 4,
              "the last row's tap area must end above the BACK zone");
void zoneRowRect(uint8_t i, int *x, int *y, int *w, int *h) {
  *y = ZONE_ROW_Y0 + i * (ZONE_ROW_H + ZONE_ROW_GAP);
  *h = ZONE_ROW_H;
  int half = uiSafeHalfWidthFor(*y, *y + *h) - 18;
  if (half > 180) half = 180;   // v4.09: 150 kept a run's rules line at text size 1
  *x = CX - half;
  *w = 2 * half;
}
int zoneRowAt(int16_t x, int16_t y) {
  for (uint8_t i = 0; i < ZONE_ROWS; i++) {
    int rx, ry, rw, rh;
    zoneRowRect(i, &rx, &ry, &rw, &rh);
    if (x >= rx && x <= rx + rw && y >= ry - ZONE_ROW_GAP / 2 && y <= ry + rh + ZONE_ROW_GAP / 2) return i;
  }
  return -1;
}
uint8_t zonePrizePages() {
  uint8_t n = zonePrizeCount(pet, pet.today());
  return (uint8_t)(n ? (n + ZONE_ROWS - 1) / ZONE_ROWS : 1);
}
// A prize row's name: the item's, or "TM <move>" (v4.08).
static void zonePrizeName(const ZonePrizeRow &z, char *buf, size_t n) {
  if (z.kind == ZPR_TM) snprintf(buf, n, "TM %s", moveName(z.what));
  else snprintf(buf, n, "%s", itemEntry((ItemKey)z.what).name);
}

// One prize for BP. Refused short of BP, with the stack full, or for a TM
// already owned (nothing spent).
bool zoneBuyPrize(uint8_t i) {
  ZonePrizeRow z;
  if (!zonePrizeAt(pet, pet.today(), i, &z) || pet.bp < z.bp) return false;
  if (z.kind == ZPR_TM) {
    if (pet.hasTm(z.what) || !pet.spendBp(z.bp)) return false;
    pet.giveTm(z.what);
  } else {
    if (bag.count((ItemKey)z.what) >= BAG_STACK_MAX || !pet.spendBp(z.bp)) return false;
    bag.add((ItemKey)z.what);
  }
  pet.saveNow();
  return true;
}

static void zoneHeader(const char *title) {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(title) * 6, 48);
  gfx->print(title);
  char b[24];
  snprintf(b, sizeof(b), T(S_ZONE_BP_FMT), (unsigned)pet.bp);
  gfx->setTextColor(UI_BAR_WARN);
  gfx->setCursor(CX - (int)strlen(b) * 6, 78);
  gfx->print(b);
}

// A status line under the zone header (v4.09): text size 2 when it fits the
// panel at that height, else 1 -- the owner found the size-1 lines hard to read.
void zoneLine(int y, const char *t, uint16_t color) {
  int half = uiSafeHalfWidthFor(y, y + 16) - 16;
  bool big = (int)strlen(t) * 12 <= 2 * half;
  gfx->setTextSize(big ? 2 : 1);
  gfx->setTextColor(color);
  gfx->setCursor(CX - (int)strlen(t) * (big ? 6 : 3), big ? y : y + 4);
  gfx->print(t);
}
#define ZONE_LINE1_Y 100
#define ZONE_LINE2_Y 120

// The custom rules: four cells in two rows (TYPE LEVEL / FORMS TEAM), then START.
#define GT_RULE_CELLS 5
void gauntRuleRect(uint8_t i, int *x, int *y, int *w, int *h) {
  if (i >= 4) {                       // START
    *y = 300; *h = 66;
    int half = uiSafeHalfWidthFor(*y, *y + *h) - 24;
    if (half > 140) half = 140;
    *x = CX - half; *w = 2 * half;
    return;
  }
  *y = 100 + (i / 2) * (UI_TAP_FINGER + 6);
  *h = UI_TAP_FINGER;
  int half = uiSafeHalfWidthFor(*y, *y + *h) - 18;
  if (half > 180) half = 180;
  *w = half - 4;
  *x = (i % 2) ? CX + 4 : CX - half;
}
int gauntRuleAt(int16_t x, int16_t y) {
  for (uint8_t i = 0; i < GT_RULE_CELLS; i++) {
    int rx, ry, rw, rh;
    gauntRuleRect(i, &rx, &ry, &rw, &rh);
    if (x >= rx && x <= rx + rw && y >= ry && y <= ry + rh) return i;
  }
  return -1;
}
static void gauntRuleValue(uint8_t i, char *out, size_t cap) {
  const GauntletRules &r = gauntCustom;
  switch (i) {
    case 0: snprintf(out, cap, "%s", r.type == GAUNTLET_TYPE_ANY ? T(S_GT_ANYTYPE) : typeName(r.type)); break;
    case 1: if (r.levelCap) snprintf(out, cap, T(S_GT_CAP_FMT), r.levelCap); else snprintf(out, cap, "%s", T(S_GT_NOCAP)); break;
    case 2: snprintf(out, cap, "%s", T((StrId)(S_GT_TIER0 + (r.tier < GT_COUNT ? r.tier : 0)))); break;
    case 3: snprintf(out, cap, T(S_GT_SIZE_FMT), r.size, r.size); break;
    default: snprintf(out, cap, "%s", T(S_GT_START)); break;
  }
}
// One tap moves a rule to its next value, wrapping.
void gauntRuleCycle(uint8_t i) {
  GauntletRules &r = gauntCustom;
  switch (i) {
    case 0: r.type = r.type == GAUNTLET_TYPE_ANY ? 0 : (r.type + 1 >= TYPE_COUNT ? GAUNTLET_TYPE_ANY : r.type + 1); break;
    case 1: { uint8_t k = 0;
              while (k < GAUNTLET_CAP_COUNT && GAUNTLET_CAPS[k] != r.levelCap) k++;
              r.levelCap = GAUNTLET_CAPS[(k + 1) % GAUNTLET_CAP_COUNT]; } break;
    case 2: r.tier = (uint8_t)((r.tier + 1) % GT_COUNT); break;
    case 3: r.size = (uint8_t)(r.size % TRAINER_TEAM_MAX + 1); break;
  }
}

static void zoneRow(uint8_t r, const char *big, const char *small, bool live) {
  int x, y, w, h;
  zoneRowRect(r, &x, &y, &w, &h);
  gfx->fillRoundRect(x, y, w, h, 12, UI_BG_DAY);
  gfx->drawRoundRect(x, y, w, h, 12, live ? UI_INK : UI_TRACK);
  gfx->setTextColor(live ? UI_INK : UI_TRACK);
  gfx->setTextSize(strlen(big) * 12 <= (size_t)w - 20 ? 2 : 1);
  gfx->setCursor(CX - (int)strlen(big) * (strlen(big) * 12 <= (size_t)w - 20 ? 6 : 3), small ? y + 12 : y + h / 2 - 8);
  gfx->print(big);
  if (small) {   // v4.09: size 2 when it fits the row
    bool sbig = strlen(small) * 12 <= (size_t)w - 20;
    gfx->setTextSize(sbig ? 2 : 1);
    gfx->setTextColor(live ? UI_INK_SOFT : UI_TRACK);
    gfx->setCursor(CX - (int)strlen(small) * (sbig ? 6 : 3), y + h - (sbig ? 26 : 20));
    gfx->print(small);
  }
}

static void renderGauntlet() {
  zoneHeader(T(S_ZONE_GAUNT));
  char l[48], rt[64];
  if (gauntBroken) {
    zoneLine(ZONE_LINE1_Y, T(S_GT_BROKEN), UI_BAR_BAD);
  } else {
    int32_t today = pet.today();
    snprintf(l, sizeof(l), T(S_GT_TODAY_FMT), (unsigned)(gaunt.bestDay == today ? gaunt.bestToday : 0));
    zoneLine(ZONE_LINE1_Y, l, UI_INK_SOFT);
  }
  snprintf(l, sizeof(l), T(S_GT_FEE_FMT), (unsigned long)ZONE_FEE[ZONE_GAUNTLET]);
  zoneLine(ZONE_LINE2_Y, l, UI_INK_SOFT);
  if (gaunt.active) {
    gauntRulesText(gaunt.rules, rt, sizeof(rt));
    snprintf(l, sizeof(l), T(S_GT_CONTINUE_FMT), (unsigned)(gaunt.wins + 1));
    zoneRow(0, l, rt, true);
    zoneRow(1, gaunt.daily ? T(S_GT_DAILY) : T(S_GT_CUSTOM), gaunt.doubled ? T(S_GT_DOUBLE) : nullptr, false);
    zoneRow(2, gauntQuitArmed ? T(S_LEAGUE_SURE) : T(S_GT_QUIT), nullptr, true);
  } else {
    GauntletRules d = gauntletDaily(pet.today());
    gauntRulesText(d, rt, sizeof(rt));
    bool dbl = gaunt.claimDay != pet.today();
    snprintf(l, sizeof(l), "%s%s%s", T(S_GT_DAILY), dbl ? "  " : "", dbl ? T(S_GT_DOUBLE) : "");
    zoneRow(0, l, rt, true);
    zoneRow(1, T(S_GT_CUSTOM), nullptr, true);
  }
  drawBackPill(BACK_ZONE);
  uiChrome();
  gfx->flush();
}

static void renderGauntRules() {
  zoneHeader(T(S_GT_RULES));
  static const StrId LBL[4] = { S_GT_L_TYPE, S_GT_L_CAP, S_GT_L_TIER, S_GT_L_TEAM };
  for (uint8_t i = 0; i < GT_RULE_CELLS; i++) {
    int x, y, w, h;
    gauntRuleRect(i, &x, &y, &w, &h);
    bool start = i == 4;
    gfx->fillRoundRect(x, y, w, h, 12, start ? UI_BAR_OK : UI_BG_DAY);
    gfx->drawRoundRect(x, y, w, h, 12, UI_INK);
    char v[24];
    gauntRuleValue(i, v, sizeof(v));
    gfx->setTextColor(start ? UI_WHITE : UI_INK);
    bool big = strlen(v) * 12 <= (size_t)w - 12;
    gfx->setTextSize(big ? 2 : 1);
    gfx->setCursor(x + w / 2 - (int)strlen(v) * (big ? 6 : 3), start ? y + h / 2 - 8 : y + h - 34);
    gfx->print(v);
    if (!start) {   // v4.09: the label at size 2 when it fits the cell
      const char *t = T(LBL[i]);
      bool lbig = strlen(t) * 12 <= (size_t)w - 12;
      gfx->setTextSize(lbig ? 2 : 1);
      gfx->setTextColor(UI_INK_SOFT);
      gfx->setCursor(x + w / 2 - (int)strlen(t) * (lbig ? 6 : 3), y + 14);
      gfx->print(t);
    }
  }
  drawBackPill(BACK_ZONE);
  uiChrome();
  gfx->flush();
}

static void renderTour() {
  zoneHeader(T(S_ZONE_TOUR));
  char l[48], sm[32];
  uint16_t lc = UI_INK_SOFT;
  if (!tour.active && tour.result == TOUR_RES_CHAMPION) {
    lc = UI_BAR_OK;
    snprintf(l, sizeof(l), "%s", T(S_TOUR_CHAMP));
  } else if (!tour.active && tour.result == TOUR_RES_BROKEN) {
    lc = UI_BAR_BAD;
    snprintf(l, sizeof(l), "%s", T(S_GT_BROKEN));
  } else if (!tour.active && tour.result == TOUR_RES_OUT) {
    lc = UI_BAR_BAD;
    snprintf(l, sizeof(l), "%s: %s", T(S_TOUR_OUT), T((StrId)(S_TOUR_R0 + (tour.resultRound & 3))));
  } else {
    snprintf(l, sizeof(l), T(S_ZONE_WINS_FMT), (unsigned)pet.zoneTourWins);
  }
  zoneLine(ZONE_LINE1_Y, l, lc);
  snprintf(l, sizeof(l), T(S_GT_FEE_FMT), (unsigned long)ZONE_FEE[ZONE_TOURNAMENT]);
  zoneLine(ZONE_LINE2_Y, l, UI_INK_SOFT);
  if (tour.active) {
    int8_t opp = tourPlayerOpponent(tour);
    ZoneFoe f;
    char nm[16] = "?";
    if (opp > 0 && tourFoe(tour.bracket[opp], tour.round, tour.seed, AVATAR_COUNT, f))
      snprintf(nm, sizeof(nm), "%s", (tour.bracket[opp] & TOUR_GEN) ? AVATARS[f.avatar % AVATAR_COUNT].name : f.name);
    snprintf(l, sizeof(l), T(S_TOUR_VS_FMT), nm);
    zoneRow(0, l, T((StrId)(S_TOUR_R0 + (tour.round & 3))), true);
    uint8_t left = 0;
    for (uint8_t i = 0; i < TOUR_SIZE; i++) if (tour.alive & (1u << i)) left++;
    snprintf(sm, sizeof(sm), T(S_TOUR_LEFT_FMT), (unsigned)left);
    zoneRow(1, sm, nullptr, false);
    zoneRow(2, tourQuitArmed ? T(S_LEAGUE_SURE) : T(S_GT_QUIT), nullptr, true);
  } else {
    zoneRow(0, T(S_TOUR_ENTER), nullptr, true);
  }
  drawBackPill(BACK_ZONE);
  uiChrome();
  gfx->flush();
}

void renderZone() {
  if (zoneMode == ZM_TOUR) { renderTour(); return; }
  if (zoneMode == ZM_GAUNT) { renderGauntlet(); return; }
  if (zoneMode == ZM_RULES) { renderGauntRules(); return; }
  if (zoneMode == ZM_PRIZES) {
    zoneHeader(T(S_ZONE_PRIZES));
    uint32_t day = pet.today();
    if (zonePage >= zonePrizePages()) zonePage = 0;   // a bought TM can shorten the list
    for (uint8_t r = 0; r < ZONE_ROWS; r++) {
      ZonePrizeRow z;
      if (!zonePrizeAt(pet, day, (uint8_t)(zonePage * ZONE_ROWS + r), &z)) break;
      int x, y, w, h;
      zoneRowRect(r, &x, &y, &w, &h);
      bool afford = pet.bp >= z.bp;
      gfx->fillRoundRect(x, y, w, h, 12, UI_BG_DAY);
      gfx->drawRoundRect(x, y, w, h, 12, afford ? UI_INK : UI_TRACK);
      gfx->setTextColor(afford ? UI_INK : UI_TRACK);
      char nm[32];
      zonePrizeName(z, nm, sizeof(nm));
      gfx->setTextSize(strlen(nm) * 12 <= (size_t)w - 24 ? 2 : 1);
      gfx->setCursor(x + 14, y + 16);
      gfx->print(nm);
      char c[16];
      snprintf(c, sizeof(c), T(S_ZONE_COST_FMT), (unsigned)z.bp);
      gfx->setTextSize(2);
      gfx->setCursor(x + w - 14 - (int)strlen(c) * 12, y + h - 28);
      gfx->print(c);
    }
    ZonePrizeRow cz;
    if (zoneConfirm != 0xFF && zonePrizeAt(pet, day, zoneConfirm, &cz)) {
      char q[48], c[16], nm[32];
      zonePrizeName(cz, nm, sizeof(nm));
      snprintf(q, sizeof(q), T(S_ZONE_BUY_Q), nm);
      snprintf(c, sizeof(c), T(S_ZONE_COST_FMT), (unsigned)cz.bp);
      drawConfirmPanel(q, c, nullptr, UI_INK_SOFT, T(S_YES), UI_BAR_OK, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
    } else {
      drawBackPill(BACK_ZONE);
    }
    uiChrome();
    gfx->flush();
    return;
  }
  zoneHeader(T(S_ZONE_TITLE));
  char l[32];
  snprintf(l, sizeof(l), T(S_ZONE_WINS_FMT), (unsigned)pet.zoneTourWins);
  zoneLine(ZONE_LINE1_Y, l, UI_INK_SOFT);
  snprintf(l, sizeof(l), T(S_ZONE_STREAK_FMT), (unsigned)pet.zoneBestStreak);
  zoneLine(ZONE_LINE2_Y, l, UI_INK_SOFT);
  static const StrId ROW[ZONE_ROWS] = { S_ZONE_TOUR, S_ZONE_GAUNT, S_ZONE_PRIZES };
  for (uint8_t r = 0; r < ZONE_ROWS; r++) {
    int x, y, w, h;
    zoneRowRect(r, &x, &y, &w, &h);
    bool live = true;
    gfx->fillRoundRect(x, y, w, h, 12, UI_BG_DAY);
    gfx->drawRoundRect(x, y, w, h, 12, live ? UI_INK : UI_TRACK);
    gfx->setTextColor(live ? UI_INK : UI_TRACK);
    gfx->setTextSize(2);
    const char *t = T(ROW[r]);
    gfx->setCursor(CX - (int)strlen(t) * 6, live ? y + h / 2 - 8 : y + 18);
    gfx->print(t);
    if (!live) {
      gfx->setTextSize(1);
      gfx->setCursor(CX - (int)strlen(T(S_PLZ_SOON)) * 3, y + h - 24);
      gfx->print(T(S_PLZ_SOON));
    }
  }
  drawBackPill(BACK_ZONE);
  uiChrome();
  gfx->flush();
}

void zoneTap(int16_t x, int16_t y) {
  if (zoneMode == ZM_PRIZES && zoneConfirm != 0xFF) {
    int b1Top, b1Bot, b2Top, b2Bot;
    uiConfirmRects(&b1Top, &b1Bot, &b2Top, &b2Bot);
    bool inX = (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W);
    if (inX && y >= b1Top && y <= b1Bot) {
      sfxPlay(zoneBuyPrize(zoneConfirm) ? SFX_TAP : SFX_DENY);
      zoneConfirm = 0xFF;
    } else if (inX && y >= b2Top && y <= b2Bot) {
      zoneConfirm = 0xFF;
    }
    return;
  }
  if (y >= backZoneY(BACK_ZONE)) { sfxPlay(SFX_TAP); zoneBack(); return; }   // v4.09: every zone screen
  if (zoneMode == ZM_PRIZES) {
    int r = zoneRowAt(x, y);
    if (r < 0) return;
    uint8_t i = (uint8_t)(zonePage * ZONE_ROWS + r);
    ZonePrizeRow z;
    if (!zonePrizeAt(pet, pet.today(), i, &z)) return;
    if (pet.bp < z.bp) { sfxPlay(SFX_DENY); return; }
    sfxPlay(SFX_TAP);
    zoneConfirm = i;
    return;
  }
  if (zoneMode == ZM_RULES) {
    int c = gauntRuleAt(x, y);
    if (c < 0) return;
    sfxPlay(SFX_TAP);
    if (c == 4) gauntOpenPicker(gauntCustom, false);
    else gauntRuleCycle((uint8_t)c);
    return;
  }
  int r = zoneRowAt(x, y);
  if (r < 0) return;
  if (zoneMode == ZM_GAUNT) {
    if (gaunt.active) {
      if (r == 0) {
        gauntQuitArmed = false;
        if (gauntletNextFight()) sfxPlay(SFX_TAP);
        else sfxPlay(SFX_DENY);        // the team broke the rules: the run is over
      } else if (r == 2) {
        sfxPlay(SFX_TAP);
        if (!gauntQuitArmed) gauntQuitArmed = true;
        else { gauntQuitArmed = false; gauntletQuit(); }
      }
      return;
    }
    if (r == 0 || r == 1) {
      if (pet.wallet < ZONE_FEE[ZONE_GAUNTLET]) { sfxPlay(SFX_DENY); return; }
      sfxPlay(SFX_TAP);
      gauntBroken = false;
      if (r == 0) gauntOpenPicker(gauntletDaily(pet.today()), true);
      else { zoneMode = ZM_RULES; }
    }
    return;
  }
  if (zoneMode == ZM_TOUR) {
    if (tour.active) {
      if (r == 0) {
        tourQuitArmed = false;
        sfxPlay(tourNextFight() ? SFX_TAP : SFX_DENY);   // a broken team ends the run
      } else if (r == 2) {
        sfxPlay(SFX_TAP);
        if (!tourQuitArmed) tourQuitArmed = true;
        else { tourQuitArmed = false; tourQuit(); }
      }
      return;
    }
    if (r == 0) {
      if (pet.wallet < ZONE_FEE[ZONE_TOURNAMENT]) { sfxPlay(SFX_DENY); return; }
      sfxPlay(SFX_TAP);
      tourOpenPicker();
    }
    return;
  }
  if (r == 0) { sfxPlay(SFX_TAP); zoneMode = ZM_TOUR; tourQuitArmed = false; return; }
  if (r == 1) { sfxPlay(SFX_TAP); zoneMode = ZM_GAUNT; gauntQuitArmed = false; return; }
  if (r == 2) { sfxPlay(SFX_TAP); zoneMode = ZM_PRIZES; zonePage = 0; return; }
}

// Down, one level: a question, then the prizes, then out to the PLAZA (where
// the code's visit lapses unless a run is on).
void zoneBack() {
  if (zoneConfirm != 0xFF) { zoneConfirm = 0xFF; return; }
  if (zoneMode == ZM_RULES) { zoneMode = ZM_GAUNT; return; }
  if (zoneMode == ZM_PRIZES || zoneMode == ZM_GAUNT || zoneMode == ZM_TOUR) {
    zoneMode = ZM_HOME; gauntQuitArmed = tourQuitArmed = false; return;
  }
  zoneOpen = false;
  if (!zoneRun.active) zoneViaCode = false;
}

// ---------- the Battle Hall (v4.07, postgame-plan § 4) ----------
// Normal play: the LIVE pet alone against one creature of each of the 18
// types, a rung at a time, saved between rungs in its own NVS key. It is a
// fight like a gym's -- the real PP book, so a nap between sittings refills it
// -- and each one costs HALL_ENERGY_COST energy. Changing the live pet ends the
// run; a loss ends it; clearing the 18th marks the creature (PMON_HALL).

static void bhallSave() {
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putBytes("bhall", &bhall, sizeof(bhall));
  p.end();
}

static void bhallEnd(uint8_t result) {
  bhall.result = result;
  bhall.resultRung = bhall.rung;
  bhall.active = 0;
  bhall.fighting = 0;
  bhallSave();
}

void bhallLoad() {
  Preferences p;
  HallSave h;
  if (p.begin("tamapoke", true)) {
    if (p.getBytesLength("bhall") == sizeof(h)) p.getBytes("bhall", &h, sizeof(h));
    p.end();
  }
  if (h.magic != HALL_SAVE_MAGIC) h = HallSave();
  // v4.11: those bytes were padding. A run saved by v4.10 keeps the shuffled
  // order it began with (-1: bhallMatchup() scores every type alike), so it
  // never meets a type twice or skips one.
  if (h.version < 2) { h.orderDex = h.active ? -1 : 0; h.version = 2; }
  bhall = h;
  if (bhall.active && bhall.fighting) bhallEnd(HALL_RES_LOST);   // the power went mid-battle: the loss
}

// THE rule that the run belongs to one creature: asked whenever the Hall is
// shown or used, so a pet that changed (a farewell, a swap, a hatch) ends it.
static void bhallCheckPet() {
  if (bhall.active && (pet.isEgg() || !(pet.uid == bhall.uid))) bhallEnd(HALL_RES_CHANGED);
}

// The species the run's type order is for: the one it started with, so an
// evolution mid-run does not reshuffle the rungs left (-1: a v4.10 run's shuffle).
static int16_t bhallOrderDex() {
  return bhall.orderDex ? bhall.orderDex : pet.speciesId;
}

bool bhallBegin() {
  bhallCheckPet();
  if (bhall.active || pet.isEgg() || pet.ceremony != CER_NONE || !pet.uid.valid()) return false;
  uint16_t clears = bhall.clears;
  bhall = HallSave();
  bhall.clears = clears;
  bhall.active = 1;
  bhall.seed = (uint32_t)random(1, 0x7FFFFFFF);
  bhall.uid = pet.uid;
  bhall.orderDex = pet.speciesId;          // the type order is fixed for the run (v4.11)
  bhallQuitArmed = false;
  bhallSave();
  return true;
}

// The next rung's fight: the live pet alone, its PP from the book. Refused
// (nothing spent) without the energy for it; `fighting` saved before it opens.
bool bhallNextFight() {
  bhallCheckPet();
  if (!bhall.active || pet.isEgg() || pet.ceremony != CER_NONE) return false;
  if (pet.energy < HALL_ENERGY_COST) return false;
  HallFoe hf;
  while (bhall.rung < HALL_RUNGS && !bhallFoe(bhall.seed, bhall.rung, pet.speciesId, pet.level(), hf, bhallOrderDex()))
    bhall.rung++;                            // a type with nothing drawable is passed
  if (bhall.rung >= HALL_RUNGS) return false;
  buildSquad(0, 1, 0x01);                    // the live pet, and only it
  if (!btlSquadN) return false;
  pet.energy = (uint8_t)(pet.energy - HALL_ENERGY_COST);
  zoneFoeMon(btlFoe, hf.dex, hf.level, hf.iv, hf.tr);
  btlFoeSquadN = 0;
  btlFoeAt = 0;
  btlFoeSent = 1;
  btlTrainer = -1;
  btlHard = hf.smart;
  btlWild = false;
  btlSafari = false;
  btlLink = false;
  btlZone = false;
  btlHall = true;
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlWinUntil = 0;
  btlWinPending = false;
  btlLost = false;
  btlSwapDue = 0;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHideReset(0); btlHideReset(1);
  btlRunAsk = false;
  btlMasterAsk = false;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(btlMusic(false));
  btlLungeUntil[0] = btlLungeUntil[1] = 0;
  btlHitUntil[0] = btlHitUntil[1] = 0;
  btlFixScene();
  bhall.fighting = 1;
  bhallSave();
  pet.saveNow();                             // the energy spent
  bhallOpen = false;
  battleOpen = true;
  return true;
}

static void bhallAfterFight(bool won) {
  if (bhall.active) {
    bhall.fighting = 0;
    if (!won) bhallEnd(HALL_RES_LOST);
    else if (++bhall.rung >= HALL_RUNGS) {   // all 18: the creature is marked for good
      pet.hallMark = true;
      if (bhall.clears < 0xFFFF) bhall.clears++;
      pet.saveNow();
      bhallEnd(HALL_RES_CLEARED);
    } else {
      bhallSave();
    }
  }
  bhallQuitArmed = false;
  plazaOpen = true;
  bhallOpen = true;
}

void bhallQuit() {
  if (bhall.active) bhallEnd(HALL_RES_LOST);
}

void renderBHall() {
  bhallCheckPet();
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  const char *title = T(S_PLZ_HALL);
  gfx->setCursor(CX - (int)strlen(title) * 6, 48);
  gfx->print(title);
  char l[48], sm[32];
  if (!pet.isEgg()) {                         // whose run it is
    const char *nm = pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name;
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setCursor(CX - (int)strlen(nm) * 6, 78);
    gfx->print(nm);
  }
  uint16_t lc = UI_INK_SOFT;
  if (!bhall.active && bhall.result == HALL_RES_CLEARED) {
    lc = UI_BAR_OK;
    snprintf(l, sizeof(l), "%s", T(S_HALL_DONE));
  } else if (!bhall.active && bhall.result == HALL_RES_LOST) {
    lc = UI_BAR_BAD;
    snprintf(l, sizeof(l), T(S_HALL_LOST_FMT), (unsigned)(bhall.resultRung + 1), (unsigned)HALL_RUNGS);
  } else if (!bhall.active && bhall.result == HALL_RES_CHANGED) {
    lc = UI_BAR_BAD;
    snprintf(l, sizeof(l), "%s", T(S_HALL_CHANGED));
  } else {
    snprintf(l, sizeof(l), T(S_HALL_CLEARS_FMT), (unsigned)bhall.clears);
  }
  zoneLine(ZONE_LINE1_Y, l, lc);
  zoneLine(ZONE_LINE2_Y, T(S_HALL_RULE), UI_INK_SOFT);
  bool tired = pet.energy < HALL_ENERGY_COST;
  if (bhall.active) {
    snprintf(l, sizeof(l), T(S_TOUR_VS_FMT), typeName(bhallTypeAt(bhall.seed, bhall.rung, bhallOrderDex())));
    if (tired) snprintf(sm, sizeof(sm), T(S_HALL_ENERGY_FMT), (unsigned)HALL_ENERGY_COST);
    else snprintf(sm, sizeof(sm), T(S_HALL_RUNG_FMT), (unsigned)(bhall.rung + 1), (unsigned)HALL_RUNGS);
    zoneRow(0, l, sm, !tired);
    zoneRow(2, bhallQuitArmed ? T(S_LEAGUE_SURE) : T(S_GT_QUIT), nullptr, true);
  } else {
    zoneRow(0, T(S_GT_START), nullptr, !pet.isEgg());
  }
  drawBackPill(BACK_ZONE);
  uiChrome();
  gfx->flush();
}

void bhallTap(int16_t x, int16_t y) {
  bhallCheckPet();
  if (y >= backZoneY(BACK_ZONE)) { sfxPlay(SFX_TAP); bhallOpen = false; bhallQuitArmed = false; return; }   // v4.09
  int r = zoneRowAt(x, y);
  if (r < 0) return;
  if (bhall.active) {
    if (r == 0) {
      bhallQuitArmed = false;
      sfxPlay(bhallNextFight() ? SFX_TAP : SFX_DENY);   // too tired: nothing happens
    } else if (r == 2) {
      sfxPlay(SFX_TAP);
      if (!bhallQuitArmed) bhallQuitArmed = true;
      else { bhallQuitArmed = false; bhallQuit(); }
    }
    return;
  }
  if (r == 0) sfxPlay(bhallBegin() ? SFX_TAP : SFX_DENY);
}

// ---------- trading ----------
// The protocol is trade.cpp's, and every decision about a creature's fate is
// made there; this is the board it runs on (party + box + one NVS key) and the
// screen. Reached from the PLAZA's LAN TRADE button (the LAN screen's TRADE
// button until v4.01).
//
// The one screen rule that matters: while a trade is PENDING the player cannot
// leave. The owner's design has both players stuck on this screen until the
// trade settles or they decide, because each screen has to say what ITS board
// holds -- that is what the other player reads to choose KEEP or REVERT -- and
// a reboot with a trade pending lands straight back here (tradeBoot()).

static Preferences tradePrefs;
static bool tradePrefsOpen = false;
static bool tradePrefsReady() {
  if (!tradePrefsOpen) tradePrefsOpen = tradePrefs.begin("tamapoke", false);
  return tradePrefsOpen;
}

// The firmware's TradeBoard: the party, Bill's PC (v3.61) and the few left in
// party.box[], NEVER the live pet. Every write says whether it LANDED: the
// protocol retries a commit by looking for the creature, so claiming what the
// flash does not hold would end the retry early and lose the trade on a reboot.
// Where FwTradeBoard found a creature. At file scope: arduino-cli's prototype
// generator stops reading the sketch at an enum declared inside a struct.
enum : uint8_t { W_NONE, W_PARTY, W_PC, W_LEFT };
struct FwTradeBoard : TradeBoard {
  static uint8_t where(const CreatureUid &u, int *i, int16_t *dex) {   // W_*
    if (!u.valid()) return W_NONE;
    for (int k = 0; k < PARTY_SLOTS; k++)
      if (!party.slots[k].empty() && party.slots[k].uid == u) { *i = k; return W_PARTY; }
    for (int k = 0; k < BOX_SLOTS; k++)
      if (!party.box[k].empty() && party.box[k].uid == u) { *i = k; return W_LEFT; }
    uint8_t s;
    if (pcFind(u, dex, &s)) { *i = s; return W_PC; }
    return W_NONE;
  }
  static bool putParty(int k, const PartyMon &in) {
    PartyMon was = party.slots[k];
    party.slots[k] = in;
    if (party.save()) return true;
    party.slots[k] = was;
    return false;
  }
  static bool remove(const CreatureUid &u) {
    int i; int16_t dex;
    switch (where(u, &i, &dex)) {
      case W_PARTY: return putParty(i, PartyMon());
      case W_PC: return pcTake(dex, (uint8_t)i, nullptr);
      case W_LEFT: {
        PartyMon was = party.box[i];
        party.box[i] = PartyMon();
        if (party.boxSave()) return true;
        party.box[i] = was;
        return false;
      }
      default: return true;   // already gone
    }
  }
  void mac(uint8_t out[6]) override {
    uint64_t m = ESP.getEfuseMac();   // the same bytes Pet::mintUid() stamps
    for (int i = 0; i < 6; i++) out[i] = (uint8_t)(m >> (8 * i));
  }
  uint32_t epoch() override { return rtcEpoch(); }
  bool findMon(const CreatureUid &u, PartyMon *out) override {
    int i; int16_t dex;
    uint8_t w = where(u, &i, &dex);
    if (w == W_NONE) return false;
    if (out) {
      if (w == W_PARTY) *out = party.slots[i];
      else if (w == W_LEFT) *out = party.box[i];
      else pcGet(dex, (uint8_t)i, *out);
    }
    return true;
  }
  // In a party slot it is one write, as before. In the PC the two creatures may
  // be different species (different files), so it is two -- in an order that is
  // safe to repeat: the incoming one is stored unless it already is, THEN the
  // outgoing one removed. A cut between them leaves both, and the retry finishes.
  bool replaceMon(const CreatureUid &out, const PartyMon &in) override {
    int i; int16_t dex;
    uint8_t w = where(out, &i, &dex);
    if (w == W_PARTY) return putParty(i, in);
    if (w == W_PC && in.dex == dex) return pcReplace(dex, (uint8_t)i, in);
    if (!findMon(in.uid, nullptr)) {
      // it takes the outgoing one's place: the PC for a PC creature (a party
      // slot only if its species is already six deep), else wherever there is room
      bool stored = (w == W_PC && pcPut(in) >= 0) || storeNew(in);
      if (!stored) return false;
    }
    return remove(out);
  }
  bool storeNew(const PartyMon &in) override {
    int i = party.firstFree();
    if (i >= 0) return putParty(i, in);
    return pcAvailable() ? pcPut(in) >= 0 : boxStore(in);
  }
  bool saveJournal(const uint8_t *buf, size_t n) override {
    return tradePrefsReady() && tradePrefs.putBytes("trade", buf, n) == n;
  }
  size_t loadJournal(uint8_t *buf, size_t cap) override {
    if (!tradePrefsReady() || !tradePrefs.isKey("trade")) return 0;
    size_t n = tradePrefs.getBytesLength("trade");
    if (!n || n > cap) return 0;
    return tradePrefs.getBytes("trade", buf, n);
  }
  // Never agree to a creature this board could only draw as a bare number --
  // the same rule that keeps a region without its pack out of the egg pool.
  bool canReceive(const PartyMon &m) override {
    return speciesHasArt(m.dex) && regionAvailable(regionOfDex(m.dex));
  }
};
static FwTradeBoard tradeBoard;

// Would the creature on offer have somewhere to go if this trade went ahead
// (v3.62)? It takes the place of the one I give: a party slot always fits, and
// so does a PC slot of its own species. Otherwise it needs a free party slot or
// room among its species in the PC -- without either the trade could never
// finish, so ACCEPT refuses it and the screen says NO ROOM.
bool tradeRoomFor(const PartyMon &in) {
  if (roomFor(in.dex)) return true;
  int i; int16_t dex;
  uint8_t w = FwTradeBoard::where(trade.mine.uid, &i, &dex);
  return w == W_PARTY || (w == W_PC && dex == in.dex);
}

static void tradeRx(void *ctx, const uint8_t *buf, uint8_t len) {
  static_cast<Trade *>(ctx)->onPacket(buf, len);
}

// Is this creature promised to a trade? Asked by every path that could
// release it, raise it or overwrite its slot.
bool tradeLocked(const PartyMon &m) { return !m.empty() && trade.locks(m.uid); }

bool tradePending() { return trade.j.active == TRADE_PENDING; }

// A fresh session: a new nonce (so the same pair traded twice is two trades),
// the radio up, and an announcement. A trade still pending from before starts
// calling its peer again; see Trade::start().
void tradeOpenScreen() {
  trade.begin(&tradeBoard, pet.trainerName, (uint32_t)random(1, 0x7FFFFFFF));
  trade.send = linkNowSend;
  trade.ctx = nullptr;
  tradeOpen = true;
  tradePicking = false;
  tradeSheetOpen = false;
  pcOpen = false;
  jumpOpen = false;
  tradeAsk = 0;
  tradeNoRadio = !linkNowOpen(tradeRx, &trade, TM_FIRST, TM_LAST, false);
  // Started even without a radio: a pending trade must still count down to
  // the player's decision, and a fresh one simply finds nobody.
  trade.start();
}

// Boot: finish a commit the power interrupted (Trade::begin() does), and if a
// trade is still pending put the player straight back on its screen.
void tradeBoot() {
  trade.begin(&tradeBoard, pet.trainerName, 1);
  if (tradePending()) {
    Serial.println("trade: a trade is pending -- reopening the trade screen");
    tradeOpenScreen();
  }
}

void tradeLeave() {
  if (tradePending()) { sfxPlay(SFX_DENY); return; }   // stuck until it settles or they decide
  trade.end();
  linkNowEnd();
  tradeOpen = false;
  tradePicking = false;
  tradeSheetOpen = false;
  pcOpen = false;
  jumpOpen = false;
  tradeAsk = 0;
}

uint8_t tradeLayer() {
  if (!tradeOpen) return TL_MAIN;
  if (tradeSheetOpen) return TL_SHEET;
  if (pcOpen && jumpOpen) return TL_JUMP;
  if (pcOpen) return TL_PC;
  return TL_MAIN;
}

// The card's buttons (v4.12): which one a tap lands on, for the tap and tests.
bool tradeSheetBtn(int16_t x, int16_t y, bool trade) {
  int bx = trade ? TRSH_TRADE_X : TRSH_BACK_X;
  return x >= bx && x < bx + TRSH_W && y >= PDET_BTN_Y && y < PDET_BTN_Y + PDET_BTN_H;
}

// A creature chosen in the picker or the PC: its card, not an offer.
static void tradeShowSheet(const PartyMon &m) {
  if (m.empty()) { sfxPlay(SFX_DENY); return; }
  tradeSheetMon = m;
  tradeSheetOpen = true;
  sfxPlay(SFX_TAP);
}

// TRADE offers it and goes back to GIVE / GET; BACK goes back to where it was
// picked. Nothing else on the card answers: leaving is the button, said plainly.
void tradeSheetTap(int16_t x, int16_t y) {
  if (tradeSheetBtn(x, y, false)) { tradeSheetOpen = false; sfxPlay(SFX_TAP); return; }
  if (!tradeSheetBtn(x, y, true)) return;
  if (trade.state != TRADE_CHOOSING || !trade.offer(tradeSheetMon.uid)) { sfxPlay(SFX_DENY); return; }
  tradeSheetOpen = false;
  pcOpen = false;
  jumpOpen = false;
  tradePicking = false;
  sfxPlay(SFX_TAP);
}

void tradePoll(uint32_t now) {
  if (!tradeOpen) return;
  linkNowPoll();
  trade.tick(now);
  if (!tradePending()) tradeAsk = 0;   // settled by a reconnect while asking
  // choosing is over (the rival left, or both accepted): the card and the PC
  // opened to choose with close, so the screen shows what is happening (v4.12)
  if (trade.state != TRADE_CHOOSING && (tradeSheetOpen || pcOpen)) {
    tradeSheetOpen = false;
    pcOpen = false;
    jumpOpen = false;
  }
}

static const char *monName(const PartyMon &m) {
  return m.nick[0] ? m.nick : DEX_TBL[m.dex].name;
}

static void tradeText(const char *s, int y, int size, uint16_t col) {
  gfx->setTextColor(col);
  gfx->setTextSize(size);
  gfx->setCursor(CX - (int)strlen(s) * 3 * size, y);
  gfx->print(s);
}

// A creature: its thumbnail at scale s centred on (cx, cy), name and level
// under it. A thumbnail is up to 32 px a side, so it reaches 16*s below the centre.
static void tradeMon(const PartyMon &m, int cx, int cy, int s) {
  if (m.empty()) return;
  const uint8_t *th = thumbs.get(m.dex);
  // drawThumb() centres the sprite in a box thumbCell() wide.
  if (th) drawThumb(th, cx - thumbCell() / 2, cy - thumbCell() / 2, s, false);
  const char *nm = monName(m);
  gfx->setTextColor(DEX_TBL[m.dex].accent);
  gfx->setTextSize(1);
  const int below = cy + 16 * s + 4;
  gfx->setCursor(cx - (int)strlen(nm) * 3, below);
  gfx->print(nm);
  char lv[12];
  snprintf(lv, sizeof(lv), T(S_LVL_FMT), (unsigned)m.level);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(cx - (int)strlen(lv) * 6, below + 12);
  gfx->print(lv);
}

// "Trade appears ... (you have X)" -- this board's own account, in the owner's
// words. It is what the OTHER player reads to decide.
static void tradeStatusLines(const TradeStatus &st, int y) {
  if (st.view == TV_NONE) return;
  tradeText(T(st.view == TV_INCOMPLETE ? S_TRADE_INCOMPLETE : S_TRADE_UNCONF), y, 1, UI_INK);
  if (st.have.empty()) return;
  char l[40];
  snprintf(l, sizeof(l), T(S_TRADE_YOUHAVE), monName(st.have));
  tradeText(l, y + 14, 2, UI_INK);
}

static void tradeButton(int x, int y, int w, int h, const char *lab, uint16_t fill, uint16_t ink) {
  gfx->fillRoundRect(x, y, w, h, 14, fill);
  gfx->drawRoundRect(x, y, w, h, 14, UI_INK);
  gfx->setTextColor(ink);
  gfx->setTextSize(2);
  gfx->setCursor(x + w / 2 - (int)strlen(lab) * 6, y + h / 2 - 8);
  gfx->print(lab);
}

// The layout, as functions of nothing, so the renderer and the tap handler
// read the same numbers. Every control is UI_TAP_FINGER-sized or larger.
#define TR_CARD_Y 92
#define TR_CARD_H 160
#define TR_GIVE_X 56
#define TR_GET_X 240
#define TR_CARD_W 170
#define TR_BTN_X 118
#define TR_BTN_Y 258
#define TR_BTN_W 230
#define TR_BTN_H UI_TAP_FINGER
#define TR_BACK_LABEL_Y 396
#define TR_BACK_ZONE_Y 384   // a 30 px dead band under the button, see CLAUDE.md § LAN BATTLE
static_assert(TR_BTN_Y + TR_BTN_H + 30 <= TR_BACK_ZONE_Y, "a back zone flush under a button is how LAN BATTLE misfired");
static_assert(TR_CARD_H >= UI_TAP_FINGER, "trade controls are finger-sized");
// The decision screen's two answers.
#define TR_DEC_Y 150
#define TR_DEC_H 170

static bool inRect(int16_t x, int16_t y, int rx, int ry, int rw, int rh) {
  return x >= rx && x <= rx + rw && y >= ry && y <= ry + rh;
}
bool tradeGiveHit(int16_t x, int16_t y) { return inRect(x, y, TR_GIVE_X, TR_CARD_Y, TR_CARD_W, TR_CARD_H); }
bool tradeAcceptHit(int16_t x, int16_t y) { return inRect(x, y, TR_BTN_X, TR_BTN_Y, TR_BTN_W, TR_BTN_H); }
bool tradeRevertHit(int16_t x, int16_t y) { return inRect(x, y, TR_GIVE_X, TR_DEC_Y, TR_CARD_W, TR_DEC_H); }
bool tradeKeepHit(int16_t x, int16_t y) { return inRect(x, y, TR_GET_X, TR_DEC_Y, TR_CARD_W, TR_DEC_H); }
bool tradeCloseHit(int16_t x, int16_t y) { return tradeAcceptHit(x, y); }   // one button slot, two jobs by state
bool tradeBackHit(int16_t x, int16_t y) { (void)x; return y >= TR_BACK_ZONE_Y; }
// The cannot-be-undone confirm: its first button is the answer chosen, the second NO.
bool tradeSureHit(int16_t x, int16_t y) {
  return inRect(x, y, CONFIRM_BTN_X, CONFIRM_B1_Y, CONFIRM_BTN_W, CONFIRM_BTN_H);
}
bool tradeNotSureHit(int16_t x, int16_t y) {
  return inRect(x, y, CONFIRM_BTN_X, CONFIRM_B2_Y, CONFIRM_BTN_W, CONFIRM_BTN_H);
}

static void renderTradePick() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  tradeText(T(S_TRADE_PICK), 46, 2, UI_INK);
  char top[16];
  if (tradePickSrc == 0) snprintf(top, sizeof(top), "%s", T(S_TRADE_PARTYLBL));
  else snprintf(top, sizeof(top), "%s %u", T(S_BOX_BTN), (unsigned)tradePickSrc);
  // the hub opens Bill's PC (v4.12); on the old box's pages it pages on
  drawPartyHub(top, (tradePickSrc == 0 && pcAvailable()) ? T(S_PC_BTN) : T(S_TRADE_HUBHINT), false);
  if (tradePickSrc == 0) {               // the party: the live pet first, never tradeable
    drawPetSlot();
    for (int i = 0; i < PARTY_BANKED; i++) drawPartySlot(i, party.slots[i]);
  } else {
    for (int i = 0; i < BOX_PER_PAGE; i++) {
      PartyMon m;
      boxViewAt((uint16_t)((tradePickSrc - 1) * BOX_PER_PAGE + i), m);
      drawRingSlot(i, m);
    }
  }
  gfx->fillRoundRect(PARTYCLOSE_X, PARTYCLOSE_Y, PARTYCLOSE_W, PARTYCLOSE_H, 12, UI_TRACK);
  gfx->drawRoundRect(PARTYCLOSE_X, PARTYCLOSE_Y, PARTYCLOSE_W, PARTYCLOSE_H, 12, UI_INK);
  tradeText(T(S_CLOSE), PARTYCLOSE_Y + 14, 2, UI_INK);
  gfx->flush();
}

static void renderTradeDecide(const TradeStatus &st) {
  tradeText(T(S_TRADE_ASK1), 66, 1, UI_BAR_BAD);
  tradeText(T(S_TRADE_ASK2), 82, 1, UI_INK);
  char l[64];
  snprintf(l, sizeof(l), T(S_TRADE_ASK3), T(S_TRADE_KEEP), T(S_TRADE_REVERT));
  tradeText(l, 96, 1, UI_INK);
  tradeStatusLines(st, 114);
  const PartyMon *pick[2] = { &st.have, &st.other };
  const char *lab[2] = { T(S_TRADE_REVERT), T(S_TRADE_KEEP) };
  const char *sub[2] = { T(S_TRADE_REVERT_SUB), T(S_TRADE_KEEP_SUB) };
  for (int i = 0; i < 2; i++) {
    int x = i ? TR_GET_X : TR_GIVE_X;
    gfx->fillRoundRect(x, TR_DEC_Y, TR_CARD_W, TR_DEC_H, 14, UI_WHITE);
    gfx->drawRoundRect(x, TR_DEC_Y, TR_CARD_W, TR_DEC_H, 14, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(x + TR_CARD_W / 2 - (int)strlen(lab[i]) * 6, TR_DEC_Y + 10);
    gfx->print(lab[i]);
    tradeMon(*pick[i], x + TR_CARD_W / 2, TR_DEC_Y + 70, 2);
    if (!pick[i]->empty()) {
      snprintf(l, sizeof(l), sub[i], monName(*pick[i]));
      gfx->setTextColor(UI_INK_SOFT);
      gfx->setTextSize(1);
      gfx->setCursor(x + TR_CARD_W / 2 - (int)strlen(l) * 3, TR_DEC_Y + TR_DEC_H - 16);
      gfx->print(l);
    }
  }
}

void renderTrade() {
  if (tradePicking) { renderTradePick(); return; }
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  tradeText(T(S_TRADE), 40, 2, UI_INK);
  const TradeStatus st = trade.status();
  char l[64];
  // "tap: back" only where no CLOSE button already says the same thing.
  bool backLabel = !tradePending() &&
                   (trade.state == TRADE_CHOOSING || trade.state == TRADE_LISTENING);

  if (tradeAsk) {
    // The warning the owner asked for, in front of the choice it guards.
    const PartyMon &m = tradeAsk == 1 ? st.have : st.other;
    snprintf(l, sizeof(l), T(tradeAsk == 1 ? S_TRADE_REVERT_SUB : S_TRADE_KEEP_SUB), monName(m));
    drawConfirmPanel(T(S_TRADE_SURE), T(S_TRADE_SURE2), l, UI_INK,
                     T(tradeAsk == 1 ? S_TRADE_REVERT : S_TRADE_KEEP), UI_BAR_BAD, UI_WHITE,
                     T(S_NO), UI_TRACK, UI_INK);
    gfx->flush();
    return;
  }

  if (tradePending()) {
    if (st.mustDecide) {
      renderTradeDecide(st);
    } else if (st.connected) {
      tradeText(T(S_TRADE_BUSY), 80, 3, UI_INK);
      tradeMon(st.have, CX - 90, 190, 2);
      tradeMon(st.other, CX + 90, 190, 2);
      tradeText("<->", 190, 2, UI_INK_SOFT);
      tradeText(T(S_TRADE_KEEPON), 320, 1, UI_INK);
    } else {
      // The stuck screen, as the owner specified it.
      tradeText(T(S_TRADE_LOST), 74, 1, UI_BAR_BAD);
      snprintf(l, sizeof(l), T(S_TRADE_LEFT), (unsigned)(st.secsLeft / 60), (unsigned)(st.secsLeft % 60));
      tradeText(l, 92, 3, UI_INK);
      tradeMon(st.have, CX, 190, 3);
      tradeStatusLines(st, 290);
      tradeText(T(S_TRADE_KEEPON), 340, 1, UI_INK_SOFT);
    }
  } else if (trade.state == TRADE_DONE) {
    tradeText(T(S_TRADE_DONE), 72, 3, UI_BAR_OK);
    tradeMon(st.have, CX, 140, 2);
    snprintf(l, sizeof(l), T(S_TRADE_GOT), st.have.empty() ? "?" : monName(st.have));
    tradeText(l, 214, 1, UI_INK);
    if (st.have.flags & PMON_TRADE_EVO) tradeText(T(S_TRADE_EVOHINT), 228, 1, UI_INK_SOFT);
    if (st.view == TV_COMPLETE_UNCONFIRMED) tradeText(T(S_TRADE_UNCONF), 242, 1, UI_INK_SOFT);
    tradeButton(TR_BTN_X, TR_BTN_Y, TR_BTN_W, TR_BTN_H, T(S_CLOSE), UI_TRACK, UI_INK);
  } else if (trade.state == TRADE_CHOOSING) {
    snprintf(l, sizeof(l), T(S_TRADE_WITH), trade.peerName);
    tradeText(l, 64, 2, UI_INK_SOFT);
    // YOU GIVE: the whole card is the control that opens the picker.
    gfx->fillRoundRect(TR_GIVE_X, TR_CARD_Y, TR_CARD_W, TR_CARD_H, 14, UI_WHITE);
    gfx->drawRoundRect(TR_GIVE_X, TR_CARD_Y, TR_CARD_W, TR_CARD_H, 14, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(TR_GIVE_X + TR_CARD_W / 2 - (int)strlen(T(S_TRADE_GIVE)) * 3, TR_CARD_Y + 8);
    gfx->print(T(S_TRADE_GIVE));
    if (trade.mine.empty()) {
      gfx->setTextSize(1);
      gfx->setCursor(TR_GIVE_X + TR_CARD_W / 2 - (int)strlen(T(S_TRADE_CHOOSE)) * 3, TR_CARD_Y + 74);
      gfx->print(T(S_TRADE_CHOOSE));
    } else {
      tradeMon(trade.mine, TR_GIVE_X + TR_CARD_W / 2, TR_CARD_Y + 70, 2);
    }
    // YOU GET: what they offered, or why it cannot be had.
    gfx->fillRoundRect(TR_GET_X, TR_CARD_Y, TR_CARD_W, TR_CARD_H, 14, UI_BG_DAY);
    gfx->drawRoundRect(TR_GET_X, TR_CARD_Y, TR_CARD_W, TR_CARD_H, 14, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(TR_GET_X + TR_CARD_W / 2 - (int)strlen(T(S_TRADE_GET)) * 3, TR_CARD_Y + 8);
    gfx->print(T(S_TRADE_GET));
    const char *why = nullptr;
    if (trade.theirsWhy == 1) why = T(S_TRADE_WHY_BAD);
    else if (trade.theirsWhy == 2) why = T(S_TRADE_WHY_PACK);
    else if (trade.theirsWhy == 3) why = T(S_TRADE_WHY_HAVE);
    else if (!trade.theirs.empty() && !tradeRoomFor(trade.theirs)) why = T(S_GC_NO_ROOM);
    else if (trade.theirs.empty()) why = T(S_TRADE_WAIT);
    // An invalid offer is never drawn: its name need not even be terminated.
    if (trade.theirsWhy != 1 && !trade.theirs.empty())
      tradeMon(trade.theirs, TR_GET_X + TR_CARD_W / 2, TR_CARD_Y + 70, 2);
    if (why) {
      gfx->setTextColor(trade.theirsWhy ? UI_BAR_BAD : UI_INK_SOFT);
      gfx->setTextSize(1);
      gfx->setCursor(TR_GET_X + TR_CARD_W / 2 - (int)strlen(why) * 3, TR_CARD_Y + TR_CARD_H - 16);
      gfx->print(why);
    } else if (trade.theirAccept && trade.theirAccept == trade.fingerprint()) {
      gfx->setTextColor(UI_BAR_OK);
      gfx->setTextSize(1);
      gfx->setCursor(TR_GET_X + TR_CARD_W / 2 - (int)strlen(T(S_TRADE_THEYOK)) * 3, TR_CARD_Y + TR_CARD_H - 16);
      gfx->print(T(S_TRADE_THEYOK));
    }
    bool ready = !trade.mine.empty() && trade.theirsOk;
    tradeButton(TR_BTN_X, TR_BTN_Y, TR_BTN_W, TR_BTN_H,
                T(trade.iAccepted ? S_TRADE_ACCEPTED : S_TRADE_ACCEPT),
                trade.iAccepted ? UI_BAR_WARN : (ready ? UI_BAR_OK : UI_TRACK),
                ready && !trade.iAccepted ? UI_WHITE : UI_INK);
  } else if (trade.state == TRADE_LISTENING) {
    tradeText(T(S_TRADE_LOOK), 150, 2 , UI_INK);
    tradeText(T(S_TRADE_LOOK2), 190, 1, UI_INK_SOFT);
  } else {
    // Ended with nothing changed here: say why, plainly.
    const char *why = T(S_TRADE_CANCELLED);
    if (tradeNoRadio) why = T(S_TRADE_NORADIO);
    else if (trade.state == TRADE_REFUSED) {
      if (trade.refusal == TREF_VERSION) why = T(S_TRADE_VERSION);
      else if (trade.refusal == TREF_SELF) why = T(S_TRADE_SELF);
      else if (trade.refusal == TREF_LOG_FULL) why = T(S_TRADE_LOGFULL);
    } else if (!trade.havePeer) why = T(S_TRADE_NOBODY);
    tradeText(why, 170, 1, trade.state == TRADE_REFUSED || tradeNoRadio ? UI_BAR_BAD : UI_INK);
    tradeButton(TR_BTN_X, TR_BTN_Y, TR_BTN_W, TR_BTN_H, T(S_CLOSE), UI_TRACK, UI_INK);
  }
  if (backLabel) tradeText(T(S_BACK), TR_BACK_LABEL_Y, 2, UI_INK_SOFT);
  gfx->flush();
}

static void tradePickTap(int16_t x, int16_t y) {
  if (partyHubAt(x, y)) {
    // v4.12: the hub opens Bill's PC itself, browsed as everywhere else. With
    // the PC down (v3.66) it still pages the old box; on the leftovers' pages
    // (reached from the PC grid's header) it pages on, then back to the party.
    if (tradePickSrc == 0 && pcAvailable()) { pcOpenFresh(); sfxPlay(SFX_TAP); return; }
    tradePickSrc = (uint8_t)((tradePickSrc + 1) % (1 + boxViewPages()));
    sfxPlay(SFX_TAP);
    return;
  }
  if (inRect(x, y, PARTYCLOSE_X, PARTYCLOSE_Y, PARTYCLOSE_W, PARTYCLOSE_H) || y < 34) {
    tradePicking = false;
    sfxPlay(SFX_TAP);
    return;
  }
  if (tradePickSrc == 0 && partyPetSlotAt(x, y)) { sfxPlay(SFX_DENY); return; }   // the live pet stays
  int i = tradePickSrc == 0 ? partySlotAt(x, y) : ringSlotAt(x, y);
  if (i < 0) return;
  PartyMon m;
  if (tradePickSrc == 0) m = party.slots[i];
  else boxViewAt((uint16_t)((tradePickSrc - 1) * BOX_PER_PAGE + i), m);
  tradeShowSheet(m);   // its card first (v4.12): TRADE offers it, BACK does not
}

void tradeTap(int16_t x, int16_t y) {
  if (tradePicking) { tradePickTap(x, y); return; }
  if (tradeAsk) {
    // Modal: anything but its two buttons does nothing.
    if (tradeSureHit(x, y)) {
      bool ok = tradeAsk == 1 ? trade.decideRevert() : trade.decideKeep();
      tradeAsk = 0;
      sfxPlay(ok ? SFX_MEDAL : SFX_DENY);
    } else if (tradeNotSureHit(x, y)) {
      tradeAsk = 0;
      sfxPlay(SFX_TAP);
    }
    return;
  }
  if (tradePending()) {
    if (!trade.canDecide()) return;   // nothing to press while it settles
    if (tradeRevertHit(x, y)) { tradeAsk = 1; sfxPlay(SFX_TAP); }
    else if (tradeKeepHit(x, y)) { tradeAsk = 2; sfxPlay(SFX_TAP); }
    return;
  }
  if (trade.state == TRADE_CHOOSING) {
    if (tradeGiveHit(x, y)) {
      tradePicking = true;
      tradePickSrc = 0;
      sfxPlay(SFX_TAP);
      return;
    }
    if (tradeAcceptHit(x, y)) {
      if (trade.iAccepted) { trade.unaccept(); sfxPlay(SFX_TAP); }
      else if (!trade.theirs.empty() && !tradeRoomFor(trade.theirs)) sfxPlay(SFX_DENY);
      else if (trade.accept()) sfxPlay(SFX_TAP);
      else sfxPlay(SFX_DENY);
      return;
    }
  } else if (trade.state != TRADE_LISTENING && tradeCloseHit(x, y)) {
    sfxPlay(SFX_TAP);
    tradeLeave();
    return;
  }
  if (tradeBackHit(x, y)) { sfxPlay(SFX_TAP); tradeLeave(); }
}

// ---------- gym list ----------
// The screen between League fights (v3.94): NEXT, BAG, GIVE UP. Rects are a
// function so a test aims where the screen answers.
void leagueBtnRect(int i, int *x, int *y, int *w, int *h) {
  if (i == 0) { *x = CX - 110; *y = 196; *w = 220; *h = UI_TAP_FINGER; return; }
  *w = 140; *h = UI_TAP_FINGER; *y = 304;
  *x = i == 1 ? CX - 150 : CX + 10;
}
int leagueBtnAt(int16_t x, int16_t y) {
  for (int i = 0; i < 3; i++) {
    int bx, by, bw, bh;
    leagueBtnRect(i, &bx, &by, &bw, &bh);
    if (x >= bx && x <= bx + bw && y >= by && y <= by + bh) return i;
  }
  return -1;
}
// Down from the League screen: the run's gym list, the run still on.
void leagueLeave() {
  leagueOpen = false;
  leagueQuitArmed = false;
  gymRegion = league.region;
  gymHard = league.hard;
  gymPick = false;
  gymOpen = true;
}
void leagueTap(int16_t x, int16_t y) {
  if (!leagueActive()) { leagueLeave(); return; }   // the hour ran out under it
  int b = leagueBtnAt(x, y);
  if (b != 2) leagueQuitArmed = false;
  if (b == 0) {                    // NEXT: the same team, the next seat
    gymRegion = league.region;
    gymHard = league.hard;
    startTrainerBattle(league.next, league.hard);
    if (battleOpen) { leagueOpen = false; sfxPlay(SFX_TAP); }
    else sfxPlay(SFX_DENY);
    return;
  }
  if (b == 1) { bagOpen = true; bagPage = 0; sfxPlay(SFX_TAP); return; }   // back here after
  if (b == 2) {
    if (!leagueQuitArmed) { leagueQuitArmed = true; sfxPlay(SFX_TAP); return; }
    uint8_t r = league.region; bool h = league.hard;
    leagueEnd();
    gymRegion = r; gymHard = h; gymPick = false; gymOpen = true;
    sfxPlay(SFX_TAP);
  }
}
void renderLeague() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  if (!leagueActive()) { gfx->flush(); return; }
  const Trainer &nx = TRAINER_SETS[league.region % GYM_REGIONS].list[league.next];
  char ln[40];
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_LEAGUE_TITLE)) * 6, 52);
  gfx->print(T(S_LEAGUE_TITLE));
  snprintf(ln, sizeof(ln), T(S_LEAGUE_DONE_FMT), (unsigned)(league.next - LEAGUE_FIRST), (unsigned)LEAGUE_FIGHTS);
  gfx->setCursor(CX - (int)strlen(ln) * 6, 90);
  gfx->print(ln);
  snprintf(ln, sizeof(ln), T(S_LEAGUE_NEXT_FMT), nx.name);
  gfx->setCursor(CX - (int)strlen(ln) * 6, 126);
  gfx->print(ln);
  uint32_t left = timeLeft(millis(), league.until) / 1000;
  snprintf(ln, sizeof(ln), T(S_LEAGUE_TIME_FMT), (unsigned)(left / 60), (unsigned)(left % 60));
  gfx->setTextSize(1);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setCursor(CX - (int)strlen(ln) * 3, 164);
  gfx->print(ln);
  const char *lab[3] = { T(S_LEAGUE_GO), T(S_BAG), leagueQuitArmed ? T(S_LEAGUE_SURE) : T(S_LEAGUE_QUIT) };
  for (int i = 0; i < 3; i++) {
    int bx, by, bw, bh;
    leagueBtnRect(i, &bx, &by, &bw, &bh);
    bool warn = i == 2 && leagueQuitArmed;
    gfx->fillRoundRect(bx, by, bw, bh, 14, i == 0 ? UI_INK : warn ? UI_BAR_BAD : UI_WHITE);
    gfx->drawRoundRect(bx, by, bw, bh, 14, UI_INK);
    gfx->setTextColor(i == 0 || warn ? UI_BG_DAY : UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(bx + (bw - (int)strlen(lab[i]) * 12) / 2, by + bh / 2 - 8);
    gfx->print(lab[i]);
  }
  gfx->flush();
}

void renderGyms() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  // The ladder's own region in the title, since a vertical swipe moves between
  // three of them and "GYMS" alone would not say which you are looking at.
  char title[28];
  snprintf(title, sizeof(title), "%s %s", TRAINER_SETS[gymRegion % GYM_REGIONS].region,
           T(S_GYMS));
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(title) * 6, 42);
  gfx->print(title);
  // The badge count used to sit here, directly behind the difficulty pill. The
  // region chooser already shows it per region, which is where you are choosing
  // from, so it was both redundant and in the way.
  // difficulty pill: hard caps YOUR team to the leader's size and level, so it
  // is a different ladder with its own badges rather than a damage multiplier
  const char *dif = T(gymHard ? S_HARD : S_EASY);
  int dw = (int)strlen(dif) * 12 + 48;      // wider as well as taller
  if (dw < 120) dw = 120;
  gfx->fillRoundRect(CX - dw / 2, GYMDIF_Y, dw, GYMDIF_H, 12,
                     gymHard ? UI_BAR_BAD : UI_TRACK);
  gfx->setTextColor(gymHard ? UI_BG_DAY : UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(dif) * 6, GYMDIF_Y + 14);
  gfx->print(dif);

  for (int i = 0; i < GYM_ROWS; i++) {
    uint8_t idx = gymPage * GYM_ROWS + i;
    if (idx >= TRAINER_COUNT) break;
    const Trainer &t = TRAINERS[idx];
    int rx, y, rw, rh;
    gymRowRect(i, &rx, &y, &rw, &rh);
    bool done = pet.hasBadge(gymRegion, idx, gymHard);
    bool open_ = gymSeatOpen(gymRegion % GYM_REGIONS, idx, gymHard);
    // a League seat whose way in is the run (v3.94) says so rather than LOCKED
    bool viaRun = !open_ && idx > LEAGUE_FIRST && pet.hasBadge(gymRegion, LEAGUE_FIRST - 1, gymHard);
    gfx->fillRoundRect(rx, y, rw, rh, 10, done ? UI_TRACK : UI_BG_DAY);
    gfx->drawRoundRect(rx, y, rw, rh, 10, open_ ? UI_INK : UI_TRACK);
    gfx->setTextColor(open_ ? UI_INK : UI_TRACK);
    gfx->setTextSize(2);
    gfx->setCursor(rx + 14, y + 8);
    gfx->print(t.name);
    gfx->setTextSize(1);
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setCursor(rx + 14, y + 28);
    gfx->print(open_ ? t.place : viaRun ? T(S_LEAGUE_ROW) : T(S_LOCKED));
    // the level of the strongest creature: the honest measure of the wall
    uint8_t top = 0;
    for (int k = 0; k < t.count; k++)
      if (t.team[k].level > top) top = t.team[k].level;
    char lv[16];
    snprintf(lv, sizeof(lv), "Lv.%u x%u", top, t.count);
    gfx->setTextColor(done ? UI_BAR_OK : (open_ ? UI_INK : UI_TRACK));
    gfx->setCursor(rx + rw - 12 - (int)strlen(lv) * 6, y + 28);
    gfx->print(lv);
    if (done) {
      gfx->setTextColor(UI_BAR_OK);
      gfx->setCursor(rx + rw - 26, y + 8);
      gfx->print("*");
    }
  }
  uiChrome();
  gfx->flush();
}

// The region pill under a waiting egg. Tapping it cycles; Pet::setRegion swaps
// the egg to that region's creature, keeping the rarity it was granted and
// remembering each region's answer so flipping back and forth is not a re-roll.
#define EGGREG_X 133
#define EGGREG_Y 374
#define EGGREG_W 200
#define EGGREG_H 34
// The hit area is BIGGER than the pill, like the BOX button and the battle
// grid, and for the same reason: a 34 px target is under UI_TAP_MIN and a
// finger is not a stylus.
//
// The guard band matters more than the padding. Missing this pill fell through
// to pet.eggTap(), and THREE taps hatch the egg -- so fumbling at the region
// selector hatched the very egg you were trying to re-aim. A near miss now
// does nothing at all, which is the correct answer for a control whose
// neighbour is irreversible.
#define EGGREG_PAD 16
#define EGGREG_GUARD 14

static void drawEggRegion() {
  char l[24];
  snprintf(l, sizeof(l), "%s >", pet.regionName());
  gfx->fillRoundRect(EGGREG_X, EGGREG_Y, EGGREG_W, EGGREG_H, 10, UI_WHITE);
  gfx->drawRoundRect(EGGREG_X, EGGREG_Y, EGGREG_W, EGGREG_H, 10, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(EGGREG_X + (EGGREG_W - (int)strlen(l) * 12) / 2, EGGREG_Y + 9);
  gfx->print(l);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(T(S_EGG_REGION)) * 3, EGGREG_Y + EGGREG_H + 6);
  gfx->print(T(S_EGG_REGION));
}

// True if the tap was on the region pill, so the egg does not also get cracked.
// The egg's region pill: its graphic, and the area that actually accepts a tap.
// Exposed so a test can prove the second is bigger than the first and that a
// near miss does not reach pet.eggTap().
void uiEggPillRect(int *x, int *y, int *w, int *h, bool hitArea) {
  int pad = hitArea ? EGGREG_PAD : 0;
  if (x) *x = EGGREG_X - pad;
  if (y) *y = EGGREG_Y - pad;
  if (w) *w = EGGREG_W + 2 * pad;
  if (h) *h = EGGREG_H + 2 * pad;
}

// 1 = cycled the region, -1 = a near miss that must NOT reach the egg, 0 = not
// ours at all.
static int eggRegionTap(int16_t x, int16_t y) {
  if (!pet.isEgg()) return 0;
  int inset = EGGREG_PAD, guard = EGGREG_PAD + EGGREG_GUARD;
  bool hit = x >= EGGREG_X - inset && x <= EGGREG_X + EGGREG_W + inset &&
             y >= EGGREG_Y - inset && y <= EGGREG_Y + EGGREG_H + inset;
  if (hit) {
    pet.setRegion(nextAvailableRegion(pet.region));
    sfxPlay(SFX_TAP);
    return 1;
  }
  bool near = x >= EGGREG_X - guard && x <= EGGREG_X + EGGREG_W + guard &&
              y >= EGGREG_Y - guard && y <= EGGREG_Y + EGGREG_H + guard;
  if (near) { sfxPlay(SFX_DENY); return -1; }
  return 0;
}

// The region chooser used by the Pokedex and the gym ladder. Each row carries
// its own progress, so the screen answers "where am I up to" as well as "where
// do I want to go".
#define RPICK_X 74
#define RPICK_W 318
#define RPICK_H 62
#define RPICK_Y(i) (108 + (i) * 72)
// The page dots sit BETWEEN the last row and the LAN button, not over it.
// They used to be at y=366, which is inside the LAN button (336..380) and on
// top of its label -- invisible until a region chooser had more than one page,
// so it appeared the moment Sinnoh made GYM_REGIONS 4 and went unnoticed
// because swipe_test drives the paging and never looks at the pixels.
#define RPICK_DOTS_Y 325
#define RPICK_DOT_R 5
// Guards, not decoration: both of these are the collision that shipped, and a
// static_assert is the only check that cannot be forgotten when somebody moves
// a button. The dots must clear the last row above.
static_assert(RPICK_DOTS_Y - RPICK_DOT_R > RPICK_Y(RPICK_PER_PAGE - 1) + RPICK_H,
              "the region-chooser page dots overlap the last region row");

// How many regions this mode lists. Gyms genuinely only exist for three
// (GYM_REGIONS); the Pokedex and the starter screen list every REAL region,
// which is GAL_REGIONS -- REGION_COUNT minus the ALL pseudo-region.
//
// This used to be GYM_REGIONS for ALL THREE MODES, with the names read out of
// TRAINER_SETS -- a trainer table driving the Pokedex chooser. So the moment
// Sinnoh landed it had no row, while the gallery's vertical swipe cycled it
// happily: built, reachable, and looking absent. That is the exact failure the
// chooser was added to prevent.
uint8_t rpickRegions(uint8_t mode) {
  return (mode == RPICK_FOR_GYMS) ? (uint8_t)GYM_REGIONS : (uint8_t)GAL_REGIONS;
}

uint8_t rpickPageCount(uint8_t mode) {
  uint8_t n = rpickRegions(mode);
  uint8_t p = (uint8_t)((n + RPICK_PER_PAGE - 1) / RPICK_PER_PAGE);
  return p ? p : 1;
}

// The chooser WRAPS rather than closing off the end, unlike the other paged
// screens. It is the root of its own screen, and at first boot there is
// nowhere to go back to at all -- exiting would strand the player before they
// have chosen anything.
// Which chooser is on the panel, or 0xFF for none. THE single answer: the
// swipe handler and swipe_test both ask this rather than each deciding.
uint8_t rpickModeNow() {
  switch (uiCurrentScreen()) {
    case SCR_REGION:  return RPICK_FOR_START;
    case SCR_DEXPICK: return RPICK_FOR_DEX;
    case SCR_PCPICK:  return RPICK_FOR_PC;
    case SCR_GYMPICK: return RPICK_FOR_GYMS;
    default: return 0xFF;
  }
}

static bool rpickSwipe(int dir) {
  uint8_t mode = rpickModeNow();
  if (mode == 0xFF) return false;
  uint8_t pages = rpickPageCount(mode);
  int p = (int)rpickPage + (dir > 0 ? -1 : 1);
  if (p < 0) p = pages - 1;
  if (p >= pages) p = 0;
  rpickPage = (uint8_t)p;
  sfxPlay(SFX_TAP);
  return true;
}

static void renderRegionPick(uint8_t mode) {
  bool forGyms = (mode == RPICK_FOR_GYMS);
  uint8_t nreg = rpickRegions(mode);
  uint8_t pages = rpickPageCount(mode);
  if (rpickPage >= pages) rpickPage = 0;
  uint8_t first = (uint8_t)(rpickPage * RPICK_PER_PAGE);
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char ttl[40];
  if (mode == RPICK_FOR_START) snprintf(ttl, sizeof(ttl), "%s", T(S_CHOOSE_REGION));
  else if (forGyms) snprintf(ttl, sizeof(ttl), "%s", T(S_GYMS));
  else if (mode == RPICK_FOR_PC) snprintf(ttl, sizeof(ttl), "%s", T(S_PC_TITLE));
  else snprintf(ttl, sizeof(ttl), T(S_POKEDEX_FMT), pet.registeredCount(), DEX_COUNT);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(ttl) * 6, 48);
  gfx->print(ttl);

  for (uint8_t row = 0; row < RPICK_PER_PAGE; row++) {
    uint8_t i = (uint8_t)(first + row);
    if (i >= nreg) break;
    int y = RPICK_Y(row);
    // The sprite pack is the gate. A region without it is drawn GREYED with a
    // reason rather than dropped from the list: hiding it would say "this
    // region does not exist" when what we mean is "download its pack".
    bool open = forGyms || regionAvailable(i);
    gfx->fillRoundRect(RPICK_X, y, RPICK_W, RPICK_H, 12, open ? UI_WHITE : UI_BG_DAY);
    gfx->drawRoundRect(RPICK_X, y, RPICK_W, RPICK_H, 12, open ? UI_INK : UI_TRACK);
    const char *nm = forGyms ? TRAINER_SETS[i].region : REGIONS[i].name;
    gfx->setTextColor(open ? UI_INK : UI_TRACK);
    gfx->setTextSize(3);
    gfx->setCursor(RPICK_X + 18, y + 12);
    gfx->print(nm);
    // At first boot there is no subtitle: naming the starter here would give
    // away the next screen, and the counts the other two modes show would all
    // read zero on a new save anyway.
    char sub[28];
    sub[0] = 0;
    if (!open)
      snprintf(sub, sizeof(sub), "%s", T(S_NEED_PACK));
    else if (mode == RPICK_FOR_GYMS)
      snprintf(sub, sizeof(sub), T(S_BADGES_FMT), pet.badgeCountIn(i, gymHard));
    else if (mode == RPICK_FOR_DEX) {
      char own[16];
      snprintf(own, sizeof(own), T(S_OWNED_FMT), ownedIn(REGIONS[i].lo, REGIONS[i].hi));
      snprintf(sub, sizeof(sub), "%u/%u  %s",
               pet.registeredCountIn(REGIONS[i].lo, REGIONS[i].hi),
               (unsigned)(REGIONS[i].hi - REGIONS[i].lo + 1), own);
    }
    else if (mode == RPICK_FOR_PC)
      snprintf(sub, sizeof(sub), "%u/%u", pcHeldIn(REGIONS[i].lo, REGIONS[i].hi),
               (unsigned)(REGIONS[i].hi - REGIONS[i].lo + 1));
    if (sub[0]) {
      gfx->setTextColor(UI_INK_SOFT);
      gfx->setTextSize(2);
      gfx->setCursor(RPICK_X + RPICK_W - 18 - (int)strlen(sub) * 12, y + 22);
      gfx->print(sub);
    }
  }
  if (pages > 1) {                        // dots: which page of regions this is
    int total = pages * 16 - 8;
    for (uint8_t d = 0; d < pages; d++) {
      int cx = CX - total / 2 + d * 16;
      if (d == rpickPage) gfx->fillCircle(cx, RPICK_DOTS_Y, RPICK_DOT_R, UI_INK);
      else gfx->drawCircle(cx, RPICK_DOTS_Y, RPICK_DOT_R, UI_TRACK);
    }
  }
  // Drawn exactly where rpickBackHit() answers: the Pokedex's and the PC's.
  if (mode == RPICK_FOR_DEX || mode == RPICK_FOR_PC) drawBackPill(BACK_RPICK);
  uiChrome();
  gfx->flush();
}

// Returns the region tapped, or -1. Takes the mode because the row on screen is
// an offset into the current page, not the region index -- and because a region
// whose sprite pack is missing must not be selectable, which is the whole point
// of the gate. The chooser still SHOWS it, greyed, saying why.
static int regionPickTap(int16_t x, int16_t y, uint8_t mode) {
  int i = rpickRowAt(x, y, mode);
  if (i < 0) return -1;
  if (mode != RPICK_FOR_GYMS && !regionAvailable((uint8_t)i)) {
    sfxPlay(SFX_DENY);      // locked: say no out loud rather than do nothing
    return -1;
  }
  return i;
}

// The region whose row is under (x,y) on the current page, locked or not, or -1.
int rpickRowAt(int16_t x, int16_t y, uint8_t mode) {
  if (x < RPICK_X || x > RPICK_X + RPICK_W) return -1;
  uint8_t nreg = rpickRegions(mode);
  for (uint8_t row = 0; row < RPICK_PER_PAGE; row++) {
    uint8_t i = (uint8_t)(rpickPage * RPICK_PER_PAGE + row);
    if (i >= nreg) break;
    if (y >= RPICK_Y(row) && y <= RPICK_Y(row) + RPICK_H) return i;
  }
  return -1;
}

// Only the Pokedex chooser has a tap-to-go-back zone. A zone under the gym
// chooser's old LAN button is what turned a low tap on LAN BATTLE into "back
// to the pet screen"; back is a swipe down there. First boot has nowhere to go
// back to.
bool rpickBackHit(int16_t x, int16_t y, uint8_t mode) {
  (void)x;
  return (mode == RPICK_FOR_DEX || mode == RPICK_FOR_PC) && y >= backZoneY(BACK_RPICK);
}

// Whether a gesture starting at (x,y) starts ON a tappable control. Such a
// gesture resolves as a tap unless it moves like a real swipe -- see
// handleTouch(). Knows the region choosers, where the misfire was reported,
// and the PLAZA's buttons, which took over the chooser's LAN button; any other
// screen answers false and keeps the plain distance rules.
bool uiOnControl(int16_t x, int16_t y) {
  if (uiCurrentScreen() == SCR_PLAZA) return plazaBtnAt(x, y) >= 0;
  uint8_t mode = rpickModeNow();
  if (mode == 0xFF) return false;
  return rpickRowAt(x, y, mode) >= 0;
}

// ---------- level-up learn prompt ----------
void renderLearn() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  uint8_t mv = pet.learnOffer();
  char head[40];
  const char *nm = pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name;
  snprintf(head, sizeof(head), T(S_LEARN_Q), nm);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(head) * 3, 48);
  gfx->print(head);
  gfx->setTextColor(DEX_TBL[pet.speciesId].accent);
  const char *move = moveName(mv);
  int moveSize = strlen(move) <= 17 ? 3 : 2;
  gfx->setTextSize(moveSize);
  gfx->setCursor(CX - (int)strlen(move) * moveSize * 3, moveSize == 3 ? 66 : 72);
  gfx->print(move);

  for (int i = 0; i < MOVE_SLOTS; i++) drawMoveRow(LEARN_ROW_Y(i), pet.moves[i], false, pet.speciesId);

  gfx->fillRoundRect(70, LEARN_SKIP_Y, 326, 44, 12, UI_TRACK);
  gfx->drawRoundRect(70, LEARN_SKIP_Y, 326, 44, 12, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_LEARN_SKIP)) * 6, LEARN_SKIP_Y + 14);
  gfx->print(T(S_LEARN_SKIP));
  gfx->flush();
}

// pagina 2: medallas con etiqueta descriptiva
void renderCardMedals() {
  int got = 0;
  for (int i = 0; i < MED_COUNT; i++)
    if (pet.hasMedal(1 << i)) got++;
  char head[20];
  snprintf(head, sizeof(head), T(S_MEDALS_FMT), got, MED_COUNT);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(head) * 9, 48);
  gfx->print(head);

  for (int i = 0; i < MED_COUNT; i++) {
    int x = 28 + (i % 2) * 206, y = 104 + (i / 2) * 54;
    bool g = pet.hasMedal(1 << i);
    gfx->fillRoundRect(x, y, 196, 44, 10, g ? UI_BAR_OK : UI_TRACK);
    if (g) {  // marca de conseguida
      gfx->fillCircle(x + 22, y + 22, 11, UI_BG_DAY);
      gfx->setTextColor(UI_BAR_OK);
      gfx->setTextSize(2);
      gfx->setCursor(x + 16, y + 13);
      gfx->print("v");
    }
    gfx->setTextColor(g ? UI_BG_DAY : 0x8410);
    gfx->setTextSize(2);
    gfx->setCursor(x + 44, y + 14);
    gfx->print(medalDesc(i));
  }
}

// pagina 3: progreso (nivel, evolucion, descuidos) — saca a la luz mecanicas
// que antes eran invisibles (cuanto falta para subir/evolucionar y por que)
// The card's evolution line, asked of evoInfo() -- the one rule canEvolveNow()
// and evolve() also use. The card used to restate the level sum itself, which
// is CLAUDE.md § 1's own example, and pure trade evolution would have left it
// promising a level-40 Alakazam that never comes. A function rather than inline
// so a test can read what the card SAYS, not just what the rule returns.
const char *uiEvoLine(char *buf, size_t n, uint16_t *col) {
  const Pet::EvoInfo ei = pet.evoInfo();
  *col = UI_INK;
  switch (ei.status) {
    case Pet::EVO_FINAL: return T(S_FINAL_FORM);
    case Pet::EVO_NEEDS_TRADE: return T(S_EVO_TRADE);
    case Pet::EVO_STEPS:        // v3.83: Meltan
      snprintf(buf, n, T(S_EVO_STEPS_FMT), (unsigned)ei.stepsLeft);
      return buf;
    case Pet::EVO_NEEDS_ITEM:   // v3.81: "Evolves with THUNDERSTONE"
      if (ei.stone == 0xFF) return T(S_EVO_EEVEE);   // Eevee: any of its stones, or bond
      snprintf(buf, n, T(S_EVO_ITEM_FMT), itemEntry((ItemKey)(IT_FIRESTONE + ei.stone)).name);
      return buf;
    case Pet::EVO_READY: *col = UI_BAR_OK; return T(S_EVO_READY);
    case Pet::EVO_BLOCKED: *col = UI_BAR_BAD; return T(S_EVO_BLOCKED);
    default:
      snprintf(buf, n, T(S_EVO_IN_FMT), ei.levelsLeft);
      return buf;
  }
}

// The card's level bar: its line and how far it is filled, in minutes of
// MINUTES_PER_LEVEL. At MAX_LEVEL there is no next level, so the bar is full
// and reads MAX LEVEL (v3.72) -- it used to count down to a level 101.
void uiNextLevelText(char *buf, size_t n, uint8_t *into) {
  if (pet.level() >= MAX_LEVEL) {
    *into = MINUTES_PER_LEVEL;
    snprintf(buf, n, "%s", T(S_MAX_LEVEL));
    return;
  }
  *into = pet.ageMinutes % MINUTES_PER_LEVEL;
  snprintf(buf, n, T(S_NEXT_LVL_FMT), MINUTES_PER_LEVEL - *into, pet.level() + 1);
}

void renderCardProgress() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_PROGRESS)) * 9, 44);
  gfx->print(T(S_PROGRESS));

  // nivel grande
  char lv[10];
  snprintf(lv, sizeof(lv), T(S_LVL_FMT), pet.level());
  gfx->setTextSize(5);
  gfx->setCursor(CX - strlen(lv) * 15, 86);
  gfx->print(lv);

  // barra de progreso al siguiente nivel (1 nivel = 60 min de juego)
  uint8_t into = 0;
  char nx[26];
  uiNextLevelText(nx, sizeof(nx), &into);
  int bx = 93, bw = 280, by = 158, bh = 22;
  gfx->fillRoundRect(bx, by, bw, bh, 6, UI_TRACK);
  int fw = (bw - 4) * into / MINUTES_PER_LEVEL;
  if (fw > 0) gfx->fillRoundRect(bx + 2, by + 2, fw, bh - 4, 5, UI_BAR_OK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(nx) * 6, by + 32);
  gfx->print(nx);

  // estado de evolucion
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setCursor(CX - strlen(T(S_EVO_LABEL)) * 6, 230);
  gfx->print(T(S_EVO_LABEL));
  char evoBuf[28];
  uint16_t evoCol = UI_INK;
  const char *evo = uiEvoLine(evoBuf, sizeof(evoBuf), &evoCol);
  gfx->setTextColor(evoCol);
  gfx->setCursor(CX - strlen(evo) * 6, 256);
  gfx->print(evo);

  // the day inherited from an early retire, said out loud -- otherwise this
  // creature simply evolves late and the player has no way to know why
  if (pet.evoPenalty()) {
    gfx->setTextSize(1);
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setCursor(CX - (int)strlen(T(S_EVO_SLOW)) * 3, 286);
    gfx->print(T(S_EVO_SLOW));
    gfx->setTextSize(2);
  }

  // descuidos (retrasan la evolucion)
  char ms[24];
  snprintf(ms, sizeof(ms), T(S_MISTAKES_FMT), pet.careMistakes);
  gfx->setTextColor(pet.careMistakes > 0 ? UI_BAR_BAD : UI_INK);
  gfx->setCursor(CX - strlen(ms) * 6, 312);
  gfx->print(ms);
}

void renderCard() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  if (cardPage == 0) renderCardProfile();
  else if (cardPage == 1) renderCardStats();
  else if (cardPage == 2) renderCardMoves();
  else renderCardProgress();

  // indicador de paginas + ayuda
  for (int i = 0; i < CARD_PAGES; i++) {
    int dx = CX - (CARD_PAGES - 1) * 13 + i * 26;
    if (i == cardPage) gfx->fillCircle(dx, 374, 5, UI_INK);
    else gfx->drawCircle(dx, 374, 4, UI_INK);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 398);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

// ---------- menu overlay ----------

// Row labels are built fresh each frame because two of them carry live counts.
static void menuRowLabel(int i, char *out, size_t n) {
  switch (i) {
    case 0: snprintf(out, n, "%s", T(S_STATS)); break;
    case 1: snprintf(out, n, "%s", T(S_BAG)); break;
    case 2: snprintf(out, n, T(S_POKEDEX_FMT), pet.registeredCount(), DEX_COUNT); break;
    case 3: snprintf(out, n, "%s", T(S_SETTINGS)); break;
    case 4: snprintf(out, n, "%s", T(S_RETIRE)); break;
    default: snprintf(out, n, "%s", T(S_CLOSE)); break;
  }
}

// Where a menu row is, asked of the firmware rather than restated.
//
// touch_test held the literal `104 + 16 + 22` next to a comment claiming it was
// MENU_ROW_Y(0) + 22 -- which it never was. It landed one pixel inside row 0
// and passed for that reason alone, until the panel gained a sixth row and the
// same tap started opening the BAG. A test that keeps its own copy of a layout
// proves the transcription; see CLAUDE.md on rpickPageCount() and
// uiButtonHeights(), which exist for exactly this.
int uiMenuRowCenterY(int i) { return MENU_ROW_Y(i) + MENU_ROW_H / 2; }

void drawMenu() {
  // dim the game behind the panel so the overlay reads as modal, and so it is
  // obvious that tapping the darkened area is a way out
  for (int y = 0; y < 466; y += 2)
    gfx->drawFastHLine(0, y, 466, gNight ? 0x0000 : 0x2104);

  gfx->fillRoundRect(MENU_X, MENU_Y, MENU_W, MENU_H, 18, UI_WHITE);
  gfx->drawRoundRect(MENU_X, MENU_Y, MENU_W, MENU_H, 18, UI_INK);

  for (int i = 0; i < MENU_ROWS; i++) {
    int y = MENU_ROW_Y(i);
    bool close = (i == MENU_ROWS - 1);
    bool dead = (i == 4 && !pet.canRetireNow());   // an egg or a companion
    gfx->fillRoundRect(MENU_X + 18, y, MENU_W - 36, MENU_ROW_H, 12,
                       close || dead ? UI_TRACK : UI_BG_DAY);
    gfx->drawRoundRect(MENU_X + 18, y, MENU_W - 36, MENU_ROW_H, 12, UI_INK);
    char lbl[28];
    menuRowLabel(i, lbl, sizeof(lbl));
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(lbl) * 6, y + MENU_ROW_H / 2 - 8);
    gfx->print(lbl);
  }
}

// ---------- who you are raising ----------

// Exchange the creature on the main screen with a stored one.
//
// A TRUE exchange: the live pet takes the slot the newcomer vacates, so this
// needs no free slot and nothing can be lost. Both records carry their full
// care state, so swapping away and back returns the creature exactly as it was
// rather than handing back a blanked copy -- which is the whole reason
// PartyMon grew a care block.
//
// An EGG is the one asymmetric case: it has nothing to bank, so the slot simply
// empties. That is what the old frozen BRING BACK did, and it is the only way
// this can cost you anything.
//
// switchTo() is called BEFORE either party write, and both are skipped if it
// reports its save failed. This used to be the other order -- bank the
// outgoing pet into the slot first, then switchTo() the incoming one -- and
// on real hardware that put the SAME creature in two places at once: the
// party write always landed, and a failed checkpoint write left the pet's
// own on-disk record still showing the OUTGOING pet as live, so a reboot
// before the next successful save reloaded it as live AND banked. Skipping
// both party writes on a failed switchTo() cannot lose the outgoing pet --
// it is still sitting in this pet's own fields in RAM, and the next
// successful save (the existing pendingSave/retryDue() machinery) persists
// whatever is currently live -- it can only cost the last few seconds of its
// care state if a crash lands in the narrow window before that catches up,
// which is the same trade every other save() caller already makes.
// Retried before giving up, rather than accepting the first failure as final
// -- saveHealthy()'s own rule is "a single short write can be a transient,
// three in a row is not coming back on its own", and focusSwap() used to not
// follow that rule at all. Real hardware showed these failures clearing up
// within the same session with nothing else changing, which is exactly the
// transient shape this retries for. Each attempt is a real flash write
// (~1s stall on this chip), so a genuinely broken NVS costs a few seconds of
// visible pause here -- a fair price for not orphaning a creature over it.
#define FOCUS_SWAP_RETRIES 3

void focusSwap(uint8_t slot) {
  if (slot >= PARTY_SLOTS) return;
  PartyMon incoming = party.slots[slot];   // by value: the slot is about to change
  if (incoming.empty()) return;
  if (tradeLocked(incoming)) { sfxPlay(SFX_DENY); return; }   // promised to a trade
  bool wasEgg = pet.isEgg();
  PartyMon outgoing = wasEgg ? PartyMon() : pet.toPartyMon();   // read BEFORE switchTo() overwrites it

  bool ok = false;
  for (uint8_t i = 0; i < FOCUS_SWAP_RETRIES && !ok; i++) ok = pet.switchTo(incoming);
  if (!ok) {
    // Roll back to what was live before, rather than leaving `incoming` on
    // screen with `outgoing` orphaned -- neither live nor banked anywhere,
    // recoverable only by a reboot landing on a stale checkpoint before the
    // next autosave overwrites it. This is a real bug that shipped: real
    // hardware left a starter unreachable through any UI path until reboot.
    // If THIS save also fails, RAM and disk already agree on `outgoing` --
    // it was never touched -- so nothing is lost either way, only another
    // entry in the existing pendingSave/retryDue() retry queue.
    Serial.println("focus swap: pet checkpoint failed after retries, rolling back");
    pet.switchTo(outgoing);
    return;
  }
  if (wasEgg) party.releaseAt(slot);
  else party.replaceAt(slot, outgoing);
}

// ---------- the bag ----------

// How many pages the field bag needs. One even when empty, so the screen can
// say so instead of drawing nothing and reading as a crash.
uint8_t bagPages() {
  uint8_t n = bag.distinctCount();
  return n ? (uint8_t)((n + BAG_PER_PAGE - 1) / BAG_PER_PAGE) : 1;
}

int uiBagRowCenterY(int i) { return BAG_ROW_Y(i) + 25; }

// A toast over the bag: what the last item did. Not a dialog -- using a vitamin
// is not a decision, and a confirmation for every tap would make training worse
// than the punching bag it competes with.
static char bagMsg[40] = "";
static uint32_t bagMsgUntil = 0;

static void bagSay(const char *fmt, const char *arg) {
  snprintf(bagMsg, sizeof(bagMsg), fmt, arg);
  bagMsgUntil = millis() + 2200;
}

// Applies a field item to the live pet. Returns false when the item was valid
// but had nothing to do -- a fully trained stat, say -- which the caller reports
// rather than silently consuming the item.
// THE vitamin rule (v3.91), for the live pet and a party creature alike: one
// training stat up by the item's amount, never past its IV-bound ceiling --
// exactly as the punching bag and a gym reward. An item that could push past
// trMaxFor() would make the IV roll decorative, which it must not be.
// False when the stat is already at its ceiling (the item is kept).
static bool vitaminInto(uint8_t k, uint8_t &trA, uint8_t &trD, uint8_t &trS,
                        uint8_t ivA, uint8_t ivD, uint8_t ivS) {
  const ItemEntry &e = itemEntry(k);
  if (e.category != IC_TRAIN) return false;
  uint8_t *cur;
  uint8_t cap;
  switch ((uint8_t)e.param) {
    case TRAIN_ATK: cur = &trA; cap = Pet::trMaxFor(ivA); break;
    case TRAIN_DEF: cur = &trD; cap = Pet::trMaxFor(ivD); break;
    default:        cur = &trS; cap = Pet::trMaxFor(ivS); break;
  }
  if (*cur >= cap) return false;
  uint16_t next = (uint16_t)*cur + e.amount;
  *cur = next > cap ? cap : (uint8_t)next;
  return true;
}
static bool bagUseOnPet(ItemKey k) {
  if (!vitaminInto(k, pet.trAtk, pet.trDef, pet.trSpe, pet.ivAtk, pet.ivDef, pet.ivSpe)) return false;
  pet.saveNow();
  return true;
}
// The same on a party creature, saved with the party. Not the PC: withdraw it.
bool vitaminOnParty(uint8_t k, uint8_t slot) {
  if (slot >= PARTY_SLOTS || party.slots[slot].empty() || tradeLocked(party.slots[slot])) return false;
  PartyMon m = party.slots[slot];
  if (!vitaminInto(k, m.trAtk, m.trDef, m.trSpe, m.ivAtk, m.ivDef, m.ivSpe)) return false;
  party.replaceAt(slot, m);
  return true;
}

void renderBag() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_BAG)) * 6, 40);
  gfx->print(T(S_BAG));

  uint8_t n = bag.distinctCount();
  uint8_t pages = bagPages();
  if (bagPage >= pages) bagPage = 0;
  const uint8_t *pmoves = nullptr; uint8_t pups = 0; const CreatureUid *puid = nullptr;
  bool picking = ppUpWho != PPUP_NONE && ppUpTarget(ppUpWho, &pmoves, &pups, &puid);
  if (ppUpWho != PPUP_NONE && !picking) ppUpWho = PPUP_NONE;   // the creature went
  bool ivPick = picking && itemEntry((ItemKey)ppPickItem).category == IC_IVCAP;
  if (ivPick) {
    // the BOTTLE CAP's IV (v4.08): the card's four, each with its value now
    static const StrId LBL[IVCAP_ROWS] = { S_STAT_ATK, S_STAT_DEF, S_STAT_SPE, S_STAT_VIT };
    gfx->fillRect(60, 30, 346, 30, UI_BG_DAY);
    gfx->setTextColor(UI_INK);
    gfx->setCursor(CX - (int)strlen(T(S_IVCAP_PICK)) * 6, 40);
    gfx->print(T(S_IVCAP_PICK));
    for (uint8_t r = 0; r < IVCAP_ROWS; r++) {
      uint8_t iv = ivCapValue(ppUpWho, r);
      bool can = iv < (uint8_t)itemEntry(IT_BOTTLECAP).param;
      int y = BAG_ROW_Y(r);
      gfx->fillRoundRect(76, y, 314, 50, 10, can ? UI_WHITE : UI_TRACK);
      gfx->drawRoundRect(76, y, 314, 50, 10, UI_INK);
      gfx->setTextColor(can ? UI_INK : 0x8410);
      gfx->setTextSize(2);
      gfx->setCursor(92, y + 17);
      gfx->print(T(LBL[r]));
      char b[10];
      snprintf(b, sizeof(b), T(S_IV_FMT), iv);
      gfx->setCursor(374 - (int)strlen(b) * 12, y + 17);
      gfx->print(b);
    }
  } else if (picking) {
    // PP UP's move (v3.92): the four slots, each with its PP and Ups so far
    gfx->fillRect(60, 30, 346, 30, UI_BG_DAY);
    gfx->setTextColor(UI_INK);
    gfx->setCursor(CX - (int)strlen(T(S_PPUP_PICK)) * 6, 40);
    gfx->print(T(S_PPUP_PICK));
    for (int s = 0; s < MOVE_SLOTS; s++) {
      uint8_t mv = pmoves[s];
      if (!mv || mv >= MOVE_COUNT) continue;
      uint8_t u = ppUpsAt(pups, s);
      // PP UP: room for another Up; ETHER (v3.94): PP to give back
      bool can = mv != MV_STRUGGLE &&
                 (ppPickItem == IT_ETHER ? ppLeftSlot(*puid, (uint8_t)s, mv, u) < ppMaxFor(mv, u)
                                         : u < PP_UPS_MAX);
      int y = BAG_ROW_Y(s);
      gfx->fillRoundRect(76, y, 314, 50, 10, can ? UI_WHITE : UI_TRACK);
      gfx->drawRoundRect(76, y, 314, 50, 10, UI_INK);
      gfx->setTextColor(can ? UI_INK : 0x8410);
      gfx->setTextSize(2);
      gfx->setCursor(92, y + 9);
      gfx->print(moveName(mv));
      // v4.22: say what the item WILL do, not only what the slot has.
      // PP UP / PP MAX: "PP 15/15 -> 18   PP UPS 0/3" (the max it would reach;
      // the PP left stays until a rest). ETHER: "PP 5/15 -> 15".
      uint8_t left = ppLeftSlot(*puid, (uint8_t)s, mv, u), mx = ppMaxFor(mv, u);
      char pl[48];
      int w;
      if (ppPickItem == IT_ETHER) {
        uint16_t to = (uint16_t)left + (uint16_t)itemEntry(IT_ETHER).param;
        if (to > mx) to = mx;
        w = can ? snprintf(pl, sizeof(pl), "%s %u/%u -> %u", T(S_PP), left, mx, (unsigned)to)
                : snprintf(pl, sizeof(pl), "%s %u/%u", T(S_PP), left, mx);
      } else {
        ItemKey k = itemPicksRow((ItemKey)ppPickItem) ? (ItemKey)ppPickItem : IT_PPUP;
        uint8_t to = (uint8_t)(u + itemEntry(k).amount);
        if (to > PP_UPS_MAX) to = PP_UPS_MAX;
        w = can ? snprintf(pl, sizeof(pl), "%s %u/%u -> %u   ", T(S_PP), left, mx, ppMaxFor(mv, to))
                : snprintf(pl, sizeof(pl), "%s %u/%u   ", T(S_PP), left, mx);
        if (w > 0 && w < (int)sizeof(pl))
          snprintf(pl + w, sizeof(pl) - w, T(S_PPUP_UPS_FMT), u, (unsigned)PP_UPS_MAX);
      }
      gfx->setTextSize(1);
      gfx->setCursor(92, y + 31);
      gfx->print(pl);
    }
  }
  if (!n && !picking) {
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setCursor(CX - (int)strlen(T(S_BAG_EMPTY)) * 6, CY - 8);
    gfx->print(T(S_BAG_EMPTY));
  }
  for (uint8_t i = 0; i < BAG_PER_PAGE && !picking; i++) {
    uint8_t idx = (uint8_t)(bagPage * BAG_PER_PAGE + i);
    if (idx >= n) break;
    ItemKey k = bag.keyAt(idx);
    int y = BAG_ROW_Y(i);
    bool usable = itemUsableInField(k);
    gfx->fillRoundRect(76, y, 314, 50, 10, usable ? UI_WHITE : UI_TRACK);
    gfx->drawRoundRect(76, y, 314, 50, 10, UI_INK);
    gfx->setTextColor(usable ? UI_INK : 0x8410);
    gfx->setTextSize(2);
    gfx->setCursor(92, y + 17);
    gfx->print(itemEntry(k).name);
    char cnt[8];
    snprintf(cnt, sizeof(cnt), "x%u", bag.count(k));
    gfx->setCursor(374 - (int)strlen(cnt) * 12, y + 17);
    gfx->print(cnt);
  }
  // No page number (v4.12): it sat at y 386 over the fifth row (344-394), and
  // the rim scrollbar uiChrome() draws already says which page this is.
  if (timerRunning(millis(), bagMsgUntil)) {
    gfx->fillRoundRect(66, CY - 26, 334, 52, 12, UI_WHITE);
    gfx->drawRoundRect(66, CY - 26, 334, 52, 12, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(bagMsg) * 6, CY - 8);
    gfx->print(bagMsg);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_BACK)) * 6, 414);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

// The Linking Cord, from the bag, on the live pet. Every decision is
// Pet::cordUse()'s; this only routes it. Used up only when it took.
void cordFromBag() {
  const char *name = itemEntry(IT_LINKCORD).name;
  switch (pet.cordUse()) {
    case Pet::CORD_SOLO:
      if (!pet.applyCord()) { sfxPlay(SFX_DENY); return; }
      bag.consume(IT_LINKCORD);
      sfxPlay(SFX_MEDAL);
      bagSay(T(S_ITEM_USED), name);
      return;
    case Pet::CORD_NEEDS_PARTNER:
      // KARRABLAST and SHELMET: pick who to link with on the party ring.
      bagOpen = false;
      partyOpen = true;
      partyDetail = 0;
      boxSwapFrom = 0;
      boxSel = 0;
      cordPick = true;
      sfxPlay(SFX_TAP);
      return;
    default:
      sfxPlay(SFX_DENY);
      bagSay("%s", T(S_ITEM_NOUSE));   // and the cord is kept
      return;
  }
}

// An evolution stone (or the Black Augurite) from the bag, on the live pet
// (v3.81). Every decision is Pet::stoneTarget()'s; it is spent only when the
// creature really evolves, and the bag closes so the evolution is seen.
// An X item's param indexes both the battle engine's stages and the stage
// names (v3.91): both lists must keep this order.
static_assert(SI_ATK == 0 && SI_DEF == 1 && SI_SPA == 2 && SI_SPD == 3 && SI_SPE == 4 &&
              S_ST_DEFENSE == S_ST_ATTACK + 1 && S_ST_SPATK == S_ST_ATTACK + 2 &&
              S_ST_SPDEF == S_ST_ATTACK + 3 && S_ST_SPEED == S_ST_ATTACK + 4,
              "X items: SI_* and S_ST_* must stay in the same order");
static_assert(IT_BLACKAUGURITE - IT_FIRESTONE + 1 == EVO_STONE_COUNT,
              "items.h's stones must follow EVO_STONES (dex.h), one for one");
void stoneFromBag(uint8_t k) {
  uint8_t stone = (uint8_t)itemEntry(k).param;
  if (!pet.useStone(stone)) {
    sfxPlay(SFX_DENY);
    bagSay("%s", T(S_ITEM_NOUSE));   // and the stone is kept
    return;
  }
  bag.consume(k);
  bagOpen = false;
}

// Nincada's shell (v3.82, plan § E6): when it becomes a Ninjask with a Poke
// Ball in the bag and room for one more, the ball is spent and a Shedinja --
// the same level, the same individual values, an ID of its own -- is stored
// like a catch. No ball or no room: only the Ninjask, as in the games.
void shedinjaCheck() {
  if (!pet.shedPending) return;
  pet.shedPending = false;
  const int16_t SHEDINJA = 292;
  if (!bag.count(IT_POKEBALL) || !roomFor(SHEDINJA) || !speciesShowable(SHEDINJA)) return;
  Pet t;
  t.dbgHatchAs(SHEDINJA, pet.shiny);
  t.ivAtk = pet.ivAtk; t.ivDef = pet.ivDef; t.ivSpe = pet.ivSpe; t.ivHp = pet.ivHp;
  t.ageMinutes = pet.ageMinutes;
  t.relearnFromLevel();
  PartyMon m = t.toPartyMon();
  m.uid = pet.mintUid();
  if (!storeNewCreature(m)) return;
  bag.consume(IT_POKEBALL);
  pet.saveNow();
}

// The partner pick. Returns to the bag either way, with a toast saying what
// happened; only a real pair spends the cord.
void cordPickTap(int16_t x, int16_t y) {
  if (partyPetSlotAt(x, y)) { sfxPlay(SFX_DENY); return; }   // the cord's own holder
  int i = partySlotAt(x, y);
  bool cancel = (y >= PARTYCLOSE_Y && y <= PARTYCLOSE_Y + PARTYCLOSE_H &&
                 x >= PARTYCLOSE_X && x <= PARTYCLOSE_X + PARTYCLOSE_W) || y < 34;
  if (i < 0 && !cancel) return;                       // a miss on the ring: nothing
  if (i >= 0 && (party.slots[i].empty() || tradeLocked(party.slots[i]))) { sfxPlay(SFX_DENY); return; }
  cordPick = false;
  partyOpen = false;
  bagOpen = true;
  if (cancel) { sfxPlay(SFX_TAP); return; }           // cord kept
  PartyMon m = party.slots[i];
  if (!pet.applyCordPair(m)) {
    sfxPlay(SFX_DENY);
    bagSay("%s", T(S_ITEM_NOUSE));
    return;
  }
  party.replaceAt((uint8_t)i, m);
  bag.consume(IT_LINKCORD);
  sfxPlay(SFX_MEDAL);
  bagSay(T(S_ITEM_USED), itemEntry(IT_LINKCORD).name);
}

// A vitamin's target (v3.91): the hub is the creature being raised, a slot a
// party creature. Back to the bag either way, with a toast; spent only when it
// took. Same cancel strip as the Linking Cord's partner pick.
void vitPickTap(int16_t x, int16_t y) {
  int i = partySlotAt(x, y);
  bool hub = partyHubAt(x, y) || (partyPetSlotAt(x, y) && !pet.isEgg());   // either is the live pet
  bool cancel = (y >= PARTYCLOSE_Y && y <= PARTYCLOSE_Y + PARTYCLOSE_H &&
                 x >= PARTYCLOSE_X && x <= PARTYCLOSE_X + PARTYCLOSE_W) || y < 34;
  if (i < 0 && !hub && !cancel) return;               // a miss on the ring: nothing
  if (i >= 0 && (party.slots[i].empty() || tradeLocked(party.slots[i]))) { sfxPlay(SFX_DENY); return; }
  uint8_t k = vitPick;
  vitPick = 0;
  partyOpen = false;
  bagOpen = true;
  if (!hub && i < 0) { sfxPlay(SFX_TAP); return; }   // cancelled: kept
  if (itemPicksRow(k)) {   // whose, then which move (or which IV)
    ppPickItem = k;
    ppUpWho = hub ? PPUP_LIVE : (uint8_t)i;
    sfxPlay(SFX_TAP);
    return;
  }
  bool took = hub ? bagUseOnPet(k) : vitaminOnParty(k, (uint8_t)i);
  if (!took) { sfxPlay(SFX_DENY); bagSay("%s", T(S_ITEM_NOUSE)); return; }
  bag.consume(k);
  sfxPlay(SFX_TAP);
  bagSay(T(S_ITEM_USED), itemEntry(k).name);
}

// The creature PP UP's move pick is about (v3.92): its moves and PP Ups. False
// if it is gone (an egg, an emptied slot).
static bool ppUpTarget(uint8_t who, const uint8_t **moves, uint8_t *ups, const CreatureUid **uid) {
  if (who == PPUP_LIVE) {
    if (pet.isEgg()) return false;
    *moves = pet.moves; *ups = pet.ppUps; *uid = &pet.uid;
    return true;
  }
  if (who >= PARTY_SLOTS || party.slots[who].empty()) return false;
  *moves = party.slots[who].moves; *ups = party.slots[who].reserved[1]; *uid = &party.slots[who].uid;
  return true;
}
// Up to `n` PP Ups on `slot` of the creature `who`, saved: PP UP is one, PP MAX
// (v4.08) as many as the slot has room for. False when the slot has no move or
// is already at PP_UPS_MAX (the item is kept). The one way they are applied.
bool ppUpsOn(uint8_t who, int slot, uint8_t n) {
  uint8_t ups, moves[MOVE_SLOTS];
  if (who == PPUP_LIVE) {
    if (pet.isEgg()) return false;
    ups = pet.ppUps;
    memcpy(moves, pet.moves, sizeof(moves));
  } else {
    if (who >= PARTY_SLOTS || party.slots[who].empty() || tradeLocked(party.slots[who])) return false;
    ups = party.slots[who].reserved[1];
    memcpy(moves, party.slots[who].moves, sizeof(moves));
  }
  uint8_t added = 0;
  while (added < n && ppUpAdd(ups, moves, slot)) added++;
  if (!added) return false;
  if (who == PPUP_LIVE) {
    pet.ppUps = ups;
    pet.saveNow();
  } else {
    PartyMon m = party.slots[who];
    m.reserved[1] = ups;
    party.replaceAt(who, m);
  }
  return true;
}
bool ppUpOn(uint8_t who, int slot) { return ppUpsOn(who, slot, 1); }

static uint8_t *ivCapField(uint8_t who, uint8_t row) {
  uint8_t *f[IVCAP_ROWS];
  if (who == PPUP_LIVE) {
    if (pet.isEgg()) return nullptr;
    f[0] = &pet.ivAtk; f[1] = &pet.ivDef; f[2] = &pet.ivSpe; f[3] = &pet.ivHp;
  } else {
    if (who >= PARTY_SLOTS || party.slots[who].empty()) return nullptr;
    PartyMon &m = party.slots[who];
    f[0] = &m.ivAtk; f[1] = &m.ivDef; f[2] = &m.ivSpe; f[3] = &m.ivHp;
  }
  return row < IVCAP_ROWS ? f[row] : nullptr;
}
// The IV a Bottle Cap row shows, 0xFF if the creature is gone.
uint8_t ivCapValue(uint8_t who, uint8_t row) {
  uint8_t *f = ivCapField(who, row);
  return f ? *f : 0xFF;
}
// A BOTTLE CAP (v4.08): the chosen IV of `who` to the item's param (31),
// saved. False when it is already there (the item is kept). Training is not
// touched: a higher IV only raises the ceiling trMaxFor() allows. The one way
// it is applied.
bool ivCapOn(uint8_t who, uint8_t row) {
  if (who != PPUP_LIVE && (who >= PARTY_SLOTS || tradeLocked(party.slots[who]))) return false;
  uint8_t to = (uint8_t)itemEntry(IT_BOTTLECAP).param;
  uint8_t cur = ivCapValue(who, row);
  if (cur == 0xFF || cur >= to) return false;
  if (who == PPUP_LIVE) {
    *ivCapField(who, row) = to;
    pet.saveNow();
  } else {
    PartyMon m = party.slots[who];
    uint8_t *f[IVCAP_ROWS] = { &m.ivAtk, &m.ivDef, &m.ivSpe, &m.ivHp };
    *f[row] = to;
    party.replaceAt(who, m);
  }
  return true;
}
// An ETHER on `slot` of `who` (v3.94): `param` PP back, never past the max.
// False when the move is full or there is none (the item is kept). Through the
// PP book, which is where spent PP lives -- the one way it is applied.
bool etherOn(uint8_t who, int slot) {
  const uint8_t *moves; uint8_t ups; const CreatureUid *uid;
  if (slot < 0 || slot >= MOVE_SLOTS || !ppUpTarget(who, &moves, &ups, &uid)) return false;
  if (who != PPUP_LIVE && tradeLocked(party.slots[who])) return false;
  uint8_t mv = moves[slot];
  if (!mv || mv >= MOVE_COUNT || mv == MV_STRUGGLE) return false;
  uint8_t left[MOVE_SLOTS];
  for (int s = 0; s < MOVE_SLOTS; s++)
    left[s] = moves[s] ? ppLeftSlot(*uid, (uint8_t)s, moves[s], ppUpsAt(ups, s)) : 0;
  uint8_t mx = ppMaxFor(mv, ppUpsAt(ups, slot));
  if (left[slot] >= mx) return false;
  uint16_t to = (uint16_t)left[slot] + (uint16_t)itemEntry(IT_ETHER).param;
  left[slot] = to > 255 ? 255 : (uint8_t)to;
  ppRecord(*uid, moves, left, ups);   // the book never records more than the max
  return true;
}
static void ppUpPickTap(int16_t x, int16_t y) {
  uint8_t who = ppUpWho;
  ItemKey k = itemPicksRow((ItemKey)ppPickItem) ? (ItemKey)ppPickItem : IT_PPUP;
  ppUpWho = PPUP_NONE;
  for (int s = 0; s < MOVE_SLOTS; s++) {
    int ry = BAG_ROW_Y(s);
    if (x < 76 || x > 390 || y < ry || y > ry + 50) continue;
    uint8_t c = itemEntry(k).category;
    bool ok = c == IC_ETHER ? etherOn(who, s)
            : c == IC_IVCAP ? ivCapOn(who, (uint8_t)s)
                            : ppUpsOn(who, s, itemEntry(k).amount);
    if (!ok) { sfxPlay(SFX_DENY); bagSay("%s", T(S_ITEM_NOUSE)); return; }
    bag.consume(k);
    sfxPlay(SFX_TAP);
    bagSay(T(S_ITEM_USED), itemEntry(k).name);
    return;
  }
  sfxPlay(SFX_TAP);   // anywhere else: cancelled, the item is kept
}

void bagTap(int16_t x, int16_t y) {
  if (ppUpWho != PPUP_NONE) { ppUpPickTap(x, y); return; }
  uint8_t n = bag.distinctCount();
  for (uint8_t i = 0; i < BAG_PER_PAGE; i++) {
    uint8_t idx = (uint8_t)(bagPage * BAG_PER_PAGE + i);
    if (idx >= n) break;
    int ry = BAG_ROW_Y(i);
    if (x < 76 || x > 390 || y < ry || y > ry + 50) continue;
    ItemKey k = bag.keyAt(idx);
    if (!itemUsableInField(k) || pet.isEgg()) { sfxPlay(SFX_DENY); return; }
    if (k == IT_LINKCORD) { cordFromBag(); return; }
    if (itemEntry(k).category == IC_STONE) { stoneFromBag(k); return; }
    if (itemPicksRow(k) && !party.count()) {
      ppPickItem = k;
      ppUpWho = PPUP_LIVE;                 // no party: straight to the live pet's moves
      sfxPlay(SFX_TAP);
      return;
    }
    if ((itemEntry(k).category == IC_TRAIN || itemPicksRow(k)) && party.count()) {
      // a vitamin with a party to choose from (v3.91): who gets it, on the ring
      bagOpen = false;
      partyOpen = true;
      partyDetail = 0;
      boxSwapFrom = 0;
      boxSel = 0;
      vitPick = k;
      sfxPlay(SFX_TAP);
      return;
    }
    if (!bagUseOnPet(k)) { sfxPlay(SFX_DENY); bagSay("%s", T(S_ITEM_NOUSE)); return; }
    bag.consume(k);
    sfxPlay(SFX_TAP);
    bagSay(T(S_ITEM_USED), itemEntry(k).name);
    return;
  }
  bagOpen = false;   // anywhere else closes, like every other list screen
}

// ---------- the Poke Mart ----------
//
// 1 pedometer step = $1 (Pet::addSteps()), spent here on the real games' own
// Poke Mart prices (see items.h). The catalogue is DERIVED from itemEntry().price
// rather than a second list kept here -- the same reasoning as the bag's
// weighted drop table, so a future item only needs a price to appear.

// SELL's rows (v3.90): what the bag holds that the Mart buys, in bag order.
uint8_t martSellCount() {
  uint8_t n = 0, d = bag.distinctCount();
  for (uint8_t i = 0; i < d; i++) if (itemSellPrice(bag.keyAt(i))) n++;
  return n;
}
// (uint8_t is an ItemKey: the emulator's generated prototypes sit above items.h)
uint8_t martSellAt(uint8_t idx) {
  uint8_t d = bag.distinctCount();
  for (uint8_t i = 0; i < d; i++) {
    ItemKey k = bag.keyAt(i);
    if (!itemSellPrice(k)) continue;
    if (!idx) return k;
    idx--;
  }
  return ITEM_NONE;
}
// The BUY | SELL switch is the title pill (v3.90): 0 = BUY, 1 = SELL, -1 = not on it.
#define MART_TAB_Y 28
#define MART_TAB_H 54
int martTabAt(int16_t x, int16_t y) {
  if (y < MART_TAB_Y || y > MART_TAB_Y + MART_TAB_H || x < 78 || x > 388) return -1;
  return x < CX ? 0 : 1;
}

// The Mart's rows: BUY is every item with a price, then today's TMs (tms.h);
// SELL is martSellAt(). One count, one row lookup, so drawing and tapping
// cannot disagree.
static uint8_t martTmRow[MART_TM_PER_DAY];
static uint8_t martRowCount() {
  if (martSelling) return martSellCount();
  return (uint8_t)(martSellableCount() + martTmToday(pet, pet.today(), martTmRow));
}
// The row's TM (a move index) if it is a TM row, else 0.
static uint8_t martRowTm(uint8_t idx) {
  if (martSelling) return 0;
  uint8_t items = martSellableCount();
  uint8_t k = martTmToday(pet, pet.today(), martTmRow);
  return (idx >= items && idx < items + k) ? martTmRow[idx - items] : 0;
}

uint8_t martPages() {
  uint8_t n = martRowCount();
  return n ? (uint8_t)((n + MART_PER_PAGE - 1) / MART_PER_PAGE) : 1;
}

// The most of an item one purchase can take: what the bag has room for (a
// stack holds BAG_STACK_MAX) and what the wallet can pay for. 0 = none at all.
uint8_t martQtyMax(uint8_t k) {
  uint32_t p = itemEntry(k).price;
  if (!p) return 0;
  uint8_t have = bag.count(k);
  uint32_t room = have >= BAG_STACK_MAX ? 0 : (uint32_t)(BAG_STACK_MAX - have);
  uint32_t afford = pet.wallet / p;
  return (uint8_t)(room < afford ? room : afford);
}
// The buy dialog's - (which 0) and + (which 1) buttons, drawn and tapped from
// here, and its taller panel's top.
#define MART_QTY_PANEL_Y 96
#define MART_QTY_Y 132
#define MART_QTY_H 52
#define MART_QTY_W 80
void martQtyRect(int which, int *x, int *y, int *w, int *h) {
  *x = which ? CONFIRM_BTN_X + CONFIRM_BTN_W - MART_QTY_W : CONFIRM_BTN_X;
  *y = MART_QTY_Y; *w = MART_QTY_W; *h = MART_QTY_H;
}
static_assert(MART_QTY_Y + MART_QTY_H + 16 <= CONFIRM_B1_Y, "the cost line fits above YES");
// The most of k one sale can take: what the bag holds and what the wallet has
// room for below its cap (money past it would be thrown away). 0 = none.
uint8_t martSellMax(uint8_t k) {
  uint32_t p = itemSellPrice(k);
  if (!p || pet.wallet >= Pet::WALLET_CAP) return 0;
  uint32_t room = (Pet::WALLET_CAP - pet.wallet) / p;
  uint8_t have = bag.count(k);
  return (uint8_t)(room < have ? room : have);
}
// An item dialog (buying or selling) carries a quantity; a TM does not.
static bool martQtyDialog() { return martConfirmItem && !martConfirmTm; }
// THE limit for the dialog's + button, its YES and the row tap.
static uint8_t martQtyLimit() {
  return martConfirmSell ? martSellMax(martConfirmItem) : martQtyMax(martConfirmItem);
}

void renderMart() {
  int h = sceneHour();
  gNight = pet.sleeping || h < 6 || h >= 20;
  drawScene(pet.isEgg() ? 0 : DEX_TBL[pet.speciesId].biome, millis(), gNight);

  // BUY | SELL (v3.90): the title pill is the switch, the active half filled
  gfx->fillRoundRect(78, MART_TAB_Y, 310, MART_TAB_H, 14, UI_BG_DAY);
  gfx->fillRoundRect(martSelling ? CX : 78, MART_TAB_Y, 155, MART_TAB_H, 14, UI_INK);
  gfx->drawRoundRect(78, MART_TAB_Y, 310, MART_TAB_H, 14, UI_INK);
  for (int t = 0; t < 2; t++) {
    const char *lab = T(t ? S_MART_TAB_SELL : S_MART_TAB_BUY);
    bool on = (t == 1) == martSelling;
    int ts = strlen(lab) <= 7 ? 3 : 2;
    gfx->setTextColor(on ? UI_WHITE : UI_INK);
    gfx->setTextSize(ts);
    gfx->setCursor((t ? CX + 77 : 78 + 77) - (int)strlen(lab) * 3 * ts, MART_TAB_Y + (ts == 3 ? 16 : 20));
    gfx->print(lab);
  }

  // Wallet is bold (size 4) and, unlike the title, sits directly on the night
  // scene rather than a light pill -- inkColor() is what the main screen's own
  // text uses to stay legible after dark, and these three lines need the same
  // switch since nothing behind them does it for them.
  uint16_t ink = inkColor();
  char wl[24];
  snprintf(wl, sizeof(wl), T(S_WALLET_FMT), (unsigned long)pet.wallet);
  gfx->setTextColor(ink);
  gfx->setTextSize(4);
  gfx->setCursor(CX - (int)strlen(wl) * 12, 116);
  gfx->print(wl);

  gfx->setTextSize(2);
  gfx->setTextColor(ink);
  gfx->setCursor(CX - (int)strlen(T(S_MART_RATE)) * 6, 156);
  gfx->print(T(S_MART_RATE));
  char sv[64];
  snprintf(sv, sizeof(sv), T(S_MART_STEPS_FMT), (unsigned long)pet.stepsTotal);
  gfx->setCursor(CX - (int)strlen(sv) * 6, 176);
  gfx->print(sv);

  uint8_t n = martRowCount();
  uint8_t pages = martPages();
  if (martPage >= pages) martPage = 0;
  for (uint8_t i = 0; i < MART_PER_PAGE; i++) {
    uint8_t idx = (uint8_t)(martPage * MART_PER_PAGE + i);
    if (idx >= n) break;
    uint8_t tm = martRowTm(idx);
    ItemKey k = tm ? ITEM_NONE : (martSelling ? martSellAt(idx) : martKeyAt(idx));
    uint32_t price = tm ? tmPrice(tm) : martSelling ? itemSellPrice(k) : itemEntry(k).price;
    // SELL: green unless the money would not fit in the wallet
    bool afford = martSelling ? pet.wallet + price <= Pet::WALLET_CAP : pet.wallet >= price;
    int y = MART_ROW_Y(i);
    // Green when affordable, matching Settings' SND ON pill (UI_BAR_OK /
    // UI_BG_DAY); grey/dimmed otherwise, matching the bag's unusable rows.
    gfx->fillRoundRect(76, y, 314, 50, 10, afford ? UI_BAR_OK : UI_TRACK);
    gfx->drawRoundRect(76, y, 314, 50, 10, UI_INK);
    gfx->setTextColor(afford ? UI_BG_DAY : 0x8410);
    gfx->setTextSize(2);
    if (tm) {
      // "TM" small, then the move's name; a long localized name drops a size
      // so it never runs into the price
      gfx->setTextSize(1);
      gfx->setCursor(90, y + 21);
      gfx->print("TM");
      const char *nm = moveName(tm);
      gfx->setTextSize(strlen(nm) > 12 ? 1 : 2);
      gfx->setCursor(106, strlen(nm) > 12 ? y + 21 : y + 17);
      gfx->print(nm);
      gfx->setTextSize(2);
    } else {
      gfx->setCursor(92, y + 17);
      gfx->print(itemEntry(k).name);
      if (martSelling) {                    // how many the bag holds
        char cnt[8];
        snprintf(cnt, sizeof(cnt), " x%u", bag.count(k));   // fits beside the longest name
        gfx->print(cnt);
      }
    }
    char pr[12];
    snprintf(pr, sizeof(pr), "$%lu", (unsigned long)price);
    gfx->setCursor(374 - (int)strlen(pr) * 12, y + 17);
    gfx->print(pr);
  }
  if (!n) {                               // SELL with nothing the Mart buys
    gfx->setTextColor(ink);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(T(S_MART_NOTHING)) * 6, MART_ROW_Y(0) + 17);
    gfx->print(T(S_MART_NOTHING));
  }
  if (pages > 1) {
    char pg[12];
    snprintf(pg, sizeof(pg), "%u/%u", martPage + 1, pages);
    gfx->setTextColor(ink);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(pg) * 6, 386);
    gfx->print(pg);
  }
  gfx->setTextColor(ink);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_BACK)) * 6, 414);
  gfx->print(T(S_BACK));

  // Asked before it happens -- what the choice costs is on screen before the
  // tap, same rule as the release/retire dialogs.
  if (martConfirmItem || martConfirmTm) {
    char nm[32], q[48];
    if (martConfirmTm) snprintf(nm, sizeof(nm), "TM %s", moveName(martConfirmTm));
    else snprintf(nm, sizeof(nm), "%s", itemEntry(martConfirmItem).name);
    snprintf(q, sizeof(q), T(martConfirmSell ? S_MART_SELL_Q : S_MART_BUY_Q), nm);
    char cost[24];
    if (martConfirmSell)
      snprintf(cost, sizeof(cost), T(S_MART_PAYS_FMT), (unsigned long)itemSellPrice(martConfirmItem));
    else
      snprintf(cost, sizeof(cost), T(S_MART_PRICE_FMT),
               (unsigned long)(martConfirmTm ? tmPrice(martConfirmTm) : itemEntry(martConfirmItem).price));
    if (martQtyDialog()) {
      // A taller panel with the quantity between the question and YES/NO,
      // which stay where every other confirm has them.
      if (martConfirmSell)
        snprintf(cost, sizeof(cost), T(S_MART_PAYS_FMT),
                 (unsigned long)itemSellPrice(martConfirmItem) * martQty);
      else
        snprintf(cost, sizeof(cost), T(S_MART_PRICE_FMT),
                 (unsigned long)itemEntry(martConfirmItem).price * martQty);
      int ph = CONFIRM_Y + CONFIRM_H - MART_QTY_PANEL_Y;
      gfx->fillRoundRect(CONFIRM_X, MART_QTY_PANEL_Y, CONFIRM_W, ph, 16, UI_WHITE);
      gfx->drawRoundRect(CONFIRM_X, MART_QTY_PANEL_Y, CONFIRM_W, ph, 16, UI_INK);
      int qs = (int)strlen(q) * 12 <= CONFIRM_W - 16 ? 2 : 1;
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(qs);
      gfx->setCursor(CX - (int)strlen(q) * 3 * qs, MART_QTY_PANEL_Y + 12);
      gfx->print(q);
      uint8_t mx = martQtyLimit();
      for (int w = 0; w < 2; w++) {
        int bx, by, bw, bh;
        martQtyRect(w, &bx, &by, &bw, &bh);
        bool live = w ? martQty < mx : martQty > 1;
        gfx->fillRoundRect(bx, by, bw, bh, 12, live ? UI_BAR_OK : UI_TRACK);
        gfx->setTextColor(live ? UI_WHITE : UI_INK_SOFT);
        gfx->setTextSize(3);
        gfx->setCursor(bx + bw / 2 - 9, by + bh / 2 - 11);
        gfx->print(w ? "+" : "-");
      }
      char qn[8];
      snprintf(qn, sizeof(qn), "x%u", (unsigned)martQty);
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(3);
      gfx->setCursor(CX - (int)strlen(qn) * 9, MART_QTY_Y + MART_QTY_H / 2 - 11);
      gfx->print(qn);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(cost) * 6, MART_QTY_Y + MART_QTY_H + 2);
      gfx->print(cost);
      gfx->fillRoundRect(CONFIRM_BTN_X, CONFIRM_B1_Y, CONFIRM_BTN_W, CONFIRM_BTN_H, 12, UI_BAR_OK);
      gfx->setTextColor(UI_WHITE);
      gfx->setCursor(CX - (int)strlen(T(S_YES)) * 6, CONFIRM_B1_Y + 18);
      gfx->print(T(S_YES));
      gfx->fillRoundRect(CONFIRM_BTN_X, CONFIRM_B2_Y, CONFIRM_BTN_W, CONFIRM_BTN_H, 12, UI_TRACK);
      gfx->setTextColor(UI_INK);
      gfx->setCursor(CX - (int)strlen(T(S_NO)) * 6, CONFIRM_B2_Y + 18);
      gfx->print(T(S_NO));
    } else {
      drawConfirmPanel(q, cost, nullptr, UI_INK_SOFT,
                       T(S_YES), UI_BAR_OK, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
    }
  }
  uiChrome();
  gfx->flush();
}

// Sells one of k for itemSellPrice(k). The item goes first and the money after
// (each saved): a power cut between them loses one sale, never duplicates
// money. Refused when the Mart does not buy it, the bag has none, or the money
// would overflow the wallet (it would be thrown away at the cap).
// martSellMany() sells n at once on the same terms: all of them or none.
bool martSellMany(uint8_t k, uint8_t n) {
  if (!n || n > martSellMax(k)) return false;
  if (!bag.consume(k, n)) return false;
  pet.earnMoney(itemSellPrice(k) * n);
  pet.saveNow();
  return true;
}
bool martSellOne(uint8_t k) { return martSellMany(k, 1); }

void martTap(int16_t x, int16_t y) {
  if (martConfirmItem || martConfirmTm) {
    int b1Top, b1Bot, b2Top, b2Bot;
    uiConfirmRects(&b1Top, &b1Bot, &b2Top, &b2Bot);
    bool inX = (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W);
    if (martQtyDialog()) {
      for (int w = 0; w < 2; w++) {   // - and +, a little larger than drawn
        int bx, by, bw, bh;
        martQtyRect(w, &bx, &by, &bw, &bh);
        if (x < bx - 6 || x > bx + bw + 6 || y < by - 6 || y > by + bh + 6) continue;
        uint8_t mx = martQtyLimit();
        if (w ? martQty < mx : martQty > 1) { martQty = (uint8_t)(martQty + (w ? 1 : -1)); sfxPlay(SFX_TAP); }
        else sfxPlay(SFX_DENY);
        return;
      }
    }
    if (inX && y >= b1Top && y <= b1Bot && martConfirmSell) {   // YES, sell
      // martSellMany() is the one way items are sold (the bot uses it too)
      sfxPlay(martSellMany(martConfirmItem, martQty) ? SFX_TAP : SFX_DENY);
      martConfirmItem = ITEM_NONE;
      martConfirmSell = false;
    } else if (inX && y >= b1Top && y <= b1Bot) {    // YES
      uint8_t qty = martConfirmTm ? 1 : martQty;
      uint32_t price = martConfirmTm ? tmPrice(martConfirmTm)
                                     : itemEntry(martConfirmItem).price * qty;
      // a TM already owned (bought, then a drop arrived) is not charged twice,
      // and nothing is charged for what the bag has no room for
      if (martConfirmTm && pet.hasTm(martConfirmTm)) {
        sfxPlay(SFX_DENY);
      } else if (!martConfirmTm && qty > martQtyMax(martConfirmItem)) {
        sfxPlay(SFX_DENY);
      } else if (pet.spendWallet(price)) {
        if (martConfirmTm) pet.giveTm(martConfirmTm);
        else bag.add(martConfirmItem, qty);
        sfxPlay(SFX_TAP);
      } else {
        sfxPlay(SFX_DENY);   // the wallet moved between the tap and the confirm
      }
      martConfirmItem = ITEM_NONE;
      martConfirmTm = 0;
    } else if (inX && y >= b2Top && y <= b2Bot) {     // NO
      martConfirmItem = ITEM_NONE;
      martConfirmTm = 0;
      martConfirmSell = false;
    }
    return;
  }
  int tab = martTabAt(x, y);
  if (tab >= 0) {
    martSelling = tab == 1;
    martPage = 0;
    sfxPlay(SFX_TAP);
    return;
  }
  uint8_t n = martRowCount();
  for (uint8_t i = 0; i < MART_PER_PAGE; i++) {
    uint8_t idx = (uint8_t)(martPage * MART_PER_PAGE + i);
    if (idx >= n) break;
    int ry = MART_ROW_Y(i);
    if (x < 76 || x > 390 || y < ry || y > ry + 50) continue;
    uint8_t tm = martRowTm(idx);
    if (martSelling) {
      ItemKey k = martSellAt(idx);
      if (!martSellMax(k)) { sfxPlay(SFX_DENY); return; }
      martQty = 1;
      martConfirmItem = k;
      martConfirmSell = true;
      sfxPlay(SFX_TAP);
      return;
    }
    uint32_t price = tm ? tmPrice(tm) : itemEntry(martKeyAt(idx)).price;
    if (pet.wallet < price) { sfxPlay(SFX_DENY); return; }
    if (!tm && !martQtyMax(martKeyAt(idx))) { sfxPlay(SFX_DENY); return; }   // the bag holds 99
    martQty = 1;
    if (tm) martConfirmTm = tm;
    else martConfirmItem = martKeyAt(idx);
    sfxPlay(SFX_TAP);
    return;
  }
  // Anywhere else, including the "tap: back" label, returns to the pet --
  // same affordance the bag screen's own "anywhere else closes" gives, just
  // going to the pet tile instead of closing a modal since the Mart is on
  // the tile axis.
  uiTileGo(TILE_PET);
}

// ---------- wild encounters ----------

// Rolls a whole wild individual and opens the fight.
//
// The species, the level band, the tier and the shiny roll are all decided
// HERE and remembered, because a capture has to hand back the creature that was
// actually fought. Re-rolling any of it at capture time would mean the thing
// you caught was not the thing on screen.
bool startWildBattle(uint8_t region, bool hard) {
  if (pet.isEgg() || pet.ceremony != CER_NONE) return false;
  if (!exploreRegionAllowed(region)) return false;
  int16_t dex = 0;
  uint8_t lvl = 1;
  int legend = -1;
  int fixed = -1;
  int swarm = -1;
  bool safari = false;
  wildCheated = false;
  wildAreaNow = WILD_NO_AREA;
  if (wildRegionHasAreas(region)) {
    // A region with areas draws from the one the player chose, weighted by the
    // game's own encounter rates, at the level band its gym ladder sets.
    // Difficulty does not touch either: hard is the smart AI (btlHard below).
    uint16_t area = exploreAreaOf(region);
    if (area == WILD_NO_AREA || !wildAreaUnlocked(area, pet)) return false;
    wildAreaNow = area;
    safari = wildAreaMode(area) == WILD_MODE_SAFARI;
    // A legendary first: its guaranteed meeting at home, or the rare repeat.
    // It is MET as the fight starts, and saved then: wild battles end in half a
    // dozen places (caught, fled, ran, fainted, won), and one start is a single
    // place to get right. A power cut mid-fight costs the guarantee, never the
    // legendary -- the rare repeat still applies.
    // No legendary in a Safari area: a fight you cannot fight is no meeting
    // (gen_wild.py refuses a home there; this keeps out the roamers and the
    // cheat's legendary too, which waits for the next ordinary area).
    if (wildAskTake) {   // YES to the question: the encounter already drawn
      legend = wildAsk.legend; fixed = wildAsk.fixed; wildCheated = wildAsk.cheated;
    } else {
      legend = (cheatLegendNext && !safari) ? wildLegendForced(region, pet) : -1;
      if (legend >= 0) { cheatLegendNext = false; wildCheated = true; }   // the CHEAT's meeting
      else if (!safari) legend = wildLegendFor(area, pet, (uint32_t)random(65536) * 31u + random(31));
      // Then a fixed one-off (v3.77), the same way: its guaranteed meeting, or
      // the rare repeat until caught.
      // A certain meeting outranks a rare repeat: a legendary's first meeting,
      // then a one-off's, then either's repeat (a legendary's first).
      if (!safari && !wildCheated && (legend < 0 || pet.legendMet((uint8_t)legend))) {
        int f = wildFixedFor(area, pet, (uint32_t)random(65536) * 31u + random(31));
        if (f >= 0 && (legend < 0 || !pet.fixedMet((uint8_t)f))) { fixed = f; legend = -1; }
      }
    }
    if (legend >= 0) {
      dex = wildLegendDex((uint8_t)legend);
      lvl = wildLegendLevel((uint8_t)legend);
    } else if (fixed >= 0) {
      dex = wildFixedDex((uint8_t)fixed);
      lvl = wildFixedLevel((uint8_t)fixed);
    } else if ((swarm = wildSwarmAt(area, pet)) >= 0 && !safari &&
               wildSwarmTakes((uint8_t)swarm, (uint16_t)random(1000))) {
      // Today's swarm (v3.78) takes its share of the area's encounters.
      dex = wildSwarmDex((uint8_t)swarm);
      lvl = wildSwarmLevel((uint8_t)swarm, (uint32_t)random(65536));
    } else {
      dex = wildAreaPick(area, wildTimeBand(exploreHour()), pet,
                         (uint32_t)random(65536) * 31u + random(31));
      if (!dex) return false;   // nothing live: the area reads NEEDS PACK
      lvl = wildAreaLevel(area, dex, (uint32_t)random(65536));
    }
    wildAskTake = false;
    // Only a CERTAIN first meeting asks (owner, v4.20): a rare repeat of a
    // creature already met is an ordinary encounter and starts at once.
    bool firstMeeting = (legend >= 0 && !pet.legendMet((uint8_t)legend)) ||
                        (fixed >= 0 && !pet.fixedMet((uint8_t)fixed));
    if (wildAskFirst && firstMeeting) {
      // Asked first: nothing is spent or marked until YES.
      if (wildCheated) cheatLegendNext = true;   // NO must not use up the cheat
      wildAsk = { true, region, hard, dex, lvl, (int8_t)legend, (int8_t)fixed, wildCheated };
      wildCheated = false;
      return false;
    }
  } else {
    // A region whose areas have not landed yet keeps the region-wide pool.
    uint8_t tier = wildTierForRoll((uint8_t)random(100));
    dex = wildPickSpecies(region, tier, (uint32_t)random(65536) * 31u + random(31));
    // A tier can be empty when only some packs are installed -- Kanto has no
    // R_LEGENDARIO gap, but a future region might. Fall back rather than refusing
    // the encounter, since "nothing happened" reads as a broken button.
    if (!dex) dex = wildPickSpecies(region, R_COMUN, random(65536));
    if (!dex) return false;
    uint8_t lo = wildLevelMin(pet.level());
    uint8_t hi = wildLevelMax(pet.level());
    lvl = (uint8_t)(lo + random(hi - lo + 1));
  }
  wildDex = dex;
  wildLvl = lvl;
  wildLegend = (int8_t)legend;
  wildFixed = (int8_t)fixed;
  for (int i = 0; i < 4; i++) wildIv[i] = (uint8_t)(8 + random(24));
  // Bonus 0: nothing in this build earns one yet, so every wild shiny is the
  // flat 1/4096. The parameter stays because it is where a farewell reward
  // would land, and wild_test already pins the curve it would follow.
  wildShiny = wildShinyForRoll((uint32_t)random(WILD_SHINY_SCALE), 0);
  if (fixed >= 0 && wildFixedShiny((uint8_t)fixed)) wildShiny = true;   // the red Gyarados
  wildApplyShiny(wildShiny, wildIv[0], wildIv[1], wildIv[2], wildIv[3]);
  wildCaught = false;
  wildDropN = 0;

  if (safari) {
    // No team: nothing of yours fights, so nothing is spent -- no energy, no
    // PP -- and btlYou stays an empty stand-in the screen never draws.
    btlSquadN = 0;
    btlSquadAt = 0;
    btlYou = Combatant();
    btlPetIn = false;
  } else {
    buildWildSquad();
    if (!btlSquadN) return false;
  }
  if (legend >= 0 && !pet.legendMet((uint8_t)legend)) {
    pet.setLegendMet((uint8_t)legend);   // the guaranteed meeting is spent
    pet.saveNow();
  }
  if (fixed >= 0 && !pet.fixedMet((uint8_t)fixed)) {
    pet.setFixedMet((uint8_t)fixed);     // the same, for a fixed one-off
    pet.saveNow();
  }

  // Built through Pet like every other opponent, so it uses the same stat
  // formula and the same learnset-driven moveset the player's creature does.
  Pet foe;
  foe.dbgHatchAs(dex, wildShiny);
  foe.ivAtk = wildIv[0]; foe.ivDef = wildIv[1];
  foe.ivSpe = wildIv[2]; foe.ivHp = wildIv[3];
  foe.ageMinutes = (uint32_t)(wildLvl ? wildLvl - 1 : 0) * MINUTES_PER_LEVEL;
  foe.rollWildMoves();         // four at random, not its best four (v3.55)
  combatantFromPet(btlFoe, foe);
  btlFoe.shiny = wildShiny;

  btlWild = true;
  btlSafari = safari;
  if (safari) safariBegin(btlSafariSt, dex, wildSafariRules(exploreAreaOf(region)));
  btlLink = false;   // never a leftover from a LAN fight that closed some other way
  btlZone = false;
  btlHall = false;
  btlLink = false;
  btlTrainer = -1;
  btlHard = hard;
  btlFoeAt = 0;
  btlFoeSent = 1;
  btlFoeSquadN = 0;
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlBagPage = 0;
  btlWinUntil = 0;
  btlWinPending = false;
  btlLost = false;
  btlSwapDue = 0;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHideReset(0); btlHideReset(1);
  btlRunAsk = false;
  btlMasterAsk = false;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(btlMusic(false));
  btlLungeUntil[0] = btlLungeUntil[1] = 0;
  btlHitUntil[0] = btlHitUntil[1] = 0;
  btlFixScene();
  battleOpen = true;
  btlSay(T(S_WILD_MET), DEX_TBL[dex].name);
  return true;
}

// Gives an ID to every creature that has none: the live pet, the six, the box
// and a handover still waiting for a slot. Those are records from before IDs
// existed (v3.30 and earlier), so each is treated as having started on this
// board -- which, on the board it was raised on, it did.
//
// Every ordinary path mints its own ID when the creature is made (hatch(), a
// wild catch, the debug PARTY fill); this is the safety net for what is already
// saved, and run_once by construction, since a record that has an ID is left
// alone. Saved only if something changed, so a normal boot writes nothing.
int backfillUids() {
  int given = 0;
  bool partyDirty = false, boxDirty = false;
  if (!pet.isEgg() && !pet.uid.valid()) { pet.uid = pet.mintUid(); given++; }
  if (!pet.endedMon.empty() && !pet.endedMon.uid.valid()) {
    pet.endedMon.uid = pet.mintUid();
    given++;
  }
  for (auto &m : party.slots)
    if (!m.empty() && !m.uid.valid()) { m.uid = pet.mintUid(); given++; partyDirty = true; }
  for (auto &m : party.box)
    if (!m.empty() && !m.uid.valid()) { m.uid = pet.mintUid(); given++; boxDirty = true; }
  if (!given) return 0;
  // The pet checkpoint first: it carries the counter, so once it lands no
  // serial handed out above can be handed out again by this save.
  pet.saveNow();
  if (partyDirty) party.save();
  if (boxDirty) party.boxSave();
  Serial.printf("ids: gave %d creature(s) an ID\n", given);
  return given;
}

// v3.97: every Ditto from before v3.96 knows nothing (TRANSFORM was not in the
// move list), wherever it is stored. At boot each one with an empty moveset --
// the live pet, the waiting handover, the party, the leftovers and Bill's PC --
// gets the TRANSFORM it learns at level 1, so nobody has to raise it first to
// find out. A Ditto that already knows a move is left alone. Idempotent.
static bool dittoMoveless(int16_t dex, const uint8_t *mv) {
  if (dex != 132) return false;
  for (int i = 0; i < MOVE_SLOTS; i++) if (mv[i]) return false;
  return true;
}
int backfillTransform() {
  int given = 0;
  bool partyDirty = false, boxDirty = false;
  if (!pet.isEgg() && dittoMoveless(pet.speciesId, pet.moves)) { pet.moves[0] = MV_TRANSFORM; given++; pet.saveNow(); }
  if (!pet.endedMon.empty() && dittoMoveless(pet.endedMon.dex, pet.endedMon.moves)) {
    pet.endedMon.moves[0] = MV_TRANSFORM; given++; pet.saveNow();
  }
  for (auto &m : party.slots)
    if (!m.empty() && dittoMoveless(m.dex, m.moves)) { m.moves[0] = MV_TRANSFORM; given++; partyDirty = true; }
  for (auto &m : party.box)
    if (!m.empty() && dittoMoveless(m.dex, m.moves)) { m.moves[0] = MV_TRANSFORM; given++; boxDirty = true; }
  if (partyDirty) party.save();
  if (boxDirty) party.boxSave();
  if (pcAvailable())
    for (uint8_t i = 0; i < PC_PER_SPECIES; i++) {
      PartyMon m;
      if (!pcGet(132, i, m) || !dittoMoveless(m.dex, m.moves)) continue;
      m.moves[0] = MV_TRANSFORM;
      if (pcReplace(132, i, m)) given++;
    }
  if (given) Serial.printf("moves: %d Ditto learned TRANSFORM\n", given);
  return given;
}

// The wild creature as a storable record. It goes through the same PartyMon the
// party and box already hold, so a caught creature is a first-class member the
// moment it lands: it can be swapped in, raised, evolved and battled with.
PartyMon wildToPartyMon() {
  PartyMon m;
  m.dex = wildDex;
  m.level = wildLvl;
  m.ivAtk = wildIv[0]; m.ivDef = wildIv[1];
  m.ivSpe = wildIv[2]; m.ivHp = wildIv[3];
  m.shiny = wildShiny ? 1 : 0;
  for (int i = 0; i < MOVE_SLOTS; i++) m.moves[i] = btlFoe.moves[i];
  // A caught creature has real care state from the start rather than being a
  // v0 record, so switching to it does not reset a creature that was never
  // banked in the first place. Its age IS its level: nothing raised it.
  m.stateVersion = 1;
  m.ageMinutes = (uint32_t)(wildLvl ? wildLvl - 1 : 0) * MINUTES_PER_LEVEL;
  m.lastLearnLevel = wildLvl;   // do not replay gates it already passed
  // Caught here, so this board is where it started. Minted from the LIVE pet's
  // counter: btlFoe was built in a throwaway Pet whose own counter means nothing.
  m.uid = pet.mintUid();
  if (wildCheated) m.flags |= PMON_CHEATED;   // met through the legendary cheat
  return m;
}

// ---------- training submenu (5th icon) ----------

// Bars here show progress toward the IV-capped ceiling, not a raw stat: 100%
// means this individual cannot train the stat any higher, which is the whole
// point of trMaxFor() gating training by IV.
static uint8_t trainPct(uint8_t cur, uint8_t cap) {
  return cap ? (uint8_t)((uint16_t)cur * 100 / cap) : 0;
}

// ---------- the training menu ----------
#define TR_JOY 0x08   // display only: what a joy/bond game raises
#define TR_BOND 0x10
struct TrainGame {
  StrId name;
  uint8_t mask;       // TR_STR / TR_DEF / TR_SPE, or TR_JOY | TR_BOND
  void (*start)();
};
// Order is the menu's order. A new game is one row here.
uint32_t trainTiredUntil = 0;   // the TOO TIRED banner on the training list (v3.96)
static const TrainGame TRAIN_GAMES[] = {
  { S_GAME_BAG,   TR_STR,          startSack },
  { S_GAME_REACT, TR_SPE,          startSpeedGame },
  { S_GAME_BALL,  TR_DEF,          startGame },
  { S_GAME_ROCK,  TR_STR | TR_SPE, startRock },
  { S_GAME_BLOCK, TR_DEF | TR_SPE, startBlock },
  { S_GAME_TILT,  TR_SPE | TR_DEF, startTilt },
  { S_GAME_PUSH,  TR_STR | TR_DEF, startPush },
  { S_GAME_BERRY, TR_JOY | TR_BOND, startCatch },
  { S_GAME_SIMON, TR_JOY | TR_BOND, startSimon },
  { S_GAME_SEEK,  TR_JOY | TR_BOND, startSeek },
};
#define TRAIN_GAME_COUNT (sizeof(TRAIN_GAMES) / sizeof(TRAIN_GAMES[0]))
#define TRAIN_PER_PAGE 3
#define TRAIN_LIST_Y 80
#define TRAIN_LIST_H UI_TAP_FINGER
#define TRAIN_LIST_GAP 6
#define TRAIN_LIST_ROW_Y(i) (TRAIN_LIST_Y + (i) * (TRAIN_LIST_H + TRAIN_LIST_GAP))
#define TRAIN_BACK_ZONE_Y 396
#define TRAIN_BACK_LABEL_Y 404
static_assert(TRAIN_LIST_ROW_Y(TRAIN_PER_PAGE - 1) + TRAIN_LIST_H + 20 <= TRAIN_BACK_ZONE_Y,
              "a dead band between the last row and the back zone");
uint8_t trainPages() { return (uint8_t)((TRAIN_GAME_COUNT + TRAIN_PER_PAGE - 1) / TRAIN_PER_PAGE); }
uint8_t trainGameCount() { return (uint8_t)TRAIN_GAME_COUNT; }

// The rectangle of row i on the current page, asked of the round panel rather
// than assumed: a box's CORNERS are what leave the glass.
void trainRowRect(int i, int *x, int *y, int *w, int *h) {
  int ry = TRAIN_LIST_ROW_Y(i);
  // One width for every row: the narrowest the panel allows across the whole
  // list, which also keeps the middle row clear of the rim scrollbar.
  int half = uiSafeHalfWidthFor(TRAIN_LIST_ROW_Y(0),
                                TRAIN_LIST_ROW_Y(TRAIN_PER_PAGE - 1) + TRAIN_LIST_H) - 12;
  if (x) *x = CX - half;
  if (y) *y = ry;
  if (w) *w = 2 * half;
  if (h) *h = TRAIN_LIST_H;
}
// Which game a tap lands on, or -1.
int trainGameAt(int16_t x, int16_t y) {
  for (int i = 0; i < TRAIN_PER_PAGE; i++) {
    int idx = trainPage * TRAIN_PER_PAGE + i;
    if (idx >= (int)TRAIN_GAME_COUNT) break;
    int rx, ry, rw, rh;
    trainRowRect(i, &rx, &ry, &rw, &rh);
    if (x >= rx && x <= rx + rw && y >= ry && y <= ry + rh) return idx;
  }
  return -1;
}
bool trainBackHit(int16_t x, int16_t y) { (void)x; return y >= TRAIN_BACK_ZONE_Y; }
// The centre of row i of the current page, for tests that tap a game: asked of
// the firmware, never retyped (CLAUDE.md § 3, a test's own copy of a layout).
void trainRowCenter(int i, int *x, int *y) {
  int rx, ry, rw, rh;
  trainRowRect(i, &rx, &ry, &rw, &rh);
  if (x) *x = rx + rw / 2;
  if (y) *y = ry + rh / 2;
}

// "STRENGTH 45% + SPEED 80%", or "JOY + BOND": what a game raises, and how
// far along each trained stat already is.
static void trainSubtitle(uint8_t mask, char *out, size_t n) {
  out[0] = 0;
  struct { uint8_t bit; StrId name; uint8_t cur, cap; } part[] = {
    { TR_STR, S_TR_ATK, pet.trAtk, pet.trMaxAtk() },
    { TR_SPE, S_TR_SPE, pet.trSpe, pet.trMaxSpe() },
    { TR_DEF, S_TR_DEF, pet.trDef, pet.trMaxDef() },
    { TR_JOY, S_ST_JOY, 0, 0 },
    { TR_BOND, S_ST_BOND, 0, 0 },
  };
  for (auto &p : part) {
    if (!(mask & p.bit)) continue;
    char one[28];
    if (p.cap) {
      uint8_t pct = trainPct(p.cur, p.cap);
      if (pct >= 100) snprintf(one, sizeof(one), "%s %s", T(p.name), T(S_ST_MAX));
      else snprintf(one, sizeof(one), "%s %u%%", T(p.name), (unsigned)pct);
    } else {
      snprintf(one, sizeof(one), "%s", T(p.name));
    }
    size_t l = strlen(out);
    snprintf(out + l, n - l, "%s%s", l ? " + " : "", one);
  }
}

void renderTrain() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_TRAIN)) * 6, 44);
  gfx->print(T(S_TRAIN));
  for (int i = 0; i < TRAIN_PER_PAGE; i++) {
    int idx = trainPage * TRAIN_PER_PAGE + i;
    if (idx >= (int)TRAIN_GAME_COUNT) break;
    const TrainGame &g = TRAIN_GAMES[idx];
    int rx, ry, rw, rh;
    trainRowRect(i, &rx, &ry, &rw, &rh);
    bool joyGame = g.mask & (TR_JOY | TR_BOND);
    gfx->fillRoundRect(rx, ry, rw, rh, 14, joyGame ? UI_BG_DAY : UI_WHITE);
    gfx->drawRoundRect(rx, ry, rw, rh, 14, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(T(g.name)) * 6, ry + 24);
    gfx->print(T(g.name));
    char sub[64];
    trainSubtitle(g.mask, sub, sizeof(sub));
    gfx->setTextColor(joyGame ? UI_BAR_BAD : UI_INK_SOFT);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(sub) * 3, ry + 58);
    gfx->print(sub);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_BACK)) * 6, TRAIN_BACK_LABEL_Y);
  gfx->print(T(S_BACK));
  if (timerRunning(millis(), trainTiredUntil)) {   // a training game refused (v3.96)
    gfx->fillRoundRect(CX - 110, 38, 220, 34, 12, UI_BAR_BAD);
    gfx->setTextColor(UI_WHITE);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(T(S_TOO_TIRED)) * 6, 48);
    gfx->print(T(S_TOO_TIRED));
  }
  uiChrome();     // the rim scrollbar: the list pages with a rim drag
  gfx->flush();   // without this the panel never updates and the screen freezes
}

void trainTap(int16_t x, int16_t y) {
  int idx = trainGameAt(x, y);
  if (idx >= 0) {
    // A tired creature does not train (v3.96, owner): the joy games stay open,
    // they are how a tired, unhappy creature is cheered up.
    if (!(TRAIN_GAMES[idx].mask & (TR_JOY | TR_BOND)) && pet.tooTiredToTrain()) {
      trainTiredUntil = millis() + 2000;
      sfxPlay(SFX_DENY);
      return;
    }
    sfxPlay(SFX_TAP);
    trainOpen = false;
    TRAIN_GAMES[idx].start();
    return;
  }
  if (trainBackHit(x, y)) { sfxPlay(SFX_TAP); trainOpen = false; }
}

// ---------- Berry Catch (joy + bond) ----------
// One gain on a result screen. A zero says WHY instead of reading as a broken
// game: "JOY MAX" when the stat is already at its ceiling, "BOND MAX TODAY"
// when the daily bond allowance is spent. A zero with room left is just +0.
static void gainPart(char *out, size_t n, uint8_t gain, StrId name, bool atMax, bool today) {
  if (!gain && today) snprintf(out, n, "%s %s", T(name), T(S_MAX_TODAY));
  else if (!gain && atMax) snprintf(out, n, "%s %s", T(name), T(S_ST_MAX));
  else snprintf(out, n, T(S_PLUS_FMT), gain, T(name));
}

// "+n JOY  +n BOND", or the reason either one paid nothing. Public for tests.
void joyGainText(char *out, size_t n, uint8_t joyGain, uint8_t bondGain) {
  char a[24], b[28];
  gainPart(a, sizeof(a), joyGain, S_ST_JOY, pet.joy >= 100, false);
  gainPart(b, sizeof(b), bondGain, S_ST_BOND, pet.bond >= 100, pet.bond < 100 && pet.bondCappedToday());
  snprintf(out, n, "%s  %s", a, b);
}

// The three single-stat games' pay (v3.96), recording what the result screen
// shows: 0 the ball (DEF), 1 the bag (ATK), 2 the reaction test (SPE).
void resultPay(uint8_t game, uint16_t score) {
  uint8_t a = pet.trAtk, d = pet.trDef, s = pet.trSpe, j = pet.joy, b = pet.bond;
  if (game == 0) pet.playResult((uint8_t)(score > 255 ? 255 : score));
  else if (game == 1) pet.trainStrength(score);
  else pet.trainSpeed(score);
  resGain[0] = pet.trAtk - a; resGain[1] = pet.trDef - d; resGain[2] = pet.trSpe - s;
  resJoy = pet.joy - j; resBond = pet.bond - b;
}

// THE gains of a result screen (v3.96), every game: the stats it trains (a
// zero says MAX when the stat is at its ceiling), then joy and bond (a zero
// says why). Text, so tests read it; the size drops to 2 when a line would not
// fit the round panel at its height.
void resultGainLines(char *stats, size_t ns, char *joyLine, size_t nj, uint8_t mask) {
  static const StrId NAMES[3] = { S_TR_ATK, S_TR_DEF, S_TR_SPE };
  const uint8_t tr[3] = { pet.trAtk, pet.trDef, pet.trSpe };
  const uint8_t cap[3] = { pet.trMaxAtk(), pet.trMaxDef(), pet.trMaxSpe() };
  uint8_t order[3] = { 0, 1, 2 };
  if (miniGame == MG_TILT) { order[1] = 2; order[2] = 1; }   // SPE + DEF, as its name reads
  stats[0] = 0;
  for (int k = 0; k < 3; k++) {
    int i = order[k];
    if (!(mask & (1 << i))) continue;
    char p[24];
    gainPart(p, sizeof(p), resGain[i], NAMES[i], tr[i] >= cap[i], false);
    size_t l = strlen(stats);
    snprintf(stats + l, ns - l, "%s%s", l ? "  " : "", p);
  }
  joyGainText(joyLine, nj, resJoy, resBond);
}
static void drawGainLine(const char *s, int y, int size, uint16_t col) {
  int half = uiSafeHalfWidth(y + 8 * size) - 8;
  if (size == 3 && (int)strlen(s) * 9 > half) size = 2;
  gfx->setTextColor(col);
  gfx->setTextSize(size);
  gfx->setCursor(CX - (int)strlen(s) * 3 * size, y);
  gfx->print(s);
}
void drawResultGains(int y, uint8_t mask, uint16_t ink) {
  char st[64], jl[64];
  resultGainLines(st, sizeof(st), jl, sizeof(jl), mask);
  if (mask & (TR_STR | TR_DEF | TR_SPE)) { drawGainLine(st, y, 3, UI_BAR_BAD); y += 40; }
  drawGainLine(jl, y, 2, ink);
}
void startCatch() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  catchOpen = true;
  catchUntil = millis() + CATCH_MS;
  catchOverUntil = 0;
  catchNextSpawn = millis() + 400;
  catchBasketX = catchTarget = CX;
  catchScore = 0;
  catchOuchUntil = 0;
  for (auto &t : catchThings) t.live = false;
}

static void catchFinish() {
  uint8_t b0 = pet.bond;
  catchJoyGain = pet.playJoyGame(catchScore > 255 ? 255 : (uint8_t)catchScore);
  catchBondGain = pet.bond - b0;
  sfxPlay(catchScore >= 10 ? SFX_MEDAL : SFX_LEVEL);
  catchOverUntil = millis() + 3500;
}

// Leaving early keeps what was caught, like every other game.
void leaveCatch() {
  if (!catchOverUntil) pet.playJoyGame(catchScore > 255 ? 255 : (uint8_t)catchScore);
  catchOpen = false;
}

// One frame of the game. Public so a test can drive it without a panel.
void catchStep(uint32_t now) {
  if (catchOverUntil) return;
  if (!timerRunning(now, catchUntil)) { catchFinish(); return; }
  float d = catchTarget - catchBasketX;                // the basket eases after the finger
  catchBasketX += d > 18 ? 18 : (d < -18 ? -18 : d);
  if (catchBasketX < 130) catchBasketX = 130;
  if (catchBasketX > 336) catchBasketX = 336;
  // Faster as the clock runs down: a spawn every 700 ms at the start, 380 at the end.
  uint32_t left = catchUntil - now;
  if (timeReached(now, catchNextSpawn)) {
    for (auto &t : catchThings) {
      if (t.live) continue;
      t.live = true;
      t.x = 130 + random(207);
      t.y = 70;
      t.vy = 4.0f + (float)(CATCH_MS - left) / CATCH_MS * 4.0f;
      t.rock = random(100) < 22;
      break;
    }
    catchNextSpawn = now + 380 + left * 320 / CATCH_MS;
  }
  for (auto &t : catchThings) {
    if (!t.live) continue;
    t.y += t.vy;
    if (t.y >= CATCH_BASKET_Y - 8 && t.y <= CATCH_BASKET_Y + 14 &&
        fabsf(t.x - catchBasketX) <= CATCH_BASKET_HALF) {
      t.live = false;
      if (t.rock) { if (catchScore) catchScore--; catchOuchUntil = now + 600; sfxPlay(SFX_DENY); }
      else { catchScore++; sfxPlay(SFX_TAP); }
    } else if (t.y > 410) {
      t.live = false;                                   // missed: no penalty
    }
  }
}

void renderCatch() {
  uint32_t now = millis();
  drawGameScene();
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  uint16_t ink = night ? UI_INK_NIGHT : UI_INK;
  if (catchOverUntil) {
    if (!timerRunning(now, catchOverUntil)) { catchOpen = false; return; }
    char b[24];
    snprintf(b, sizeof(b), T(S_CATCH_FMT), catchScore);
    gfx->setTextColor(ink);
    gfx->setTextSize(3);
    gfx->setCursor(CX - (int)strlen(b) * 9, 160);
    gfx->print(b);
    char g[56];
    joyGainText(g, sizeof(g), catchJoyGain, catchBondGain);
    gfx->setTextColor(UI_BAR_BAD);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(g) * 6, 220);
    gfx->print(g);
    gfx->flush();
    return;
  }
  catchStep(now);
  for (auto &t : catchThings) {
    if (!t.live) continue;
    if (t.rock) {
      // A rock has to read as "avoid" at a glance: dark and lumpy, with a red
      // cross on it -- a plain grey ball looked like it might be another berry.
      int x = (int)t.x, y = (int)t.y;
      uint16_t stone = C565(0x5a, 0x55, 0x50);
      gfx->fillCircle(x - 4, y + 2, 11, stone);
      gfx->fillCircle(x + 5, y + 3, 10, stone);
      gfx->fillCircle(x, y - 5, 10, stone);
      for (int k = -1; k <= 1; k++) {
        gfx->drawLine(x - 7 + k, y - 7, x + 7 + k, y + 7, UI_BAR_BAD);
        gfx->drawLine(x + 7 + k, y - 7, x - 7 + k, y + 7, UI_BAR_BAD);
      }
    } else {
      gfx->fillCircle((int)t.x, (int)t.y, 13, C565(0xd8, 0x3a, 0x4a));
      gfx->fillCircle((int)t.x - 4, (int)t.y - 4, 3, UI_WHITE);
      gfx->fillRect((int)t.x - 2, (int)t.y - 19, 4, 7, C565(0x3a, 0x8a, 0x3a));
    }
  }
  int bx = (int)catchBasketX;
  gfx->fillRoundRect(bx - CATCH_BASKET_HALF, CATCH_BASKET_Y, 2 * CATCH_BASKET_HALF, 26, 8,
                     C565(0xa8, 0x70, 0x38));
  gfx->drawRoundRect(bx - CATCH_BASKET_HALF, CATCH_BASKET_Y, 2 * CATCH_BASKET_HALF, 26, 8, ink);
  gfx->drawFastHLine(bx - CATCH_BASKET_HALF + 4, CATCH_BASKET_Y + 9, 2 * CATCH_BASKET_HALF - 8, ink);
  if (timerRunning(now, catchOuchUntil)) {                       // a rock in the basket costs a berry
    gfx->setTextColor(UI_BAR_BAD);
    gfx->setTextSize(3);
    gfx->setCursor(bx - 18, CATCH_BASKET_Y - 34);
    gfx->print("-1");
  }
  char sc[8];
  snprintf(sc, sizeof(sc), "%u", catchScore);
  gfx->setTextColor(ink);
  gfx->setTextSize(4);
  gfx->setCursor(CX - (int)strlen(sc) * 12, 92);
  gfx->print(sc);
  if (CATCH_MS - (catchUntil - now) < 2500) {       // the hint, for the first moments
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(T(S_CATCH_HINT)) * 6, 140);
    gfx->print(T(S_CATCH_HINT));
  }
  uint32_t left = timeLeft(now, catchUntil);
  int bw = 260, fw = (int)((uint64_t)bw * left / CATCH_MS);
  gfx->fillRoundRect(CX - bw / 2, 396, bw, 14, 5, UI_TRACK);
  if (fw > 2) gfx->fillRoundRect(CX - bw / 2, 396, fw, 14, 5, UI_BAR_OK);
  gfx->flush();
}

// ---------- the hybrid training games ----------
// Rock Smash (strength + speed), Block! (defence + speed), Tilt Maze (speed +
// defence). Each counts what the player did into mgScore, converts that into
// training points at the end, and pays them through Pet::trainSplit().
uint8_t mgMask = 0;
uint32_t mgStart = 0, mgUntil = 0, mgOverUntil = 0, mgLast = 0;
uint16_t mgScore = 0;          // what the screen counts: smashes, blocks, goals
uint16_t mgPoints = 0;         // what it pays, before trainSplit's session cap
uint8_t mgGain[3] = { 0, 0, 0 };   // STR, DEF, SPE actually gained
uint8_t mgJoyGain = 0, mgBondGain = 0;   // what a joy/bond game paid
bool mgNoSensor = false;
StrId mgGradeStr = S_MISS;     // PERFECT / GOOD / MISS, flashed until mgGradeUntil
uint32_t mgGradeUntil = 0;

// Rock Smash: a ring closes on the rock; tap as it lands. Beats speed up.
#define ROCK_BEATS 16
#define ROCK_LEAD_MS 1200
#define ROCK_PERIOD0 1100
#define ROCK_PERIOD_STEP 30
#define ROCK_PERIOD_MIN 650
#define ROCK_PERFECT_MS 90
#define ROCK_GOOD_MS 180
#define ROCK_EARLY_MS 350      // a tap earlier than this is not aimed at the beat
#define ROCK_R 46
#define ROCK_RING_R 150
#define ROCK_CY 236
uint8_t rockBeat = 0;          // the beat being waited on
uint32_t rockBeatAt = 0, rockPeriod = ROCK_PERIOD0;
uint8_t rockPerfects = 0, rockGoods = 0;

// Block!: attacks fly in from the four sides; tap that side before they land.
#define BLOCK_MS 20000UL
#define BLOCK_MAX 4
#define BLOCK_FROM 200
#define BLOCK_SHIELD 60
#define BLOCK_ATK_R 14         // an attack's drawn radius
#define BLOCK_FULL 20          // blocks for a full session
#define BLOCK_WHIFF_MS 400     // a tap at an empty side locks the shield this long
BlockAttack blockAtk[BLOCK_MAX];
uint32_t blockNext = 0, blockLockUntil = 0;
static const int8_t BLOCK_DX[4] = { 0, 1, 0, -1 };   // up, right, down, left
static const int8_t BLOCK_DY[4] = { -1, 0, 1, 0 };

// Tilt Maze: roll the ball into the goal, around the holes, by tilting the
// board. The QMI8658 sits a quarter-turn round from the panel, so its axes are
// SWAPPED relative to the screen, not merely signed differently: on a real
// board (2026-10-20) tilting down sent the ball left, left sent it up and up
// sent it right. tiltToScreen() is the one place that maps them.
#define TILT_MS 30000UL
#define TILT_ARENA 180
#define TILT_BALL 14
#define TILT_GOAL 26
#define TILT_HOLE 22
#define TILT_HOLES 2
#define TILT_K 9.0f            // px per frame per g of tilt
#define TILT_FRICTION 0.95f
// Sensor-axis change (dx, dy) -> the screen direction the ball should roll.
// Board-verified: sensor +x is the screen tilting DOWN, sensor +y is LEFT.
void tiltToScreen(float dx, float dy, float *sx, float *sy) {
  *sx = -dy;
  *sy = dx;
}

// The tilt games' ONE calibration (v3.55): tiltLevel() records the angle the
// board is held at as level, tiltRead() gives the tilt since then in SCREEN
// directions (+x = toward the right edge, +y = toward the bottom), through
// tiltToScreen(). Tilt Maze and Surfing Pikachu both read the sensor only
// through these, so the hardware-measured mapping cannot drift between them.
bool tiltLevel(float *x0, float *y0) { return pedoTilt(x0, y0); }

bool tiltRead(float x0, float y0, float *ax, float *ay) {
  float tx, ty;
  if (!pedoTilt(&tx, &ty)) return false;
  tiltToScreen(tx - x0, ty - y0, ax, ay);
  return true;
}
#define TILT_GOAL_PTS 3
float tiltBx = CX, tiltBy = CY, tiltVx = 0, tiltVy = 0, tilt0x = 0, tilt0y = 0;
float tiltGx = CX, tiltGy = CY, tiltHx[TILT_HOLES], tiltHy[TILT_HOLES];

static uint8_t mgCap(uint16_t v) { return v > 255 ? 255 : (uint8_t)v; }

static bool mgCanStart() { return !(pet.isEgg() || pet.sleeping || pet.ceremony); }

static void mgBegin(uint8_t which, uint8_t mask) {
  miniGame = which;
  mgMask = mask;
  mgStart = mgLast = millis();
  mgOverUntil = 0;
  mgScore = mgPoints = 0;
  mgGain[0] = mgGain[1] = mgGain[2] = 0;
  mgNoSensor = false;
  mgGradeUntil = 0;
}

static void mgGrading(StrId g, uint32_t now) { mgGradeStr = g; mgGradeUntil = now + 450; }

// Pays what was earned. Leaving early pays too, like every other game.
// A joy/bond game pays through Pet::playJoyGame() -- which also makes petting
// fresh again -- and pays for turning up even at 0, like Berry Catch; a
// training game pays through trainSplit() and charges nothing for nothing.
static void mgPay(bool finished) {
  resGain[0] = resGain[1] = resGain[2] = resJoy = resBond = 0;
  if (mgMask & TR_JOY) {
    if (!finished && !mgPoints) return;
    uint8_t b0 = pet.bond;
    mgJoyGain = pet.playJoyGame(mgCap(mgPoints));
    mgBondGain = pet.bond - b0;
    resJoy = mgJoyGain; resBond = mgBondGain;
    return;
  }
  if (!mgPoints) return;                             // nothing earned, nothing charged
  uint8_t a = pet.trAtk, d = pet.trDef, sp = pet.trSpe, j = pet.joy, b = pet.bond;
  pet.trainSplit(mgMask, mgCap(mgPoints));
  mgGain[0] = resGain[0] = pet.trAtk - a;
  mgGain[1] = resGain[1] = pet.trDef - d;
  mgGain[2] = resGain[2] = pet.trSpe - sp;
  resJoy = pet.joy - j; resBond = pet.bond - b;
}

static void mgFinish(uint32_t now) {
  if (mgOverUntil) return;
  if (!mgNoSensor) mgPay(true);
  sfxPlay(mgNoSensor ? SFX_DENY : (mgPoints >= TRAIN_SESSION_MAX ? SFX_MEDAL : SFX_PLAY));
  mgOverUntil = now + 3500;
}

void leaveMini() {
  if (!mgOverUntil && !mgNoSensor) mgPay(false);
  miniGame = MG_NONE;
}

// --- Rock Smash
void startRock() {
  if (!mgCanStart()) return;
  mgBegin(MG_ROCK, TR_STR | TR_SPE);
  rockBeat = 0;
  rockPeriod = ROCK_PERIOD0;
  rockBeatAt = mgStart + ROCK_LEAD_MS;
  rockPerfects = rockGoods = 0;
}

static void rockAdvance() {
  rockBeat++;
  rockPeriod = rockPeriod > ROCK_PERIOD_MIN + ROCK_PERIOD_STEP ? rockPeriod - ROCK_PERIOD_STEP
                                                               : ROCK_PERIOD_MIN;
  rockBeatAt += rockPeriod;
  // Two points a perfect, one a good: a flawless round is exactly a full session.
  mgPoints = (uint16_t)((2 * rockPerfects + rockGoods) * TRAIN_SESSION_MAX / (2 * ROCK_BEATS));
}

static void rockPress(uint32_t now) {
  if (rockBeat >= ROCK_BEATS) return;
  if (!timeReached(now + ROCK_EARLY_MS, rockBeatAt)) return;      // not aimed at this beat yet
  uint32_t dt = timeReached(now, rockBeatAt) ? now - rockBeatAt : rockBeatAt - now;
  if (dt <= ROCK_PERFECT_MS) { rockPerfects++; mgScore++; mgGrading(S_PERFECT, now); sfxPlay(SFX_HIT); }
  else if (dt <= ROCK_GOOD_MS) { rockGoods++; mgScore++; mgGrading(S_GOOD, now); sfxPlay(SFX_TAP); }
  else { mgGrading(S_MISS, now); sfxPlay(SFX_DENY); }
  rockAdvance();
}

// A beat the player could not see is not a miss (v3.96). Frames come every
// 85 ms; a gap past ROCK_STALL_MS means the board stalled (one board freezes
// its picture for ~1 s now and then), so the beats wait for it.
#define ROCK_STALL_MS 250
static void rockStep(uint32_t now) {
  uint32_t gap = now - mgLast;
  if (gap > ROCK_STALL_MS && rockBeat < ROCK_BEATS) {
    rockBeatAt += gap - 85;
    // v3.98: says so, so a frozen picture with no line here was the panel,
    // not the game (the game's frames kept coming)
    Serial.printf("rock: %lu ms between frames at %lu ms\n", (unsigned long)gap, (unsigned long)now);
  }
  if (rockBeat < ROCK_BEATS && !timeReached(rockBeatAt + ROCK_GOOD_MS, now)) {
    mgGrading(S_MISS, now);                          // let it pass: a miss
    rockAdvance();
  }
  if (rockBeat >= ROCK_BEATS && !timeReached(rockBeatAt - rockPeriod + ROCK_GOOD_MS, now)) mgFinish(now);
}

// --- Block!
void startBlock() {
  if (!mgCanStart()) return;
  mgBegin(MG_BLOCK, TR_DEF | TR_SPE);
  mgUntil = mgStart + BLOCK_MS;
  blockNext = mgStart + 700;
  blockLockUntil = 0;
  for (auto &b : blockAtk) b.live = false;
}

int blockAttackR() { return BLOCK_ATK_R; }

// Which side of the creature a tap is on: the dominant axis from the centre.
uint8_t blockSideAt(int16_t x, int16_t y) {
  int dx = x - CX, dy = y - CY;
  if (abs(dx) > abs(dy)) return dx > 0 ? 1 : 3;
  return dy > 0 ? 2 : 0;
}

// How far in an attack is, 0 at spawn to 1 when it lands.
static float blockFrac(const BlockAttack &b, uint32_t now) {
  return timeReached(b.at, now) ? 0.0f : (float)(now - b.at) / (float)b.dur;
}

// Where attack i is drawn, or false if it is not in the air. The render and
// the tests both ask this, so neither keeps its own copy of the lanes.
bool blockAttackPos(int i, uint32_t now, int *x, int *y) {
  const BlockAttack &b = blockAtk[i];
  if (!b.live) return false;
  float fr = blockFrac(b, now);
  int d = BLOCK_FROM - (int)((BLOCK_FROM - BLOCK_SHIELD) * (fr > 1 ? 1 : fr));
  *x = CX + BLOCK_DX[b.side] * d;
  *y = CY + BLOCK_DY[b.side] * d;
  return true;
}

static void blockPress(int16_t x, int16_t y, uint32_t now) {
  if (!timerRunning(now, mgUntil) || timerRunning(now, blockLockUntil)) return;
  uint8_t side = blockSideAt(x, y);
  BlockAttack *best = nullptr;
  for (auto &b : blockAtk)
    if (b.live && b.side == side && (!best || blockFrac(b, now) > blockFrac(*best, now))) best = &b;
  if (!best) {                                       // nothing there: the shield wobbles
    blockLockUntil = now + BLOCK_WHIFF_MS;
    mgGrading(S_MISS, now);
    sfxPlay(SFX_DENY);
    return;
  }
  best->live = false;
  mgScore++;
  mgPoints = (uint16_t)(mgScore * TRAIN_SESSION_MAX / BLOCK_FULL);
  sfxPlay(SFX_HIT);
}

static void blockStep(uint32_t now) {
  if (!timerRunning(now, mgUntil)) { mgFinish(now); return; }
  uint32_t el = now - mgStart;
  for (auto &b : blockAtk)
    if (b.live && blockFrac(b, now) >= 1.0f) { b.live = false; mgGrading(S_MISS, now); sfxPlay(SFX_DENY); }
  if (timeReached(now, blockNext)) {
    uint8_t taken = 0;
    for (auto &b : blockAtk) if (b.live) taken |= 1 << b.side;
    if (taken != 0x0F) {
      uint8_t side;
      do { side = random(4); } while (taken & (1 << side));
      for (auto &b : blockAtk) {
        if (b.live) continue;
        b.live = true;
        b.side = side;
        b.at = now;
        b.dur = 1500 - el * 700 / BLOCK_MS;          // 1.5 s to land, 0.8 s by the end
        break;
      }
    }
    blockNext = now + 1100 - el * 600 / BLOCK_MS;    // one every 1.1 s, 0.5 s by the end
  }
}

// --- Tilt Maze
static float tiltDist(float ax, float ay, float bx, float by) {
  return sqrtf((ax - bx) * (ax - bx) + (ay - by) * (ay - by));
}

// A random point inside the arena, at least `gap` from (x, y).
static void tiltSpot(float *ox, float *oy, float x, float y, float gap) {
  for (int tries = 0; tries < 40; tries++) {
    float a = random(360) * 0.0174533f, r = 30 + random(TILT_ARENA - 30 - TILT_GOAL);
    *ox = CX + r * cosf(a);
    *oy = CY + r * sinf(a);
    if (tiltDist(*ox, *oy, x, y) >= gap) return;
  }
}

static void tiltLayout() {
  tiltSpot(&tiltGx, &tiltGy, tiltBx, tiltBy, 110);
  for (int i = 0; i < TILT_HOLES; i++) {
    for (int tries = 0; tries < 40; tries++) {
      tiltSpot(&tiltHx[i], &tiltHy[i], tiltBx, tiltBy, 70);
      bool ok = tiltDist(tiltHx[i], tiltHy[i], tiltGx, tiltGy) >= TILT_GOAL + TILT_HOLE + 20;
      for (int j = 0; j < i; j++)
        if (tiltDist(tiltHx[i], tiltHy[i], tiltHx[j], tiltHy[j]) < 2 * TILT_HOLE + 10) ok = false;
      if (ok) break;
    }
  }
}

void startTilt() {
  if (!mgCanStart()) return;
  mgBegin(MG_TILT, TR_SPE | TR_DEF);
  mgUntil = mgStart + TILT_MS;
  tiltBx = CX; tiltBy = CY; tiltVx = tiltVy = 0;
  // Whatever angle the board is held at when the game opens is level.
  if (!tiltLevel(&tilt0x, &tilt0y)) {
    mgNoSensor = true;
    mgOverUntil = mgStart + 2500;
    sfxPlay(SFX_DENY);
    return;
  }
  tiltLayout();
}

static void tiltStep(uint32_t now) {
  if (!timerRunning(now, mgUntil)) { mgFinish(now); return; }
  float ax, ay;
  if (!tiltRead(tilt0x, tilt0y, &ax, &ay)) return;
  // Scaled by the real frame time: the panel draws slower on hardware.
  float f = (float)(now - mgLast) / 85.0f;
  if (f > 3) f = 3;
  tiltVx = (tiltVx + ax * TILT_K * f) * TILT_FRICTION;
  tiltVy = (tiltVy + ay * TILT_K * f) * TILT_FRICTION;
  tiltBx += tiltVx * f;
  tiltBy += tiltVy * f;
  float d = tiltDist(tiltBx, tiltBy, CX, CY), lim = TILT_ARENA - TILT_BALL;
  if (d > lim) {                                     // the wall: clamp and bounce
    float nx = (tiltBx - CX) / d, ny = (tiltBy - CY) / d;
    tiltBx = CX + nx * lim;
    tiltBy = CY + ny * lim;
    float vn = tiltVx * nx + tiltVy * ny;
    if (vn > 0) { tiltVx -= 1.6f * vn * nx; tiltVy -= 1.6f * vn * ny; }
  }
  if (tiltDist(tiltBx, tiltBy, tiltGx, tiltGy) < TILT_GOAL - 6) {
    mgScore++;
    mgPoints = (uint16_t)(mgScore * TILT_GOAL_PTS);
    sfxPlay(SFX_LEVEL);
    tiltLayout();
    return;
  }
  for (int i = 0; i < TILT_HOLES; i++)
    if (tiltDist(tiltBx, tiltBy, tiltHx[i], tiltHy[i]) < TILT_HOLE - 4) {
      tiltBx = CX; tiltBy = CY; tiltVx = tiltVy = 0;  // fell in: back to the middle
      mgGrading(S_MISS, now);
      sfxPlay(SFX_DENY);
      return;
    }
}

// --- Boulder Push (strength + defence): a needle swings across a power bar;
// tap while it is in the green to shove the boulder up the slope. A tap
// outside the bar's middle lets it slip back, so mashing loses ground.
#define PUSH_MS 20000UL
#define PUSH_FULL 45           // steps for a full session (a perfect round is ~54)
#define PUSH_TOP 10            // steps from the foot of the slope to the top
#define PUSH_GREEN 0.12f       // half-widths of the zones, as a fraction of the bar
#define PUSH_YELLOW 0.30f
#define PUSH_SLIP_MS 350
// Slowed 25% in v3.37 (was 1/1400 and 1/900): on the board the panel's touch
// latency made the green too hard to hit in time.
#define PUSH_F0 (1.0f / 1867)  // needle swings per ms at the start...
#define PUSH_F1 (1.0f / 1200)  // ...and by the end
uint16_t pushSteps = 0;
uint32_t pushLockUntil = 0;

void startPush() {
  if (!mgCanStart()) return;
  mgBegin(MG_PUSH, TR_STR | TR_DEF);
  mgUntil = mgStart + PUSH_MS;
  pushSteps = 0;
  pushLockUntil = 0;
}

// Where the needle is, -1..1 across the bar. Its swing quickens over the round.
float pushNeedle(uint32_t now) {
  float t = (float)(timeReached(mgStart, now) ? 0 : now - mgStart);
  float turns = PUSH_F0 * t + (PUSH_F1 - PUSH_F0) * t * t / (2.0f * PUSH_MS);
  return sinf(turns * 6.2831853f);
}

// 2 in the green, 1 in the yellow, 0 outside.
uint8_t pushZone(float v) {
  float a = fabsf(v);
  return a <= PUSH_GREEN ? 2 : a <= PUSH_YELLOW ? 1 : 0;
}

static void pushPress(uint32_t now) {
  if (!timerRunning(now, mgUntil) || timerRunning(now, pushLockUntil)) return;
  uint8_t z = pushZone(pushNeedle(now));
  if (z) {
    pushSteps += z;
    mgGrading(z == 2 ? S_PERFECT : S_GOOD, now);
    sfxPlay(z == 2 ? SFX_HIT : SFX_TAP);
  } else {
    if (pushSteps) pushSteps--;                      // it slips back
    pushLockUntil = now + PUSH_SLIP_MS;
    mgGrading(S_MISS, now);
    sfxPlay(SFX_DENY);
  }
  mgScore = pushSteps;
  mgPoints = (uint16_t)((uint32_t)pushSteps * TRAIN_SESSION_MAX / PUSH_FULL);
}

static void pushStep(uint32_t now) {
  if (!timerRunning(now, mgUntil)) mgFinish(now);
}

// --- Memory (joy + bond): four berries light up in a sequence; tap them back.
// Each round adds one. A wrong berry ends the game; the longest run scores.
#define SIMON_MAX 12
#define SIMON_R 120            // the berries' distance from the centre
#define SIMON_BERRY 44
#define SIMON_ON_MS 450
#define SIMON_GAP_MS 200
#define SIMON_PAUSE_MS 700     // before each showing
uint8_t simonSeq[SIMON_MAX];
uint8_t simonLen = 0, simonPos = 0;
bool simonShowing = false;
uint32_t simonShowAt = 0, simonLitUntil = 0;
int8_t simonLit = -1;
static const uint16_t SIMON_COL[4] = { C565(0xd8, 0x3a, 0x4a), C565(0x3a, 0x7a, 0xd8),
                                       C565(0xe8, 0xc0, 0x30), C565(0x4a, 0xa8, 0x4a) };

// The secret codes (codes.h) are tapped during the WATCH phase, which the game
// itself ignores. Each tap holds the showing back SIMON_CODE_HOLD_MS, so a
// code can be entered calmly; a player who never taps there sees no change.
#define SIMON_CODE_HOLD_MS 1500
uint8_t codeTaps[CODE_LEN];
uint8_t codeTapN = 0;

void startSimon() {
  if (!mgCanStart()) return;
  mgBegin(MG_SIMON, TR_JOY | TR_BOND);
  codeTapN = 0;
  for (auto &s : simonSeq) s = random(4);
  simonLen = 1;
  simonPos = 0;
  simonShowing = true;
  simonShowAt = mgStart + SIMON_PAUSE_MS;
  simonLit = -1;
}

// The centre of berry i (0 up, 1 right, 2 down, 3 left -- Block!'s sides).
void simonBerryPos(uint8_t i, int *x, int *y) {
  *x = CX + BLOCK_DX[i] * SIMON_R;
  *y = CY + BLOCK_DY[i] * SIMON_R;
}

// Which berry a tap lands on, or -1.
int simonBerryAt(int16_t x, int16_t y) {
  for (uint8_t i = 0; i < 4; i++) {
    int bx, by;
    simonBerryPos(i, &bx, &by);
    int dx = x - bx, dy = y - by;
    if (dx * dx + dy * dy <= (SIMON_BERRY + 12) * (SIMON_BERRY + 12)) return i;
  }
  return -1;
}

static void simonPress(int16_t x, int16_t y, uint32_t now) {
  if (simonShowing) {                                // watch first -- or a code
    int c = simonBerryAt(x, y);
    if (c < 0) return;
    memmove(codeTaps, codeTaps + 1, CODE_LEN - 1);
    codeTaps[CODE_LEN - 1] = (uint8_t)c;
    if (codeTapN < CODE_LEN) codeTapN++;
    simonShowAt = now + SIMON_CODE_HOLD_MS;          // the showing waits, then starts over
    int code = codeTapN == CODE_LEN ? codeMatch(codeTaps) : -1;
    if (code >= 0) {                                 // no pay: the round just ends
      sfxPlay(SFX_MEDAL);
      miniGame = MG_NONE;
      codeApply((uint8_t)code);
    }
    return;
  }
  int b = simonBerryAt(x, y);
  if (b < 0) return;                                 // between berries: nothing
  simonLit = b;
  simonLitUntil = now + 250;
  if (b != simonSeq[simonPos]) {                     // wrong: the run is over
    sfxPlay(SFX_DENY);
    mgGrading(S_MISS, now);
    mgFinish(now);
    return;
  }
  sfxPlay(SFX_TAP);
  if (++simonPos < simonLen) return;
  mgScore = simonLen;                                // a whole run repeated
  mgPoints = (uint16_t)(mgScore * 2);
  if (simonLen >= SIMON_MAX) { mgFinish(now); return; }
  simonLen++;
  simonPos = 0;
  simonShowing = true;
  simonShowAt = now + SIMON_PAUSE_MS;
}

static void simonStep(uint32_t now) {
  if (!simonShowing) {
    if (!timerRunning(now, simonLitUntil)) simonLit = -1;
    return;
  }
  if (timerRunning(now, simonShowAt)) { simonLit = -1; return; }
  uint32_t k = (now - simonShowAt) / (SIMON_ON_MS + SIMON_GAP_MS);
  if (k >= simonLen) { simonShowing = false; simonLit = -1; return; }
  bool on = (now - simonShowAt) % (SIMON_ON_MS + SIMON_GAP_MS) < SIMON_ON_MS;
  simonLit = on ? simonSeq[k] : -1;
}

// --- Hide and Seek (joy + bond): the creature hides in one of three bushes,
// the bushes shuffle, and you point at where it went. Five rounds, faster each.
#define SEEK_ROUNDS 5
#define SEEK_Y 270
#define SEEK_GAP 120           // slot spacing
#define SEEK_HALF 52           // a bush's half-width, and its hit area
#define SEEK_SHOW_MS 1300
#define SEEK_REVEAL_MS 1100
#define SEEK_FIND_PTS 5
enum { SEEK_SHOW, SEEK_SHUFFLE, SEEK_PICK, SEEK_REVEAL };
uint8_t seekSlot[3] = { 0, 1, 2 };   // the slot (left..right) each bush stands in
uint8_t seekPet = 0;                 // the bush hiding the creature
uint8_t seekRound = 0, seekStage = SEEK_SHOW, seekSwapsLeft = 0, seekA = 0, seekB = 1;
uint8_t seekPicked = 0;
uint32_t seekStageAt = 0, seekSwapMs = 500;

static void seekNextRound(uint32_t now) {
  seekStage = SEEK_SHOW;
  seekStageAt = now;
  seekPet = random(3);
  seekSwapsLeft = 3 + seekRound;
  seekSwapMs = 520 - 60 * seekRound;
}

void startSeek() {
  if (!mgCanStart()) return;
  mgBegin(MG_SEEK, TR_JOY | TR_BOND);
  for (uint8_t i = 0; i < 3; i++) seekSlot[i] = i;
  seekRound = 0;
  seekNextRound(mgStart);
}

// Where bush i is drawn right now: mid-swap the two moving bushes travel on
// opposite arcs so they never pass through each other.
void seekBushPos(uint8_t i, uint32_t now, int *x, int *y) {
  float sx = CX + ((int)seekSlot[i] - 1) * SEEK_GAP;
  *x = (int)sx;
  *y = SEEK_Y;
  if (seekStage != SEEK_SHUFFLE || (i != seekA && i != seekB)) return;
  uint8_t other = i == seekA ? seekB : seekA;
  float tx = CX + ((int)seekSlot[other] - 1) * SEEK_GAP;
  float f = (float)(now - seekStageAt) / (float)seekSwapMs;
  if (f < 0) f = 0;
  if (f > 1) f = 1;
  *x = (int)(sx + (tx - sx) * f);
  // The arc rises with the distance, so a swap of the two outer bushes clears
  // the one standing between them.
  int lift = 45 * abs((int)seekSlot[other] - (int)seekSlot[i]);
  *y = SEEK_Y + (int)((i == seekA ? -lift : lift) * sinf(f * 3.14159f));
}

// Which bush a tap lands on, or -1. Only asked while the bushes stand still.
int seekBushAt(int16_t x, int16_t y) {
  for (uint8_t i = 0; i < 3; i++) {
    int bx, by;
    seekBushPos(i, 0, &bx, &by);
    if (abs(x - bx) <= SEEK_HALF && abs(y - by) <= 70) return i;
  }
  return -1;
}

static void seekPress(int16_t x, int16_t y, uint32_t now) {
  if (seekStage != SEEK_PICK) return;
  int b = seekBushAt(x, y);
  if (b < 0) return;
  seekPicked = b;
  bool right = b == seekPet;
  if (right) { mgScore++; sfxPlay(SFX_LEVEL); mgGrading(S_FOUND, now); }
  else       { sfxPlay(SFX_DENY); mgGrading(S_NOT_HERE, now); }
  mgPoints = (uint16_t)(mgScore * SEEK_FIND_PTS);
  seekStage = SEEK_REVEAL;
  seekStageAt = now;
}

static void seekStep(uint32_t now) {
  switch (seekStage) {
    case SEEK_SHOW:
      if (now - seekStageAt >= SEEK_SHOW_MS) {
        seekStage = SEEK_SHUFFLE;
        seekStageAt = now;
        seekA = random(3);
        seekB = (seekA + 1 + random(2)) % 3;
      }
      break;
    case SEEK_SHUFFLE:
      if (now - seekStageAt >= seekSwapMs) {
        uint8_t t = seekSlot[seekA];
        seekSlot[seekA] = seekSlot[seekB];
        seekSlot[seekB] = t;
        seekStageAt = now;
        if (--seekSwapsLeft == 0) { seekStage = SEEK_PICK; break; }
        seekA = random(3);
        seekB = (seekA + 1 + random(2)) % 3;
      }
      break;
    case SEEK_REVEAL:
      if (now - seekStageAt >= SEEK_REVEAL_MS) {
        if (++seekRound >= SEEK_ROUNDS) mgFinish(now);
        else seekNextRound(now);
      }
      break;
  }
}

static void drawBush(int x, int y) {
  uint16_t dark = C565(0x2e, 0x6e, 0x34), light = C565(0x4a, 0x9a, 0x4a);
  gfx->fillCircle(x - 26, y + 6, 30, dark);
  gfx->fillCircle(x + 26, y + 6, 30, dark);
  gfx->fillCircle(x, y - 14, 36, light);
  gfx->fillCircle(x - 12, y - 20, 12, C565(0x6a, 0xb8, 0x5a));
}

// Above this a tap leaves the game. In Block! that is above the top edge of
// an attack just launched from the top.
int mgLeaveStripY() {
  if (miniGame == MG_BLOCK) return CY - BLOCK_FROM - BLOCK_ATK_R;
  if (miniGame == MG_SIMON) return CY - SIMON_R - SIMON_BERRY - 12;   // above the top berry's hit area
  return 72;
}
// --- shared
void mgPress(int16_t x, int16_t y, uint32_t now) {
  if (mgOverUntil) return;
  if (miniGame == MG_ROCK) rockPress(now);
  else if (miniGame == MG_BLOCK) blockPress(x, y, now);
  else if (miniGame == MG_PUSH) pushPress(now);
  else if (miniGame == MG_SIMON) simonPress(x, y, now);
  else if (miniGame == MG_SEEK) seekPress(x, y, now);
}

// One frame of whichever game is open. Public so a test can drive it.
void mgStep(uint32_t now) {
  if (mgOverUntil) {
    if (!timerRunning(now, mgOverUntil)) miniGame = MG_NONE;
    return;
  }
  if (miniGame == MG_ROCK) rockStep(now);
  else if (miniGame == MG_BLOCK) blockStep(now);
  else if (miniGame == MG_TILT) tiltStep(now);
  else if (miniGame == MG_PUSH) pushStep(now);
  else if (miniGame == MG_SIMON) simonStep(now);
  else if (miniGame == MG_SEEK) seekStep(now);
  mgLast = now;
}

static void mgCentered(const char *s, int y, int size, uint16_t col) {
  gfx->setTextColor(col);
  gfx->setTextSize(size);
  gfx->setCursor(CX - (int)strlen(s) * 3 * size, y);
  gfx->print(s);
}

static void mgTimeBar(uint32_t now, uint32_t total, int y) {
  uint32_t left = timeLeft(now, mgUntil);
  int bw = 260, fw = (int)((uint64_t)bw * left / total);
  gfx->fillRoundRect(CX - bw / 2, y, bw, 14, 5, UI_TRACK);
  if (fw > 2) gfx->fillRoundRect(CX - bw / 2, y, fw, 14, 5, UI_BAR_OK);
}

static void renderMiniResult(uint16_t ink) {
  if (mgNoSensor) {
    mgCentered(T(S_TILT_NOSENSOR), 200, 2, ink);
    return;
  }
  char b[28];
  if (miniGame == MG_SEEK) snprintf(b, sizeof(b), T(S_SEEK_FMT), mgScore, (unsigned)SEEK_ROUNDS);
  else {
    StrId fmt = miniGame == MG_ROCK ? S_SMASH_FMT : miniGame == MG_BLOCK ? S_BLOCKED_FMT :
                miniGame == MG_TILT ? S_TILT_DONE_FMT : miniGame == MG_PUSH ? S_PUSHED_FMT : S_SIMON_FMT;
    snprintf(b, sizeof(b), T(fmt), mgScore);
  }
  mgCentered(b, 160, 3, ink);
  drawResultGains(214, mgMask, ink);
}

void renderMini() {
  uint32_t now = millis();
  drawGameScene();
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  uint16_t ink = night ? UI_INK_NIGHT : UI_INK;
  mgStep(now);
  if (!miniGame) return;
  if (mgOverUntil) {
    renderMiniResult(ink);
    gfx->flush();
    return;
  }
  bool hint = now - mgStart < 2500;
  if (miniGame == MG_ROCK) {
    // The rock cracks a little more with every smash.
    uint16_t stone = C565(0x8a, 0x82, 0x7a);
    gfx->fillCircle(CX, ROCK_CY, ROCK_R, stone);
    gfx->drawCircle(CX, ROCK_CY, ROCK_R, ink);
    for (uint8_t i = 0; i < mgScore && i < ROCK_BEATS; i++) {
      float a = i * 2.39996f;                        // golden angle: cracks spread evenly
      int x1 = CX + (int)(10 * cosf(a)), y1 = ROCK_CY + (int)(10 * sinf(a));
      int x2 = CX + (int)((ROCK_R - 4) * cosf(a + 0.3f)), y2 = ROCK_CY + (int)((ROCK_R - 4) * sinf(a + 0.3f));
      gfx->drawLine(x1, y1, x2, y2, ink);
    }
    if (rockBeat < ROCK_BEATS && timeReached(now + rockPeriod, rockBeatAt)) {
      int32_t to = (int32_t)(rockBeatAt - now);
      int r = ROCK_R + (int)((int64_t)(ROCK_RING_R - ROCK_R) * (to > 0 ? to : 0) / (int32_t)rockPeriod);
      uint16_t col = to <= ROCK_PERFECT_MS && to >= -ROCK_PERFECT_MS ? UI_BAR_OK : UI_BAR_WARN;
      gfx->drawCircle(CX, ROCK_CY, r, col);
      gfx->drawCircle(CX, ROCK_CY, r + 1, col);
      gfx->drawCircle(CX, ROCK_CY, r + 2, col);
    }
    char c[12];
    snprintf(c, sizeof(c), "%u/%u", (unsigned)(rockBeat < ROCK_BEATS ? rockBeat + 1 : ROCK_BEATS),
             (unsigned)ROCK_BEATS);
    mgCentered(c, 400, 2, ink);
    if (hint) mgCentered(T(S_ROCK_HINT), 62, 2, ink);
  } else if (miniGame == MG_BLOCK) {
    const uint8_t *th = pet.isEgg() ? nullptr : thumbs.get(pet.speciesId);
    if (th) drawThumb(th, CX - thumbCell() / 2, CY - thumbCell() / 2, 3, false);
    bool locked = timerRunning(now, blockLockUntil);
    gfx->drawCircle(CX, CY, BLOCK_SHIELD, locked ? UI_BAR_BAD : ink);
    gfx->drawCircle(CX, CY, BLOCK_SHIELD + 1, locked ? UI_BAR_BAD : ink);
    for (int i = 0; i < BLOCK_MAX; i++) {
      int x, y;
      if (!blockAttackPos(i, now, &x, &y)) continue;
      gfx->fillCircle(x, y, BLOCK_ATK_R, C565(0xf0, 0x80, 0x30));
      gfx->fillCircle(x, y, BLOCK_ATK_R / 2, C565(0xff, 0xd8, 0x60));
      gfx->drawCircle(x, y, BLOCK_ATK_R, ink);
    }
    // The four lanes are the axes, so the score and the clock sit on the
    // diagonals, where nothing ever flies.
    char c[8];
    snprintf(c, sizeof(c), "%u", mgScore);
    gfx->setTextColor(ink);
    gfx->setTextSize(3);
    gfx->setCursor(CX - 120 - (int)strlen(c) * 9, CY - 132);
    gfx->print(c);
    uint32_t left = (timeLeft(now, mgUntil) + 999) / 1000;
    snprintf(c, sizeof(c), "%lu", (unsigned long)left);
    gfx->setTextColor(left <= 5 ? UI_BAR_BAD : ink);
    gfx->setCursor(CX + 120 - (int)strlen(c) * 9, CY - 132);
    gfx->print(c);
    if (hint) mgCentered(T(S_BLOCK_HINT), CY + 96, 2, ink);
  } else if (miniGame == MG_TILT) {
    gfx->drawCircle(CX, CY, TILT_ARENA, ink);
    gfx->drawCircle(CX, CY, TILT_ARENA + 1, ink);
    gfx->fillCircle((int)tiltGx, (int)tiltGy, TILT_GOAL, UI_BAR_OK);
    gfx->drawCircle((int)tiltGx, (int)tiltGy, TILT_GOAL, ink);
    for (int i = 0; i < TILT_HOLES; i++) gfx->fillCircle((int)tiltHx[i], (int)tiltHy[i], TILT_HOLE, RGB565_BLACK);
    gfx->fillCircle((int)tiltBx, (int)tiltBy, TILT_BALL, UI_WHITE);
    gfx->drawCircle((int)tiltBx, (int)tiltBy, TILT_BALL, ink);
    char c[8];
    snprintf(c, sizeof(c), "%u", mgScore);
    mgCentered(c, 22, 3, ink);
    if (hint) mgCentered(T(S_TILT_HINT), 120, 2, ink);
    mgTimeBar(now, TILT_MS, 428);
  } else if (miniGame == MG_PUSH) {
    // The slope, the boulder on it, and the creature shoving from below.
    const int x0 = 70, y0 = 360, x1 = 400, y1 = 190;
    gfx->fillTriangle(x0, y0 + 4, x1, y1 + 4, x1, y0 + 4, C565(0x8a, 0x6a, 0x4a));
    gfx->drawLine(x0, y0, x1, y1, ink);
    float f = 0.1f + 0.8f * (float)(pushSteps % PUSH_TOP) / PUSH_TOP;
    int bx = x0 + (int)((x1 - x0) * f), by = y0 + (int)((y1 - y0) * f) - 34;
    gfx->fillCircle(bx, by, 34, C565(0x8a, 0x82, 0x7a));
    gfx->drawCircle(bx, by, 34, ink);
    const uint8_t *th = pet.isEgg() ? nullptr : thumbs.get(pet.speciesId);
    float fc = f - 0.15f;                            // the creature, just behind it on the slope
    int cx = x0 + (int)((x1 - x0) * fc), cy = y0 + (int)((y1 - y0) * fc) - 30;
    if (th) drawThumb(th, cx - thumbCell() / 2, cy - thumbCell() / 2, 2, false);
    // The power bar along the top: yellow, green in the middle, and the needle.
    const int bw = 280, bh = 22, bxl = CX - bw / 2, byt = 84;
    gfx->fillRoundRect(bxl, byt, bw, bh, 6, UI_TRACK);
    int yw = (int)(bw / 2 * PUSH_YELLOW), gw = (int)(bw / 2 * PUSH_GREEN);
    gfx->fillRect(CX - yw, byt, 2 * yw, bh, UI_BAR_WARN);
    gfx->fillRect(CX - gw, byt, 2 * gw, bh, UI_BAR_OK);
    gfx->drawRoundRect(bxl, byt, bw, bh, 6, ink);
    int nx = CX + (int)(pushNeedle(now) * (bw / 2 - 4));
    gfx->fillRect(nx - 3, byt - 8, 6, bh + 16, timerRunning(now, pushLockUntil) ? UI_BAR_BAD : ink);
    char c[8];
    snprintf(c, sizeof(c), "%u", (unsigned)(pushSteps / PUSH_TOP));   // boulders up the hill
    mgCentered(c, 30, 3, ink);
    if (hint) mgCentered(T(S_PUSH_HINT), 126, 2, ink);
    mgTimeBar(now, PUSH_MS, 420);
  } else if (miniGame == MG_SIMON) {
    for (uint8_t i = 0; i < 4; i++) {
      int x, y;
      simonBerryPos(i, &x, &y);
      bool lit = simonLit == (int8_t)i;
      gfx->fillCircle(x, y, SIMON_BERRY, lit ? UI_WHITE : SIMON_COL[i]);
      if (lit) gfx->fillCircle(x, y, SIMON_BERRY - 8, SIMON_COL[i]);
      gfx->drawCircle(x, y, SIMON_BERRY, ink);
      gfx->fillRect(x - 3, y - SIMON_BERRY - 10, 6, 12, C565(0x3a, 0x8a, 0x3a));
    }
    const uint8_t *th = pet.isEgg() ? nullptr : thumbs.get(pet.speciesId);
    if (th) drawThumb(th, CX - thumbCell() / 2, CY - thumbCell() / 2, 2, false);
    mgCentered(T(simonShowing ? S_SIMON_WATCH : S_SIMON_GO), 414, 2, ink);
    char c[8];
    snprintf(c, sizeof(c), "%u", mgScore);
    gfx->setTextColor(ink);
    gfx->setTextSize(3);
    gfx->setCursor(CX - 120 - (int)strlen(c) * 9, CY - 132);
    gfx->print(c);
  } else if (miniGame == MG_SEEK) {
    // The creature peeks out while it is shown and when it is found.
    bool peek = seekStage == SEEK_SHOW || (seekStage == SEEK_REVEAL);
    const uint8_t *th = pet.isEgg() ? nullptr : thumbs.get(pet.speciesId);
    for (uint8_t i = 0; i < 3; i++) {
      int x, y;
      seekBushPos(i, now, &x, &y);
      if (peek && i == seekPet && th) drawThumb(th, x - thumbCell() / 2, y - 60 - thumbCell() / 2, 2, false);
      drawBush(x, y);
      if (seekStage == SEEK_REVEAL && i == seekPicked && i != seekPet)
        gfx->drawCircle(x, y - 10, SEEK_HALF, UI_BAR_BAD);
    }
    char c[12];
    snprintf(c, sizeof(c), "%u/%u", (unsigned)(seekRound < SEEK_ROUNDS ? seekRound + 1 : SEEK_ROUNDS),
             (unsigned)SEEK_ROUNDS);
    mgCentered(c, 60, 2, ink);
    if (seekStage == SEEK_SHOW && seekRound == 0) mgCentered(T(S_SEEK_HINT), 110, 2, ink);
    if (seekStage == SEEK_PICK) mgCentered(T(S_SEEK_PICK), 110, 2, ink);
  }
  if (timerRunning(now, mgGradeUntil)) {
    uint16_t col = mgGradeStr == S_PERFECT || mgGradeStr == S_FOUND ? UI_BAR_OK :
                   mgGradeStr == S_GOOD ? UI_BAR_WARN : UI_BAR_BAD;
    int gy = miniGame == MG_ROCK ? 330 : miniGame == MG_PUSH ? 150 : 360;
    mgCentered(T(mgGradeStr), gy, 3, col);
  }
  gfx->flush();
}

// ---------- the box view over Bill's PC (v3.61) ----------
// Until the PC has screens of its own (v3.62) the box screen pages over it:
// one page per species the PC holds, its six slots on the ring, then pages of
// whatever did not fit the PC when it took the box over (party.box[], usually
// empty). An index is page * BOX_PER_PAGE + slot. Every box caller asks these.
static uint16_t boxLeftPages() {
  int last = -1;
  for (int i = 0; i < BOX_SLOTS; i++) if (!party.box[i].empty()) last = i;
  return (uint16_t)((last + BOX_PER_PAGE) / BOX_PER_PAGE);
}

uint16_t boxViewPages() {
  uint32_t n = (uint32_t)pcSpeciesHeld() + boxLeftPages();
  if (!n) n = 1;
  return n > 255 ? 255 : (uint16_t)n;   // the page is a byte; v3.62 replaces this screen
}

// Where a view index points, pinned down. Resolve it BEFORE moving anything: a
// deposit can add a species, which shifts every later page by one, so an index
// read after it names somebody else (pcmig_test caught exactly that).
// (struct BoxLoc is declared at the top: arduino-cli hoists these prototypes)
static BoxLoc boxLoc(uint16_t idx) {
  uint16_t page = idx / BOX_PER_PAGE, held = pcSpeciesHeld();
  uint8_t slot = idx % BOX_PER_PAGE;
  if (page < held) return { pcSpeciesAt(page), slot, -1 };
  uint16_t k = (uint16_t)((page - held) * BOX_PER_PAGE + slot);
  return { 0, slot, k < BOX_SLOTS ? (int16_t)k : (int16_t)-1 };
}

static bool boxLocAt(const BoxLoc &l, PartyMon &out) {
  out = PartyMon();
  if (l.dex) return pcGet(l.dex, l.slot, out);
  if (l.left < 0) return false;
  out = party.box[l.left];
  return !out.empty();
}

bool boxViewAt(uint16_t idx, PartyMon &out) { return boxLocAt(boxLoc(idx), out); }

// Empties the slot; true only if that LANDED.
static bool boxLocTake(const BoxLoc &l, PartyMon *out) {
  if (l.dex) return pcTake(l.dex, l.slot, out);
  int16_t k = l.left;
  if (k < 0 || party.box[k].empty()) return false;
  PartyMon was = party.box[k];
  party.box[k] = PartyMon();
  if (!party.boxSave()) { party.box[k] = was; return false; }
  if (out) *out = was;
  return true;
}

bool boxViewRelease(uint16_t idx) { return boxLocTake(boxLoc(idx), nullptr); }

// Undoes a deposit that landed in the PC when the party write after it did not.
static void pcUndoPut(const PartyMon &m) {
  int16_t d; uint8_t s;
  if (pcFind(m.uid, &d, &s)) pcTake(d, s, nullptr);
}

// Deposit, withdraw or exchange between party slot `partyIdx` and view `idx`.
// A deposit goes to the creature's OWN species in the PC, whatever page was
// tapped. Ordered so a failure part-way leaves a creature in two places rather
// than none, and then undone; false (nothing moved) when there is no room.
bool boxViewSwap(uint8_t partyIdx, uint16_t idx) {
  if (partyIdx >= PARTY_SLOTS) return false;
  PartyMon p = party.slots[partyIdx], v;
  const BoxLoc loc = boxLoc(idx);
  bool has = boxLocAt(loc, v);
  if (p.empty() && !has) return false;
  if (has && tradeLocked(v)) return false;
  if (!p.empty() && tradeLocked(p)) return false;
  if (has && !p.empty() && p.dex == v.dex && loc.dex) {
    // same species: one slot of the PC changes hands, so a full six is no bar
    if (!pcReplace(v.dex, loc.slot, p)) return false;
    party.slots[partyIdx] = v;
    if (party.save()) return true;
    party.slots[partyIdx] = p;
    pcReplace(v.dex, loc.slot, v);
    return false;
  }
  if (!p.empty() && pcPut(p) < 0) return false;          // deposit first: no room, no move
  if (has) {
    if (!boxLocTake(loc, nullptr)) { if (!p.empty()) pcUndoPut(p); return false; }
    party.slots[partyIdx] = v;
  } else {
    party.slots[partyIdx] = PartyMon();
  }
  if (party.save()) return true;
  party.slots[partyIdx] = p;                              // the party did not land: undo
  if (has && pcPut(v) < 0) { party.slots[partyIdx] = v; party.save(); }
  if (!p.empty()) pcUndoPut(p);
  return false;
}

// How many of a species the player OWNS right now: in the PC, in the party, or
// as the live pet (owner, 2026-10-24). The one answer the Pokedex will ask.
uint8_t ownedCount(int16_t dex) {
  uint16_t n = pcCount(dex);
  for (auto &m : party.slots) if (!m.empty() && m.dex == dex) n++;
  for (auto &m : party.box) if (!m.empty() && m.dex == dex) n++;
  if (!pet.isEgg() && pet.speciesId == dex) n++;
  return n > 255 ? 255 : (uint8_t)n;
}

// The Pokedex's filled entry (owner, v3.89): the species has been the player's.
// Raised (registered), held right now, or a legendary or one-off already caught
// -- the ones that do not come back if traded away; their caught bits are
// saved already, so this needs no new save data. An ordinary species released
// or traded away to the last one goes back to its silhouette, and is easy to
// meet again. The green dot is registered: raised and fully logged.
bool dexObtained(int16_t dex) {
  if (dex < 1 || dex > DEX_COUNT) return false;
  if (pet.isRegistered(dex) || ownedCount(dex)) return true;
  for (uint8_t i = 0; i < wildLegendCount(); i++)
    if (wildLegendDex(i) == dex && pet.legendCaught(i)) return true;
  for (uint8_t i = 0; i < wildFixedCount(); i++)
    if (wildFixedDex(i) == dex && pet.fixedCaught(i)) return true;
  return false;
}

// The first boot of v3.61 moves the NVS box into the PC, once. Each creature
// already in the PC (a power cut part-way through an earlier attempt) is
// skipped, so it cannot arrive twice. What does not fit -- more than six of a
// species -- stays in party.box[] under the new key "boxl"; the old "box" key
// is never written again, so a downgrade reads the box as it was today.
void pcMigrateBox() {
  // PC unavailable: the old box stands in. If it had already moved ("boxl"
  // exists), "box" is migration day's copy of creatures now in the PC, so
  // read what did not fit instead -- never the stale copy.
  if (!pcAvailable()) { if (party.boxKeyStored("boxl")) party.loadBox("boxl"); return; }
  if (pcMigrated()) { party.loadBox("boxl"); return; }
  PartyMon left[BOX_SLOTS];
  int nl = 0, moved = 0;
  for (int i = 0; i < BOX_SLOTS; i++) {
    const PartyMon &m = party.box[i];
    if (m.empty()) continue;
    if (pcFind(m.uid, nullptr, nullptr) || pcPut(m) >= 0) moved++;
    else left[nl++] = m;
  }
  party.loadBox("boxl");
  for (int i = 0; i < BOX_SLOTS; i++) party.box[i] = i < nl ? left[i] : PartyMon();
  if (!party.boxSave()) return;            // try again next boot; nothing is lost
  if (!pcSetMigrated()) return;
  Serial.printf("pc: moved %d from the box, %d did not fit\n", moved, nl);
}

// ---------- Bill's PC, the screens (v3.62) ----------
// The party hub opens it: a region chooser (the Pokedex's), then that region's
// species on the Pokedex's 4x4 grid -- COLOURED where the PC holds one (with how
// many, 1-6), OUTLINED where only the party, the leftovers or the live pet does,
// a grey silhouette otherwise -- then a species' ring of six: its sheet, TO
// PARTY, RELEASE. A seventh of a species with a full party opens the same ring
// to choose who makes room. Everything moves through the box view, so the
// rules are the ones v3.61 tested.
bool pcMissingOnly = false;   // v3.63: list only species not owned
int16_t pcJumpMark = 0;       // v3.63: the cell GO TO # landed on, outlined

#define PC_LO (REGIONS[pcRegion % GAL_REGIONS].lo)
#define PC_HI (REGIONS[pcRegion % GAL_REGIONS].hi)
#define PC_FOOT_Y (GAL_Y + 4 * GAL_CELL)   // below the grid: GO TO # and the filter

// Species OWNED in a range (v3.63): the Pokedex chooser's count.
uint16_t ownedIn(int16_t lo, int16_t hi) {
  uint16_t n = 0;
  for (int16_t d = lo; d <= hi && d <= DEX_COUNT; d++) n += ownedCount(d) ? 1 : 0;
  return n;
}

uint16_t pcHeldIn(int16_t lo, int16_t hi) {
  uint16_t n = 0;
  for (int16_t d = lo; d <= hi && d <= DEX_COUNT; d++) n += pcCount(d) ? 1 : 0;
  return n;
}

// The species the grid lists, in order: the region's, or only the ones not
// owned. THE one list -- drawing, tapping and paging all walk it.
static bool pcListed(int16_t d) { return !pcMissingOnly || !ownedCount(d); }
uint16_t pcListCount() {
  uint16_t n = 0;
  for (int16_t d = PC_LO; d <= PC_HI && d <= DEX_COUNT; d++) n += pcListed(d) ? 1 : 0;
  return n;
}
int16_t pcListAt(uint16_t k) {
  for (int16_t d = PC_LO; d <= PC_HI && d <= DEX_COUNT; d++)
    if (pcListed(d) && k-- == 0) return d;
  return 0;
}
uint8_t pcPages() {
  uint16_t n = (pcListCount() + GAL_PER_PAGE - 1) / GAL_PER_PAGE;
  return (uint8_t)(n ? (n > 255 ? 255 : n) : 1);
}

// Cell i (0..15) of the grid, and the species under a tap (0 = none).
void pcCellPos(uint8_t i, int *x, int *y) {
  *x = GAL_X + (i % 4) * GAL_CELL;
  *y = GAL_Y + (i / 4) * GAL_CELL;
}
int16_t pcGridAt(int16_t x, int16_t y) {
  int c = (x - GAL_X) / GAL_CELL, r = (y - GAL_Y) / GAL_CELL;
  if (x < GAL_X || y < GAL_Y || c > 3 || r > 3) return 0;
  return pcListAt((uint16_t)(pcPage * GAL_PER_PAGE + r * 4 + c));
}

// The box-view index of a PC slot: the species' rank among those held, times
// six, plus the slot. The sheet, TO PARTY and RELEASE all take one.
uint16_t boxViewIndexOf(int16_t dex, uint8_t slot) {
  uint16_t rank = 0;
  for (int16_t d = 1; d < dex; d++) rank += pcCount(d) ? 1 : 0;
  return (uint16_t)(rank * BOX_PER_PAGE + slot);
}

void pcOpenFresh() {
  pcOpen = true;
  pcPick = true;
  pcSpecies = 0;
  pcSeventh = false;
  pcJumpMark = 0;
  rpickPage = 0;
  boxDetail = 0;
  releaseConfirm = false;
}

// Is the newcomer waiting on the party screen a seventh of its species? Then
// the hub offers its ring, to let one of the six go instead.
bool pcSeventhDue() {
  return partyPick && pcAvailable() && pet.endedKind != CER_NONE &&
         pcCount(pet.endedMon.dex) >= PC_PER_SPECIES;
}
void pcOpenSeventh() {
  pcOpenFresh();
  pcPick = false;
  pcSpecies = pet.endedMon.dex;
  pcSeventh = true;
}

// A party creature into the PC, at its own species. False (nothing moved) with
// six already, no PC, or a creature promised to a trade.
bool pcDeposit(uint8_t partyIdx) {
  PartyMon p = party.slots[partyIdx];
  if (p.empty() || tradeLocked(p)) return false;
  if (!pcAvailable()) {                       // the old box stands in (v3.66)
    if (!boxStore(p)) return false;
    party.slots[partyIdx] = PartyMon();
    if (party.save()) return true;
    party.slots[partyIdx] = p;
    for (auto &b : party.box) if (!b.empty() && b.uid == p.uid) b = PartyMon();
    party.boxSave();
    return false;
  }
  if (pcPut(p) < 0) return false;
  party.slots[partyIdx] = PartyMon();
  if (party.save()) return true;
  party.slots[partyIdx] = p;
  pcUndoPut(p);
  return false;
}

// Down is one level up: the sheet, the ring, the grid, the chooser, the party.
void pcBack() {
  if (boxDetail) { boxDetail = 0; releaseConfirm = false; return; }
  if (pcSpecies) {
    pcSpecies = 0;
    if (pcSeventh) { pcSeventh = false; pcOpen = false; }   // back to the waiting newcomer
    return;
  }
  if (!pcPick) { pcPick = true; return; }
  pcOpen = false;
}

static void pcRenderGrid() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char head[36];
  snprintf(head, sizeof(head), "%s %u", REGIONS[pcRegion % GAL_REGIONS].name, pcHeldIn(PC_LO, PC_HI));
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(head) * 9, 36);
  gfx->print(head);
  if (party.boxCount()) {             // what did not fit the PC: the old list
    char more[20];
    snprintf(more, sizeof(more), T(S_PC_MORE_FMT), (unsigned)party.boxCount());
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(more) * 3, 66);
    gfx->print(more);
  }
  for (uint8_t i = 0; i < GAL_PER_PAGE; i++) {
    int16_t dex = pcListAt((uint16_t)(pcPage * GAL_PER_PAGE + i));
    if (!dex) break;
    int x, y;
    pcCellPos(i, &x, &y);
    uint8_t held = pcCount(dex);
    bool owned = ownedCount(dex) > 0;
    const uint8_t *t = thumbs.get(dex);
    if (t) {
      if (held) drawThumb(t, x, y, 2, false);
      else drawThumbInk(t, x, y, 2, owned ? INK_K : UI_TRACK);
    } else {
      char num[6];
      snprintf(num, sizeof(num), "%d", dex);
      gfx->setTextColor(held ? UI_INK : UI_INK_SOFT);
      gfx->setTextSize(2);
      gfx->setCursor(x + 24, y + 32);
      gfx->print(num);
    }
    if (!held && owned) gfx->drawRoundRect(x + 2, y + 2, GAL_CELL - 4, GAL_CELL - 4, 10, UI_BAR_OK);
    if (dex == pcJumpMark) gfx->drawRoundRect(x, y, GAL_CELL, GAL_CELL, 12, UI_BAR_WARN);
    if (held) {
      char n[3] = { (char)('0' + held), 0, 0 };
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(x + GAL_CELL - 16, y + 4);
      gfx->print(n);
    }
  }
  char foot[40];
  snprintf(foot, sizeof(foot), "%d/%d  %s", pcPage + 1, (int)pcPages(), T(S_GOTO));
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(foot) * 6, PC_FOOT_Y + 6);
  gfx->print(foot);
  const char *flt = T(pcMissingOnly ? S_SHOW_ALL : S_MISSING_ONLY);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(flt) * 3, PC_FOOT_Y + 28);
  gfx->print(flt);
  uiChrome();
  gfx->flush();
}

static void pcRenderRing() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char head[32];
  snprintf(head, sizeof(head), "%s %u/%u", DEX_TBL[pcSpecies].name, pcCount(pcSpecies), PC_PER_SPECIES);
  gfx->setTextColor(DEX_TBL[pcSpecies].accent);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(head) * 6, 40);
  gfx->print(head);
  if (pcSeventh) {
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(T(S_PC_SEVENTH)) * 3, PSLOT_PROMPT_Y);
    gfx->print(T(S_PC_SEVENTH));
  }
  for (uint8_t i = 0; i < PC_PER_SPECIES; i++) {
    PartyMon m;
    pcGet(pcSpecies, i, m);
    drawRingSlot(i, m);
  }
  drawPartyHub(T(S_PC_BTN), T(S_BACK), false);
  uiChrome();
  gfx->flush();
}

void renderPc() {
  if (pcPick) { renderRegionPick(RPICK_FOR_PC); return; }
  if (pcSpecies && !boxDetail && !pcSeventh && !pcCount(pcSpecies)) pcSpecies = 0;   // its last one left
  if (pcSpecies && boxDetail) { renderBoxDetail(); return; }
  if (pcSpecies) { pcRenderRing(); return; }
  pcRenderGrid();
}

static void pcRingTap(int16_t x, int16_t y) {
  if (tradeOpen) {                         // chosen for a trade (v4.12): its card
    if (partyHubAt(x, y)) { pcBack(); sfxPlay(SFX_TAP); return; }
    int i = ringSlotAt(x, y);
    if (i < 0 || i >= PC_PER_SPECIES) return;
    PartyMon m;
    if (!pcGet(pcSpecies, (uint8_t)i, m)) { sfxPlay(SFX_DENY); return; }
    tradeShowSheet(m);
    return;
  }
  if (boxDetail) {                         // the sheet, as the box's
    if (releaseConfirm) { monSheetConfirmTap(x, y, true); return; }
    if (monSheetBtn(x, y, true)) {         // TO PARTY: a free slot, or choose who steps out
      int free = party.firstFree();
      if (free < 0) {
        boxSel = boxDetail;
        boxDetail = 0;
        pcOpen = false;
        sfxPlay(SFX_TAP);
        return;
      }
      sfxPlay(boxViewSwap((uint8_t)free, boxDetail - 1) ? SFX_MEDAL : SFX_DENY);
      boxDetail = 0;
      if (!pcCount(pcSpecies)) pcSpecies = 0;
      return;
    }
    if (monSheetBtn(x, y, false)) { releaseConfirm = true; sfxPlay(SFX_TAP); return; }
    boxDetail = 0;
    releaseConfirm = false;
    return;
  }
  if (partyHubAt(x, y)) { pcBack(); sfxPlay(SFX_TAP); return; }
  int i = ringSlotAt(x, y);
  if (i < 0 || i >= PC_PER_SPECIES) return;
  PartyMon m;
  if (!pcGet(pcSpecies, (uint8_t)i, m)) { sfxPlay(SFX_DENY); return; }
  if (pcSeventh) {                         // this one goes; the newcomer takes its slot
    if (tradeLocked(m) || !pcReplace(pcSpecies, (uint8_t)i, pet.endedMon)) { sfxPlay(SFX_DENY); return; }
    snprintf(partyBannerName, sizeof(partyBannerName), "%s",
             pet.endedMon.nick[0] ? pet.endedMon.nick : DEX_TBL[pet.endedMon.dex].name);
    partyBannerUntil = millis() + 3500;
    pet.clearEnded();
    partyPick = false;
    pcSeventh = false;
    pcSpecies = 0;
    pcOpen = false;
    partyOpen = false;
    sfxPlay(SFX_MEDAL);
    return;
  }
  boxDetail = boxViewIndexOf(pcSpecies, (uint8_t)i) + 1;
  releaseConfirm = false;
  sfxPlay(SFX_TAP);
}

void pcTap(int16_t x, int16_t y) {
  if (pcPick) {
    int r = regionPickTap(x, y, RPICK_FOR_PC);
    if (r >= 0) { pcRegion = (uint8_t)r; pcPage = 0; pcPick = false; pcJumpMark = 0; sfxPlay(SFX_TAP); }
    else if (rpickBackHit(x, y, RPICK_FOR_PC)) pcOpen = false;
    return;
  }
  if (pcSpecies) { pcRingTap(x, y); return; }
  if (y < GAL_Y) {                          // the header: the list of what did not fit
    if (party.boxCount() && tradeOpen) {    // in a trade: the picker on the leftovers' pages
      pcOpen = false;
      tradePickSrc = (uint8_t)(pcSpeciesHeld() + 1);
      sfxPlay(SFX_TAP);
      return;
    }
    if (party.boxCount()) { pcOpen = false; boxOpen = true; boxPage = 0; sfxPlay(SFX_TAP); }
    return;
  }
  if (y >= PC_FOOT_Y) {                     // the footer: GO TO #, or the filter below it
    if (y >= PC_FOOT_Y + 24) { pcMissingOnly = !pcMissingOnly; pcPage = 0; pcJumpMark = 0; }
    else jumpOpenFor(true);
    sfxPlay(SFX_TAP);
    return;
  }
  int16_t dex = pcGridAt(x, y);
  if (!dex || !pcCount(dex)) { sfxPlay(SFX_DENY); return; }
  pcSpecies = dex;
  pcJumpMark = 0;
  sfxPlay(SFX_TAP);
}

// ---------- GO TO # (v3.63) ----------
// A number pad shared by the Pokedex and Bill's PC. dexJump() is the ONE answer
// for where a number lands -- region, page and the outlined cell -- on either.
bool jumpOpen = false;
bool jumpForPc = false;
char jumpBuf[5] = "";
int16_t galleryJumpMark = 0;   // the Pokedex cell GO TO # landed on
#define JUMP_KEY 74
#define JUMP_X (CX - 3 * JUMP_KEY / 2)
#define JUMP_Y 104      // v3.96: up 14, so the taller BACK still sits on the glass
#define JUMP_BACK_Y (JUMP_Y + 4 * JUMP_KEY)   // the band under the pad: BACK

void jumpOpenFor(bool forPc) {
  jumpOpen = true;
  jumpForPc = forPc;
  jumpBuf[0] = 0;
}

// Key k: 0-8 are 1-9, then DEL, 0, GO.
void jumpKeyRect(uint8_t k, int *x, int *y) {
  *x = JUMP_X + (k % 3) * JUMP_KEY;
  *y = JUMP_Y + (k / 3) * JUMP_KEY;
}
int jumpKeyAt(int16_t x, int16_t y) {
  if (x < JUMP_X || y < JUMP_Y) return -1;
  int c = (x - JUMP_X) / JUMP_KEY, r = (y - JUMP_Y) / JUMP_KEY;
  return (c < 3 && r < 4) ? r * 3 + c : -1;
}

bool dexJump(int16_t n, bool forPc) {
  if (n < 1 || n > DEX_COUNT) return false;
  uint8_t r = regionOfDex(n);
  if (r >= GAL_REGIONS || !regionAvailable(r)) return false;   // no pack: nothing to show
  uint8_t page = (uint8_t)((n - REGIONS[r].lo) / GAL_PER_PAGE);
  if (forPc) {
    pcMissingOnly = false;          // the number asked for must be on the grid
    pcRegion = r; pcPick = false; pcSpecies = 0; pcPage = page; pcJumpMark = n;
  } else {
    galleryRegion = r; galleryPick = false; galleryDetail = 0; galleryPage = page;
    galleryJumpMark = n; galleryDirty = true;
  }
  return true;
}

void renderJump() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char shown[12];
  snprintf(shown, sizeof(shown), "#%s_", jumpBuf);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(shown) * 9, 72);
  gfx->print(shown);
  static const char *const KEYS[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "<", "0", "GO" };
  for (uint8_t k = 0; k < 12; k++) {
    int x, y;
    jumpKeyRect(k, &x, &y);
    gfx->fillRoundRect(x + 3, y + 3, JUMP_KEY - 6, JUMP_KEY - 6, 12, k == 11 ? UI_BAR_OK : UI_WHITE);
    gfx->drawRoundRect(x + 3, y + 3, JUMP_KEY - 6, JUMP_KEY - 6, 12, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(3);
    gfx->setCursor(x + JUMP_KEY / 2 - (int)strlen(KEYS[k]) * 9, y + JUMP_KEY / 2 - 11);
    gfx->print(KEYS[k]);
  }
  drawBackPill(BACK_JUMP);
  uiChrome();
  gfx->flush();
}

void jumpTap(int16_t x, int16_t y) {
  int k = jumpKeyAt(x, y);
  if (k < 0) {   // BACK below the pad (labelled), or above it as before
    if (y < JUMP_Y - 10 || y >= backZoneY(BACK_JUMP)) { jumpOpen = false; sfxPlay(SFX_TAP); }
    return;
  }
  size_t len = strlen(jumpBuf);
  if (k == 9) { if (len) jumpBuf[len - 1] = 0; sfxPlay(SFX_TAP); return; }
  if (k == 11) {
    if (len && dexJump((int16_t)atoi(jumpBuf), jumpForPc)) { jumpOpen = false; sfxPlay(SFX_TAP); }
    else sfxPlay(SFX_DENY);
    return;
  }
  if (len >= 4) { sfxPlay(SFX_DENY); return; }
  jumpBuf[len] = (char)(k == 10 ? '0' : '1' + k);
  jumpBuf[len + 1] = 0;
  sfxPlay(SFX_TAP);
}

// ---------- the box ----------
// Storage past the six that fight. A creature is moved by picking a party slot
// and then a box slot, which swaps them -- so one gesture covers deposit,
// withdraw and exchange rather than needing three.
void renderBox() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char head[32];
  snprintf(head, sizeof(head), T(S_BOX_FMT), (unsigned)(pcTotal() + party.boxCount()),
           (unsigned)(DEX_COUNT * PC_PER_SPECIES));
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(head) * 6, 40);
  gfx->print(head);
  if (boxSwapFrom) {
    const PartyMon &p = party.slots[boxSwapFrom - 1];
    char sub[40];
    snprintf(sub, sizeof(sub), T(S_BOX_SWAP),
             p.empty() ? "-" : (p.nick[0] ? p.nick : DEX_TBL[p.dex].name));
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(sub) * 3, PSLOT_PROMPT_Y);
    gfx->print(sub);
  }
  for (uint8_t i = 0; i < BOX_PER_PAGE; i++) {
    PartyMon m;
    boxViewAt((uint16_t)(boxPage * BOX_PER_PAGE + i), m);
    drawRingSlot(i, m);
  }
  {
    char pg[12];
    snprintf(pg, sizeof(pg), "%u/%u", (unsigned)(boxPage + 1), (unsigned)boxViewPages());
    drawPartyHub(pg, T(S_BOX_BTN), boxSwapFrom != 0);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 392);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

void boxTap(int16_t x, int16_t y) {
  // The sheet is checked first and is modal in the same way the party's is.
  if (boxDetail) {
    if (releaseConfirm) { monSheetConfirmTap(x, y, true); return; }
    if (monSheetBtn(x, y, true)) {          // TO PARTY
      int free = party.firstFree();
      if (free < 0) { sfxPlay(SFX_DENY); return; }
      if (!boxViewSwap((uint8_t)free, boxDetail - 1)) { sfxPlay(SFX_DENY); return; }
      boxDetail = 0;
      boxSel = 0;
      sfxPlay(SFX_MEDAL);
      return;
    }
    if (monSheetBtn(x, y, false)) {         // RELEASE -- ask first, always
      releaseConfirm = true;
      sfxPlay(SFX_TAP);
      return;
    }
    boxDetail = 0;                          // anywhere else backs out
    releaseConfirm = false;
    sfxPlay(SFX_TAP);
    return;
  }
  for (uint8_t i = 0; i < BOX_PER_PAGE; i++) {
    uint16_t idx = (uint16_t)(boxPage * BOX_PER_PAGE + i);
    if (ringSlotAt(x, y) != (int)i) continue;
    PartyMon here;
    bool has = boxViewAt(idx, here);
    if (boxSwapFrom) {           // a party slot is waiting: complete the trade
      if (!boxViewSwap(boxSwapFrom - 1, idx)) {   // nothing to move, or no room
        sfxPlay(SFX_DENY);
        return;
      }
      boxSwapFrom = 0;
      boxSel = 0;
      sfxPlay(SFX_MEDAL);
      return;
    }
    // Otherwise open its SHEET. It used to go straight to the party, which is a
    // lot to happen from one tap and left nowhere to put RELEASE; the sheet
    // offers TO PARTY explicitly and shows what you are about to move.
    if (!has) { sfxPlay(SFX_DENY); return; }
    if (party.firstFree() < 0) {
      boxSel = idx + 1;          // party is full: go choose who steps out
      boxOpen = false;
      sfxPlay(SFX_TAP);
      return;
    }
    boxDetail = idx + 1;
    releaseConfirm = false;
    sfxPlay(SFX_TAP);
    return;
  }
  boxOpen = false;               // anywhere else backs out
  boxSwapFrom = 0;
  boxDetail = 0;
  releaseConfirm = false;
}

// ---------- party ----------

void drawPartySlot(int i, const PartyMon &m) { drawRingSlot(i + 1, m); }

// The creature being raised, in the party ring's first position (v4.15): drawn
// like a banked slot from a snapshot of the live pet, in a gold ring so it reads
// as the one being raised. An egg shows as one.
void drawPetSlot() {
  int cx, cy;
  partyPetSlotPos(&cx, &cy);
  if (pet.isEgg()) {
    gfx->fillCircle(cx, cy, PSLOT_R, UI_WHITE);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(cx - (int)strlen(T(S_EGG_HDR)) * 6, cy - 8);
    gfx->print(T(S_EGG_HDR));
  } else {
    drawRingSlot(0, pet.toPartyMon());
  }
  for (int k = 0; k < 3; k++) gfx->drawCircle(cx, cy, PSLOT_R + 1 + k, UI_BAR_WARN);
}

void drawRingSlot(int r, const PartyMon &m) {
  int cx, cy;
  ringSlotPos(r, &cx, &cy);
  gfx->fillCircle(cx, cy, PSLOT_R, m.empty() ? UI_TRACK : UI_WHITE);
  gfx->drawCircle(cx, cy, PSLOT_R, UI_INK);
  gfx->drawCircle(cx, cy, PSLOT_R - 1, UI_INK);
  if (m.empty()) {
    gfx->setTextColor(0x8410);
    gfx->setTextSize(2);
    gfx->setCursor(cx - (int)strlen(T(S_PARTY_EMPTY)) * 6, cy - 8);
    gfx->print(T(S_PARTY_EMPTY));
    return;
  }
  const uint8_t *th = thumbs.get(m.dex);
  if (th) drawThumb(th, cx - 24, cy - 44, 1, false);
  const DexEntry &d = DEX_TBL[m.dex];
  const char *nm = m.nick[0] ? m.nick : d.name;
  gfx->setTextColor(d.accent);
  gfx->setTextSize(1);
  gfx->setCursor(cx - (int)strlen(nm) * 3, cy + 8);
  gfx->print(nm);
  if (m.shiny) {
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setCursor(cx + (int)strlen(nm) * 3 + 3, cy + 8);
    gfx->print("*");
  }
  char lv[12];
  snprintf(lv, sizeof(lv), T(S_LVL_FMT), (unsigned)m.level);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(cx - (int)strlen(lv) * 6, cy + 20);
  gfx->print(lv);
}

// The hub in the middle of the ring. On the party it is the BOX button; in the
// box it is the page. Either way the centre of a round panel is the easiest
// place on it to hit, so the primary action belongs there.
void drawPartyHub(const char *top, const char *bot, bool armed) {
  gfx->fillCircle(CX, PSLOT_CY, PSLOT_HUB_R, armed ? UI_BAR_WARN : UI_BG_DAY);
  gfx->drawCircle(CX, PSLOT_CY, PSLOT_HUB_R, UI_INK);
  gfx->drawCircle(CX, PSLOT_CY, PSLOT_HUB_R - 1, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(top) * 6, PSLOT_CY - 14);
  gfx->print(top);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(bot) * 3, PSLOT_CY + 10);
  gfx->print(bot);
}

void renderParty() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);

  char head[24];
  snprintf(head, sizeof(head), T(S_PARTY_FMT), party.count() + 1);   // the live pet is one of the six
  gfx->setTextColor(UI_INK);
  if (cordPick || vitPick) {
    // The Linking Cord asking for KARRABLAST's or SHELMET's partner, or a
    // vitamin for its target: the question REPLACES the title. Under it, it
    // collided with the size-3 header; the count is not what anybody is
    // looking at here.
    const char *ask = T(cordPick ? S_CORD_PICK : S_VIT_PICK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(ask) * 6, 52);
    gfx->print(ask);
  } else {
    gfx->setTextSize(3);
    gfx->setCursor(CX - (int)strlen(head) * 9, 42);
    gfx->print(head);
  }

  // the box lives behind the hub in the middle of the ring; it also shows how
  // full it is, so the player knows there is anything in there without opening
  if (vitPick && !pet.isEgg()) {
    // the hub is the creature being raised
    drawPartyHub(pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name, T(S_VIT_LIVE), true);
  } else if ((!partyPick && !cordPick && !vitPick) || pcSeventhDue()) {
    char bl[24];
    snprintf(bl, sizeof(bl), "%u", (unsigned)(pcTotal() + party.boxCount()));
    drawPartyHub(bl, T(S_PC_BTN), boxSwapFrom != 0 || partyPick);
  }

  if (boxSel) {
    PartyMon b;
    boxViewAt(boxSel - 1, b);
    char sw[44];
    snprintf(sw, sizeof(sw), T(S_BOX_SWAP),
             b.nick[0] ? b.nick : DEX_TBL[b.dex].name);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(sw) * 3, PSLOT_PROMPT_Y);
    gfx->print(sw);
  }

  // when a newcomer is waiting, say so instead of the usual hint. The urgency
  // is carried by the red CLOSE button below, not by tinting the sentence:
  // UI_BAR_BAD as small text on cream is 3.2:1.
  if (partyPick) {
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(T(S_PARTY_FULL)) * 3, PSLOT_PROMPT_Y);
    gfx->print(T(S_PARTY_FULL));
  }

  drawPetSlot();
  for (int i = 0; i < PARTY_BANKED; i++) drawPartySlot(i, party.slots[i]);

  // exit: an explicit button, always in the same place
  const char *ex = partyPick ? T(S_PARTY_LETGO) : T(S_CLOSE);
  gfx->fillRoundRect(PARTYCLOSE_X, PARTYCLOSE_Y, PARTYCLOSE_W, PARTYCLOSE_H, 12,
                     partyPick ? UI_BAR_BAD : UI_TRACK);
  gfx->drawRoundRect(PARTYCLOSE_X, PARTYCLOSE_Y, PARTYCLOSE_W, PARTYCLOSE_H, 12, UI_INK);
  gfx->setTextColor(partyPick ? UI_WHITE : UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(ex) * 6, PARTYCLOSE_Y + 14);
  gfx->print(ex);
  uiChrome();
  gfx->flush();
}

// ---------- a party of seven (v4.15) ----------
// Before v4.15 the creature being raised was not a party member, so a save
// could hold it AND six banked. Now a trainer holds six in all, and an older
// save's seventh is the player's to choose (owner, 2026-12-27): the six banked
// on the raw ring, a tap asks, YES sends that one to Bill's PC (or, with six of
// its species already there, to the leftovers the PC grid lists). The screen
// is modal and is asked of the party itself -- partyTrimDue() -- so nothing can
// start (a fight brings the first six, a farewell would bank an eighth) until
// it is done.
uint8_t trimSel = 0;   // party index + 1 being asked about, 0 = none

bool partyTrimDue() { return party.overfull() && !pet.awaitingStarter(); }

// THE move off the party for the trim: the PC, else the leftovers -- the
// leftovers always have room, so a creature is never stuck in a seventh slot.
bool trimSend(uint8_t i) {
  if (i >= PARTY_SLOTS || party.slots[i].empty() || tradeLocked(party.slots[i])) return false;
  if (!pcDeposit(i)) {
    PartyMon p = party.slots[i];
    if (!boxStore(p)) return false;
    party.slots[i] = PartyMon();
    if (!party.save()) {
      party.slots[i] = p;
      for (auto &b : party.box) if (!b.empty() && b.uid == p.uid) b = PartyMon();
      party.boxSave();
      return false;
    }
  }
  party.compact();   // the last slot moves into the gap, so slots 0-4 hold the five
  return true;
}

void renderTrim() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_TRIM_TITLE)) * 9, 42);
  gfx->print(T(S_TRIM_TITLE));
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(T(S_TRIM_ASK)) * 3, PSLOT_PROMPT_Y);
  gfx->print(T(S_TRIM_ASK));
  for (int r = 0; r < PARTY_SLOTS; r++) drawRingSlot(r, party.slots[r]);
  drawPartyHub(T(S_PC_BTN), "", false);
  if (trimSel && trimSel <= PARTY_SLOTS && !party.slots[trimSel - 1].empty()) {
    const PartyMon &m = party.slots[trimSel - 1];
    char q[48];
    snprintf(q, sizeof(q), T(S_TRIM_Q), m.nick[0] ? m.nick : DEX_TBL[m.dex].name);
    drawConfirmPanel(q, nullptr, nullptr, UI_INK, T(S_YES), UI_BAR_OK, UI_WHITE, T(S_NO), UI_TRACK, UI_INK);
  }
  gfx->flush();
}

// Where the trim's slot r is drawn, and its confirm's two buttons, for a test.
void trimSlotPos(int r, int *x, int *y) { ringSlotPos(r, x, y); }

void trimTap(int16_t x, int16_t y) {
  if (trimSel) {                              // modal: YES, NO, nothing else
    uint8_t i = trimSel - 1;
    if (inRect(x, y, CONFIRM_BTN_X, CONFIRM_B1_Y, CONFIRM_BTN_W, CONFIRM_BTN_H)) {
      trimSel = 0;
      sfxPlay(trimSend(i) ? SFX_MEDAL : SFX_DENY);
    } else if (inRect(x, y, CONFIRM_BTN_X, CONFIRM_B2_Y, CONFIRM_BTN_W, CONFIRM_BTN_H)) {
      trimSel = 0;
      sfxPlay(SFX_TAP);
    }
    return;
  }
  int r = ringSlotAt(x, y);
  if (r < 0 || party.slots[r].empty()) return;
  if (tradeLocked(party.slots[r])) { sfxPlay(SFX_DENY); return; }
  trimSel = (uint8_t)(r + 1);
  sfxPlay(SFX_TAP);
}

// ---------- teclado para renombrar ----------

static const char KB_KEYS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ.-";  // 28 + DEL + OK = 30
#define KB_COLS 6
#define KB_X 40
#define KB_Y 150
#define KB_W 64
#define KB_H 52

// The keyboard is shared, so it has to be told what it is naming. It used to
// hardcode pet.rename() on commit, which is why a second caller needed this.
void openKeyboardFor(uint8_t target) {
  kbTarget = target;
  kbOpen = true;
  const char *cur = (target == KB_TRAINER) ? pet.trainerName : pet.nick;
  strncpy(nameBuf, cur, sizeof(nameBuf) - 1);
  nameBuf[sizeof(nameBuf) - 1] = 0;
  nameLen = strlen(nameBuf);
}
void openKeyboard() { openKeyboardFor(KB_PET); }

void renderKeyboard() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_NAME)) * 6, 56);
  gfx->print(T(S_NAME));
  // buffer actual
  gfx->fillRoundRect(83, 84, 300, 40, 8, UI_WHITE);
  gfx->drawRoundRect(83, 84, 300, 40, 8, UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(95, 94);
  gfx->print(nameLen ? nameBuf : "_");

  for (int i = 0; i < 30; i++) {
    int x = KB_X + (i % KB_COLS) * KB_W, y = KB_Y + (i / KB_COLS) * KB_H;
    bool special = (i >= 28);
    gfx->fillRoundRect(x, y, KB_W - 6, KB_H - 6, 6, special ? UI_BAR_WARN : UI_WHITE);
    gfx->drawRoundRect(x, y, KB_W - 6, KB_H - 6, 6, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    if (i < 28) {
      gfx->setCursor(x + KB_W / 2 - 9, y + KB_H / 2 - 10);
      gfx->print(KB_KEYS[i]);
    } else {
      const char *lab = (i == 28) ? "<-" : "OK";
      gfx->setCursor(x + KB_W / 2 - 15, y + KB_H / 2 - 10);
      gfx->print(lab);
    }
  }
  gfx->flush();
}

void keyboardTap(int16_t x, int16_t y) {
  int col = (x - KB_X) / KB_W, row = (y - KB_Y) / KB_H;
  if (col < 0 || col >= KB_COLS || row < 0 || row >= 5) return;
  int i = row * KB_COLS + col;
  if (i >= 30) return;
  if (i == 28) {  // borrar
    if (nameLen) nameBuf[--nameLen] = 0;
  } else if (i == 29) {  // OK
    if (kbTarget == KB_TRAINER) pet.renameTrainer(nameBuf);
    else pet.rename(nameBuf);
    kbOpen = false;
  } else if (nameLen < sizeof(nameBuf) - 1) {
    nameBuf[nameLen++] = KB_KEYS[i];
    nameBuf[nameLen] = 0;
  }
}

// ---------- galeria pokedex ----------


// The box drawThumb() centres a sprite in, for callers defined above GAL_CELL.
int thumbCell() { return GAL_CELL; }

// dibuja una miniatura centrada en su celda; sil=true la pinta en tinta
void drawThumb(const uint8_t *b, int x, int y, int s, bool sil) {
  uint8_t w = b[0], h = b[1], n = b[2];
  const uint8_t *pal = b + 3;
  const uint8_t *d = pal + n * 2;
  int ox = x + (GAL_CELL - w * s) / 2;
  int oy = y + (GAL_CELL - h * s) / 2;
  for (int r = 0; r < h; r++) {
    for (int c = 0; c < w; c++) {
      uint8_t idx = d[r * w + c];
      if (idx == 0xFF) continue;
      uint16_t col = sil ? INK_K : (uint16_t)(pal[idx * 2] | (pal[idx * 2 + 1] << 8));
      gfx->fillRect(ox + c * s, oy + r * s, s, s, col);
    }
  }
}

// A thumbnail as a solid silhouette in `col`: Bill's PC draws the owned-but-not-
// stored ones in ink and the rest in the track grey.
void drawThumbInk(const uint8_t *b, int x, int y, int s, uint16_t col) {
  uint8_t w = b[0], h = b[1], n = b[2];
  const uint8_t *d = b + 3 + n * 2;
  int ox = x + (GAL_CELL - w * s) / 2;
  int oy = y + (GAL_CELL - h * s) / 2;
  for (int r = 0; r < h; r++)
    for (int c = 0; c < w; c++)
      if (d[r * w + c] != 0xFF) gfx->fillRect(ox + c * s, oy + r * s, s, s, col);
}

// "3/10  GO TO #": the page and the pad, the line under the grid's title.
void galleryHeaderText(char *buf, size_t n) {
  snprintf(buf, n, "%d/%d  %s", galleryPage + 1, (int)GAL_PAGES, T(S_GOTO));
}
// BACK as a button: a pill around the word, top edge at y. Every Pokedex screen
// draws it in the band its own BACK answers (v3.88).
void backPillRect(uint8_t which, int *x, int *y, int *w, int *h) {
  int ww = (int)strlen(T(S_BTN_BACK)) * 12 + 28;
  *w = ww < 96 ? 96 : ww;
  *x = CX - *w / 2;
  *h = BACK_PILL_H;
  *y = which == BACK_RPICK ? RPICK_BACK_PILL_Y : which == BACK_DEX ? DEX_BACK_Y + 8 :
       which == BACK_ZONE ? ZONE_BACK_Y : JUMP_BACK_Y + 8;
}
// A tap at or below this is BACK, across the whole width (the panel narrows).
int backZoneY(uint8_t which) { int x, y, w, h; backPillRect(which, &x, &y, &w, &h); return y - 4; }
static void drawBackPill(uint8_t which) {
  const char *t = T(S_BTN_BACK);
  int x, y, w, h;
  backPillRect(which, &x, &y, &w, &h);
  gfx->fillRoundRect(x, y, w, h, h / 2, UI_WHITE);
  gfx->drawRoundRect(x, y, w, h, h / 2, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(t) * 6, y + h / 2 - 7);
  gfx->print(t);
}
static void drawDexBack() { drawBackPill(BACK_DEX); }
// Up one level in the Pokedex: a creature's page -> the grid -> the region
// chooser. The swipe down and the BACK label both ask this (v3.88).
void galleryBack() {
  if (galleryDetail) {
    galleryDetail = 0;
  } else {
    galleryPick = true;
    rpickPage = 0;
  }
  galleryPmd.unload();
  galleryDirty = true;
  sfxPlay(SFX_TAP);
}

void renderGallery() {
  if (galleryDetail) {  // vista detalle: se redibuja siempre (animada)
    gfx->fillScreen(RGB565_BLACK);
    gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
    const DexEntry &d = DEX_TBL[galleryDetail];
    bool reg = dexObtained(galleryDetail);   // name and colour once it is yours (v3.89)
    char head[24];
    snprintf(head, sizeof(head), "N.%03d %s%s", galleryDetail,
             pet.isShinyRegistered(galleryDetail) ? "*" : "", reg ? d.name : "???");
    gfx->setTextColor(reg ? d.accent : UI_INK);
    int glen = strlen(head);
    int gts = (glen <= 13) ? 3 : 2;  // auto-encoge nombres largos (no caben a t3)
    gfx->setTextSize(gts);
    gfx->setCursor(CX - glen * (gts == 3 ? 9 : 6), gts == 3 ? 56 : 60);
    gfx->print(head);
    if (pet.isRegistered(galleryDetail))     // the grid's dot: raised and fully logged
      gfx->fillCircle(CX - glen * (gts == 3 ? 9 : 6) - 14, gts == 3 ? 66 : 67, 6, UI_BAR_OK);
    if (galleryPmd.loaded) {
      // animado y a color si esta registrado; silueta estatica si no (estilo "?")
      drawPmdActM(galleryPmd, PMD_IDLE, CX, 300, reg ? millis() : 0, true, !reg, 6);
    } else {
      const uint8_t *t = thumbs.get(galleryDetail);
      if (t) drawThumb(t, CX - GAL_CELL, 135, 4, !reg);
    }
    drawDexBack();
    uiChrome();
    gfx->flush();
    return;
  }

  if (!galleryDirty) return;  // la rejilla es estatica
  galleryDirty = false;

  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  // the region's own name and its own tally: "how much of Johto have I seen"
  // is the question you are actually asking here
  char head[32];
  const RegionInfo &grg = REGIONS[galleryRegion % GAL_REGIONS];
  snprintf(head, sizeof(head), "%s %u/%u", grg.name,
           pet.registeredCountIn(grg.lo, grg.hi), (unsigned)GAL_SPAN);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(head) * 9, 30);
  gfx->print(head);
  // The page and GO TO # under the title: tapping the header opens the pad.
  char pgl[32];
  galleryHeaderText(pgl, sizeof(pgl));
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(pgl) * 6, 60);
  gfx->print(pgl);

  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) {
      int16_t dex = GAL_LO + galleryPage * GAL_PER_PAGE + r * 4 + c;
      if (dex > GAL_HI || dex > DEX_COUNT) break;
      int x = GAL_X + c * GAL_CELL, y = GAL_Y + r * GAL_CELL;
      const uint8_t *t = thumbs.get(dex);
      // the dot: raised and fully logged (v3.89; it meant "held now" before)
      if (pet.isRegistered(dex)) gfx->fillCircle(x + 9, y + 9, 5, UI_BAR_OK);
      if (dex == galleryJumpMark) gfx->drawRoundRect(x, y, GAL_CELL, GAL_CELL, 12, UI_BAR_WARN);
      if (t) {
        drawThumb(t, x, y, 2, !dexObtained(dex));     // filled once it is yours
        if (pet.isShinyRegistered(dex)) {
          gfx->setTextColor(UI_BAR_WARN);
          gfx->setTextSize(2);
          gfx->setCursor(x + 62, y + 4);
          gfx->print("*");
        }
      } else {
        char num[6];
        snprintf(num, sizeof(num), "%d", dex);
        gfx->setTextColor(UI_INK_SOFT);
        gfx->setTextSize(2);
        gfx->setCursor(x + 24, y + 32);
        gfx->print(num);
      }
    }
  }
  drawDexBack();
  uiChrome();
  gfx->flush();
}

void galleryTap(int16_t x, int16_t y) {
  if (galleryDetail) { galleryBack(); return; }   // nothing else to hit on a detail
  if (y < GAL_Y) { jumpOpenFor(false); sfxPlay(SFX_TAP); return; }   // the header: GO TO #
  if (y >= backZoneY(BACK_DEX)) { galleryBack(); return; }          // BACK
  if (y >= DEX_BACK_Y) return;                                       // the dead band above it
  int c = (x - GAL_X) / GAL_CELL, r = (y - GAL_Y) / GAL_CELL;
  if (c < 0 || c > 3 || r < 0 || r > 3) return;
  int16_t dex = GAL_LO + galleryPage * GAL_PER_PAGE + r * 4 + c;
  if (dex > GAL_HI || dex > DEX_COUNT) return;
  galleryJumpMark = 0;
  galleryDetail = dex;
  galleryPmd.load(dex, pet.isShinyRegistered(dex));
}

void drawBattery() {
  int pc = batPercent();
  if (pc < 0) return;  // sin bateria conectada
  int x = CX - 14, y = 12, w = 24, h = 11;
  bool charging = batCharging();
  uint16_t col = charging ? UI_BAR_OK
                 : (pc >= 40) ? inkColor()
                 : (pc >= 15) ? UI_BAR_WARN
                              : UI_BAR_BAD;
  gfx->drawRoundRect(x, y, w, h, 2, col);
  gfx->fillRect(x + w, y + 3, 3, 5, col);  // borne
  if (charging) {
    // rayo de carga (zigzag) en vez de la barra de nivel
    uint16_t bolt = C565(0xff, 0xd9, 0x4a);
    int bx = x + w / 2;
    gfx->fillTriangle(bx + 3, y + 1, bx - 4, y + 6, bx + 1, y + 6, bolt);
    gfx->fillTriangle(bx - 1, y + 5, bx + 4, y + 5, bx - 3, y + 10, bolt);
  } else {
    int fw = (w - 4) * pc / 100;
    if (fw > 0) gfx->fillRect(x + 2, y + 2, fw, h - 4, col);
  }
}

// Drawn beside the battery when Pet::saveHealthy() goes false: NVS would not
// open, or it has refused three writes in a row.
//
// Deliberately not a dialog. The condition persists, so a modal would be
// dismissed once and then forgotten, and it is not actionable in the moment --
// what the player needs is to know before they put in another week, so they can
// EXPORT. The firmware could not say this at all before: the only symptom was a
// line on a serial port no player has attached.
void drawSaveWarning() {
  // Bill's PC not mounting is the same warning (v3.61): it reads as
  // unavailable rather than empty, and the player should know to EXPORT.
  if (pet.saveHealthy() && pcAvailable()) return;
  const int x = CX - 40, y = 11, w = 13, h = 13;
  gfx->fillTriangle(x + w / 2, y, x, y + h, x + w, y + h, UI_BAR_BAD);
  gfx->fillRect(x + w / 2, y + 5, 2, 4, RGB565_BLACK);   // the "!"
  gfx->fillRect(x + w / 2, y + 10, 2, 2, RGB565_BLACK);
}

void drawHeader(const char *name, uint16_t nameColor, const char *msg) {
  drawBattery();
  drawSaveWarning();
  gfx->setTextColor(nameColor);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(name) * 9, HEADER_NAME_Y);
  gfx->print(name);
  gfx->setTextColor(inkColor());
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(msg) * 6, 90);
  gfx->print(msg);
}

// animacion de la ceremonia (10s): despedida = reverencia con corazones y se
// aleja caminando; escapada = se asusta y sale corriendo. Sustituye al idle.
void drawCeremony() {
  if (!pmd.loaded) { drawPet(); return; }  // respaldo si no hay sprite PMD
  uint32_t now = millis();
  float t = pet.ceremonyT();               // 0..1 a lo largo de los 10s
  bool panic = (pet.ceremony == CER_RUNAWAY);
  int x = CX, y = PET_GROUND;
  uint8_t act = PMD_IDLE;

  if (panic) {
    // final triste: penumbra azulada + lluvia
    for (int i = 0; i < 46; i++) {
      int rx = (i * 47 + now / 3) % 466;
      int ry = (i * 91 + now / 2) % 470;
      gfx->drawLine(rx, ry, rx - 3, ry + 12, C565(0x6a, 0x84, 0xb0));
    }
    bool fade = false;
    if (t < 0.30f) {                       // cabizbajo, temblando
      act = pmd.has(PMD_HURT) ? PMD_HURT : PMD_IDLE;
      x = CX + (int)(4 * sinf(now * 0.04f));
    } else {                               // se aleja despacio y se desvanece
      act = pmd.has(PMD_WALKL) ? PMD_WALKL : PMD_IDLE;
      x = CX - (int)(((t - 0.30f) / 0.70f) * (CX + 120));
      fade = (t > 0.6f) && ((now / 160) % 2 == 0);  // parpadea hacia la silueta
    }
    drawPmdAct(act, x, y, now, true, fade, 5);  // fade=silueta: se difumina al irse
    // lagrima cayendo del bicho
    if (t < 0.55f) {
      int ty = y - 150 + (int)((now / 6) % 40);
      gfx->fillRect(x + 6, ty, 3, 6, C565(0x9a, 0xc4, 0xe8));
    }
    return;
  }

  // despedida epica: halo dorado pulsante + chispas y corazones que ascienden
  int gcy = PET_GROUND - 96;
  for (int k = 0; k < 4; k++) {
    int r = 60 + k * 34 + (int)(10 * sinf(now * 0.02f));
    gfx->drawCircle(CX, gcy, r, C565(0xff, 0xdf, 0x8a));
  }
  for (int i = 0; i < 16; i++) {
    int px = (i * 71 + 28) % 466;
    int py = 410 - (int)((now / 8 + i * 70) % 360);   // suben y reaparecen abajo
    if (py < 30) continue;
    if (i % 4 == 0) drawMap(SPR_HEART, 32, px - 8, py - 8, 1, false);  // corazoncito
    else gfx->fillRect(px, py, 4, 4, (i % 2) ? C565(0xff, 0xe7, 0x9f) : C565(0xff, 0x9a, 0xc0));
  }

  if (t < 0.45f) {                         // reverencia / pose de despedida
    act = pmd.has(PMD_POSE) ? PMD_POSE : (pmd.has(PMD_NOD) ? PMD_NOD : PMD_IDLE);
  } else {                                 // se aleja por la derecha
    act = pmd.has(PMD_WALKR) ? PMD_WALKR : PMD_IDLE;
    x = CX + (int)(((t - 0.45f) / 0.55f) * (CX + 140));
  }
  drawPmdAct(act, x, y, now, true, false, 5);
  if (pet.showHeart())                     // corazon grande siguiendo al bicho
    drawMap(SPR_HEART, 32, x + 50, y - 190, 2, false);
}

// dialogo de decision (2 botones apilados): evolucionar/mantener o despedirse/quedaros
// The two confirm buttons' hit areas, so a test can hold them to UI_TAP_MIN and
// prove they do not overlap without restating the numbers.
// The confirm buttons' x span, so a test aims beside them without restating it.
void uiConfirmX(int *x0, int *x1) { *x0 = CONFIRM_BTN_X; *x1 = CONFIRM_BTN_X + CONFIRM_BTN_W; }
void uiConfirmRects(int *b1Top, int *b1Bot, int *b2Top, int *b2Bot) {
  *b1Top = CONFIRM_B1_Y;
  *b1Bot = CONFIRM_B1_Y + CONFIRM_BTN_H;
  *b2Top = CONFIRM_B2_Y;
  *b2Bot = CONFIRM_B2_Y + CONFIRM_BTN_H;
}

// Draws the panel and its two buttons. sub1/sub2 are optional lines between the
// question and the buttons -- what the choice COSTS, which for anything
// irreversible has to be on screen before the tap, not after it.
void drawConfirmPanel(const char *q, const char *sub1, const char *sub2,
                      uint16_t subCol, const char *o1, uint16_t c1, uint16_t t1,
                      const char *o2, uint16_t c2, uint16_t t2) {
  gfx->fillRoundRect(CONFIRM_X, CONFIRM_Y, CONFIRM_W, CONFIRM_H, 16, UI_WHITE);
  gfx->drawRoundRect(CONFIRM_X, CONFIRM_Y, CONFIRM_W, CONFIRM_H, 16, UI_INK);
  gfx->setTextColor(UI_INK);
  // a long question (an evolution names its target) drops a size, so it
  // never runs past the panel's 320 px
  int qs = (int)strlen(q) * 12 <= CONFIRM_W - 16 ? 2 : 1;
  gfx->setTextSize(qs);
  gfx->setCursor(CX - (int)strlen(q) * 3 * qs, qs == 2 ? 176 : 180);
  gfx->print(q);
  gfx->setTextSize(2);
  if (sub1 || sub2) {
    gfx->setTextSize(1);
    gfx->setTextColor(subCol);
    if (sub1) {
      gfx->setCursor(CX - (int)strlen(sub1) * 3, sub2 ? 188 : 194);
      gfx->print(sub1);
    }
    if (sub2) {
      gfx->setCursor(CX - (int)strlen(sub2) * 3, 197);
      gfx->print(sub2);
    }
    gfx->setTextSize(2);
    gfx->setTextColor(UI_INK);
  }
  gfx->fillRoundRect(CONFIRM_BTN_X, CONFIRM_B1_Y, CONFIRM_BTN_W, CONFIRM_BTN_H, 12, c1);
  gfx->setTextColor(t1);
  gfx->setCursor(CX - (int)strlen(o1) * 6, CONFIRM_B1_Y + 18);
  gfx->print(o1);
  gfx->fillRoundRect(CONFIRM_BTN_X, CONFIRM_B2_Y, CONFIRM_BTN_W, CONFIRM_BTN_H, 12, c2);
  gfx->setTextColor(t2);
  gfx->setCursor(CX - (int)strlen(o2) * 6, CONFIRM_B2_Y + 18);
  gfx->print(o2);
}

// Where the main screen's EVOLVE button is, so a test taps what is drawn.
void uiEvolveBtnCenter(int *x, int *y) { *x = EVO_BTN_X + EVO_BTN_W / 2; *y = EVO_BTN_Y + EVO_BTN_H / 2; }

// Applin's and Charcadet's choice (v3.82): one button per branch, then KEEP.
// The geometry is a function so the test taps what the panel draws.
#define EVOPICK_Y0 150
#define EVOPICK_STEP 58
void evoPickRect(int i, int *top, int *bot) {
  *top = EVOPICK_Y0 + i * EVOPICK_STEP;
  *bot = *top + CONFIRM_BTN_H;
}
void drawEvoPickDialog() {
  int16_t opts[4];
  uint8_t n = pet.evoChoices(opts);
  int t, b;
  evoPickRect(n, &t, &b);
  gfx->fillRoundRect(CONFIRM_X, EVOPICK_Y0 - 44, CONFIRM_W, b - EVOPICK_Y0 + 56, 16, UI_WHITE);
  gfx->drawRoundRect(CONFIRM_X, EVOPICK_Y0 - 44, CONFIRM_W, b - EVOPICK_Y0 + 56, 16, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_EVO_PICK)) * 6, EVOPICK_Y0 - 30);
  gfx->print(T(S_EVO_PICK));
  for (uint8_t i = 0; i <= n; i++) {
    evoPickRect(i, &t, &b);
    bool keep = (i == n);
    gfx->fillRoundRect(CONFIRM_BTN_X, t, CONFIRM_BTN_W, CONFIRM_BTN_H, 12, keep ? UI_TRACK : UI_BAR_BAD);
    gfx->setTextColor(keep ? UI_INK : UI_WHITE);
    const char *l = keep ? T(S_EVO_KEEP) : DEX_TBL[opts[i]].name;
    gfx->setCursor(CX - (int)strlen(l) * 6, t + 18);
    gfx->print(l);
  }
}

void drawChoiceDialog() {
  if (choiceKind == 4) { drawEvoPickDialog(); return; }
  const char *q, *o1, *o2;
  const char *sub1 = nullptr, *sub2 = nullptr;
  uint16_t c1, c2, t1, t2;
  static char evoQ[40];
  if (choiceKind == 1) {  // evolucion: the question names what it becomes (v3.82)
    int16_t t = pet.evoInfo().target;
    if (t >= 1 && t <= DEX_COUNT) {
      snprintf(evoQ, sizeof(evoQ), T(S_EVO_INTO_FMT), DEX_TBL[t].name);
      q = evoQ;
    } else {
      q = T(S_EVO_Q);
    }
    o1 = T(S_EVO_TAP); o2 = T(S_EVO_KEEP);
    c1 = UI_BAR_BAD; t1 = UI_WHITE; c2 = UI_TRACK; t2 = UI_INK;
  } else if (choiceKind == 3) {   // retirada a peticion
    q = T(S_RETIRE_Q); o1 = T(S_FAR_GO); o2 = T(S_FAR_STAY);
    c1 = UI_BAR_WARN; t1 = UI_INK; c2 = UI_BAR_OK; t2 = UI_WHITE;
    // The price, spelled out, and only when there is one: retiring a creature
    // that has already earned its farewell costs nothing and must not claim to.
    // An EARLY one now costs TWO things and says both -- the creature is not
    // banked at all, which is the half a player would not otherwise discover
    // until the party screen came up empty.
    if (!pet.retireIsFree()) { sub1 = T(S_RETIRE_COST); sub2 = T(S_RETIRE_GONE); }
  } else {                // despedida
    q = T(S_FAR_Q); o1 = T(S_FAR_GO); o2 = T(S_FAR_STAY);
    c1 = UI_BAR_WARN; t1 = UI_INK; c2 = UI_BAR_OK; t2 = UI_WHITE;
  }
  drawConfirmPanel(q, sub1, sub2, UI_BAR_BAD, o1, c1, t1, o2, c2, t2);
}

// boton-CTA rojo y grande para evolucionar (pulsa para llamar la atencion)
void drawEvolveButton() {
  uint32_t now = millis();
  int p = (int)(5 * sinf(now * 0.006f));  // late: -5..5
  int x = EVO_BTN_X - p, y = EVO_BTN_Y - p, w = EVO_BTN_W + 2 * p, h = EVO_BTN_H + 2 * p;
  gfx->fillRoundRect(x, y, w, h, 18, UI_BAR_BAD);
  gfx->drawRoundRect(x, y, w, h, 18, UI_WHITE);
  gfx->drawRoundRect(x + 2, y + 2, w - 4, h - 4, 16, UI_WHITE);
  gfx->setTextColor(UI_WHITE);
  gfx->setTextSize(3);
  const char *t = T(S_EVO_TAP);
  gfx->setCursor(CX - (int)strlen(t) * 9, y + h / 2 - 11);
  gfx->print(t);
}

// boton-CTA dorado de despedida: "<nombre> quiere decirte algo..."
void drawFarewellButton() {
  uint32_t now = millis();
  int p = (int)(4 * sinf(now * 0.005f));
  int x = FAR_BTN_X - p, y = FAR_BTN_Y - p, w = FAR_BTN_W + 2 * p, h = FAR_BTN_H + 2 * p;
  gfx->fillRoundRect(x, y, w, h, 16, UI_BAR_WARN);
  gfx->drawRoundRect(x, y, w, h, 16, UI_INK);
  char buf[52];
  const char *nm = pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name;
  snprintf(buf, sizeof(buf), T(S_FAREWELL_BTN), nm);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(buf) * 6, y + h / 2 - 8);
  gfx->print(buf);
}

// boton-CTA sombrio de escapada por abandono: "<nombre> se siente abandonado..."
// (final triste: azul-gris oscuro, latido lento y apagado)
void drawRunawayButton() {
  uint32_t now = millis();
  int p = (int)(3 * sinf(now * 0.003f));
  int x = FAR_BTN_X - p, y = FAR_BTN_Y - p, w = FAR_BTN_W + 2 * p, h = FAR_BTN_H + 2 * p;
  gfx->fillRoundRect(x, y, w, h, 16, C565(0x3a, 0x44, 0x5a));
  gfx->drawRoundRect(x, y, w, h, 16, C565(0x70, 0x80, 0x98));
  char buf[52];
  const char *nm = pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name;
  snprintf(buf, sizeof(buf), T(S_RUNAWAY_BTN), nm);
  gfx->setTextColor(C565(0xc8, 0xd2, 0xe0));
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(buf) * 6, y + h / 2 - 8);
  gfx->print(buf);
}

// animacion epica de evolucion: halo radial + rayos giratorios + parpadeo del
// sprite acelerando + chispas que salen disparadas + fogonazo final
void drawEvolveFX(uint32_t now) {
  float t = pet.evolveT();          // 0..1
  int cx = CX, cy = PET_GROUND - 96;

  // halo radial que crece y pulsa
  int halo = 36 + (int)(t * 150) + (int)(8 * sinf(now * 0.02f));
  for (int k = 0; k < 4; k++) {
    int r = halo - k * 7;
    if (r > 0) gfx->drawCircle(cx, cy, r, UI_WHITE);
  }
  // rayos giratorios desde el centro del bicho
  float base = now * 0.004f;
  for (int i = 0; i < 12; i++) {
    float a = base + i * (float)(PI / 6);
    int len = 90 + (int)(70 * (0.5f + 0.5f * sinf(now * 0.012f + i)));
    gfx->drawLine(cx, cy, cx + (int)(cosf(a) * len), cy + (int)(sinf(a) * len), UI_WHITE);
  }
  // parpadeo entre la forma ANTERIOR y la NUEVA (siluetas), acelerando; al
  // final (t>0.9) se queda fija en la nueva para el fogonazo de revelado
  int period = 60 + (int)(220 * (1.0f - t));
  bool showOld = t < 0.9f && evoPmd.loaded && ((now / period) % 2) == 0;
  if (showOld) drawPmdActM(evoPmd, PMD_IDLE, cx, PET_GROUND, 0, true, true, 5);
  else drawPmdAct(PMD_IDLE, cx, PET_GROUND, 0, true, true, 5);
  // chispas que salen disparadas
  for (int i = 0; i < 10; i++) {
    float a = i * (float)(PI / 5) + t * 4.0f;
    int d = (int)((now / 14 + i * 33) % 200);
    int sx = cx + (int)(cosf(a) * d), sy = cy + (int)(sinf(a) * d);
    gfx->fillRect(sx - 2, sy - 2, 5, 5, (i & 1) ? C565(0xff, 0xe0, 0x70) : UI_WHITE);
  }
  // fogonazo final antes de revelar la forma nueva
  if (t > 0.9f) gfx->fillCircle(cx, cy, (int)(300 * (t - 0.9f) / 0.1f), UI_WHITE);
}

void drawPet() {
  if (pmd.loaded) {
    drawPetPMD();
    return;
  }
  if (mon.loaded) {
    drawPetSD();
    return;
  }
  int fi = flashIdxForDex(pet.speciesId);
  if (fi < 0) {
    // sin SD y sin sprite de flash: aviso claro de que faltan sprites
    gfx->setTextColor(inkColor());
    gfx->setTextSize(6);
    gfx->setCursor(CX - 18, PET_CY - 80);
    gfx->print("?");
    gfx->setTextSize(2);
    const char *l1 = T(S_NO_SPRITES);
    gfx->setCursor(CX - (int)strlen(l1) * 6, PET_CY - 4);
    gfx->print(l1);
    const char *l2 = T(S_LOAD_SPRITES);
    gfx->setCursor(CX - (int)strlen(l2) * 6, PET_CY + 20);
    gfx->print(l2);
    return;
  }
  const Species &sp = SPECIES[fi];
  int s = sp.scale;
  int x = CX - 16 * s;
  int y = PET_CY - 16 * s;

  // animacion de evolucion: alterna la silueta de la forma anterior y la nueva
  if (pet.evolving()) {
    bool flash = (millis() / 300) % 2;
    int16_t showDex = (flash && pet.prevSpeciesId >= 0) ? pet.prevSpeciesId : pet.speciesId;
    int sfi = flashIdxForDex(showDex);
    if (sfi >= 0) {
      const Species &show = SPECIES[sfi];
      drawMap(show.sprite, SPRITE_H, CX - 16 * show.scale, PET_CY - 16 * show.scale, show.scale, flash);
    }
    return;
  }

  PetMood m = pet.mood();
  if (m == MOOD_HAPPY && (millis() / 500) % 2) y -= 6;  // saltito

  drawMap(sp.sprite, SPRITE_H, x, y, s, false);

  // expresiones superpuestas usando las anclas de la especie
  bool blink = (millis() % 3500 < 300);
  if (m == MOOD_SLEEPING || blink) {
    overlayEye(sp, x, y, s, sp.eyeColL);
    overlayEye(sp, x, y, s, sp.eyeColR);
  }
  if (m == MOOD_EATING) overlayMouth(sp, x, y, s, true);
  else if (m == MOOD_SAD) overlayMouth(sp, x, y, s, false);

  if (pet.showHeart()) drawMap(SPR_HEART, 32, x + 20 * s, y - 2 * s, 2, false);
}

// ---------- escena de bano ----------

void startBath() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony || bathUntil) return;
  bathUntil = millis() + 3000;
  bathPending = true;
  int cx = (int)beh.x;
  for (auto &b : bubbles) {
    b.x = cx - 70 + random(140);
    b.y = PET_GROUND - random(150);
    b.r = 8 + random(16);
    b.ph = random(64);
  }
}

void drawBath() {
  uint32_t now = millis();
  if (!timerRunning(now, bathUntil)) {
    bathUntil = 0;
    if (bathPending) {
      bathPending = false;
      pet.clean();
      // pose de alegria al quedar limpio
      if (pmd.has(PMD_POSE)) {
        beh.mode = 2;
        beh.act = PMD_POSE;
        beh.t0 = now;
        beh.until = now + pmdActTotalMs(pmd.acts[PMD_POSE]) * 2;
      }
    }
    return;
  }
  uint32_t left = bathUntil - now;
  if (left > 800) {
    // espuma: pompas meciendose y subiendo poco a poco
    float t = now / 220.0f;
    for (auto &b : bubbles) {
      int bx = b.x + (int)(sinf(t + b.ph) * 6);
      int by = b.y - (int)((3000 - left) / 90);
      gfx->fillCircle(bx, by, b.r, UI_WHITE);
      gfx->drawCircle(bx, by, b.r, 0x7E3D);
      gfx->fillCircle(bx - b.r / 3, by - b.r / 3, b.r / 4, UI_BG_DAY);
    }
  } else {
    // las pompas revientan: destellos
    for (int i = 0; i < 8; i++) {
      auto &b = bubbles[i];
      int sx = b.x + (i % 3) * 6 - 6, sy = b.y - 18;
      uint16_t col = (i % 2) ? UI_BAR_WARN : UI_WHITE;
      gfx->fillRect(sx - 6, sy - 1, 13, 3, col);
      gfx->fillRect(sx - 1, sy - 6, 3, 13, col);
    }
  }
}

// ---------- mascota PMD: comportamiento ----------

uint32_t pmdActTotalMs(const PmdAct &a) {
  uint32_t t = 0;
  for (uint8_t i = 0; i < a.frames; i++) t += a.ms[i];
  return t ? t : 100;
}

uint8_t pmdFrameAt(const PmdAct &a, uint32_t t, bool loop) {
  uint32_t total = pmdActTotalMs(a);
  if (!loop && t >= total) return a.frames - 1;
  t %= total;
  uint8_t i = 0;
  while (t >= a.ms[i]) {
    t -= a.ms[i];
    i = (i + 1) % a.frames;
  }
  return i;
}

// dibuja una accion anclada por la base (centro-x, suelo) y devuelve su escala
// dibuja una accion de un PmdMon concreto (m); drawPmdAct usa el global pmd
void drawPmdActM(PmdMon &m, uint8_t actId, int cx, int groundY, uint32_t t, bool loop, bool sil, uint8_t maxS) {
  const PmdAct &a = m.acts[actId];
  if (!a.frames) return;
  uint8_t sBase = m.acts[PMD_IDLE].h ? 170 / m.acts[PMD_IDLE].h : 5;
  if (sBase < 2) sBase = 2;
  if (sBase > maxS) sBase = maxS;
  uint8_t s = sBase;
  while (s > 2 && a.h * s > 250) s--;  // acciones con frame grande (ataque)
  uint8_t fi = pmdFrameAt(a, t, loop);
  const uint8_t *fr = a.data + (uint32_t)fi * a.w * a.h;
  // anclar por los pies (a.base), no por el alto del lienzo: asi las acciones
  // con padding distinto (Hurt, Eat...) quedan todas a la misma altura de suelo
  int x0 = cx - a.w * s / 2, y0 = groundY - (a.base ? a.base : a.h) * s;
  for (int r = 0; r < a.h; r++) {
    const uint8_t *row = fr + r * a.w;
    for (int c = 0; c < a.w; c++) {
      uint8_t idx = row[c];
      if (idx == 0xFF) continue;
      gfx->fillRect(x0 + c * s, y0 + r * s, s, s, sil ? INK_K : m.pal[idx]);
    }
  }
}
void drawPmdAct(uint8_t actId, int cx, int groundY, uint32_t t, bool loop, bool sil, uint8_t maxS) {
  drawPmdActM(pmd, actId, cx, groundY, t, loop, sil, maxS);
}

// elige el siguiente capricho del bicho cuando esta contento
void behNext() {
  uint32_t now = millis();
  beh.t0 = now;
  int r = random(100);
  if (r < 35 && (pmd.has(PMD_WALKL) || pmd.has(PMD_WALKR))) {
    beh.mode = 1;  // paseo
    beh.targetX = 150 + random(176);
    beh.until = now + 15000;
  } else if (r < 60) {
    // gesto aleatorio entre los disponibles
    // (Hop fuera: salta demasiado alto; Sit fuera: mira hacia atras)
    static const uint8_t flair[] = { PMD_POSE, PMD_NOD, PMD_BREATH };
    uint8_t pick[3], n = 0;
    for (uint8_t f : flair)
      if (pmd.has(f)) pick[n++] = f;
    if (n) {
      beh.mode = 2;
      beh.act = pick[random(n)];
      beh.until = now + pmdActTotalMs(pmd.acts[beh.act]);
      return;
    }
    beh.mode = 0;
    beh.until = now + 2000 + random(3000);
  } else {
    beh.mode = 0;  // mirar al frente
    beh.until = now + 2000 + random(3000);
  }
}

void drawPetPMD() {
  uint32_t now = millis();

  if (pet.evolving()) {
    drawEvolveFX(now);
    return;
  }
  if (evoPmd.loaded) evoPmd.unload();  // termino la evolucion: libera la forma anterior

  PetMood m = pet.mood();
  uint8_t act;
  bool loop = true;
  if (m == MOOD_SLEEPING && pmd.has(PMD_SLEEP)) {
    act = PMD_SLEEP;
    beh.mode = 0;
  } else if (m == MOOD_EATING && pmd.has(PMD_EAT)) {
    act = PMD_EAT;
    beh.t0 = 0;
  } else if (m == MOOD_SAD && pmd.has(PMD_HURT)) {
    act = PMD_HURT;
  } else {
    // contento: el planificador decide (idle / paseo / gesto)
    if (!timerRunning(now, beh.until)) behNext();
    if (beh.mode == 1) {
      float d = beh.targetX - beh.x;
      if (fabsf(d) < 4) {
        behNext();
        act = PMD_IDLE;
      } else {
        beh.x += (d > 0 ? 3.0f : -3.0f);
        act = (d > 0) ? PMD_WALKR : PMD_WALKL;
      }
    } else {
      act = (beh.mode == 2) ? beh.act : PMD_IDLE;
      loop = false;
    }
    if (!pmd.has(act)) act = PMD_IDLE;
  }

  drawPmdAct(act, (int)beh.x, PET_GROUND, now - beh.t0, loop || act == PMD_IDLE, false, 5);

  if (pet.showHeart()) drawMap(SPR_HEART, 32, (int)beh.x + 50, PET_GROUND - 190, 2, false);
}

// sprite animado desde la SD: zoom entero por pixel, frames a su ritmo
void drawPetSD() {
  int s = mon.scale;
  int w = mon.w * s, h = mon.h * s;
  int x = CX - w / 2;
  int y = PET_CY - h / 2;

  bool sil = false;
  if (pet.evolving()) {
    sil = (millis() / 300) % 2;
  } else if (pet.mood() == MOOD_HAPPY && (millis() / 500) % 2) {
    y -= 6;  // saltito
  }

  uint16_t fm = mon.frameMs ? mon.frameMs : 100;
  uint16_t fi = pet.sleeping ? 0 : (millis() / fm) % mon.frames;
  const uint8_t *fr = mon.data + (uint32_t)fi * mon.w * mon.h;
  for (int r = 0; r < mon.h; r++) {
    const uint8_t *row = fr + r * mon.w;
    for (int c = 0; c < mon.w; c++) {
      uint8_t idx = row[c];
      if (idx == 0xFF) continue;
      gfx->fillRect(x + c * s, y + r * s, s, s, sil ? INK_K : mon.pal[idx]);
    }
  }

  // emotes en vez de expresiones (los sprites importados no tienen anclas)
  if (pet.showHeart()) drawMap(SPR_HEART, 32, x + w - 30, y - 50, 2, false);
}

// ojo cerrado: borra el ojo 3x4 y dibuja el parpado
void overlayEye(const Species &sp, int x, int y, int s, int col) {
  gfx->fillRect(x + col * s, y + sp.eyeRow * s, 3 * s, 4 * s, sp.bodyColor);
  gfx->fillRect(x + col * s, y + (sp.eyeRow + 2) * s, 3 * s, s, INK_K);
}

// borra la sonrisa base y pinta boca abierta (comer) o ceno (triste)
void overlayMouth(const Species &sp, int x, int y, int s, bool open) {
  int mc = sp.mouthCol, mr = sp.mouthRow;
  gfx->fillRect(x + (mc - 3) * s, y + mr * s, 7 * s, 2 * s, sp.bodyColor);
  if (open) {
    gfx->fillRect(x + (mc - 2) * s, y + mr * s, 5 * s, 2 * s, INK_K);
  } else {
    gfx->fillRect(x + (mc - 2) * s, y + mr * s, 5 * s, s, INK_K);
    gfx->fillRect(x + (mc - 3) * s, y + (mr + 1) * s, s, s, INK_K);
    gfx->fillRect(x + (mc + 3) * s, y + (mr + 1) * s, s, s, INK_K);
  }
}

void drawPoops() {
  for (int i = 0; i < pet.poops; i++) {
    drawMap(SPR_POOP, 32, 36 + i * 46, 244, 2, false);
  }
}

// The four care stats, on the panel's RIM.
//
// They were 2x2 bars across y 318..361 -- four 100 px tracks laid over the
// widest part of the circle, which is the one place a round panel has room to
// spare, while the home row below them had to make do with 60 px icons. An arc
// lives where no rectangular layout can put anything at all.
//
// Colour still means SEVERITY, exactly as the bars did; the label says which
// stat it is. The gap at 12 o'clock is for the name, and the arcs stop short of
// +-102 degrees so the ends stay clear of the poop row on the left.
#define CARE_R 216        // the track's radius
#define CARE_W 12         // and its thickness
#define CARE_LBL_R 190    // labels hug the track rather than floating mid-field
static const int16_t CARE_ARC[4][2] = {
  { -108, -82 }, { -78, -52 }, { 52, 78 }, { 82, 108 },
};
// One hue each. Four arcs in the same colour are four arcs you have to read the
// labels of; and the severity colours they used to share were 1.64:1 against
// their own groove, so the filled part barely differed from the empty part.
static const uint16_t CARE_COL[4] = {
  UI_CARE_FOOD, UI_CARE_JOY, UI_CARE_ENE, UI_CARE_HYG,
};
#define CARE_LOW 25       // below this the LABEL carries the warning

int uiCareArcTop(int i) {
  if (i < 0 || i >= 4) return -1;
  int top = 466;
  for (int a = CARE_ARC[i][0]; a <= CARE_ARC[i][1]; a++) {
    float rad = ((float)a - 90.0f) * 0.01745329f;
    int y = CY + (int)(sinf(rad) * CARE_R) - CARE_W / 2;
    if (y < top) top = y;
  }
  return top;
}

int uiHeaderNameBottom() { return HEADER_NAME_Y + HEADER_NAME_H; }

static void drawCareArc(int i, const char *label, uint8_t val) {
  int a0 = CARE_ARC[i][0], a1 = CARE_ARC[i][1];
  uiArc(CX, CY, CARE_R, a0, a1, CARE_W, UI_TRACK);
  if (val) uiArc(CX, CY, CARE_R, a0, a0 + (a1 - a0) * val / 100, CARE_W, CARE_COL[i]);
  float mid = ((float)(a0 + a1) / 2.0f - 90.0f) * 0.01745329f;
  int lx = CX + (int)(cosf(mid) * CARE_LBL_R);
  int ly = CY + (int)(sinf(mid) * CARE_LBL_R);
  gfx->setTextColor(val < CARE_LOW ? UI_BAR_BAD : inkColor());
  gfx->setTextSize(2);
  gfx->setCursor(lx - (int)strlen(label) * 6, ly - 8);
  gfx->print(label);
}

void drawBars() {
  drawCareArc(0, T(S_BAR_FOOD), pet.fullness);
  drawCareArc(1, T(S_BAR_JOY), pet.joy);
  drawCareArc(2, T(S_BAR_ENE), pet.energy);
  drawCareArc(3, T(S_BAR_HYG), pet.hygiene);
}

void drawButtons() {
  for (int i = 0; i < BTN_COUNT; i++) {
    bool off = uiButtonDisabled(i);   // durmiendo solo funciona LUZ
    int bx = buttons[i].cx - BTN_HALF, by = buttons[i].cy - BTN_HALF;
    if (!pet.sleeping) gfx->fillRoundRect(bx, by, 2 * BTN_HALF, 2 * BTN_HALF, 16, UI_WHITE);
    gfx->drawRoundRect(bx, by, 2 * BTN_HALF, 2 * BTN_HALF, 16, inkColor());
    if (!off) drawMap(buttons[i].icon, 16, buttons[i].cx - 16, buttons[i].cy - 16, 2, false);
  }
}

const char *eggMsg() {
  switch (pet.eggCracks()) {
    case 0: return T(S_EGG_TOUCH);
    case 1: return T(S_EGG_MOVES);
    default: return T(S_EGG_ALMOST);
  }
}

const char *statusMsg() {
  if (pet.evolving()) return T(S_EVOLVING);
  if (bathUntil) return "Splish splash!";  // onomatopeya universal
  if (pet.sleeping) return "Zzz...";
  if (pet.eating()) return T(S_EATING);
  if (pet.showHeart()) return T(S_LIKES);
  if (pet.fullness < 25) return T(S_HUNGRY);
  if (pet.hygiene < 25) return T(S_NEEDS_BATH);
  if (pet.energy < 25) return T(S_EXHAUSTED);
  if (pet.joy < 25) return T(S_SAD);
  if (pet.weight > 60) return T(S_CHUBBY);
  if (pet.shiny && pet.ageMinutes < 15) return T(S_IS_SHINY);
  return T(S_HAPPY);
}

// dibuja un mapa de n x n pixeles escalado; silhouette=true lo pinta en tinta
// An 8bpp indexed avatar, same shape as the badge art: 0xFF is transparent.
void drawAvatar(uint8_t which, int x, int y, int s) {
  drawArt(AVATARS[which % AVATAR_COUNT], x, y, s);
}

// Any of the overworld sprites: a player's avatar or a character like Mom.
static void drawArt(const AvatarArt &a, int x, int y, int s) {
  for (int r = 0; r < AVATAR_PX; r++)
    for (int c = 0; c < AVATAR_PX; c++) {
      uint8_t v = a.idx[r * AVATAR_PX + c];
      if (v == 0xFF) continue;
      gfx->fillRect(x + c * s, y + r * s, s, s, a.pal[v]);
    }
}

void drawMap(const char *const *map, int n, int x, int y, int s, bool silhouette) {
  for (int r = 0; r < n; r++) {
    for (int c = 0; c < n; c++) {
      char ch = map[r][c];
      if (ch == '.') continue;
      gfx->fillRect(x + c * s, y + r * s, s, s, silhouette ? INK_K : spriteColor(ch));
    }
  }
}
