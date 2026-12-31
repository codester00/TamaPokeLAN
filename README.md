# TamaPoke

[![Flash in browser](https://img.shields.io/badge/flash-in%20browser-FF6B00?logo=googlechrome&logoColor=white)](https://codester00.github.io/TamaPokeLAN/web/)
[![MakerWorld](https://img.shields.io/badge/MakerWorld-3D%20case-00AE42?logo=bambulab&logoColor=white)](https://makerworld.com/es/models/2937822-tamapoke-a-pokemon-pokeball-tamagotchi)
![Board](https://img.shields.io/badge/board-ESP32--S3%20round%20AMOLED-E7352C?logo=espressif&logoColor=white)
![Firmware](https://img.shields.io/badge/firmware-v4.23-8A2BE2)
![Code](https://img.shields.io/badge/code-MIT-blue)
![Languages](https://img.shields.io/badge/languages-6-FFCB05)
[![Stars](https://img.shields.io/github/stars/DylanPDao/TamaPoke?style=flat&logo=github&color=yellow)](https://github.com/DylanPDao/TamaPoke/stargazers)

A gen-1-Pokémon-inspired tamagotchi for the
**Waveshare ESP32-S3-Touch-AMOLED-1.75** (round 466×466 AMOLED, CO5300 driver
over QSPI, CST9217 touch over I2C). Raise any of the 1025, evolve it, train it
and complete them all (shinies included).

> ### 🙏 This is a fork of a fork of a fork: [**socquique/TamaPoke**](https://github.com/socquique/TamaPoke) → [**DylanPDao/TamaPoke**](https://github.com/DylanPDao/TamaPoke) → here
>
> Quique Tortosa wrote the original TamaPoke — the firmware, the sprite
> pipeline, the six-language UI, the web installer, the whole thing. Dylan Dao
> forked and extended it (Kalos/Alola, several real-hardware save-corruption
> fixes). This fork builds on both; it did not start any of it. If you like
> this, go star **[the original](https://github.com/socquique/TamaPoke)** and
> **[Dylan's fork](https://github.com/DylanPDao/TamaPoke)**.
>
> Original: MIT © 2026 Quique Tortosa. Changes in this fork and in Dylan's are
> MIT on the same terms.

> **Personal, non-commercial fan project.** Code is MIT; the sprites are from
> PMD SpriteCollab (CC BY-NC, Pokémon © Nintendo/Game Freak), and the 3D case is
> CC BY-NC-SA. See **[License](#license)** and **Credits**.

🔴 **3D-printed Pokéball case + print profiles → [on MakerWorld](https://makerworld.com/es/models/2937822-tamapoke-a-pokemon-pokeball-tamagotchi)** · flash it in your browser → **[web installer](https://codester00.github.io/TamaPokeLAN/web/)** · how to play → **[player's guide](docs/players-guide.md)** ([PDF](docs/players-guide.pdf))

## Status

Running on hardware. Implemented: 1025 species + shinies animated from microSD, full
life cycle (egg by rarity → evolution → farewell/release/runaway, each gated
behind a decision dialog), bred-Pokédex with gallery, turn-based trainer, wild
and LAN battles, **wild capture and a shared bag**, battle stats (IVs +
training), retention hooks (streak / bond / medals / name), biome + real-time
backgrounds, **ten training games**, animated bath, RTC with offline
progression, battery (AXP2101) and PWR button, anti-burn-in dimming,
**sound (ES8311)**, **6 UI languages (English default)**, **starter choice on
first run**, and a one-click **web installer**.

All nine regions are in the dex, each with its own sprite pack in the web
installer. A region whose pack is not on the card shows as NEEDS PACK and stays
out of the egg pool until it is — the same gating every region has always used.

**Added in this fork:**

- **LAN battles are fully working now** — scan for and battle another player
  head-to-head over WiFi Direct (no router or home WiFi needed!), with
  win/loss records kept per rival.
- **Trading** — swap a party or box creature one-for-one with another board,
  over the same radio as LAN battles. Built so a dropped connection or a flat
  battery mid-trade never loses a creature; see § Trading below. Trades have
  been done between real boards; the dropped-connection recovery has so far
  only been exercised in the emulator.
- **Ten training games** (v3.34) — pick a game from a list instead of a fixed
  stat; some train one stat, some split the same points across two, and three
  raise joy and bond instead. § Actions has every rule.
- **Kinder care rules** (v3.34) — walk away from a fully cared-for creature
  for **8 hours** and it will be hungry and tired but unpunished; petting wears
  off until you play with it; a daytime **nap** ends by itself so a child can
  put it to bed and go to school. § The four stats and § Actions.
- **The Poké Mart** — spend real steps, turned into Pokédollars, on balls,
  potions and vitamins between EXPLORE and the gyms.
- **A pedometer** drives it, with no extra battery draw — the QMI8658's own
  onboard step-counting engine never worked reliably on this board, so
  steps are detected from the same accelerometer readings instead.
- **`tools/debugger/`** — a live serial monitor + save editor for testing
  against real hardware. Not part of the firmware itself.

## Screens

All shots are straight off the 466x466 round panel, rendered headlessly by the
emulator (`tools/emu/tamapoke-emu --shot <name>`), so they are exactly what the
hardware draws.

### Starting out

| Pick a region | ...then its starter | Johto's three |
|---|---|---|
| <img src="docs/screens/region.png" width="240"> | <img src="docs/screens/starter.png" width="240"> | <img src="docs/screens/starterj.png" width="240"> |

A new game asks which region you are playing before it asks which creature you
want. The choice sets both: you pick from that region's three starters, and it
becomes where your eggs come from afterwards (changeable later on the egg's
region pill). Existing saves never see this screen — it only appears when the
Pokédex is empty.

### Raising one

| Your creature | Its egg | Moves it knows |
|---|---|---|
| <img src="docs/screens/main.png" width="240"> | <img src="docs/screens/egg.png" width="240"> | <img src="docs/screens/moves.png" width="240"> |

The egg carries a **region pill** — pick which of the nine regions it hatches
from, or ALL for the mixed pool. Switching keeps the rarity it was granted and
remembers each region's answer, so it cannot be flipped to farm a legendary.
Regions with no sprite pack installed are skipped rather than offered.

### Battling

| The fight | Choosing a move | Choosing a team | Winning |
|---|---|---|---|
| <img src="docs/screens/btlmenu.png" width="180"> | <img src="docs/screens/btlmoves.png" width="180"> | <img src="docs/screens/pick.png" width="180"> | <img src="docs/screens/win.png" width="180"> |

Turn- and move-based, with the real type chart, ailments and STAB. Moves sit in a
2x2 grid with each one's type and remaining uses. Real Game Boy music plays
throughout (since v3.56 with its bass line and at the game's own tempo): Red's
wild, trainer, gym leader and champion battle themes, each with its own victory
jingle, and the Game Corner's theme in the halls.

**You choose who comes on after a faint** (since v4.02), in every fight,
LAN included; with only one left it comes straight on, and choosing costs no
turn. **Fights against trainers are SHIFT style**: when the trainer's creature
faints, you are told what it sends next and may switch for free first. **LAN
fights are SET style** (no free switch), as the games' link battles are. On
**easy** a trainer sends its team in order; on **hard** it picks its next by
matchup against the creature in front of it.

### Nine gym ladders

| Pick a ladder | Johto's gyms | LAN battle |
|---|---|---|
| <img src="docs/screens/gympick.png" width="240"> | <img src="docs/screens/gymsj.png" width="240"> | <img src="docs/screens/lanready.png" width="240"> |

Every region has eight leaders, an Elite 4 and a champion, on easy and hard.
**The Elite 4 and the champion are one run** (v3.94) — see "The League run"
below. Four of the nine are the games' own
teams, checked against the pokecrystal, pokeemerald and pokeplatinum
disassemblies — **0 differences across all 39 verified trainers**, re-checkable
with `tools/verify_rosters.py`.

**Unova, Kalos, Alola, Galar and Paldea are the exceptions, and say so.** pret's
work stops at the DS generation, so those five ladders are written from knowledge rather than
from the games' own tables; `verify_rosters.py` prints each of them as NOT
VERIFIED rather than letting a clean run imply otherwise. Unova follows Black 2 /
White 2, which unlike Black/White has no version- or starter-dependent leaders.

Galar follows **Sword** (Bea and Gordie, not Shield's Allister and Melony), and
since Galar has no Elite Four its four Elite slots are the Champion Cup —
Marnie, then Nessa, Bea and Raihan with their stronger teams — before Leon.
Paldea is Scarlet/Violet as played, Larry appearing twice just as he does there.
Where a leader's creature has no sprite art it is swapped for a close stand-in of
the same type, so no fight opens on a bare dex number; `trainers.h` lists each.

Sinnoh follows **Platinum**, where Fantina is the *third* gym rather than
Diamond/Pearl's fifth; the level ramp only runs 14/22/26/32/37/41/44/50 that
way. Same reasoning that makes Hoenn Emerald throughout.

### Exploring

| Choose where to hunt | Kanto's areas | A wild encounter |
|---|---|---|
| <img src="docs/screens/explore.png" width="240"> | <img src="docs/screens/area.png" width="240"> | <img src="docs/screens/wild.png" width="240"> |

| The Safari Zone |
|---|
| <img src="docs/screens/safari.png" width="240"> |

Wild creatures are met by exploring rather than only in gyms. The `< REGION >`
selector picks where the next encounter comes from, independently of your egg's
region, so changing hunting grounds never rerolls or moves the egg. Regions whose
sprite pack is not installed are skipped. **Kanto and Johto are split into the
games' own areas** -- Route 1, Mt. Moon and Cerulean Cave; Route 29, Ilex Forest
and the Whirl Islands; 71 in all -- each holding the creatures the games put
there, and each opening with the badge that opened it in the games. Tap the area
row to choose one; a locked area says which badge it needs, a starred one
(`* AREA *`) has a legendary waiting to be met, and one marked `! AREA !` a
one-off creature standing there, as in the games. Weaken one and throw a ball to keep it;
a caught creature goes to the party or the box, and does *not* fill the Pokédex
until you actually raise it.

### The Poké Mart

| The catalogue | Buying something |
|---|---|
| <img src="docs/screens/mart.png" width="240"> | <img src="docs/screens/martconfirm.png" width="240"> |

Two steps left of the pet on the tile axis, between the Pokédex and the party. Real steps become
Pokédollars at 1:1 — see § Game manual below for the wallet cap and price list.
The title pill is a **BUY | SELL** switch: SELL lists what your bag holds and
pays half the Mart's price for each (v3.90).

### Training

| The games | Rock Smash | Block! | Tilt Maze |
|---|---|---|---|
| <img src="docs/screens/train.png" width="180"> | <img src="docs/screens/rock.png" width="180"> | <img src="docs/screens/block.png" width="180"> | <img src="docs/screens/tilt.png" width="180"> |
| **Boulder Push** | **Memory** | **Hide and Seek** | |
| <img src="docs/screens/push.png" width="180"> | <img src="docs/screens/simon.png" width="180"> | <img src="docs/screens/seek.png" width="180"> | |

The dumbbell opens a list of games, each naming the stats it raises and how far
along they are. Some train one stat, some split the same points across two, and
Berry Catch raises joy and bond instead — see § Actions below.

### Trading

| The PLAZA | Choosing a trade | When the connection drops |
|---|---|---|
| <img src="docs/screens/plaza.png" width="240"> | <img src="docs/screens/tradechoose.png" width="240"> | <img src="docs/screens/tradestuck.png" width="240"> |

One creature for one, from the PLAZA's **LAN TRADE** button. If the boards lose
each other mid-trade, each screen says what its board holds and counts down
while it keeps trying — see § Trading in the manual below.

### The Battle Hall

| The Hall |
|---|
| <img src="docs/screens/bhall.png" width="240"> |

On the PLAZA, open to everyone: your live pet alone against one creature of
each of the 18 types, a rung at a time. Clear all 18 and it is marked HALL
CHAMPION for good. See § The Battle Hall in the manual below.

### The Battle Zone (post-game)

| The zone | The prize counter | The gauntlet | Custom rules | The tournament |
|---|---|---|---|---|
| <img src="docs/screens/zone.png" width="240"> | <img src="docs/screens/zoneprizes.png" width="240"> | <img src="docs/screens/gauntlet.png" width="240"> | <img src="docs/screens/gauntrules.png" width="240"> | <img src="docs/screens/tour.png" width="240"> |

On the PLAZA, open once every region's champion is beaten (either difficulty).
The **gauntlet** (v4.04): challengers one after another, under a day's rules
or your own, until you lose. The **tournament** (v4.06): a 16-trainer bracket
of gym leaders, Elite Four and champions from every region. See § The Battle
Zone in the manual below.

### Collecting

| Pick a region | Kanto | Johto |
|---|---|---|
| <img src="docs/screens/dexpick.png" width="240"> | <img src="docs/screens/gallery.png" width="240"> | <img src="docs/screens/gallery2.png" width="240"> |

| Trainer card | Johto badges |
|---|---|
| <img src="docs/screens/player.png" width="240"> | <img src="docs/screens/player2.png" width="240"> |

| Bill's PC | A species' six |
|---|---|
| <img src="docs/screens/pc.png" width="240"> | <img src="docs/screens/pcring.png" width="240"> |

Bill's PC holds six of every species. Coloured: it holds some (how many, in the
corner). Outlined: only your party or the creature you are raising. Grey: none.

| Choose your look | More trainers | Blacked out |
|---|---|---|
| <img src="docs/screens/avatarpick.png" width="240"> | <img src="docs/screens/avatarpick2.png" width="240"> | <img src="docs/screens/blackout.png" width="240"> |

## Game manual (the actual numbers)

A quick reference to how the game really works (values straight from the code).

### Controls

The round panel has no corners to anchor a back button, so touch gestures carry
the navigation — three axes, one meaning each, everywhere:

| Gesture | Means |
|---|---|
| **Horizontal swipe** | move along the **tile axis**: `PLAYER · POKÉDEX · MART · PARTY · [PET] · EXPLORE · GYM · PLAZA` (since v4.01: your things to the left, battles to the right). It **bumps** at both ends and never closes anything. |
| **Swipe up** | go **deeper** — from the pet, its stat card |
| **Swipe down** | go **back**, one level, from anywhere |
| **Drag the rim** | **page** whatever is in front of you (the arc scrollbar at 2–5 o'clock) |

- **Tap the name** at the top opens the **menu** (Pokédex / Bag / Settings).
- **Tap the creature** to pet it. **Long press (3 s)** opens the **release**
  dialog — gated to the main screen only, so it can never fire on a party slot.
- **Physical PWR button:** short press = screen on/off · long press (4 s) =
  full power-off (the RTC keeps running, so time still passes while it's off).

### Time & leveling

- **1 real minute = 1 in-game minute.** Your Pokémon gains **+1 level every hour**
  of real time. Leveling is purely time-based — caring well doesn't speed it up,
  but neglect *delays evolution*.
- **Level caps at 100**, reached at 4 days 3 hours; the card's level bar then
  reads MAX LEVEL. Farewell is only *offered* at
  3 days (level 73) — **not a deadline**: your Pokémon is still growing, and
  declining it to reach 100 is a real choice. Declining re-offers a day later.
- It keeps **living while powered off** (the RTC runs), catching up to **2 weeks**
  max. **Since v4.13 the catch-up is the same game as a running board**: every
  minute the board was off is played through the same rules with the clock
  moving, so it sleeps, wakes, gets hungry, makes slip-ups and **runs away**
  exactly as if the board had stayed on (since v4.14 the catch-up stops there:
  a creature forgotten for two weeks is gone, not a level 100 waiting for you). Switching off to save battery
  changes nothing about how the creature lives.

### The four stats (0–100)

Needs: **FOOD**, **JOY**, **ENE** (energy), **HYG** (hygiene). Start 80 / 80 / 80 / 100.

**The rule (v3.34): you can walk away from a topped-up creature for 8 hours**,
screen on and awake, and come back to one that is hungry, tired and wants
attention — but has not been penalised. Past 8 hours, neglect counts.

While **awake**:

| Stat | Drain | Notes |
|---|---|---|
| FOOD | **−1 every 6 min** (10/h) | |
| ENE | **−1 every 6 min** (10/h) | twice that if out of shape (fitness < 50 → sluggish) |
| HYG | **−1 every 8 min** (7.5/h) | **4/h more per poop** on screen (max 3 poops) |
| JOY | **−1 every 6 min** (10/h) | **5/h more** if FOOD < 30, and 5/h more if HYG < 30 |

- **~1 %/min** chance to poop while FOOD > 40 — about one every 100 minutes.
- **The 8-hour grace window.** It starts when the creature is **fully cared
  for — all four needs at 90 or more** — and counts awake minutes from there.
  A single snack, bath or game does **not** restart it, and neither does
  petting: only getting every need back above 90 does (a care action while it
  is already fully cared for counts too, so a creature kept topped up all day
  never runs out of window). Sleep doesn't count; awake time with the board
  switched off does, since v4.13 — so the 8 hours protect a school or work day
  with the board off just as with it on. Inside the window no need drops below **15**. From full, 8 hours
  leaves it around FOOD 20 / ENE 20 / JOY 15 / HYG 15. Energy only comes back
  with rest, so a full top-up usually means a nap.
- **Past 8 hours** the needs fall to 0. A **care slip-up** is any need at **≤ 10**
  (counted at most once an hour); each one **delays evolution by 1 level** and
  cools the bond by 1. Slip-ups stop counting at **255** (since v4.14; they
  used to wrap back to 0). An hour at **zero on everything**, awake, and it
  **runs away by itself** — roughly 13 hours untended from full (at night a
  drained creature may pass out first: see Sleep below).
- **Fitness** (shown on the card, 0–99) starts at **75**, and next to it the
  creature's **weight in kg**: its real Pokédex weight at fitness 75, **1% lighter
  per point above, 1% heavier per point below** — so at most 24% under, at worst
  75% over. A Snorlax (460 kg in the Pokédex) ranges from 349.6 kg at fitness 99
  to 805 kg at 0. Fitness rises by itself, **+1 every 9 min** awake and **+1 every
  27 min** asleep, up to **99**, board on or off (until v4.13 the board being
  off capped it at 85). Below **50** the energy drain doubles, and below **40** the
  creature is described as chubby.

### Actions

- 🍎 **Berry** (3 flavors): +25 FOOD, −3 fitness. Each species has a **hidden
  favorite flavor** → +35 FOOD, +10 JOY, only −1 fitness, ♥, bond, and it gets
  revealed.
- 🍬 **Candy:** +10 FOOD, +12 JOY, but **−12 fitness** (fattening).
- 🏋️ **Training menu** (the dumbbell): a list of **games**, each row naming
  what it raises and how far along those stats already are. A session pays at
  most **18 training points**; a game that trains **two** stats splits them
  evenly (9 + 9), so it's the same total, divided. Leaving a game early keeps what
  you earned. A game restarts the 8-hour window only if it leaves every need at
  90 or more. **What it costs is in proportion to what it paid** (v3.96): a full
  session of 18 points costs **−12 energy and −5 food**, 10 points −7 and −3, and
  a round that earned nothing costs nothing (rounded up, so 1 point costs 1).
  **Below 15 energy** a training game will not start ("TOO TIRED"); the joy games
  still do. Every result screen says what the session paid: the stats, then joy
  and bond, and a zero says why (MAX, or the day's bond already earned).
  - 🥊 **Punching bag** — **STRENGTH** (~4 hits = 1 pt). +1 fitness
    per 10 hits (max +4).
  - 🎯 **Reaction test** — **SPEED**: tap the target before it shrinks away; the
    window tightens as you go. +1 fitness per 10 hits (max +4).
  - ⚽ **Ball game** — **DEFENCE** (2 rallies = 1 pt), plus a little joy
    (**+3, +1 per 2 rallies**, max +13). +1 fitness per 5 rallies (max +4).
  - 🪨 **Rock Smash** — **STRENGTH + SPEED**: a ring closes on a rock 16 times,
    a little faster each beat (1.1 s down to 0.65 s). Tap as it lands: within
    **0.09 s is PERFECT** (2), within **0.18 s GOOD** (1). All 16 perfect is a
    full session (9 + 9). A tap well ahead of the ring is ignored; one aimed
    at it but early spends the beat.
  - 🛡️ **Block!** — **DEFENCE + SPEED**: for 20 s attacks fly at your creature
    from the four sides (one every 1.1 s, down to 0.5 s; never two down one
    side). Tap that side to block. Tapping a side with nothing on it wobbles
    the shield for 0.4 s, so hammering every side doesn't work. **20 blocks**
    is a full session.
  - 🌀 **Tilt Maze** — **SPEED + DEFENCE**: tilt the board to roll a ball into
    the green goal, around two holes (a hole sends it back to the middle). 30 s,
    **3 points per goal**. Whatever angle you hold the board at when it starts
    counts as level. Needs the board's motion sensor.

  - 🪨 **Boulder Push** — **STRENGTH + DEFENCE**: a needle swings across a power
    bar (one swing every ~1.9 s at first, ~1.2 s by the end). Tap while it's in the **green** to shove the
    boulder up the slope 2 steps (**yellow**: 1). Tap outside the middle and it
    **slips back** a step and won't budge for 0.35 s, so mashing gets nowhere.
    **45 steps** is a full session; a perfect round is about 54.

    All four cost what any training does (above) and pay +4 joy, bond, and +1
    fitness per 5 points (max +4).
  - 🍓 **Berry Catch** — **JOY + BOND**: drag the basket for 20 s, catch berries,
    dodge rocks (dark, with a red cross: one in the basket costs a point and
    flashes −1; a miss costs nothing). Pays **+6 joy, +2
    per berry** (max **+30**) and **+1 bond per 8 berries** (+1 to +3), and makes
    petting fresh again.
  - 🧠 **Memory** — **JOY + BOND**: four berries light up in a sequence; tap
    them back in the same order. Each round adds one, up to 12; a wrong berry
    ends it. Scores **2 per berry** of your longest run.
  - 🌳 **Hide and Seek** — **JOY + BOND**: your creature hides in one of three
    bushes, the bushes shuffle (more swaps, faster, each round), and you point
    at where it went. 5 rounds, **5 per find**.

    Memory and Hide and Seek pay like Berry Catch (**+6 joy** for playing, then
    2 per point to **+30**; bond **+1 per 8 points**, max +3), and make petting
    fresh again — even a round with nothing found pays the +6.

    Joy stops at 100 and bond rises at most **20 a day**, so a game can pay
    nothing: the result then reads **JOY MAX** or **BOND MAX TODAY** instead of
    +0. A training stat at its ceiling reads **MAX** the same way.
- 🫧 **Bath:** clears poops, HYG → 100.
- 👆 **Pet it:** wears off. Each tap gives **+10, +8, +6, +4, +2, then 0** JOY
  (and +1 bond while it still gives joy), until a joy/bond game (Berry Catch)
  makes it fresh again. Petting restarts the 8-hour window only if it is what
  brings the last need up to 90.
- 🌙 **Sleep:** rest — ENE **+6/min**, FOOD and JOY fall **1 every 18 min**
  and HYG **1 every 24 min**, with floors (FOOD 30 / JOY 35 / HYG 45). Sleep
  doesn't count toward the 8-hour window. No poops, no slip-ups, can't run away while
  asleep. The screen no longer puts it to sleep (the v3.x screen-off sleep is
  retired in v4.13); only the light button, and passing out, do.
- 🥱 **Passing out (v4.13):** from **18:00** a creature still awake stays up
  until it is drained. Once its energy has sat at its floor — **15** inside the
  8-hour window, **0** after it — for **2 hours of night**, it **passes out**
  where it stands: one **slip-up**, and a poor night's sleep with **no sleep
  floors** under food, joy and hygiene. It gets up at **06:00** with no
  sleeping in, energy back but hungry, dirty and sad, and slip-ups start at
  once if the 8-hour window is spent. The 2 hours count from 18:00, so it
  passes out at **20:00 at the earliest**; one still with energy at dawn stays
  up all day, tired. Asleep it cannot run away; a forgotten creature that
  passes out before its hour at zero is up runs away by itself once it has
  woken and spent that hour. With no clock there is no night, so it
  never passes out.
- ⏰ **The morning (v4.12):** from 06:00 to 08:00 it **sleeps in**: a creature
  that went to bed at night stays asleep until 08:00 — unless disturbed: since
  v4.13 petting it wakes it then. The care buttons (food, bath, training) are
  greyed whenever it sleeps, every sleep alike (since v4.16): turn on the light
  first. **From 08:00 to 18:00
  anything still asleep gets up by itself once its energy is full** — a
  night's bed or a nap alike. Wake it by hand whenever
  you like; put back to bed between 06:00 and 18:00, it is a nap. (Before
  v4.12 a creature put to bed before 06:00 never got up on its own.)
- 💤 **Naps (light button, 06:00–18:00):** a daytime bed is a **nap**, and the
  creature **gets up by itself once fully rested** (from tired, about
  15 minutes) — so you can put it down and go to school.
  - **Fed, bathed and happy, just tired:** it wakes fully cared for, which
    starts a fresh **8-hour window**. You come home to a hungry, tired, dirty
    creature that is awake and glad to see you, with no slip-ups.
  - **Put down hungry, dirty or unhappy:** it still wakes when rested, and the
    nap **changes nothing about the 8-hour window**. With 3 hours of it left,
    it wakes with those same 3 hours, and slip-ups count once they run out. A
    window that was already over stays over: a nap is not a top-up.
  - **Bed from 18:00 to 06:00 is bedtime:** it sleeps through the night until
    you wake it, and sleeps in until 08:00. With the clock never set there's no
    daytime, so a bed by hand is always bedtime.
- 📅 **The day of the week (v4.12):** SETTINGS shows it under SET TIME — tap
  the right half for the next day, the left half for the one before — and SET
  moves the board's date to the nearest such day, keeping the time. The
  one-off encounters that keep a weekday (Lapras on Fridays) follow it. Until
  v4.12 only the time could be set, so a board's weekday was whatever its first
  boot's date had counted on to.

### Eggs & who you get (spawn odds)

- Hatch the egg: tap it **3×** (or wait — it hatches on its own).
- Every later egg rolls a **rarity tier** (over the ~79 base forms that come from eggs):

| Tier | Base chance | After a proper goodbye | # species |
|---|---|---|---|
| ✨ Legendary | ~3 %\* | ~10 % | 5 |
| 🔵 Rare | ~27 % | ~45 % | 27 |
| ⚪ Common | the rest | the rest | 47 |

  \* Legendaries only start appearing once you've **registered ≥ 25** Pokémon.
- A daily **streak** and high **bond** push rare/legendary odds higher.
- A clean **goodbye blesses** the next egg; a **run-away curses** it (forces Common).
- **The legendary safety net** (v3.56, secret: nothing on screen mentions it).
  After **10 farewell eggs in a row** without a legendary, the next farewell egg
  is one -- as long as the egg's region still has an unregistered legendary that
  can hatch, and you are past the 25-species gate. Only farewells count: an early
  retire or a release neither builds the count nor gets the net, so dumping
  creatures for eggs gains nothing from it. Sized so a player who raises every
  creature to its farewell completes the egg-only legendaries in about **two
  years** (37 legendaries; ~3 years without it, ~2.1 with it, 9 players in 10
  within 2.3).
- **The farming lockout** (v3.56, also secret). An egg after an early retire or a
  release is a legendary *attempt*. The first one since your last farewell keeps
  the plain ~3 % -- a care mistake costs nothing extra -- but every one after that
  has a **0 %** legendary chance (the rare chance is untouched) until a creature
  is raised to its farewell, which clears the count. A runaway neither counts nor
  clears. Hatching and dumping over and over used to reach every egg-only
  legendary in ~1,240 eggs, about 8 hours of tapping; now it stops after one.
- Within a tier it favors species whose **evolution line you haven't finished** (so
  all 1025 are completable).
- **Shiny:** **1 / 100** right after a goodbye, **1 / 200** after any other
  ending, and up to **4×** likelier with the best streak and bond (a 30-day
  streak and bond 100: **1 / 25** after a goodbye, **1 / 50** otherwise; in
  proportion below that). Since v3.99 -- it was 1 / 24 and 1 / 48 *minus* the
  care bonus, down to 1 / 8. Tracked separately in the dex.
- Every hatch rolls unique **IVs** (see below) — no two are identical.

### Evolution and moves

- Triggers when **level ≥ its evolution level** (16 for most base forms; ~25
  for friendship-style like GOLBAT → CROBAT) **and every
  stat ≥ 40** at that moment.
- **Gender (v3.80).** Every creature has one, fixed by its own ID when it
  hatches or is caught, so it never changes and travels with it in a trade.
  The games' one-gender species are forced (Tauros and Hitmonlee always male,
  Chansey and Jynx always female), the genderless ones have none (Magnemite,
  Staryu, the legendaries), and everything else is **50/50**. The card and the
  party sheet show it beside the name, blue ♂ or red ♀. It decides three
  evolutions, as in the games: **BURMY** at 20 becomes WORMADAM if female and
  MOTHIM if male; only a **female COMBEE** (21) becomes VESPIQUEN and only a
  **female SALANDIT** (33) SALAZZLE -- a male one is a final form (its farewell
  does not wait). MOTHIM no longer hatches from eggs.
- **No chain evolves twice at once (v3.79).** Where a creature's second
  evolution sat at or below its first, it now comes **ten levels after the
  first**: URSALUNA 40 (Teddiursa → Ursaring at 30), MAMOSWINE 43 (33),
  KINGAMBIT 62 (52), AZUMARILL 35 (Azurill → Marill at 25), BLISSEY 40
  (Happiny → Chansey at 30), HYDRAPPLE 40. A creature already past those levels
  simply evolves at the next level-up.
- **Trade evolutions happen only by trading**, as in the games: KADABRA,
  MACHOKE, GRAVELER, HAUNTER, ONIX, SCYTHER, PORYGON and 15 more no longer
  evolve at any level (their card says *Evolves by trade*). A creature you
  receive in a trade is **marked**, not evolved: it evolves — at any level, once
  every stat is ≥ 40 — the next time you make it your live pet, so both forms
  reach your Pokédex. POLIWHIRL and SLOWPOKE still level into POLIWRATH and
  SLOWBRO; traded, they become POLITOED and SLOWKING instead. KARRABLAST and
  SHELMET only evolve when traded **for each other**, and a traded CLAMPERL
  becomes HUNTAIL or GOREBYSS (each one is fixed from the start). PORYGON2 needs
  a second trade to reach PORYGON-Z. MILOTIC keeps its level route. POLITOED,
  SLOWKING and GOREBYSS no longer hatch from eggs: they are reached by trading.
- **No second board? Use a Linking Cord** ($9,800 at the Mart). From the bag it
  marks your **live** pet exactly as a trade would, so it can evolve right
  away (bank-and-raise a party member first to cord it). **One cord, one
  evolution**, used up — and kept if it would do nothing (a Pikachu, a final
  form, a creature already marked). On a KARRABLAST or SHELMET the cord asks
  **which party creature to link with**: link the pair and **both** are marked
  for one cord; pick anything else and the cord is kept.
- **Never automatic** — a button appears and **you tap to witness it** (with a
  flicker between the old and new form). Each **slip-up delays it by 1 level**.
- You can **decline** ("keep form"); it re-offers at the next level.
- **At level 100 the levels stop counting (v4.14).** Slip-ups can push an
  evolution past 100, which used to mean never; from 100 only care decides (every
  need at 40+), and a decline re-offers **a day later**. A level 100 creature
  whose evolution you declined is offered its farewell as well.
- **Stone evolutions need their stone (v3.81)**, used from the bag on the live
  pet, at any level, and they happen on the spot. There is **no level route**
  any more: a Pikachu waits for its Thunderstone, and its farewell does not
  wait for one. The ten stones (Fire, Water, Thunder, Leaf, Moon, Sun, Shiny,
  Dusk, Dawn, Ice) cover every stone evolution of the games (48, from 44
  species) except the four that need a regional form this dex does not have.
  GLOOM takes two (Leaf → VILEPLUME, Sun → BELLOSSOM); KIRLIA and SNORUNT keep
  their level route (Gardevoir at 30, Glalie at 42) and also take the **Dawn
  Stone by gender** (a male Kirlia → GALLADE, a female Snorunt → FROSLASS).
  **SCYTHER** becomes KLEAVOR with the **Black Augurite**, or SCIZOR by trade —
  whichever comes first: a Scyther marked for its trade refuses the augurite.
  A stone is spent only when the creature really evolves, and only into a
  creature whose region's pack is on the card. Bellossom, Gallade, Froslass
  and Kleavor no longer hatch. Stones are sold at the Mart and, since v3.84,
  found after wins in the areas where the games leave them (see the wild
  battle rewards).
- **Branches without an item (v3.82).** **TYROGUE** at 20 becomes HITMONLEE
  if its Attack is higher than its Defense, HITMONCHAN if lower, HITMONTOP if
  equal. **WURMPLE** at 7 becomes SILCOON or CASCOON, and **COSMOEM** at 53
  SOLGALEO or LUNALA, each 50/50 by the creature's own ID (fixed for good, and
  not tied to its gender) -- except that a player who already owns one of
  Solgaleo and Lunala always gets the other. Evolving a Cosmoem owns that
  legendary as a catch would: it stops appearing in Explore, and the other's
  guaranteed meeting there is still due. **APPLIN** and **CHARCADET** offer a
  choice at 30 (FLAPPLE / APPLETUN / DIPPLIN, ARMAROUGE / CERULEDGE) -- the
  games' apples and armours are not items here. When **NINCADA** becomes
  NINJASK with a Poké Ball in the bag and room, the ball is spent and a
  **SHEDINJA** joins too. The evolution question now names what it becomes.
  Hitmonchan, Hitmontop, Cascoon, Shedinja, Appletun, Dipplin and Ceruledge
  no longer hatch.
- **MELTAN walks to MELMETAL (v3.83)**: **10,000 steps** walked while it is
  the live pet (a nod to Pokémon GO's 400 candies), counted in hundreds and
  kept by the creature through banking and trades. The card counts down the
  steps; its farewell does not wait for the walk. Melmetal no longer hatches.
- *Eevee* follows the stones: Water, Thunder, Fire, Leaf and Ice give
  Vaporeon, Jolteon, Flareon, Leafeon and Glaceon. Its other three need **bond
  40 and two days of age** (48 hours: the daily bond cap resets at midnight, so
  bond alone could be had in two hours) — then it evolves into **Sylveon** if
  it knows a Fairy move, else **Espeon** by day (06:00-18:00, or with no clock
  set) and **Umbreon** by night. None of the eight hatches from an egg, and a
  branch is offered only if that region's sprite pack is on the card.

Each creature also knows up to **4 moves**, from a pool of **239** (v3.50 added 150:
first the real early attacks creatures were missing, then the most widely learned;
see `docs/move-expansion-report.md`). Two kinds:

- **Level-up moves** are gated: Charizard learns FLAMETHROWER at 34, WING ATTACK
  at 36, DRAGON RAGE at 54. A hatchling starts with **only** what its species
  knows at level 1 — a Charmander opens with GROWL alone, and the other three
  slots stay empty. Crossing a gate fills an empty slot silently; with all four
  full you get a **prompt** asking which to forget (or to skip it). Offers queue,
  so coming back to a pet that aged two weeks offline asks one at a time.
  Evolving keeps the moves it already has, and the new form **learns the
  level-up moves it has already passed** (since v3.72): empty slots fill, the
  rest are offered — except moves the old form learned by then too, which were
  offered once already. Before, an Abra that evolved late (evolution waits for
  your tap) became a Kadabra that knew nothing, since every Kadabra move counted
  as passed. A Pokémon you make your live pet also fills any empty slots from
  the moves it has passed, without offers. The **MOVES** page still lets you
  swap in any move your Pokémon could know at its level, any time. Its list shows
  each move's PP (v4.21): the move already in the slot reads what it has left,
  any other the PP it would have in that slot, PP Ups included.
- **TMs are items** (since v3.51). A move your species learns only by TM is
  learnable once you **own that TM**, at any level, and chosen on demand from
  the **MOVES** page of the stats card (swipe across, then tap a slot). A TM is
  **reusable**, as from Gen 5 on: owned once, it teaches every creature that can
  learn it. A move that is *also* a TM keeps its level gate. Levels come from
  FireRed/LeafGreen, the Kanto games that still gate properly. Moves a creature
  already knew before v3.51 are kept. **Opponents are unchanged**: gym leaders
  still get their TM moves at level 40, as NPCs had TM moves in the games.
- **Wild creatures know four moves at random** (since v3.55) from everything
  they could know at their level — not their best four. Past level 40 that
  includes their TM moves, so a wild creature *may* know one, never must; each
  set has at least one attack when the creature has any. See which by watching
  what it uses, or by catching it.

**Two-turn moves that hide (v4.12).** DIG digs a hole, FLY flies up high,
BOUNCE springs up, DIVE hides underwater and SHADOW FORCE vanishes: the first
turn says so and the creature leaves the field (up off the screen, down into the
ground or the water, or blinking out), and the next turn it strikes and comes
back. **While it is away, anything aimed at it is avoided** ("X avoided the
attack!") — status moves too — **except the moves that reach it, as in the
games:**

| Hidden by | Still reached by |
|---|---|
| DIG | EARTHQUAKE, at **double** damage |
| FLY, BOUNCE | GUST at **double**; THUNDER, HURRICANE, SKY UPPERCUT at normal |
| DIVE | SURF, at **double** |
| SHADOW FORCE | nothing |

While your creature is winding up, FIGHT strikes at once and the bag and
switching wait. SOLAR BEAM and SOLAR BLADE still take a turn to charge, in
plain sight. The same rules hold in LAN battles; both boards need v4.12.

**Stat changes.** Stages run from −6 to +6 on ATTACK, DEFENSE, SP. ATK, SP. DEF
and SPEED, reset on switching out, and the battle text says when one moves
("CHARIZARD's ATTACK rose!"). A status move such as GROWL or SWORDS DANCE changes
them outright; since v3.50 **an attack can too**, as in the games: BUBBLE BEAM has
a 10% chance to lower SPEED, MUD SHOT always does, METAL CLAW may raise the
user's ATTACK, CLOSE COMBAT and OVERHEAT lower the user's own stats. 48 attacks
carry one, including PSYCHIC, CRUNCH, SHADOW BALL and ACID, which used to ignore
theirs. Accuracy and evasion stages are deliberately left out. Every species can
attack by level-up except the ones that cannot in the games either (METAPOD,
KAKUNA, ABRA, DITTO, whose one move is TRANSFORM...) and five whose only real attacks need effects
this game does not have (UNOWN, WOBBUFFET, WYNAUT, PYUKUMUKU, APPLIN).

**TRANSFORM** (since v3.96) is DITTO's one move, learned at level 1 (a DITTO
from an older version learns it on its first level check). Used in a fight,
DITTO becomes the opponent for the rest of that fight (every DITTO already in a
save, raised or stored, learns it when the board first starts on v3.97): its look and typing (the
sprite changes on the line that says so, since v3.98; the name stays its own, as in the games), its
stats except HP, its stat stages and its four moves, each at the move list's
full PP. It fails on a creature that is itself transformed. Switched out, or
when the fight ends, it is a DITTO again: nothing is kept, and only the TRANSFORM
it used is spent from its own PP. In a LAN battle the host decides it and the
guest's board copies the same moves from the team it was sent at pairing (both
boards need v3.96).

**SKETCH** (since v3.69) is SMEARGLE's whole movepool, as in the games. It
learns SKETCH at levels 1, 11, 21 ... 91 like any level-up move: into an empty
slot by itself, or, with all four full, the "forget a move?" offer -- and not at
all while it still knows SKETCH, since no creature learns a move it knows. Used
in a fight, SKETCH turns into the move the opponent used last, with that move's
full PP, **for good**: the creature keeps it after the fight, saved on the spot,
and its other moves are untouched. It fails if the opponent has not moved yet,
used STRUGGLE or SKETCH, or the move is one SMEARGLE already knows -- and
**a failed SKETCH keeps its 1 PP** (since v4.04), so it can be tried again
next turn. It works in LAN battles too: the host resolves it and the
guest's board keeps the move. A wild SMEARGLE meets you with four random moves
from the whole list (at least one attack) and keeps them if caught; no trainer
uses one.

**PP** (since v3.52). Every move has the games' own PP — TACKLE 35, SURF 15,
RECOVER 5 — shown on each move button in a fight and on the creature's move
pages. A move costs 1 PP each time it is used (a two-turn move such as SOLAR
BEAM costs it once, when it winds up; a turn lost to sleep or paralysis costs
nothing). A move at 0 PP cannot be chosen; when every move is empty, any move you
tap becomes **STRUGGLE** (50 power, the user takes a quarter of the damage back).
**Your creatures' PP carries over** from fight to fight and across restarts, per
creature, and comes back for the **whole team** when the live pet's energy fills
up while it sleeps — a night's sleep or a nap. A newly learned move starts full.
Opponents always start full. **A LAN battle counts PP too** (since v3.55):
both sides start full and spend PP as they fight, so a long fight runs out the
same way a gym does — but your saved PP is left alone, before and after. Both
boards need v3.55 to fight each other (the link refuses an older build).

**PP UP** (since v3.92, $10,000 at the Mart). From the bag it asks whose move
(the party ring, or the creature you are raising when there is no party), then
which move, and raises that move's PP by **a fifth of its base, rounded down —
three times at most**: TACKLE 35 → 42 → 49 → 56, SURF 15 → 18 → 21 → 24. The
move list shows each move's new maximum and its PP Ups so far
(`PP 15/15 -> 18   PP UPS 0/3`, since v4.22; it read a bare `+0` before, which
looked like no effect). The PP left fills to the new maximum at the next rest. The
PP Ups belong to the creature (they travel with it through the party, Bill's PC,
trades and LAN battles) and to the move SLOT: teaching a new move in that slot
keeps them, which is simpler than the games, where a forgotten move loses its
PP Ups. A trade or a LAN battle needs v3.92 on both boards.

**ETHER** (since v3.94): **10 PP back to one move**, never past its max, from the
bag outside a fight (whose, then which move, like PP UP) and, since v4.23, **in
a fight**: the battle's BAG offers it, it asks which of the creature out's moves
(each reads `PP 5/15 -> 15`; a full move is greyed and refused), and it costs
the turn like any item. Not where the battle bag is off (the Battle Zone, the
Hall, LAN), and not when PP is not counted. **Wild drops only**, at
drop weight 2 of 122 (about 1.6% an item drawn), never sold — so, like the
Master Ball, the Mart does not buy it either.

**The League run** (v3.94). The **Elite 4 and the champion are fought in one
run**, as in the games. Challenging the first Elite 4 member starts it; each
win moves it to the next seat, and the five must fall in order. Between fights
the League screen offers **NEXT** (the next seat, the same team), **BAG** and
**GIVE UP** (two taps). **HP comes back every fight, as always; PP does not**:
during a run the bed button is refused and nothing refills PP, even if the
creature dozes off with the screen off. That is what PP UP and ETHER are for.
The run ends on a **loss** (Mom's blackout, as ever), **GIVE UP**, the
**champion's defeat**, **an hour** after it started, or a restart of the board.
**Badges are kept the moment they are won**, but a seat past the first is only
reached inside a run, so the next run starts at the first Elite 4 member again
— and since that badge is held, the win pays the **rematch half**. The gym list
reads **BEAT ALL IN ONE RUN** on those seats; while a run is on, tapping any of
them opens the League screen. Easy and hard keep separate runs, and the region
and difficulty a run started on are the only ones it opens. Fights go on
carrying their PP outside the League as before.

**The battle AI and healing.** The smart AI heals when it is hurt, as it always
has; what ends a heal loop is **PP**: RECOVER has 5, so a leader can heal five
times and then has to fight. (v3.52 also made each heal worth less than the
last; v3.55 took that back out, by the owner's call, since PP does the job.)

Moves **freeze when a pet is banked** into the party, alongside its level and
training: the set you chose while it was alive is what it fights with forever.

### The Game Corners

Since v3.53 two Explore areas are not wild areas at all: **CELADON GAME CORNER**
in Kanto's area list, opening after **Lt. Surge**, and **GOLDENROD GAME CORNER**
in Johto's, after **Bugsy**. Since v3.55 each sits where it falls in the story —
after the last area its gate shares, before the first that needs a later badge —
rather than at the top of the list. Tapping one
opens the hall, never a fight. Swipe down to back out, one level at a time.

- **Coins** are bought at the games' price, **50 for $1,000** of step money, up
  to **9,999**, and saved with the player.
- **Slots** (both halls): Red's reels at Celadon, Crystal's at Goldenrod — the
  games' own reel strips and payouts (Red: 7s 300, BARs 100, cherries 8, the
  creatures 15; Crystal: 7s 300, Poké Balls 50, Staryu 15, Squirtle 10, Pikachu
  8, cherries 6). Bet 1-3 coins: 1 plays the middle line, 2 adds the top and
  bottom, 3 the diagonals. SPIN, then STOP each reel; a win is paid when the
  last one stops (backing out mid-spin pays it too). One line pays at a time.
  **Since v3.73 each hall runs its own game's machine**, rigging and all, ported
  from the disassemblies:
  - **Celadon (Red):** each spin rolls whether a small win is allowed (about 1
    in 6), and the reels slip to line one up; now and then the machine enters
    **7/BAR mode**, which stays on until a 7 or BAR pays (three 7s keep it on
    half the time), and rarely it allows the next **60 small wins**. Wins come
    about 1 spin in 10 at 1 coin, 1 in 3 at 3. One machine is **lucky** each time
    you walk in (more 7/BAR mode), so sitting down finds it about 1 time in 35.
  - **Goldenrod (Crystal):** each spin the machine picks a symbol to work toward,
    or none -- and with none, nothing pays. A 7 stays the target until 7s pay
    (and a quarter of the time after). Stingy on one line (1 win in 30), about
    1 in 6 at 2 or 3 coins. The reel-2 rush to 7s, the slow last reel, Golem
    and Chansey are the show; the target decides them. One machine is always
    lucky and each other one 1 time in 6, so about 1 sitting in 5 is lucky.
  - Both pay out **more than they take**, as the originals did: about two coins
    back per coin over a long session, most of it in 7 streaks. Walk away and
    sit down again for another machine.
- **Card flip** (Goldenrod): the deck is 24 cards, four creatures (PIKACHU,
  JIGGLYPUFF, POLIWAG, ODDISH) each numbered 1-6. Tap the **POKEMON** box to step
  through ANY and the four creatures, the **NUMBER** box for ANY and 1-6, then
  FLIP: 3 coins a flip, paying 12 if you named the creature, 18 the number, 72
  both — Crystal's odds, which are exactly fair. The deck runs down before it
  is shuffled again, so the CARDS LEFT count is worth watching. (Before v3.67
  the result line was hidden behind the two boxes.)
- **Prizes**: Celadon (FireRed's counter) ABRA Lv.9 180, CLEFAIRY Lv.8 500,
  DRATINI Lv.18 2,800, SCYTHER Lv.25 5,500, PINSIR Lv.18 2,500 (LeafGreen's),
  PORYGON Lv.26 9,999, and TMs: SURF
  4,000, ICE BEAM 4,000, IRON TAIL 3,500, THUNDERBOLT 4,000, SHADOW BALL 4,500,
  FLAMETHROWER 4,000. Goldenrod (Gold's) ABRA Lv.5 200, EKANS Lv.5 700,
  SANDSHREW Lv.5 700 (Silver's), DRATINI
  Lv.10 2,100, and THUNDER, BLIZZARD and FIRE BLAST at 5,500. A prize creature
  joins the party or the box like a catch; a TM you own is not sold twice.

### Surfing Pikachu (a secret)

**Kept out of the release notes and the installer page on purpose** — like the
best rod, it is a secret for players to find. A **SUMMER BEACH HOUSE** row
appears in Kanto's area list, right after SEA ROUTES 19-21, only while **all
four** hold, and nothing hints at it before:

1. the live pet is a **PIKACHU**,
2. it **knows SURF** (Celadon sells the TM),
3. **SEA ROUTES 19-21** is unlocked (gate 5, as for the wild area), and
4. **every species that area offers** is registered in the Pokédex — raised
   from any source; species with no art are not counted.

Tapping it starts a **60-second ride**, **right to left as in Yellow** (v3.67;
it went the other way, Pikachu riding backwards). **Hold the left side** of the
screen to lean forward (nose down), **the right side** to lean back (nose up) —
or tilt the board the same way (the Tilt Maze sensor, held level the same way
Tilt Maze calibrates it); a held side wins over the tilt. **Lean with the
wave**: forward going down a face, back going up one. That builds speed;
leaning against it, or riding level, loses it. Fast over a crest Pikachu jumps;
in the air every **swing of the board from one side to the other** — rock left,
right, left — is a **trick**. Land roughly level with the sea to bank the jump —
10 + 1 per 50 ms in the air + 50 per trick, shown as it lands — or wipe out and
lose it and most of the speed. A press in the top strip leaves, keeping what was
earned. (v3.54's sea was too choppy to lean into and its jumps too short for a
trick; v3.67 has one long swell and longer air.)

The ride plays **Yellow's own Surfing Pikachu theme** (v3.56).

It pays **coins** (a tenth of the score, at most 500), **joy and bond** (as a
joy game scoring score/25, at most 40) and keeps your **best score**, shown on
the row. Backing out mid-ride pays what was earned so far.

### Wild encounters, catching and the bag

**EXPLORE** is its own stop immediately beside the pet on the horizontal axis.
Its large `< REGION >` selector moves through every installed sprite pack in
either direction, independently of the region chosen for the current egg.
Below it, the **area row** names where the next encounter comes from; tap it for
the region's list of areas. Then the normal/hard pill and one large action.
(The mixed ALL region is switched off in Explore for now.)

**Your whole party comes** (since v4.15): every wild fight brings everyone in
the party, the creature you are raising first, then the rest in party-slot
order. It used to borrow, without showing it, whatever team was last picked for
a gym or a LAN battle -- so after taking two into a gym, Explore brought two.

**CAUGHT** (v3.64): a small ball on the wild creature's name plate means you
already own one of its species — in Bill's PC, your party, or as the creature you
are raising.

**In every fight, health falls with the line that explains it** (v3.64): the bar
drains while "X used Y!" is shown, not the moment the moves are picked, and poison
and burns have their own line ("X is hurt by poison!") with their own drop. In LAN
battles both boards now read the same lines.

**Indoor battles** (v3.65): gym leaders fight in the gym, each Elite Four member
and the champion in their own room, and LAN battles in the Battle Frontier --
Emerald's battle backgrounds, at every hour. Wild fights stay outdoors.

**Kanto's areas (v3.39).** 36 areas built from FireRed and LeafGreen's own
encounter tables (the `pret/pokefirered` disassembly), both versions combined so
every creature Kanto offers can be caught on one board -- a version exclusive
simply comes up half as often. Each area mixes walking, surfing, the best
fishing rod and Rock Smash, every creature at the game's own rate within its
method, the methods weighted walk 1.0 / surf 0.5 / fishing 0.3 / Rock Smash 0.2.
`tools/verify_wild.py --table` prints every area's exact odds.

**The Safari Zone (v3.75).** Kanto's SAFARI ZONE is met the way FireRed meets
it: **no team of yours fights** (so nothing of yours spends energy or PP), and
each encounter brings **30 Safari Balls** of its own -- never the bag's balls --
with **BALL / BAIT / ROCK / RUN** in place of the usual menu. There is no entry
fee and no step limit: each EXPLORE tap is one encounter, like any area. The
numbers are FireRed's (`pret/pokefirered`):

- **Catch factor** = the species' catch rate x 100 / 1275 (0-20); a Safari Ball
  is Gen 3's catch formula on a full-health creature with a x1.5 ball, using
  catch rate = factor x 1275 / 100.
- **Escape factor** = the species' FireRed Safari flee rate x 100 / 1275, at
  least 2 (24 species have their own rate: Chansey, Kangaskhan, Scyther,
  Pinsir, Tauros and Dragonair 125, Dratini 100...). Each turn it **flees with
  5 x the factor %** -- decided as the turn begins, before your throw lands.
- **BAIT**: catch factor halved (at least 3), 2-6 turns of eating, during which
  it flees at 5 x (factor / 4) % (at least 5%).
- **ROCK**: catch factor doubled (at most 20), 2-6 angry turns, during which it
  flees at 5 x (factor x 2) % (at most 100%). When the anger wears off the catch
  factor goes back to the species' own. Bait clears rock and rock clears bait.
- **RUN** always works. Out of Safari Balls, the encounter ends.

**Hoenn's and Sinnoh's Safari (v3.76).** Hoenn's **SAFARI ZONE** and **SAFARI
EXTENSION** play by Emerald's rules (`pret/pokeemerald`), Sinnoh's **GREAT
MARSH** by Platinum's (`pret/pokeplatinum`) -- the same frame, no team and 30
Safari Balls, each with its game's own menu:

- **Emerald: BALL / POKEBLOCK / GO NEAR / RUN.** Every species starts at escape
  factor 3 (flees 15% of turns) and the catch factor from its catch rate.
  **GO NEAR** adds 4, 3, 2, then 1 to the catch factor (at most 20) and 4 to the
  escape factor every time (at most 20); after three it "can't get any closer".
  **POKEBLOCK** takes 3, 2, then 1 off the escape factor (never below 1). This
  game has no natures or Pokeblock flavours, so every block is the game's
  "curious" one -- the middle of its three outcomes.
- **Platinum: BALL / BAIT / MUD / RUN.** A catch stage and an escape stage,
  0-12, start at 6; each stage is x0.25, x0.29, x0.33, x0.4, x0.5, x0.67, x1,
  x1.5, x2, x2.5, x3, x3.5, x4. Each turn it **flees when a random 0-254 is at
  most its species' Platinum flee rate x the escape stage's multiplier** (Wooper
  and Yanma 120, Tropius, Quagsire and Bibarel 60...). **BAIT** raises the catch
  stage and, 9 times in 10, the escape stage; **MUD** lowers the escape stage
  and, 9 times in 10, the catch stage. The ball multiplies the species' catch
  rate by the catch stage's multiplier.

Fuchsia City's pond, which used to ride with the Safari Zone, is part of
**ROUTES 12-15** now (and Pastoria City's water joined **ROUTE 213**, whose
tables it matches slot for slot), so the Safari Zone holds only its own
creatures.

**The best rod's catch waits for the rod (v3.41).** The fishing slots are the
Super Rod's, so they stay out of an area until the badge the game hands that
rod out at: Kanto's after the **Rainbow Badge** (FireRed's Super Rod is on
Route 12, past the Poke Flute), Johto's after the **champion** (Crystal's is
in Kanto), Hoenn's after the **Feather Badge** (Emerald's is in Mossdeep),
Sinnoh's after the **champion** (Platinum's is in the Battle Zone's Fight
Area), Unova's after the **champion** (B2W2's only rod is Cedric Juniper's
gift after the Hall of Fame), Kalos's after the **Fairy Badge** (Route 16's
Fishing Shack), Alola's after **Lana's trial** (Sun/Moon's only rod is her
reward, with the Waterium Z). Galar's rod comes before the first gym, so it
holds nothing back -- but Galar's **lakes** wait the same way for the **Rotom
Bike's water mode**, given on Route 9 after the **Rock Badge**: until then the
Wild Area's water creatures (Lapras, Wailmer, Milotic, Jellicent and others)
stay out of their zones. Paldea has no fishing; its one such lock is **wild
Orthworm, which waits for its Titan** (Path of Legends, around level 29) --
mapped to the gym at that level, Kofu's Water Badge. Until then the area's other creatures share its encounters at their
own relative rates. **Nothing on the screen says so** -- by design, like the
care window: the row is not greyed, nothing is starred, and an area always has
something to meet. Easy or hard badges both count. Creatures met only that way
until then: in Kanto Poliwag, Poliwhirl, Shellder, Krabby, Horsea, Staryu and
Gyarados; in Johto Shellder, Kingler, Staryu, Dragonair, Chinchou, Lanturn,
Qwilfish and Corsola; in Hoenn Magikarp, Carvanha, Sharpedo, Wailmer, Barboach
and Corphish; in Sinnoh seventeen, among them Dratini, Lumineon, Whiscash,
Gyarados and Seaking. `tools/verify_wild.py` prints that list from the data.

**Johto's areas (v3.40).** 35 areas from Crystal's own tables (the
`pret/pokecrystal` disassembly) -- Crystal alone, which keeps every one of them
verifiable against the game. Crystal has **morning (04-10), day (10-18) and
night (18-04)**, and so does Johto here: in the grass Hoothoot comes out at night,
read from the board's clock (a clock that was never set counts as day). Johto
adds **Headbutt** trees (weight 0.2, the only home of Heracross, Aipom and Pineco
in Crystal); its Rock Smash rocks are Crystal's own four (Cianwood, Route 40,
Dark Cave, Slowpoke Well). Fishing uses Crystal's super rod groups, with their
day and night catches. Not wild in Crystal's Johto, so not in Johto's areas:
Mareep's line, Houndour, Murkrow, Slugma, Girafarig, Remoraid (a swarm only),
Sudowoodo (a one-off encounter), the starters, the babies and many final forms
-- eggs and evolution still bring them. `tools/verify_wild.py` lists every Johto
species no area offers.

**Hoenn's areas (v3.42).** 43 areas from Emerald's own tables (the
`pret/pokeemerald` disassembly), Emerald alone, the same game as the Hoenn gym
ladder. Emerald has no times of day and no Headbutt, so Hoenn's areas are
walking, surfing (including Dive's seabed, as the UNDERWATER area), the best rod
and Rock Smash. Both games' Altering Cave hold nine encounter sets of which
only the first (Zubat) is used without a Mystery Event, so that is the one
taken -- Kanto's had come out as Smeargle until v3.42. Not wild in Emerald, so
not in Hoenn's areas: the starters, Feebas (Route 119's special fishing tiles),
Surskit and Meditite (not in Emerald's tables), Zangoose and Lunatone (the
other versions' exclusives), the fossils, Beldum
(a gift), Castform and many final forms -- eggs and evolution still bring them.

**Sinnoh's areas (v3.43).** 54 areas from Platinum's own tables (the
`pret/pokeplatinum` disassembly), Platinum alone, the same game as the Sinnoh
gym ladder. Platinum's grass has **morning, day and night** like Crystal's: two
of its twelve slots change with the clock (Kricketot on Route 201 comes out in
the morning and at night, never by day). Areas mix walking, surfing and the
best rod. Left out as special methods: honey trees, swarms, the Poke Radar,
the GBA-cartridge slots and the Great Marsh's and Trophy Garden's daily
creatures -- so Combee, Cherubi, Burmy and others come from eggs, as do the
starters, the fossils and Spiritomb and Rotom (one-off encounters).

**Unova's areas (v3.44) -- the first region with no disassembly.** 43 areas
from Black 2 and White 2, both versions averaged, built from **PokeAPI's**
location-area encounter data, so every number is PokeAPI's and Unova is listed
NOT VERIFIED (as its gym ladder already is). B2W2 has seasons instead of times
of day; they are averaged, so every Unova creature comes all day. Areas mix
walking (dark grass too -- ordinary grass that may give a double battle),
surfing, the best rod and, at weight 0.2 like Headbutt, Gen 5's **field
phenomena** -- shaking grass, dust clouds, bridge shadows and rippling water --
which are the only wild home of Audino, Drilbur, Emolga, Ducklett and the
elemental monkeys. Hidden Grottos are left out. B2W2's post-game is Black and
White's old Unova, so Routes 1-3, the Dreamyard and Pinwheel Forest open after
the champion, at post-game levels.

**Kalos's areas (v3.45).** 30 areas from X and Y, both versions averaged, from
PokeAPI like Unova (NOT VERIFIED). X/Y has no times of day or seasons in its
encounters. Grass includes the flower beds and rough terrain; **hordes** (five
at once in the grass) come in at weight 0.2 like Unova's phenomena; Rock Smash
counts; the scripted ambushes (ceiling, trash can, bush, ground, sky), berry
trees and the Friend Safari are left out.

**Alola's areas (v3.46).** 54 areas from Sun and Moon, both versions averaged,
from PokeAPI (NOT VERIFIED). Sun and Moon, not Ultra Sun and Ultra Moon, because
the trial ladder is Sun and Moon's: Kukui is champion and Lana's totem is
Wishiwashi. Mixing the two would give an island challenge that exists in
neither. Alola has no gyms, so a gate is a trial or grand trial passed, in the
ladder's order -- Ilima, Lana, Kiawe, Mallow, Sophocles, Mina, Nanu, Hapu --
and a locked area names the Z-Crystal it needs, `REQUIRES WATERIUM Z`. Mina
sits sixth by level, so Poni's coast opens after her trial and inland Poni
after Nanu's. Three things in PokeAPI's Sun/Moon data are handled on the way in:

- **SOS allies count**, at weight 0.2 like the phenomena: a creature that only
  ever answers a call for help (Pikachu, Mareanie, Goomy, Castform, Hakamo-o)
  would otherwise never be met. Allies of a fished creature are left out.
- **"Bubbling spots" are two things under one name**: the rippling fishing
  rocks, and the rustling grass, dust clouds and bird shadows on land. A row is
  the rod's when the same place's rod catches that species, and a phenomenon
  otherwise -- so Route 2's Makuhita is there from the start and Brooklet
  Hill's Magikarp waits for the rod.
- **Fishing and SOS rows all start at level 10** in the data, even on Poni
  (10-59). They are read at the top three levels of their range instead,
  Sun/Moon's usual spread.

Island Scan, berry trees, gifts and trades are left out.

**Galar's areas (v3.47).** 39 areas from Sword and Shield, both versions
averaged, from PokeAPI (NOT VERIFIED); the ladder stays Sword's. The **Wild
Area has weather, as in the game (v3.48)**: each zone draws one of its nine
weathers -- clear, overcast, rain, thunderstorm, snow, snowstorm, harsh sun,
sandstorm, fog -- **once a day** from the board's clock, and holds it until
midnight; zones keep their own sky. The day's weather uses that weather's own
table, so 58 creatures come only on their weather's days -- Mimikyu, Sylveon and
the Clefairy line in fog, Riolu and Weavile in a snowstorm, Umbreon and Pupitar
in a sandstorm, Jolteon in a thunderstorm. Every weather comes round, so nothing
is out of reach for long. The draw is even among a zone's weathers (the data
says which a zone has, not how often each comes), and the game took it from the
console's date, never the real sky. **Explore's area row shows today's
weather** after the zone's levels (`Lv.26-34 FOG`), in the list as well. A board
whose clock was never set shows no weather and uses the average of all nine
instead. Only the tables before the Hall of Fame are
read -- the ones after repeat each zone at level 60, and every creature they add
is met elsewhere first. Creatures seen walking about count as grass (or water),
the ones that burrow and the **strong wanderers** at weight 0.2 like other
phenomena, so a zone can hold the odd creature well above its band, as the game
has them. Max Raid dens, berry trees, gifts and trades are left out. The Wild
Area lets you walk almost anywhere from the start but caps what you can catch by
badges; here each zone opens at the badge its levels fit, which is what that cap
amounts to. PokeAPI labels Rolling Fields' ordinary tables with a Max Raid den
condition; they are read as the ordinary tables they are.

**Paldea's areas (v3.49) -- an open world.** 32 zones from Scarlet and Violet:
the fifteen Province areas, Asado Desert, Tagtree Thicket, Glaseado Mountain,
Casseroya Lake, Dalizapa Passage, Alfornada Cavern, Socarrat Trail, the four
Paldean seas, Poco Path, Inlet Grotto, Mesagoza, Montenevera, the League's
grounds and Area Zero. NOT VERIFIED, from two sources that both come from the
game files: **PKHeX** (the save editor) for which creatures each zone has, their
levels, times and weathers, and the game's own **spawn table** for how often --
each creature's spawn weight, the same figure Bulbapedia prints. How much of a
zone each biome covers is in neither, so each creature simply carries its own
weight: South Province Area One leads with Lechonk, Fletchling and Tarountula,
Asado Desert with Sandile and Cacnea. Two versions' exclusives count half each.
Scarlet/Violet let you walk almost anywhere from the start; what holds you back
is a zone's level, so **a zone opens at the badge its typical level fits**,
following Paldea's south-to-north climb. Daily weather and Explore's weather
label work as in Galar (Paldea's mist is fog). Kitakami and Blueberry Academy,
the expansions' regions, are not here: their creatures come from eggs.

**NO VALID SPRITES (v3.45).** Every area is built from the games' data whether
or not its creatures can be drawn yet. An open area with nothing to meet that
can be drawn -- its species have no art yet, or all it holds still waits behind
a gate such as the best rod's -- stays **grey and reads NO VALID SPRITES**,
refuses the tap and starts no fight, and Explore never opens on it while a live
area is open. It lights up by itself when the art is ingested (re-run
`tools/check_sprites.py --emit` and rebuild) or the gate opens. A missing
region pack still reads NEEDS PACK. `tools/verify_wild.py` lists every area
that reads NO VALID SPRITES and until when; today there are none.

**An area opens with the badge that opened it in the games**, on either
difficulty. Kanto: Route 1, 2, 22 and Viridian Forest from the start; Mt. Moon
after the Boulder Badge; the Safari Zone after the Rainbow Badge; Seafoam Islands
and the Power Plant after the Soul Badge (that was Surf); Sevii Islands 1-3 after
the Volcano Badge; Victory Road after the Earth Badge; Cerulean Cave and Sevii
4-7 after the champion. Johto: Routes 29-31, Route 46, Sprout Tower and Dark Cave
from the start; Ilex Forest after the Hive Badge (Cut); Route 36 after the Plain
Badge (the SquirtBottle); the sea after the Fog Badge (Surf); the Whirl Islands
after the Glacier Badge (Whirlpool); Dragon's Den and Victory Road after the
Rising Badge; Tin Tower and Mt. Silver after the champion. Hoenn: Routes
101-104, 115 and 116, Petalburg Woods and Rusturf Tunnel from the start;
Granite Cave after the Stone Badge (Mr. Briney's boat); Routes 110, 117 and 118
after the Knuckle Badge; New Mauville and the road north after the Dynamo Badge;
the Route 111 desert after the Heat Badge (the Go-Goggles); the western sea
after the Balance Badge (Surf); Mt. Pyre, the Safari Zone and the eastern sea
after the Feather Badge; the seabed, Seafloor Cavern, the Cave of Origin and Sky
Pillar after the Mind Badge (Dive); Victory Road after the Rain Badge
(Waterfall); the Safari Zone extension, Desert Underpass, Artisan Cave, Altering
Cave and Steven's cave after the champion. Sinnoh: Routes 201-204 and 207,
Lake Verity, Oreburgh Gate and Oreburgh Mine from the start; Ravaged Path, the
road north and Eterna Forest after the Coal Badge (Rock Smash); the Old
Chateau, Mt. Coronet's first floor and the roads to Hearthome after the Forest
Badge; the Lost Tower, Solaceon Ruins and Routes 209-215 after the Relic Badge;
Route 214, the Ruin Maniac's cave and the Great Marsh after the Cobble Badge;
Route 210's north, Canalave's coast and the southern sea after the Fen Badge
(Surf); Iron Island, Lake Valor and the snowy north after the Mine Badge; Lake
Acuity, Mt. Coronet's peak, Sendoff Spring, Turnback Cave and Route 222 after
the Icicle Badge; Victory Road after the Beacon Badge; Victory Road's back
rooms, the Battle Zone's routes, Stark Mountain and Snowpoint Temple after the
champion. Unova: Routes 19-20 and Floccesy Ranch from the start; Virbank
Complex after the Basic Badge; Castelia after the Toxic Badge; Route 4, the
Desert Resort, Relic Castle, Route 16 and Lostlorn Forest after the Insect
Badge; Route 5 after the Bolt Badge; Route 6, the Relic Passage and
Chargestone Cave after the Quake Badge; Route 7, Celestial Tower, Reversal
Mountain, Undella and Routes 11-14 after the Jet Badge; Route 9 and Route 21
after the Legend Badge; Route 22, the Giant Chasm, Seaside Cave, Route 23 and
Victory Road after the Wave Badge; Black and White's Unova after the champion.
Kalos: Santalune Forest and Routes 2, 3 and 22 from the start; the road
through Camphrier to Cyllage after the Bug Badge; Routes 10-11 and Reflection
Cave after the Cliff Badge; Route 12 after the Rumble Badge; the Lumiose
Badlands and Azure Bay after the Plant Badge; Route 14 after the Voltage Badge;
Routes 15-17, the Lost Hotel and Frost Cavern after the Fairy Badge; Routes
18-20, Terminus Cave and the Pokemon Village after the Psychic Badge; Route 21
and Victory Road after the Iceberg Badge. Alola: Route 1, Hau'oli, Route 2,
its cemetery and Verdant Cavern from the start; the rest of Melemele, Ten Carat
Hill and Akala up to Brooklet Hill after Ilima's trial (Normalium Z); the open
sea, Routes 6-7 and Wela Volcano Park after Lana's (Waterium Z); Route 8 and Lush
Jungle after Kiawe's (Firium Z); the end of Akala and Ula'ula up to Mount
Hokulani and Route 11 after Mallow's (Grassium Z); the rest of Ula'ula after
Sophocles's (Electrium Z); Seafolk Village, Poni Wilds and the Ancient Poni Path
after Mina's (Fairium Z); Exeggutor Island and Vast Poni Canyon after Nanu's
grand trial (Darkinium Z); Mount Lanakila after Hapu's (Groundium Z); Poni's far
side and Resolution Cave after the champion. Paldea: Poco Path, Inlet Grotto,
South Province Areas One and Two, Mesagoza and the League's grounds from the
start; the rest of the south, West and East Province Area One and the southern
sea after the Grass Badge (Brassius -- Koraidon/Miraidon can swim by then);
Asado Desert, East Province Areas Two and Three, the eastern sea and West
Province Area Two after the Electric Badge; Tagtree Thicket, West Province Area
Three and the western sea after the Water Badge; Dalizapa Passage, Montenevera,
Glaseado Mountain and Alfornada Cavern after the Normal Badge; South Province
Area Six after the Ghost Badge; the north, its sea, Casseroya Lake and Socarrat
Trail after the Ice Badge; Area Zero after the champion. Galar: the Slumbering Weald, Routes
1-4, the Galar Mine, Motostoke's water and the Wild Area's southern fields and
lakes from the start; Route 5 and Hulbury after the Grass Badge; Galar Mine No. 2
and Motostoke's outskirts after the Water Badge; the northern Wild Area,
Hammerlocke's hills and Route 6 after the Fire Badge; Glimwood Tangle and Giant's
Seat after the Fighting Badge; Routes 7-8, Steamdrift Way and Axew's Eye after
the Fairy Badge; Route 9, Circhester Bay, outer Spikemuth, Route 2's far shore and
the Dusty Bowl after the Rock Badge; Route 10 and the Lake of Outrage after the
Dragon Badge; the Slumbering Weald's depths after the champion. A locked area is
listed, greyed, saying what it needs -- `REQUIRES BOULDER BADGE`.

**Legendaries live somewhere (v3.40).** Each story legendary has a home:

| Legendary | Home | Appears after | Level |
|---|---|---|---|
| Articuno | Seafoam Islands | Soul Badge | 50 |
| Zapdos | Power Plant | Soul Badge | 50 |
| Moltres | Mt. Ember | Volcano Badge | 50 |
| Mewtwo | Cerulean Cave | the champion | 70 |
| Raikou, Entei | Burned Tower, then **roaming Johto** | Plain Badge | 40 |
| Suicune | Burned Tower (Tin Tower's first floor has no wild table) | Glacier Badge | 40 |
| Lugia | Whirl Islands | the champion | 60 |
| Ho-Oh | Tin Tower | the champion | 60 |
| Regirock, Regice, Registeel | Route 111 desert, Routes 105-109, Route 120 (their chambers have no wild tables) | Mind Badge (Dive opens the Sealed Chamber) | 40 |
| Latias, Latios | Routes 130-134 (off Southern Island), then **roaming Hoenn** | the champion | 40 |
| Kyogre | Routes 126-129 (where Marine Cave surfaces) | the champion | 70 |
| Groudon | Routes 113-114 (where Terra Cave opens) | the champion | 70 |
| Rayquaza | Sky Pillar | the champion | 70 |
| Uxie, Azelf | Lake Acuity, Lake Valor (their caverns have no wild tables) | Icicle Badge | 50 |
| Mesprit | Lake Verity, then **roaming Sinnoh** | Icicle Badge | 50 |
| Giratina | Turnback Cave | Icicle Badge | 47 |
| Dialga, Palkia | Mt. Coronet's peak (Spear Pillar has no wild table) | the champion | 70 |
| Heatran | Stark Mountain | the champion | 50 |
| Regigigas | Snowpoint Temple | the champion | 70 (Platinum's script says 1; raised to Diamond/Pearl's 70) |
| Cresselia | Route 218 (Fullmoon Island's coast), then **roaming Sinnoh** | the champion | 50 |
| Cobalion, Virizion | Route 13, Route 11 | Jet Badge | 45 |
| Terrakion | Route 22 | Wave Badge | 45 |
| Reshiram, Zekrom | Dragonspiral Tower (both versions' dragons) | the champion | 70 |
| Kyurem | Giant Chasm | the champion | 70 |
| Xerneas, Yveltal | Route 13 (Team Flare's HQ under Lumiose has no wild table) | Psychic Badge | 50 |
| Zygarde | Terminus Cave | the champion | 70 |
| Solgaleo, Lunala | Vast Poni Canyon (the Altars of the Sunne and Moone have no wild table) | Darkinium Z (Nanu) | 55 |
| Tapu Koko, Lele, Bulu, Fini | Route 1 (Mahalo Trail), Akala Outskirts, Haina Desert, Poni Wilds -- beside their ruins | the champion | 60 |
| Nihilego, Buzzwole, Pheromosa, Xurkitree | Wela Volcano Park, Melemele Meadow, Verdant Cavern, Lush Jungle | the champion | 55, 65, 60, 65 |
| Celesteela, Kartana, Guzzlord | Haina Desert, Route 17, Resolution Cave | the champion | 65, 60, 70 |
| Necrozma | Ten Carat Hill | the champion, **and every Ultra Beast caught** | 75 |
| Zacian, Zamazenta | the Slumbering Weald's depths (both versions') | the champion | 70 |
| Eternatus | Hammerlocke's hills (the Energy Plant has no wild table) | the champion | 60 |
| Wo-Chien, Chien-Pao, Ting-Lu, Chi-Yu | South Province Area One, West Province Area One, Socarrat Trail, North Province Area Two (their shrines) | the champion | 60 |
| Koraidon, Miraidon | Area Zero (both versions') | the champion | 72 |

Unova's levels are PokeAPI's B2W2 static encounters. Tornadus, Thundurus and
Landorus are never met in B2W2 (only through the 3DS Dream Radar), so like the
mythicals they stay rare egg spawns.

Alola's levels are PokeAPI's Sun/Moon encounters. The **Ultra Beasts** are not
legendaries in the games' own terms, but each is one creature met once at a
fixed place after the Hall of Fame (Looker's quest), so they get homes like the
legendaries and leave the rare egg tier. **Necrozma waits until all seven are
caught**, as in the game -- met is not enough -- and its home wears no star until
then. Type: Null and Cosmog are
gifts, never fought, so they stay in eggs.

Paldea's levels are PKHeX's. In the game each Treasure of Ruin's shrine opens
after eight stakes are pulled across Paldea -- no badge, but they are level 60
and the stake hunt is post-game play, so they wait for the champion. Koraidon
and Miraidon are the Zero Lab's rematch after the story. Area Zero's Paradox
creatures are ordinary spawns there, both versions'.

Galar's levels are PokeAPI's Sword/Shield statics. Eternatus is fought before the
final with Leon, a step the ladder has no place for, so it waits for the
champion. The expansions' legendaries (Kubfu, the Regis of Galar, Calyrex and its
steeds) are in no table here and stay egg-only.

| A legendary (*) and a one-off (!) waiting |
|---|
| <img src="docs/screens/areaj.png" width="240"> |

Levels are read from the games' scripts. The **first Explore in its home after
its badge always meets it** -- once. Win, lose, run or let it flee, the meeting
is spent as the fight starts; after that it comes back in **3 %** of that area's
encounters (a roamer, in 3 % across every open area of its region) until it is
**caught**, and then never again. Its home's row wears a star while that first,
certain meeting is still due; once met, the star goes, caught or not -- a marker
means a meeting for certain, never a chance (v3.77). Difficulty does not change
its level. **Its first meeting asks first (v4.19):** tapping EXPLORE when a
legendary's or a one-off's certain first meeting is due shows "Battle <NAME>
now?" -- YES opens the fight, NO opens nothing and spends nothing, so the
meeting stays due for the next tap. A rare repeat of one already met starts at
once, like any encounter (v4.20).

**One-offs stand where the games put them (v3.77).** A few creatures were not in
any wild table but stood on the map, met once: the **row reads `! AREA !`**
while that meeting is due, and the first Explore there meets it for certain.
Missed (fled, fainted, you ran), it is not gone: like a legendary it comes back
in **3 %** of that area's encounters until caught. Unlike a legendary it **still
hatches from eggs** and still turns up in its ordinary wild slots elsewhere. A
legendary of the same area is met first; a certain meeting always comes before
a rare repeat. Levels are read from the games' scripts:

| One-off | Area | Level | Note |
|---|---|---|---|
| Snorlax | Routes 12-15, and another on Routes 16-18 | 30 | FireRed's two |
| Electrode, twice | Power Plant | 34 | after Zapdos |
| Sudowoodo | Routes 36-37 | 20 | Crystal |
| Lapras | Union Cave B2F | 20 | **Fridays only**, by the board's day of the week (set it under SET TIME; none without a clock), repeats too |
| Gyarados | Lake of Rage | 30 | **always shiny** -- the red one, repeats too |
| Kecleon | Route 120 | 30 | Emerald's Devon Scope Kecleon |

**Swarms (v3.78).** Each region with swarms in its game has **one a day**, chosen
by the board's date (none without a clock) and changing at midnight; the area's
row adds **SWARM** after its band and weather. On that day the swarm creature
takes a share of the area's encounters worked out from the game's own swarm-day
tables, at the area's usual levels:

| Region | Swarms | Share of the area | Opens |
|---|---|---|---|
| Johto (Crystal's phone calls) | Dunsparce, Dark Cave; Yanma, Route 35 (their grass tables replaced); Qwilfish, Route 32 (the best rod's) | 20 %, 15 %, 14 % | with the area; Qwilfish with the best rod |
| Hoenn (Emerald's TV outbreaks) | Seedot, Routes 102, 117, 120; Nuzleaf, Route 114; Skitty, Route 116 | 50 % of the route's grass | with the area |
| Sinnoh (Platinum, daily) | the 22 of `sSwarmMapIdTable`, the swarm species taking grass slots 0 and 1 | 11-40 % | the champion (the National Dex) |

Crystal's Remoraid swarm never happens in the game (Route 44's map fishes from
the Pond group, not the Remoraid one the swarm swaps), so it is not here.

**Story legendaries are caught, not hatched.** A legendary with a home is never
in an egg. **Mythicals** (Mew, Celebi and the rest) have no home in any game's
story and stay egg-only, rare, under the same egg odds as ever: the legendary
egg tier opens at 25 species registered and is 3 % of eggs, 10 % after a
farewell, plus a care bonus. Since v3.49 every region's story legendaries have
homes; the legendaries of the games' expansions (Kubfu, Calyrex, the Loyal
Three, Ogerpon, Terapagos) and Pecharunt stay in eggs.

**Levels follow the gym ladder, not your pet.** An area's band ends just below
the level cap of the next gym battle it leads to:

| Areas opened by | Level band |
|---|---|
| nothing (the start) | 1 to (first leader's cap - 2): **1-12** in Kanto |
| g badges | (next battle's cap - 10) to (cap - 2): Mt. Moon **11-19**, Safari Zone **33-41**, Victory Road **44-52** |
| the champion | champion's cap +-5: **60-70** |

Caps are running maxima, so a band never goes down. An evolved form never
appears below where it could exist -- its floor is the lower of its evolution
level and the lowest level the game has it wild (a Metapod can be 4, as in
Viridian Forest). Where that floor is above the band, the creature stays where
the game put it and appears at its floor: Route 22's fishing Gyarados is level
15 though the band stops at 12 (and, being a best-rod catch, only after the
Rainbow Badge). The gym ladder's level cap handicaps a strong
early catch the same way it handles an over-raised pet.

**Hard changes how the wild creature fights, not how strong it is**: same band,
the smart battle AI, and a better chance of a second item. A won wild battle
drops **one item, and a second 25% of the time on easy, 50% on hard** (v3.90;
it was 1–2 easy and 2–3 hard, which filled the bag in days). Stones and TMs
are separate rolls on top. Every region has areas
since v3.49; the old region-wide pool below is only reached through ALL, which
Explore keeps switched off:

| Tier (the old region-wide pool) | Chance |
|---|---|
| ✨ Legendary | 1 % |
| 🔵 Rare | 7 % |
| ⚪ Evolved | 22 % |
| ⚪ Common | the rest |

- **Level** there: within 5 either side of yours, on either difficulty.
- **Shiny**: exactly **1/4096** per encounter, flooring every IV at 20 without
  capping one that already rolled higher.
- Ordinary IVs roll **8–31**, independently.

**Catching.** Pick a ball from the battle **BAG**. It spends your turn either way,
so throwing is never free. The battle bag shows four items a page, balls first;
drag along the right edge to reach the rest (since v3.71 -- before, only the
first four could be reached).

`chance = base × hpFactor × statusFactor × ball / 10000`, capped at **95 %** — a
ball is always a gamble. The Master Ball is the one exception and never rolls; tapping it
in the battle bag asks "Use the MASTER BALL?" first (since v4.18), so a stray
tap cannot spend it.

| | |
|---|---|
| base | Common 30 · Evolved 24 · Rare 18 · Legendary 5 |
| hpFactor | 100 at full health rising to **180** just before fainting |
| statusFactor | **130** with any ailment, 100 without |
| ball | Poké **100** · Great **150** · Ultra **200** · Master *guaranteed* |

**Getting away.** Running from a wild fight is a roll, not a certainty: **90 %**
against something at or below your level, scaled down by the level ratio above it
with a **10 % floor**. Failing costs the turn.

**The wild creature can leave too**, and its curve is a tent rather than a slope —
it stops running once it is nearly beaten, which is what makes weakening it the
right way to catch it instead of a race:

| Its HP | Chance to flee |
|---|---|
| above 40 % | 0 % |
| 40 % | 10 % |
| 20 % | 20 % (the peak) |
| 10 % and below | 10 % |

It spends its **action** fleeing rather than fleeing *and* attacking, and a fight
it leaves pays nothing.

**Rewards.** A win grants **1** weighted item, and a second one **25 %** of the
time on normal or **50 %** on hard (v3.90; it was 1 or 2 and a 30 % bonus).
Each draw excludes every earlier one, so a settlement can never list the same
item twice.

| Item | Weight | What it does |
|---|---|---|
| Poké Ball | 30 | catch ×100 |
| Potion | 20 | +20 HP |
| Great Ball | 15 | catch ×150 |
| Super Potion / Full Heal | 10 each | +50 HP · clears an ailment |
| Protein / Iron / Carbos | 8 each | +10 STRENGTH / DEFENCE / SPEED (+5 before v3.91) |
| Ultra Ball | 6 | catch ×200 |
| Hyper Potion | 4 | +120 HP |
| **Master Ball** | **1** | catches without fail |

**Stones in the wild (v3.84, v3.85).** An evolution stone drops only where the
games leave one — an item ball or a hidden item. Kanto to Sinnoh are read from
the maps of FireRed, Crystal, Emerald and Platinum; Unova onward from
Bulbapedia's item pages (Black 2/White 2, X/Y, Sun/Moon, Sword/Shield,
Scarlet/Violet; NOT VERIFIED), whose reading is checked against the four
decompiled games and agrees with them area for area. 128 areas in all: Mt.
Moon's Moon Stone, the Power Plant's Thunderstone, Unova's Route 6 (Moon and
Shiny), Glaseado Mountain's Ice Stone and so on. A win there finds one of the
area's stones **4 %** of the time (**one win in 25**), on either difficulty and
on top of the item draws above; anywhere else, never. In the Safari Zone and the
Great Marsh a **catch** is the win, so their Leaf Stones come with a catch. A
place with a stone but no area of its own lends it to the area beside it
(Floaroma Meadow to Route 205, the Veilstone warehouse to Route 215, Nimbasa
City to Route 5, Turffield to Route 4...). Only the Black Augurite is the
Mart's alone.

A new save starts with **5 Poké Balls and 3 Potions**. Stacks cap at 99.

The **BAG** menu row is the field bag, and it only offers the vitamins: the pet has
no persistent HP or ailment outside a fight, so a potion in the field would have
nothing to act on. Vitamins respect the same **IV-bound training ceiling**
(`trMaxFor`) as the punching bag and a gym reward — an item that could push past it
would make the IV roll decorative. **Since v3.91 a vitamin gives +10 and works
on a party creature too**: with anyone in the party, the bag opens the party
ring and asks who gets it — a slot, or the middle for the creature you are
raising — so a team for hard mode can be trained without swapping each one in.
A creature in Bill's PC is withdrawn to the party first.

**X items (v3.91)** are for battle: **X Attack, X Defense, X Sp. Atk, X Sp. Def,
X Speed** each raise that stat **two stages** (Gen 7 onward's rule) for as long
as the creature stays in, up to the usual +6, and cost the turn like every item.
They go past anything training can reach, which is the point: a well-stocked bag
can out-stat a leader. Sold at the Mart only, never dropped, and not usable in a
LAN battle (no items are).

A caught creature takes a party slot, then a place in **Bill's PC**, then asks —
the same path a farewell already uses.

**Bill's PC** (since v3.61) replaced the 18-slot box: it holds up to **6 of every
species** (6,150 creatures), on the board's own flash. A seventh of a species
needs a free party slot, or makes room: the party screen's **PC** button opens that
species' six, and the one you tap goes in favour of the newcomer. A trade that
would bring in a seventh with a full party is refused at **ACCEPT** ("NO ROOM").

- **Opening it:** the middle of the party ring. Tapping a party creature only
  opens its sheet; its **TO PC** button deposits it, into its own species
  (v3.96 -- before, a look at a creature and then the middle deposited it).
- **The grid** is the Pokédex's, region by region: **coloured** with a count (1–6)
  where the PC holds that species, **outlined** where only your party or the
  creature you are raising does, **grey** otherwise. Tap a species for its ring of
  six: a creature's sheet offers **TO PARTY** and **RELEASE**.
- **GO TO #** jumps to any number: the PC grid's footer, the Pokédex grid's
  header (under the region name, with the page). Every Pokédex screen has a
  **BACK** button at the bottom that goes up one level (v3.88).
  **MISSING ONLY** lists just the species you do not own.
- The first boot on v3.61 moved the old box in; more than six of one species stay
  put, reached from the grid's header (**+N MORE**). Backups carry the PC; one taken
  before v3.61 still restores, and its box moves into the PC again.

**The Pokédex grid** (v3.89): a species is drawn **in colour** once it has been
yours — raised, held right now (the PC, the party or the creature you are
raising), or a legendary or one-off you caught, even if you later traded it
away. Anything else is a silhouette. The **green dot** means **REGISTERED**:
you raised it, and it is fully logged. Releasing or trading away the last of an
ordinary species turns it back into a silhouette; it is easy to meet again.

**OWNED** (v3.63): a species you have right now — in the PC, the party, or as the
creature you are raising. The region chooser counts it beside REGISTERED. It is
**not** registered on capture: registration means "you raised this", so it
happens when you actually make it the one you raise.

**Losing.** When a gym or wild fight is lost, the screen goes dark: you have
**blacked out**, and Mom is waiting at home to tell you your team is all better.
A tap or a swipe takes you back to your creature. Nothing is taken from you — no
money and no training; it is a moment, not a penalty. A LAN battle never blacks
out: a friendly match is just a result.

**Running is a loss (v4.12).** RUN from a wild creature is the usual escape
roll. From anything else — a gym leader, the League, the Battle Zone, the
Battle Hall or a LAN rival — it first asks *"Leave? It counts as a loss"*. NO
goes back to the fight; YES ends it as a loss: a gym or League fight blacks out
(and ends a League run), the zone's run and the Hall's end as on any loss, and
in LAN your rival is told and wins by forfeit, with both head-to-head records
counting it. The QUIT button that appears after waiting a long time on a silent
rival is not a loss: they are the one who dropped.

### Gym battles and badges

**Choosing your team, and its order** (since v3.70). Tapping a leader opens the
team picker: your whole party of six -- the creature you are raising and the
five beside it -- two to a row, on one page. Tap a creature to
bring it; the number on its card is its place in the **battle order**, and **1
leads** -- so tap them in the order you want them to fight, and tap one again to
take it out (the rest move up). The picker remembers your last team and its
order for the next fight, by creature, so moving one to another party slot does
not lose its place. On hard, only the first ones up to the leader's team size
come. The same picker chooses your team for LAN battles.

**Your TMs are the ones you own** (see Evolution and moves), so the early game
runs on level-up moves — SCRATCH, PECK, POISON STING, BUBBLE, ABSORB, SPARK,
FURY ATTACK and the rest — plus whatever TMs you have bought or found. A
leader's own TM moves open at level 40.

The first five gym leaders sit at levels **14–43**, so you fight the early
ladder on what your species actually learns. A creature retires at 73 and caps at 100. See "Nine gym ladders" above
for which regions have ladders and how they're verified.

**Gym wins train too**, which is what makes the ladder worth replaying rather than
a checklist you tick once:

| | Training a win is worth |
|---|---|
| Easy | **3–5** points, **+1 per 3 leaders** deeper into the ladder |
| Hard | **6–10** points, same ladder bonus |
| Which stat | **random**, but only among stats **not already at their ceiling** |
| Who gets it | the **live pet**, and only if it was in the squad |

A random stat that landed on a maxed one would silently evaporate, so it never
picks one; and the IV-bound ceiling above still applies, so a win can never push a
stat past what its IV allows. Banked members are frozen at what they were banked
with, and battling already costs the live pet energy — that, not a cooldown, is
what rate-limits rematching. A fully trained creature is told so.

### LAN battles

Pair two boards over ESP-NOW from the PLAZA's **LAN BATTLE** button (the last
tile on the right; it was on the gym chooser until v4.01), then
**HOST BATTLE** on one board and **JOIN BATTLE** on the other. Bring whichever team you like: unlike the gym ladders there
is no level or team-size cap, since you already know what your opponent is
bringing. A running **head-to-head record** is kept against each rival —
keyed by their device, not their typed name, so renaming doesn't reset the
score — and shown on the pairing screen the next time you two fight.
Each player chooses their own replacement after a faint; the board with
nothing to choose waits. Since v4.02 both boards need v4.02 or later.

### The Battle Hall

Part of normal play (v4.07), from the PLAZA's **BATTLE HALL** button. Your
**live pet alone**, 1 on 1, against one creature of **each of the 18 types**,
a rung at a time.

- **Your counters come first, the types you beat come last** (v4.11): the 18
  types are ordered by how they meet your pet -- its best type against them,
  less theirs against it -- so a loss to an obvious counter comes early, while
  the foes are weakest, and the strong late foes are the types it beats. Types
  that meet it alike are shuffled for each run. The order is fixed for the
  species the run started with, so evolving mid-run changes nothing.
- **The foe** is a drawable, non-legendary species of the rung's type, drawn
  from the 6 of that type nearest **90%** of your pet's species' base-stat
  total (v4.11; 80% in v4.10, before the ordering made the Hall easier).
- **It starts below your pet and climbs, and never outlevels it** (v4.10): the
  first rung is 3 levels under, level with your pet only at the 18th; IVs rise
  from 4 to a moderate 16 (never perfect, so a perfect-IV pet has the edge),
  training from 0 to 90, and the smart AI fights from rung 11.
- **Measured** (`docs/zone-economy.md`, a fully trained pet of any final form,
  legendaries included): IV 20 clears 8-13% of runs, IV 31 14-23%, IV 10 4-6%,
  at levels 50 to 100; about half of all losses come in the first six rungs.
  The strongest species clear far more often.
- **Each fight costs 6 energy** (a clear is about 108: a full bar and a nap); with less, the Hall waits (a tired pet
  rests, and the run is still there). It uses your pet's **real PP**, as a gym
  fight does, so a nap between sittings refills it. No items.
- **Pay**: a little money a rung -- 2 x the foe's level x (4 + a point every
  three rungs): about $11,700 for a level-50 clear, about one first champion
  win (v4.09).
- **Saved between rungs**, for as long as you like. A loss, a reboot mid-fight,
  or **changing your live pet** ends the run; QUIT asks twice. A loss never
  blacks out.
- **Clear all 18 and the creature is marked HALL CHAMPION** on its card and
  sheet, and with a gold star on its battle plate. The mark is for good: it
  stays when it is banked, in Bill's PC, traded (both boards need v4.07) and in
  LAN fights, where the rival sees it. The Hall counts the runs you clear.

### The Battle Zone

The post-game, on the PLAZA tile, open once **every region's champion is
beaten** on either difficulty (v4.03). It pays **Battle Points (BP)**, its own
currency, capped at 9,999 and kept with the player. The landing page shows the
BP, the tournaments won and the gauntlet's best streak.

- **A run costs Pokedollars to enter** ($2,500 the tournament, $1,500 the
  gauntlet: less than one hard gym rematch pays) and **pays BP per win** (3 in
  both). Tuned in v4.09 with `tools/emu/zone_sim.cpp`; the measurements and the
  owner's targets are in `docs/zone-economy.md`.
- **Every zone screen has a BACK button** at the bottom (v4.09), as well as the
  swipe down.
- **A zone fight**: your team as it entered, at full HP every fight; **PP is
  the run's**: it starts full (PP Ups counted) and carries from fight to fight,
  and the saved PP of your creatures is never touched. **No bag.** **SET
  style** (no free switch when the foe's creature faints). The opponents pick
  their next creature by matchup. A SKETCH learned in the
  zone is not kept. Running forfeits; a loss ends the run and never blacks out.
- **The prize counter** trades BP for items (v4.09 prices): Master Ball 800,
  PP Up 45, **PP Max 120** (every PP Up a move slot still has room for, at
  once), **Bottle Cap 120** (one IV of your choice to 31; training is untouched,
  only its ceiling rises), Ether 4, Protein / Iron / Carbos 40, Linking Cord 40,
  each evolution stone 10, the Black Augurite 14. PP Max and the Bottle Cap are
  sold nowhere else (v4.08). A PP Max or a Bottle Cap is one 40-win gauntlet
  run or about four casual ones; the Master Ball about a week of steady play;
  what the Mart also sells is about $220 a BP.
- **TMs at the counter** (v4.08): the ten **signature-move TMs** you do not own,
  48 BP for a legendary's, 32 for a starter ultimate (v4.09), then **five ordinary TMs a day** you do not own that the Mart is
  not offering that day, at the Mart price / 250 (6-20 BP). A signature move is
  learnable only by its own species, and no opponent or wild creature ever knows
  one:

  | move | type | power / acc. | effect | who |
  |---|---|---|---|---|
  | ROAR OF TIME | Dragon special | 150 / 90 | recharge | Dialga |
  | ETERNABEAM | Dragon special | 160 / 90 | recharge | Eternatus |
  | SHADOW FORCE | Ghost physical | 120 / 100 | charges a turn, hidden | Giratina |
  | SEARING SHOT | Fire special | 100 / 100 | 30 % burn | Victini |
  | BLUE FLARE | Fire special | 130 / 85 | 20 % burn | Reshiram |
  | BOLT STRIKE | Electric physical | 130 / 85 | 20 % paralysis | Zekrom |
  | LAND'S WRATH | Ground physical | 90 / 100 | -- | Zygarde |
  | BLAST BURN | Fire special | 150 / 90 | recharge | every final Fire starter |
  | HYDRO CANNON | Water special | 150 / 90 | recharge | every final Water starter |
  | FRENZY PLANT | Grass special | 150 / 90 | recharge | every final Grass starter |
- **The zone's symbols** (v4.08) are on the player card's medal page: one for
  the first tournament won, a silver one for beating the gauntlet's first boss
  (a streak of 20) and a gold one for the second (40), v4.09.
- **AI switching** (v4.05): only opponents whose format turns it on (the
  gauntlet from its twelfth challenger, v4.09) ever switch, and only sanely: the
  creature out must be losing the type matchup, the one coming in must do at
  least 100 points better on the matchup scale and take no more than neutral
  damage from your creature's types, and a creature stays in for at least its
  first 3 turns. The switch is its turn: it does not attack too.
#### The tournament (v4.06)

Sixteen contestants, four rounds, single elimination: you and 15 opponents
drawn at random from every gym leader, Elite Four member and champion whose
whole team your installed sprite packs can draw (generated trainers fill the
bracket when fewer than 15 can). Enter with any team of one to six.

- **Seeding**: the opponents are seeded by their story strength (their
  roster's best level in the story), the strongest first, in the standard 16-draw: you meet the weakest first, and the
  strongest (seed 2, on the other half) only in the final.
- **Every opponent brings six at level 100** (v4.10, the post-game, not the
  story): their own roster, each at its final form (Brock's Geodude is a
  Golem; a roster with a line twice brings two), then the open slots filled
  with final forms of their specialty type -- the same team every time.
  **In your match they bring as many as you do**, so a team of three meets
  three. Your team fights at its own levels.
- **How hard a seat fights** is its IVs, training and AI, set by how far into
  its story it stood (its roster's best level, an early gym to a champion):
  IVs 4 to 24, training 0 to 80, the smart AI from the middle of the ladder.
  **They switch in the semi-final and the final** (the AI switching rule
  above). Measured: a typical endgame team (IV 20, training 75, TMs) wins the
  title 54-63%, a casual one 2-9%, a perfect team with legendaries ~100%.
- **The other matches are fought in the background** by the real battle
  engine, AI against AI, so the same pairing can go either way.
- **PP carries** through the run for you and for every opponent; HP is full
  every match. **BP**: 3 a win and **10 more for the title** (v4.09). Winning
  the final counts a tournament win on the landing page. A full, strong team
  of six wins almost every time (99% in `docs/zone-economy.md`); the tournament
  is the quick way to turn money into BP.
- **Saved between rounds**, one tournament at a time: CONTINUE plays your next
  match. A reboot or power cut mid-match is the loss; a team member no longer
  in the party (or as the live pet) ends the run. QUIT asks twice.

#### The gauntlet (v4.04)

Challengers one after another until you lose. **Rules** bind both sides:

| rule | values |
|---|---|
| TYPE | any, or one of the 18: every creature must have it |
| LEVEL | no cap, 30, 50 or 70: a creature **above it cannot enter** (no scaling down) |
| FORMS | all; BASIC (a base form that evolves); MIDDLE (an evolution that evolves again); FINAL (evolves no further, legendaries included); NO LEGENDS |
| TEAM | 1-6, both sides |

- **DAILY** rules come from the date, the same on every board that day (type
  any one day in four; team 3-6; a day whose rules leave too few species for
  a team drops its FORMS rule). **CUSTOM** rules are set on the rules page:
  each cell steps to its next value. Then the team picker: exactly the rule's
  team size, and a creature that breaks the rules cannot be picked. The level
  cap is there to make you build a team other than your best six.
- **Challengers** are trainers of the stock classes with a team drawn from
  every drawable, non-legendary species that fits the rules. **The first are
  easy** and they ramp up: the first fights 10 levels under the cap (or under
  your team's highest level with no cap) and each one after is a level closer;
  IVs start at 10 and rise one a round (to 31); training is 0 for the first
  three, then 4 a round (to 100); the smart AI from the sixth challenger, and
  switching from the twelfth (below). **Every 20th challenger is a BOSS**
  (v4.09): IV 31, full training, your team's level, the smart AI and switching,
  with a team drawn from the 100 strongest species the rules allow. **BP**: 3 a
  win, flat, +10 for a boss (v4.09).
- **PP is the run's barrier.** HP is full every fight but PP carries, so a
  strong team usually ends a run out of its best moves: PP Ups on those slots
  are what take it past the first boss (measured: +5-8 wins for a good team).
- **The day's 2x**: the first DAILY run that beats a challenger doubles its BP
  for the rest of that run, however many days it lasts; a run that loses its
  first battle leaves the 2x unclaimed. Custom rules pay 1x.
- **Saved between battles**, for as long as you like: CONTINUE meets the next
  challenger, with the PP the run has left. **Only one run at a time**: QUIT
  (two taps) or lose to start another. **A reboot or power cut mid-battle is
  the loss.** A run ends if one of its creatures is no longer in the party or
  the live pet, or no longer fits the rules (it evolved past its FORMS rule, or
  the live pet aged past the level cap).
- **Records**: the best streak (challengers beaten in one run) and the day's
  best daily streak.

### Trading

Tap the PLAZA's **LAN TRADE** button on both boards.
They find each other on their own (no host or join).

- **What can be traded:** any creature in your **party or Bill's PC**, never
  the one you are raising. One for one. Tap **YOU GIVE** to choose: your party
  is on the ring, and the middle of the ring opens **Bill's PC** (regions, the
  grid, GO TO #, the six of a species), browsed as everywhere else; the header
  of the PC's grid reaches what did not fit the PC. Tapping a creature opens its
  **card** — its moves and stats — with **TRADE** and **BACK** (v4.12): TRADE
  puts it under YOU GIVE, BACK goes back without offering it. The other player's
  offer appears under **YOU GET**.
- **Both players tap ACCEPT** on the same two creatures. Changing either offer
  takes both acceptances back, so nobody can be switched out at the last
  second. Tap ACCEPT again to take yours back.
- **Refused before anyone accepts:** a creature from a region whose sprite pack
  is not on your card ("needs its region pack"), one with no sprite art at all,
  and one that is already on your board.
- **Trade evolution:** a creature that evolves by trade arrives *marked* and
  evolves the next time you raise it (§ Evolution and moves).
- **Keep both boards on and close** while it says TRADING. It takes a second or
  two.

**If the connection drops in the middle** — out of range, a reboot, a flat
battery — nothing is lost and nothing is duplicated, and you cannot leave the
trade screen until it is settled:

1. Both boards keep trying for **5 minutes**. The screen says
   *Connection lost... reattempting* with the time left, and what **this**
   board holds: *Trade appears incomplete (you have X)* or *Trade appears
   complete without confirmation (you have Y)*. Bring the boards back together,
   or switch the other one back on, and it finishes by itself. A board that
   rebooted mid-trade opens straight onto this screen.
2. After 5 minutes you are asked to decide, by **looking at the other board's
   screen**: if it says *complete*, choose **KEEP** (take theirs); if it says
   *incomplete*, choose **REVERT** (keep yours). It warns you first, because
   it **cannot be undone** — the board takes your word for it.

### The three endings, retiring, and your party

Every life ends one of three ways. You choose the farewell and the release; the
runaway chooses itself (since v4.14), and you still witness all three:

- 💛 **Farewell** — offered once it's a **final form** that has lived **3 days**.
  A Pokémon whose next form comes only by trade (Kadabra, Haunter, Graveler,
  Machoke...) counts as final until it is traded or given a Linking Cord; one
  marked for its trade evolution waits for it (since v3.72 — before, a Kadabra
  was never offered a farewell at all).
  Triggering it **blesses your next egg**; you can postpone it ("stay together",
  re-offered a day later).
- 💔 **Run-away** — if you let **all four stats sit at 0 for a full hour**, it
  **leaves by itself** (since v4.14; it used to wait for a tap, so a forgotten
  creature never left). A single act of care before then cancels it. Nothing on
  screen stops it, and only an open battle, trade or LAN session delays it, to
  the minute it closes. If nobody saw it go — the board off or dimmed — the
  creature waits on the pet screen and its goodbye plays when you are next there;
  the egg comes after. It **curses the next egg** (forces Common).
- 👋 **Release** — long-press the creature on the main screen to let it go on
  your terms, no conditions.

**Your party is six in all** (since v4.15): the creature you are raising is
its first member, shown in a gold ring in the first slot of the party screen
(tap it for its card), and up to **five** more are banked beside it. Before
v4.15 the creature being raised did not count, so a full party was seven; a save
like that opens on a screen that asks you to send one of the six banked to
**Bill's PC** (tap it, then YES) before anything else, and nothing is lost.

**Farewell and release bank the creature** into your party (five banked slots) instead
of ending the relationship — species, nickname, shiny status, IVs, training,
moves, level and its whole care state, frozen until you raise it again.
**A runaway does not join** — that's what makes it the one ending with a real
cost — and **neither does an early retire**:

**RETIRE** on the menu ends a creature whenever you like — what it costs
depends on whether the farewell had already been earned:

| | |
|---|---|
| Retiring one that has **earned** its farewell | free — it is simply the farewell reached by another button. It **joins your party** and **blesses** the next egg |
| Retiring one that has **not** | it is **gone for good** — not banked, not in the box — the next egg is **neutral** instead of blessed, and evolves **1 day later** than it otherwise would |

That evolution delay does not compound: retiring early more than once in a row
still costs only one extra day. The confirm dialog states the cost before you
accept it.

- **Choosing who you raise.** Tap a party slot and press **RAISE THIS ONE**. It
  is a true *exchange* — the creature on the main screen takes the slot the
  newcomer vacates — so it needs no free slot and nothing is ever lost. Both
  keep their full care state, so swapping away and back returns the creature
  exactly as it was. The one asymmetric case is an **egg**: it has nothing to
  bank, so its slot simply empties.
- **RELEASE also works on a banked creature** — tap a party or box slot to open
  its sheet, where RELEASE removes it permanently. It asks first, every time,
  and the creature does not fall into the box — the one way to free a slot
  without something taking its place. A box slot opens the same sheet rather
  than jumping straight into the party; **TO PARTY** does that instead.
- With a full party you're taken straight to the party screen to pick who the
  newcomer replaces, or to let it go. Nothing is ever overwritten silently.

After any ending, a **new egg** appears.

### The Poké Mart

Two steps left of the pet on the tile axis, it turns real steps (the
board's onboard QMI8658 pedometer) into stock. **1 step = $1**, wallet capped at
**$999,999** — the real games' own money ceiling, not an invented number —
and a lifetime step count is tracked separately and never spent. **Trainer wins pay
too (v3.79)**: Gen 3's rule, 4 × the level of the trainer's last creature × 25
(× 50 for a champion), on hard; **easy pays half**, and **every win after the
first** over that leader on that difficulty pays half again. Brock: $1,400 hard,
$700 hard rematch, $700 easy, $350 easy rematch; Kanto's champion $13,000. Wild
wins, losses and LAN fights pay nothing. Prices are
the real Poké Mart's (stable since Gen 1); Master Ball is never sold, same as
every game:

| Item | Price |
|---|---|
| Poké Ball | $200 |
| Great Ball | $600 |
| Ultra Ball | $1,200 |
| Potion | $300 |
| Super Potion | $700 |
| Hyper Potion | $1,200 |
| Full Heal | $600 |
| Protein / Iron / Carbos | $9,800 each |
| Linking Cord | $9,800 |
| Fire / Water / Thunder / Leaf / Moon / Sun / Shiny / Dusk / Dawn / Ice Stone | $2,100 each |
| Black Augurite | $3,000 |
| X Attack / X Sp. Atk / X Speed | $1,000 each |
| X Defense / X Sp. Def | $2,000 each |
| PP Up | $10,000 (Scarlet/Violet's, the only game that sells it) |

The **Linking Cord** is the one item that is *not* a real Poké Mart price: it
comes from *Legends: Arceus*, and its price was set to match the vitamins —
about a day's walking per evolution. See [trade evolution](#evolution-and-moves).
The stones are the X/Y Stone Emporium's **$2,100**; the **Black Augurite**
(*Legends: Arceus*, sold nowhere there) is **$3,000** by the owner's call.

**Buying many at once (v4.20).** Tapping an item asks first, and the dialog
has **-** and **+** for how many: from 1 up to what the wallet pays for and
what the bag has room for (a stack holds 99). The cost shown is the total, and
YES buys them all in one go. An item with 99 in the bag cannot be bought (it
used to charge and add nothing). TMs are owned once and buy one at a time.
**Selling** has the same - and +, up to what the bag holds (and what the
wallet has room for below its cap), and pays the total.

**Selling (v3.90).** Tap **SELL** on the Mart's title pill: it lists what your
bag holds, with how many, and the Mart pays **half its price** for each — the
games' own rule, so buying to sell back always loses. A stone found in the wild
sells for $1,050, the Black Augurite $1,500, a Linking Cord $4,900. What the Mart
never sells it never buys (the Master Ball). A sale that would push the wallet
past $999,999 is refused rather than lose the money.

**TMs.** Below the items the Mart sells **five TMs a day**, a different five
each day (the same all day; with no clock set, always the same five). A TM you
own is never offered again, and one you buy leaves the day's list without
anything taking its place. A status TM costs **$2,000**; an attack **40 × its
power**, between **$1,500** and **$5,000**. A won wild battle also drops a TM
you do not own **5%** of the time on easy and **8%** on hard.

### Battle stats & IVs

Every pet rolls four **IVs** (individual values, 0–31) at hatch — ATK / DEF / SPD /
VIT — that never change and make each one genuinely unique:

```
stat = base + level + (IV × level)/100 + (training × level)/100
```

**Training counts in proportion to level** (since v3.58), the same way IVs do:
full training is **+100** at level 100, **+73** at 73 and **+14** at 14. The
training screen and the minigames still show training on its **0–100** scale;
the stat card shows the numbers the creature actually fights with. Vitality's
flat **+10** is not training and does not scale.

**Leaders:** on **easy** they fight with no training (the games' story leaders
have none) and IVs of 16; on **hard** with perfect IVs (31) and a training set
**for each leader** (v3.96, `HARD_TRAINING` in trainers.h), tuned with each
battle fought on its own: a team chosen for that leader's matchups, with perfect
IVs, full training and its TMs, wins 90–100% against every one, while six random
final forms at IV 16 and training 50 with only level-up moves aim at about 30% for
a gym leader and about 10% for an Elite Four member or a champion. Most early gym
leaders cannot be held that low by training alone: their two or three unevolved
creatures lose to final forms even fully trained (Brock 85%, Falkner 99%), so
those leaders fight at full training, 100. The champions and most Elite Four
members land on target; in one run the casual six win no Leagues at all. Hoenn's
last three (Glacia 60, Drake 50, Wallace 50) are set for the League RUN instead
(v3.97): at their single-battle values the optimal six won only 48% of runs, now
96%. Wild creatures have no training.

The `(IV × level)/100` term is the **real formula from Gen III onward** — a perfect
IV is worth +31 at level 100. But IVs do a second job here that they don't do in
the games: **they cap training.**

| | Effect |
|---|---|
| Innate bonus | up to **+22** at level 73 (end of a normal life) |
| Training ceiling | `70 + (30 × IV)/31` → **77** at IV 8, **100** at IV 31 |
| Total spread | ~**40 points**, about **15 %** between a great and a poor individual |

- **Rolls are 8–31, never 0.** In the real games a 0 IV is survivable because you can
  breed hundreds of eggs; here a pet lives 3 days, so a dud would just be a punishment.
- **Streak + bond bias the roll upward** (up to +7) — using the *previous* pet's care
  score. Raising one well genuinely improves the next.
- **Legendaries hatch with 3 of 4 IVs perfect**, exactly as they're guaranteed 3
  perfect IVs in the games.
- **Shinies floor every IV at 20** — a nod to Gen 2, where shininess *was* a DV
  pattern and a shiny was never mediocre.
- IVs are shown on the Battle page of the stat card; a perfect 31 is highlighted.

Training: **STRENGTH** ← the bag, **SPEED** ← the reaction test, **DEFENSE** ← the
ball game (and still 1 h of wellbeing passively), and two stats at half rate each
from Rock Smash (STR + SPD), Block! (DEF + SPD), Tilt Maze (SPD + DEF) and Boulder
Push (STR + DEF). A session pays at most 18 points however it is split. **VIT**
can't be trained. All of them live in the training menu (§ Actions).

**Special attack and defence** come off the species' own `bSpA`/`bSpD` base stats
(Alakazam is 50 Attack but 135 Special Attack), reusing the physical IV and
training rather than rolling their own — special attack runs off the ATK IV and
training, special defence off the DEF IV and training. So the physical/special
split lives on the species, not the individual — no extra IVs to roll.

### Bonds, streaks, medals, Pokédex

- **Streak** (player-wide, survives across pets): first care each real day; milestones
  at **3 / 7 / 30 / 100** days; skipping a day breaks it.
- **Bond** (per pet, resets on hatch): grows with affection (**cap +20/day**), cools on
  neglect. Both streak & bond improve egg/shiny odds — **and the IVs of your next pet**.
- **8 medals** (Lv10/25/50, favorite berry found, 7-day streak, max bond, final form,
  "fit" = fitness 80+ & no slip-ups), per-pet + a global counter.
- **Pokédex:** raising a species registers it. **809 can be obtained today**
  (Kanto to Alola) **+ shinies**; Galar and Paldea join when their sprite packs
  exist, which is why the counter reads out of 1025.
  Browsed **one region at a time** from a region chooser — drag along the rim to
  page within a region (swipe up jumps to the next one, down goes back), so
  nothing is more than ten pages from the front.
- **Name:** tap the header to open the touch keyboard; the nickname replaces the
  species name there and on the stat card.
- **Your avatar:** tap it on the trainer card to choose a look. There are **19**:
  RED, BLUE, and every Gen 1 trainer class with a sprite of its own (BEAUTY, BIKER,
  CHANNELER, ACE M/F, FISHER, GAMBLER, GENTLEMAN, GIRL, HIKER, ROCKER, ROCKET,
  SAILOR, SCIENTIST, SUPER NERD, SWIMMER, YOUNGSTER), three pages of nine.
- **Languages:** the UI ships in 6 — English (default), Spanish, French, German,
  Italian, Portuguese — switchable from Settings. Move names and battle
  narration follow whichever is chosen.
- **Region:** the pill under a waiting egg picks which generation it comes from —
  **Kanto / Johto / Hoenn / Sinnoh / Unova / Kalos / Alola / Galar / Paldea / All**. A first egg gives that
  region's starter. 37 species have no sprite art anywhere yet (13 in Unova,
  4 in Alola, 3 in Galar, 17 in Paldea); they keep their dex numbers but never hatch, since the egg would
  give a creature that could only ever draw as a number.
  A region whose **sprite pack is not on the card** shows as locked and is kept
  out of the egg pool, so a partial sprite install is a supported state. A pack
  sent from the web installer is picked up **as it lands** — the region unlocks
  without a reboot.

### Choosing your egg's region

The species is decided when the egg **appears**, not when it cracks, so changing
region moves the egg you are holding. Two rules stop that being a re-roll button:

| | Rule |
|---|---|
| Rarity | the tier the egg was granted is **kept** — only which species of that tier changes, so flipping can never fish for a legendary |
| Memory | each region's answer is **remembered** for the current egg, so switching back shows the same creature |

The region is first chosen at the **very start of a new game**, on the screen
before the starter (see "Starting out" in Screens above) — so the creature you
begin with and the eggs that follow come from the same place. Everything here
is about changing it afterwards.

A region is decided by the **base** species, and evolutions follow wherever they
lead — a Kanto run still reaches Crobat and Blissey.

## Hardware

- Board: [ESP32-S3-Touch-AMOLED-1.75](https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.75)
  — get the **Standard** (no case) or **-G** (GPS, also fits) version; **not the "-B"**
  (ships with a protective case that won't fit). The separate "1.75**C**" is a different board.
- Round 466×466 AMOLED, **CO5300** driver (QSPI, 80 MHz)
- Capacitive touch **CST9217** (I2C, address 0x5A)
- **AXP2101** (power management + battery + PWR button), **PCF85063** (RTC),
  microSD slot, **ES8311** audio codec (→ amplifier → external speaker on the
  MX1.25 connector)
- Pins taken from the [official Waveshare repo](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75) (see `pin_config.h`)

## Libraries (Arduino IDE / arduino-cli)

| Library | Author | Use |
|---|---|---|
| GFX Library for Arduino (`Arduino_GFX`) | moononournation | CO5300 over QSPI + framebuffer in PSRAM |
| SensorLib **0.4.1** (not 0.5.0, which boot-loops the board; see `sensorlib_guard.h`) | Lewis He | CST9217 touch + PCF85063 RTC + QMI8658 accelerometer |
| XPowersLib | Lewis He | AXP2101 PMU (battery, brightness, PWR button) |
| ESP_I2S (bundled in the ESP32 core) | Espressif | I2S to the ES8311 codec |

## IDE setup / build

- Board: **ESP32S3 Dev Module** · Flash **16MB** · PSRAM **OPI PSRAM**
  (required: the 466×466×16-bit framebuffer ≈ 434 KB lives in PSRAM) ·
  Partition Scheme with FAT (e.g. `16M Flash (3MB APP/9MB FATFS)`) ·
  USB CDC On Boot **Enabled**

```bash
FQBN="esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB"
arduino-cli compile --fqbn "$FQBN" .
arduino-cli upload -p /dev/cu.usbmodemXXXX --fqbn "$FQBN" .

# or just, which finds the port itself and can open the console:
bash tools/flash.sh --monitor
```

### Run it on your computer

`tools/emu/` compiles the **real firmware** — `TamaPoke.ino`, `pet.cpp`,
`i18n.cpp`, `party.cpp`, unmodified — into a clickable desktop app, stubbing only
the hardware. Click to touch, drag to swipe, type serial commands in the
terminal, and `--fast 60` runs a whole 3-day life in about an hour.

```bash
brew install sdl2          # Debian: apt install libsdl2-dev
bash tools/emu/build.sh
tools/emu/tamapoke-emu --scale 2 --fast 60
```

There's a headless `--shot` mode for screenshots too. See
[`tools/emu/README.md`](tools/emu/README.md). It won't tell you anything about
timing, DMA tearing, PSRAM or audio — those still need the board.

### Easiest install: the web installer

`web/index.html` flashes the firmware (ESP Web Tools) and pushes the sprites to
the SD over Web Serial, no Arduino needed. Serve it over HTTPS or `localhost`
(secure context) and open it in **Chrome/Edge**. See [`web/README.md`](web/README.md).

### Updating from an older version

Your creature, party, box, bag, badges and Pokédex carry over: the installer
never writes the part of the flash that holds the save. Still, **download a
backup first** (the installer's *Backup, then install* does it for you), and
**leave "Erase device" unchecked** — that box is the one thing that wipes a save.

- **A black screen right after installing is usually not a crash.** The board
  can be left in its download mode. Hold **PWR for about 10 seconds** to switch
  it fully off, then press it again.
- **Coming from v3.28 or earlier:** every creature is given its own ID on the
  first boot (needed for trading). **Going back below v3.31 afterwards empties
  the party and the box**, because older versions cannot read the longer
  records — keep the backup you took if you might downgrade.
- **Coming to v3.34:** hunger, energy, joy and hygiene now fall much more
  slowly while awake. An existing pet starts with a fresh 8-hour care window
  when it first boots on v3.34; after that only a **full** top-up (all four
  needs at 90+) restarts it. Petting wears off until you play a joy/bond game. A pet that was already asleep stays asleep until you wake it.
  The LAN BATTLE button is now just **LAN**, with HOST BATTLE, JOIN BATTLE and
  TRADE inside.
- **Building it yourself:** SensorLib must be **0.4.1**. 0.5.0 compiles and then
  boot-loops the board; the build now refuses it.

### Generate and load the sprites yourself

All sprites come from **[PMD SpriteCollab](https://github.com/PMDCollab/SpriteCollab)**
(CC BY-NC). You can regenerate the whole set and load it onto your board with the
pipeline below — the firmware accepts files over USB (PUT protocol with per-block
ACK), so you don't have to remove the card (it formats the SD to FAT if needed).

```bash
python3 tools/unpack_bundle.py  # FASTEST: restore tools/sdcard/mons/ from the committed web/sprites-*.pak (no network)
python3 tools/pack_pmd.py       # or fetch from source: PMD sprites, normal + shiny, every region in dex_data.REGIONS
python3 tools/make_thumbs.py    # Pokédex thumbnails (from the PMD sprites) -> thumbs.bin
python3 tools/send_sd.py        # send tools/sdcard/mons/* to the board's SD over USB
```

`unpack_bundle.py` is the one you want unless you are adding a region: the `.pak`
bundles are committed, so it needs no network and gives you the exact bytes that
ship. `pack_pmd.py` re-fetches ~40 MB per region from SpriteCollab.

To make the **one-click web-installer bundle** instead of sending over USB:

```bash
python3 tools/pack_bundle.py    # bundle tools/sdcard/mons/* into web/sprites.pak
```

Then load it from the web installer's **"Load sprites"** button (or `send_sd.py`
above). `pack_pmd.py` also takes individual dex numbers, e.g. `pack_pmd.py 7 25`.
(~40 MB total, all PMD. Versioned under `tools/sdcard/`.)

## Sprites: PMD SpriteCollab everywhere

- **PMD SpriteCollab** (everything — main screen, stat card, minigame **and the
  Pokédex grid + detail view**): behaviour sprites — `tools/pack_pmd.py` packs
  actions (Idle, Walk L/R, Sleep, Eat, Hurt, Attack, Pose, Nod, DeepBreath) into
  the multi-action **TPK2** format (`/mons/pNNN.bin`). The engine in `TamaPoke.ino`
  makes the creature wander, gesture, curl up to sleep, chew and wince. Anchored by
  the feet (lowest content row), not the canvas. The Pokédex thumbnails
  (`thumbs.bin`, TPTH) are derived from these by `tools/make_thumbs.py`.
- **In-house workshop** (`tools/sprites.py`): 9 primitive-drawn sprites as a
  no-SD fallback + the UI icons. Generates `species.h`. Preview in
  `tools/sheet.png`, emit with `python3 tools/sprites.py emit`.

`sdmon.h/.cpp` loads the PMD sprites into PSRAM (`PmdMon` for TPK2) plus the
thumbnails (`SdThumbs`). `SdMon` (TPK1) remains as a dormant legacy fallback only.

## Pokédex and species data

`tools/dex_data.py` is the **single source**: name, slug, type (accent colour +
background biome), evolution line with gen-1 levels, rarities and starters.
`tools/dex_stats.py` has the base stats and `tools/dex_types.py` the typings and
type chart (both from PokéAPI). Note these are **current** values, not Gen 1 ones —
Pidgeot has 101 Speed here, not the 91 it had in Red/Blue. `gen_dex.py` emits
`dex.h` (the `DEX_TBL[152]` table). The pet's identity is its Pokédex number
(persisted in NVS). See [Evolution](#evolution) in Game manual for the rules.

## Types

Every species carries its real **typing** (one or two of the 18 types) and the game
ships the full **18×18 effectiveness chart** — `dex.h` holds both, generated from
`tools/dex_types.py`.

The chart is the **current (Gen 6+) one, not Gen 1's**, which is a deliberate call:

- Gen 1's chart shipped real bugs — Ghost moves did literally nothing to Psychic —
  and Psychic was resisted only by Psychic, so it ran away with every fight.
- The base stats here were **already** pulled from PokéAPI at current values, so
  modern stats with an ancient chart was the inconsistent pairing.
- **Fairy earns its keep:** Dragonite has the highest Attack in the dex, and before
  Gen 6 Dragon was resisted only by Steel. Dragon → Fairy is **0×**, so Clefable
  hard-walls the strongest thing you can hatch.

Seven of the original 151 differ from their Gen 1 typing: Magnemite and Magneton gained Steel
(Gen 2), and Clefairy, Clefable, Jigglypuff, Wigglytuff and Mr. Mime gained Fairy
(Gen 6) — the first two losing Normal entirely.

Typing is shown on the Battle page of the stat card.

## Backgrounds: biome + real time

The idle screen paints the sky from the **RTC's real time** (dawn / day / dusk /
night with moon and stars) and the ground from the **type's biome** (meadow,
beach, forest, volcano, mountain, snow). Sleeping forces night.

## Layout

- `TamaPoke.ino` — init, game loop, render of every screen, gestures, serial console, audio
- `pet.h` / `pet.cpp` — pet state and logic (stats, evolution, life cycle, streak/bond/medals, NVS)
- `party.h` / `party.cpp` — the 6 retired pets kept from farewells and releases
- `sdmon.h` / `sdmon.cpp` — TPK1 (animated) and TPK2 (PMD) sprites + thumbnails, and file reception over USB (PUT/LS)
- `rtcbat.h` / `rtcbat.cpp` — PCF85063 RTC + AXP2101 PMU (battery, brightness, PWR button)
- `audio.h` / `audio.cpp` — ES8311 + I2S + the audio task; `gbsynth.cpp` the Game Boy style synth (two pulses, wave, noise); `musicplay.cpp` the music sequencer; `music.h` the themes (`tools/gen_music.py`)
- `battle.h` / `battle.cpp` — the battle engine: damage, crits, stages, ailments, turn order, the AI
- `link.h` / `link.cpp` — the LAN battle protocol, radio-free so it can be tested
- `linknow.h` / `linknow.cpp` — its ESP-NOW transport, shared with trading
- `trade.h` / `trade.cpp` — the trading protocol (the design is the header comment)
- `save.h` / `save.cpp` — `EXPORT` / `IMPORT`, the key-driven save backup
- `wild.h` / `wild.cpp`, `inventory.h` / `inventory.cpp`, `items.h` — wild encounters, capture, the bag, Mart prices
- `pedometer.h` / `pedometer.cpp` — software step detector (and the tilt reading Tilt Maze uses)
- `sensorlib_guard.h` — refuses to build against SensorLib 0.5.0, which boot-loops the board
- `i18n.h` / `i18n.cpp` — the 6-language string tables
- `move_names.h` — GENERATED (`gen_moves.py`): move display names in all 6 languages
- `dex.h` — GENERATED (`gen_dex.py`): the species table, `DEX_COUNT` 1025
- `species.h` — GENERATED (`sprites.py`): fallback sprites, UI icons, colours
- `pin_config.h` — the board's official pins
- `tools/` — pipeline: `dex_data.py` (data), `dex_stats.py`, `dex_types.py`, `gen_dex.py`,
  `dex_move_names.py` / `gen_moves.py` (localized moves),
  `sprites.py` (workshop), `pack_pmd.py` / `make_thumbs.py`
  (packers), `pack_bundle.py` (web bundle), `send_sd.py` (SD upload), `touch_log.py`
- `tools/emu/` — desktop emulator (real firmware + stubbed hardware, SDL)
- `tools/sdcard/mons/` — the generated .bin files (animated, shiny, PMD, thumbnails)
- `web/` — the browser installer (ESP Web Tools + Web Serial sprite loader)

## Serial console (115200, debug)

`STATS` (full state) · `SPEC <dex>` (change species) · `LVL <n>` ·
`IV <atk> <def> <spd> <vit>` (force individual values) · `HATCH` ·
`EGG <dex> [shiny]` (hatch a chosen species — the only way to test the
legendary/shiny IV guarantees, which apply at hatch) ·
`SHINY` · `NICK <x>` · `BYE` / `RUN` (farewell / runaway) · `ABANDON` (force the
runaway-ready state; it leaves by itself within the minute) · `WIPE` (factory reset → new game) · `BEEP` (audio test) ·
`REG` (Pokédex) · `EGGS` (simulate 20 eggs) · `GAL` (gallery) · `CAREDAY` ·
`PARTY` / `PARTY <dex>` / `PARTY CLEAR` (inspect and fill the party) ·
`FOCUS <slot>` (swap the creature you are raising with a party slot) ·
`BAG` (list it) · `GIVE <key> [n]` (stock it) · `WILD` / `WILD HARD` (force an
encounter, naming the area and flagging a legendary) · `AREA` / `AREA <n>` (list the Explore region's
areas with their gates, bands and today's weather / pick one) ·
`TIME <epoch>` / `RTCSET <epoch>` · `HEALTH` (uptime + heap for the soak test) ·
`LS` / `PUT` (SD files).

To test fast: lower `PET_TICK_MS`, `MINUTES_PER_LEVEL` and `FAREWELL_AGE_MIN` in `pet.h`.

## Credits

This is a fork of [**DylanPDao/TamaPoke**](https://github.com/DylanPDao/TamaPoke)
by **Dylan Dao**, which is itself a fork of the original
[**socquique/TamaPoke**](https://github.com/socquique/TamaPoke) by
**Quique Tortosa** — the firmware, sprite pipeline, six-language UI and web
installer all started there.

All sprites: [PMD SpriteCollab](https://github.com/PMDCollab/SpriteCollab)
(community, CC BY-NC). Base stats: [PokéAPI](https://pokeapi.co). Pokémon is a ™ of
Nintendo / Game Freak / The Pokémon Company. Non-commercial, personal-use project.
Full list in [`CREDITS.md`](CREDITS.md).

## License

- **Source code** (firmware + tooling): **[MIT](LICENSE)**.
- **Sprites & names**: © Nintendo / Game Freak / The Pokémon Company; pixel art
  from [PMD SpriteCollab](https://github.com/PMDCollab/SpriteCollab) (CC BY-NC 4.0).
  **Non-commercial use only.**
- **3D-printed case**: remix of *"Pokeball"* by **yoyothechicken**
  ([MakerWorld #839922](https://makerworld.com/es/models/839922-pokeball)),
  licensed **CC BY-NC-SA**, and shared here under the same terms.

This is an unofficial fan project, not affiliated with or endorsed by Nintendo.
