#!/usr/bin/env python3
"""Build wild_areas.h -- Explore's per-area encounter tables -- from the games.

    python3 tools/gen_wild.py            # fetch (cached) + emit wild_areas.h
    python3 tools/gen_wild.py --refresh  # re-download the sources first

Two inputs, kept apart on purpose:

- tools/wild_areas.py, HAND-WRITTEN: which maps make an area, its name, its
  badge gate, where each legendary lives.
- the pret disassemblies, FETCHED: every species, encounter rate, level and
  time of day, and every legendary's level. Nothing a game decides is typed
  by hand, so nothing can be misremembered.

The raw sources are cached in tools/wild_cache/ (gitignored). Output is
deterministic: two runs over the same sources give the same bytes, which is
what lets verify_wild.py compare the committed header against a fresh build.

How an area's weights are made (docs/explore-plan.md § 12), once for EACH time
band (morning, day, night -- Crystal's own bands; a game with no times of day
gives three identical answers):
  1. per version, per encounter method: average the method's species
     distribution over the area's maps that have that method in this band,
     using each slot's in-game rate;
  2. mix the methods by METHOD_WEIGHT, renormalised over the methods present;
  3. average the versions, so an exclusive comes in at half weight;
  4. scale to WILD_WEIGHT_TOTAL, never rounding a present species to zero.
A species whose weight is the same in several bands is emitted ONCE with those
bands' bits, so a game without times of day costs no more than before.

Levels are NOT taken from the source. Each area's BAND comes from the gym
ladder in trainers.h (§ 6.1): gate 0 is 1 .. first cap - 2, gate g is the
next battle's cap - 10 .. cap - 2, the champion's areas cap - 5 .. cap + 5,
caps being running maxima so a band never goes down. What the source does
decide is each species' FLOOR: the lowest level an evolved form may appear
at, the lower of our own evolution level and the lowest level the game itself
has it wild (§ 6.3).

Every species STAYS in the area the game puts it in (owner's call). An evolved
form whose floor is above its area's band -- FireRed's best rod puts a level
15+ Gyarados on Route 22, before Brock's cap of 14 -- simply appears at its
floor, above the band. That is the same edge the gym ladder already handles
for an over-raised pet: the ladder caps every creature's level in the fight,
so a strong early catch is handicapped there anyway.
"""
import json
import os
import re
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
# wild_areas.py is edited by hand and read back at once; a same-size edit
# inside one second would otherwise load a stale .pyc (it did, in testing).
sys.dont_write_bytecode = True
from dex_data import DEX, REGIONS as DEX_REGIONS, EEVEE_BRANCHES   # noqa: E402
from dex_trade import TRADE_EVOS                                   # noqa: E402
from dex_rates import EVO_STONES                                   # noqa: E402
import wild_areas as WA                                            # noqa: E402

CACHE = os.path.join(HERE, 'wild_cache')
OUT = os.path.join(ROOT, 'wild_areas.h')
WEIGHT_TOTAL = 10000

MORN, DAY, NITE = 1, 2, 4
ANY = MORN | DAY | NITE
# Galar's weathers, in WILD_WX_* bit order -- APPEND-ONLY like any table the
# firmware indexes. A slot's weather mask has bit i for WEATHERS[i] and
# WX_AVG for the all-weather average (the fallback with no clock set); an
# area without weather marks every slot WX_ANY.
WEATHERS = ('weather-normal', 'weather-overcast', 'weather-raining',
            'weather-thunderstorm', 'weather-snowing', 'weather-snowstorm',
            'weather-intense-sun', 'weather-sandstorm', 'weather-fog')
WX_AVG = 1 << len(WEATHERS)
WX_ANY = (WX_AVG << 1) - 1
BANDS = (MORN, DAY, NITE)

FRLG = 'https://raw.githubusercontent.com/pret/pokefirered/master/'
CRYSTAL = 'https://raw.githubusercontent.com/pret/pokecrystal/master/'
EMERALD = 'https://raw.githubusercontent.com/pret/pokeemerald/master/'
# The Gen 3 decomps share one JSON shape and one script language.
GEN3 = {'frlg': FRLG, 'emerald': EMERALD}
# Pinned (2026-12-27): on 2026-11-04 pokeplatinum moved its map scripts
# (1f3d93a) and then its encounter tables (2f43c3b) into a per-map build, so
# the res/field/ files read here are gone from master. This is 1f3d93a's
# parent, the last commit with every file this generator reads.
PLATINUM = ('https://raw.githubusercontent.com/pret/pokeplatinum/'
            '91260044f5597ecb422365a7f9b77bf6e03f7a38/')
# PokeAPI's data dump: the source for regions no disassembly covers (Unova
# onward). Fetched from GitHub, not pokeapi.co, which some networks block.
POKEAPI = 'https://raw.githubusercontent.com/PokeAPI/pokeapi/master/data/v2/csv/'
# Paldea (no decomp, nothing in PokeAPI): PKHeX's game-derived legality data
# for WHERE and at what level, and the game's own spawn table (pokedata_array,
# published as JSON by an open-source randomizer) for HOW OFTEN. Both pinned
# to a commit: these files change with the projects, and a silent upstream
# change must not reshuffle Paldea.
PKHEX = ('https://raw.githubusercontent.com/kwsch/PKHeX/'
         '0a7854f64e118ad228513f3cf4b84c308dac2fdc/PKHeX.Core/')
SV_SPAWNS = ('https://raw.githubusercontent.com/XLuma/SV-Randomizer/'
             '3c28a5c9485b37cf858d5c1254dfe8867790a11b/Randomizer/WildEncounters/')

SLUG = {slug: n for n, slug, *_ in DEX}


# source -> every map that source has wild encounters on, filled in by the
# loaders for verify_wild.py's "nothing silently dropped" check.
SOURCE_MAPS = {}

# trainers.h's ladders, in REGIONS order.
LADDER_ARRAYS = ['TRAINERS_KANTO', 'TRAINERS_JOHTO', 'TRAINERS_HOENN',
                 'TRAINERS_SINNOH', 'TRAINERS_UNOVA', 'TRAINERS_KALOS',
                 'TRAINERS_ALOLA', 'TRAINERS_GALAR', 'TRAINERS_PALDEA']


def ladder_caps():
    """region -> running-max team level of ladder slots 0..12."""
    text = open(os.path.join(ROOT, 'trainers.h')).read()
    caps = {}
    for r, arr in enumerate(LADDER_ARRAYS):
        block = text.split(arr + '[TRAINER_COUNT] = {')[1].split('};')[0]
        run, out = 0, []
        for line in block.splitlines():
            lv = [int(x) for x in re.findall(r'\{\d+,\s*(\d+)\}', line)]
            if lv:
                run = max(run, max(lv))
                out.append(run)
        if len(out) != 13:
            sys.exit('gen_wild: %s has %d trainers, expected 13' % (arr, len(out)))
        caps[r] = out
    return caps


def band(caps, gate):
    """(lo, hi) for an area of this gate, from one region's ladder caps."""
    if gate == WA.GATE_CHAMPION:
        return caps[12] - 5, min(100, caps[12] + 5)
    if gate == 0:
        return 1, caps[0] - 2
    return caps[gate] - 10, caps[gate] - 2


def dex_of(const):
    """SPECIES_MR_MIME / MR__MIME -> 122. An unknown species is a hard error."""
    s = re.sub(r'[^a-z0-9]', '', const.replace('SPECIES_', '').lower())
    if s not in SLUG:
        sys.exit('gen_wild: unknown species %s' % const)
    return SLUG[s]


def fetch_bytes(url, name, refresh=False):
    os.makedirs(CACHE, exist_ok=True)
    path = os.path.join(CACHE, name)
    if refresh or not os.path.exists(path):
        # curl, not urllib: urllib has no cert store in some environments
        # this project runs in. -f makes a 404 fail instead of caching a page.
        data = subprocess.run(['curl', '-sSfL', url], check=True,
                              capture_output=True).stdout
        with open(path, 'wb') as f:
            f.write(data)
    with open(path, 'rb') as f:
        return f.read()


def fetch(url, name, refresh=False):
    return fetch_bytes(url, name, refresh).decode('utf-8')


# ---------------------------------------------------------------------------
# Sources. Each loader returns
#   {version: {map: {method: [(dex, level, rate, when), ...]}}}
# with `rate` the slot's in-game percentage within its method and `when` the
# time bands it applies to.

def load_gen3(src, refresh=False):
    """FireRed/LeafGreen or Emerald: src/data/wild_encounters.json. FRLG keeps
    one table per version (the label ends in FireRed or LeafGreen); Emerald is
    one game. A map listed twice (Emerald's Altering Cave: nine sets, the
    first being what the game uses until a Mystery Event changes it) keeps
    its FIRST table, which is what the engine reads by default."""
    d = json.loads(fetch(GEN3[src] + 'src/data/wild_encounters.json',
                         '%s_wild_encounters.json' % src, refresh))
    group = d['wild_encounter_groups'][0]
    rates = {f['type']: f['encounter_rates'] for f in group['fields']}
    fish = next(f for f in group['fields'] if f['type'] == 'fishing_mons')
    # Only the best rod counts (plan § 4); its slots are read from the
    # file's own groups where it has them (Emerald), FRLG's being 5-9 too.
    super_rod = set(fish.get('groups', {}).get('super_rod', range(5, 10)))
    keys = {'land_mons': 'land', 'water_mons': 'water',
            'fishing_mons': 'fishing', 'rock_smash_mons': 'rock_smash'}
    out = {'FireRed': {}, 'LeafGreen': {}} if src == 'frlg' else {'Emerald': {}}
    for e in group['encounters']:
        ver = next((v for v in out if e['base_label'].endswith(v)), None)
        if src == 'emerald':
            ver = 'Emerald'
        if ver is None:
            sys.exit('gen_wild: encounter %s belongs to no version' % e['base_label'])
        mp = e['map'].replace('MAP_', '')
        if mp in out[ver]:
            continue
        m = out[ver][mp] = {}
        for key, method in keys.items():
            if key not in e:
                continue
            slots = list(enumerate(e[key]['mons']))
            if method == 'fishing':
                slots = [(i, s) for i, s in slots if i in super_rod]
            m[method] = [(dex_of(s['species']), s['min_level'], rates[key][i], ANY)
                         for i, s in slots]
    SOURCE_MAPS[src] = set().union(*(set(v) for v in out.values()))
    return out


# Platinum's slot rates, from src/overlay006/wild_encounters.c: the grass roll
# (GetLandEncounterSlot's 20/20/10/10/10/10/5/5/4/4/1/1), the surf roll and the
# SUPER rod's roll (GetRodEncounterSlot: 40/40/15/4/1).
PLAT_LAND_RATES = [20, 20, 10, 10, 10, 10, 5, 5, 4, 4, 1, 1]
PLAT_SURF_RATES = [60, 30, 5, 4, 1]
PLAT_SUPER_ROD_RATES = [40, 40, 15, 4, 1]


def load_platinum(refresh=False):
    """Platinum: one JSON per encounter table under res/field/encounters/,
    named in encounters.order. Grass slots 2 and 3 hold the MORNING species;
    WildEncounters_ReplaceTimedEncounters swaps in the `day` pair by day and
    at twilight, the `night` pair at night -- our three bands exactly. Every
    other replacement is a special method the plan leaves out (§ 4): swarms
    (slots 0-1), the Trophy Garden's and the Great Marsh's daily slots, the
    GBA-cartridge dual slots (8-9) and the Poke Radar (4, 5, 10, 11) -- the
    base table under them is what a player meets without any of those.
    A map is the table's file name: ROUTE_201, IRON_ISLAND_B3F."""
    base = PLATINUM + 'res/field/encounters/'
    order = [ln.strip() for ln in
             fetch(base + 'encounters.order', 'platinum_encounters.order', refresh).splitlines()
             if ln.strip()]
    out = {}
    for name in order:
        d = json.loads(fetch(base + name + '.json', 'platinum_%s.json' % name, refresh))
        mp = name.replace('encounters_', '').upper()
        m = {}
        if d['land_rate']:
            land = d['land_encounters']
            if len(land) != len(PLAT_LAND_RATES):
                sys.exit('gen_wild: %s has %d grass slots' % (name, len(land)))
            slots = []
            for i, e in enumerate(land):
                if i in (2, 3):
                    k = i - 2
                    for when, sp in ((MORN, e['species']), (DAY, d['day'][k]),
                                     (NITE, d['night'][k])):
                        slots.append((dex_of(sp), e['level'], PLAT_LAND_RATES[i], when))
                else:
                    slots.append((dex_of(e['species']), e['level'], PLAT_LAND_RATES[i], ANY))
            m['land'] = slots
        for key, rate_key, method, rates in (
                ('surf_encounters', 'surf_rate', 'water', PLAT_SURF_RATES),
                ('super_rod_encounters', 'super_rod_rate', 'fishing', PLAT_SUPER_ROD_RATES)):
            if d[rate_key]:
                m[method] = [(dex_of(e['species']), e['level_min'], rates[i], ANY)
                             for i, e in enumerate(d[key]) if e['species'] != 'SPECIES_NONE']
        if m:
            out[mp] = m
    SOURCE_MAPS['platinum'] = set(out)
    return {'Platinum': out}


# PokeAPI encounter methods that are ordinary encounters, by our method name.
# Dark grass is grass that may give a double battle -- ordinary grass. Gen 5's
# field phenomena -- shaking grass, dust clouds, bridge shadows, rippling
# water -- happen to anyone walking, unlike the Poke Radar or a swarm, and are
# the only wild home of Audino, Drilbur, Emolga and the elemental monkeys, so
# they come in as 'phenomenon' at a small weight, like Headbutt; fishing in
# rippling water is still fishing, behind the rod. Left out as special
# methods (plan § 4): Hidden Grottos, statics, gifts, trades.
#
# X/Y (Gen 6): flower beds and rough terrain are grass of their own colour --
# ordinary walking. Hordes (five at once in the grass) are an ordinary random
# event, weighted like a phenomenon. Rock Smash is Rock Smash. The ambushes --
# ceiling, trash can, rustling bush, ground, sky -- are scripted one-offs, and
# berry trees and the Friend Safari special, so they stay out. Only the best
# rod is fishing, as in every other region.
POKEAPI_METHODS = {'walk': 'land', 'dark-grass': 'land', 'surf': 'water',
                   'super-rod': 'fishing', 'super-rod-spots': 'fishing',
                   'grass-spots': 'phenomenon', 'cave-spots': 'phenomenon',
                   'bridge-spots': 'phenomenon', 'surf-spots': 'phenomenon',
                   'yellow-flowers': 'land', 'red-flowers': 'land',
                   'purple-flowers': 'land', 'rough-terrain': 'land',
                   'horde': 'phenomenon', 'rock-smash': 'rock_smash',
                   # Sun/Moon: an SOS ally is a creature the wild one calls in,
                   # a phenomenon of its own. 'bubbling-spots' is decided per
                   # row in load_pokeapi(); 'sos-from-bubbling-spot' (allies of
                   # a fished creature) is left out.
                   'sos': 'phenomenon',
                   # Sword/Shield: creatures seen walking about are land (or
                   # water); the ones that burrow, and the strong wanderers,
                   # are phenomena. Max Raid dens are left out.
                   'overworld': 'land', 'overworld-flying': 'land',
                   'overworld-water': 'water', 'overworld-dirt': 'phenomenon',
                   'wanderer': 'phenomenon', 'wanderer-water': 'water'}
POKEAPI_SEASONS = ('season-spring', 'season-summer', 'season-autumn', 'season-winter')


def pokeapi_csv(name, refresh=False):
    import csv
    import io
    return list(csv.DictReader(io.StringIO(
        fetch(POKEAPI + name + '.csv', 'pokeapi_%s.csv' % name, refresh))))


def pokeapi_tables(refresh=False):
    """The PokeAPI tables every PokeAPI region shares, read once."""
    if not hasattr(pokeapi_tables, 'cache'):
        t = {n: pokeapi_csv(n, refresh) for n in (
            'encounters', 'encounter_slots', 'encounter_methods',
            'encounter_condition_value_map', 'encounter_condition_values',
            'location_areas', 'locations', 'versions', 'pokemon')}
        cv = {r['id']: r['identifier'] for r in t['encounter_condition_values']}
        t['cond'] = {}
        for r in t['encounter_condition_value_map']:
            t['cond'].setdefault(r['encounter_id'], set()).add(cv[r['encounter_condition_value_id']])
        t['method'] = {r['id']: r['identifier'] for r in t['encounter_methods']}
        t['weathers'] = {v for v in cv.values() if v.startswith('weather-')}
        if t['weathers'] != set(WEATHERS):
            sys.exit('gen_wild: PokeAPI weathers %s are not WEATHERS' % sorted(t['weathers']))
        t['slot'] = {r['id']: r for r in t['encounter_slots']}
        loc = {r['id']: r for r in t['locations']}
        # A "map" is the location and its area, as PokeAPI names them:
        # unova-route-19, floccesy-ranch/inner.
        t['area'] = {r['id']: (loc[r['location_id']]['identifier'] +
                               ('/' + r['identifier'] if r['identifier'] else''),
                               loc[r['location_id']]['region_id'])
                     for r in t['location_areas']}
        t['version'] = {r['identifier']: r['id'] for r in t['versions']}
        t['species'] = {r['id']: int(r['species_id']) for r in t['pokemon']}
        pokeapi_tables.cache = t
    return pokeapi_tables.cache


def load_pokeapi(reg, refresh=False):
    """A region with no disassembly, from PokeAPI's location-area encounters
    for the region's games (reg['versions'], averaged like FRLG's two). Rates
    are each slot's own (PokeAPI's `rarity`); a slot's level is its minimum.
    Gen 5 has seasons, not times of day: a slot that holds in some seasons
    only counts for that share of the year, so the four seasons are averaged
    and every slot is ANY. A slot with any other condition (a story flag, an
    item) is a special encounter and is left out."""
    t = pokeapi_tables(refresh)
    vids = {t['version'][v]: v for v in reg['versions']}
    out = {v: {} for v in reg['versions']}
    bubbling = []
    exclude = set(reg.get('exclude', ()))
    for e in t['encounters']:
        if e['version_id'] not in vids:
            continue
        mp, region = t['area'][e['location_area_id']]
        if int(region) != reg['pokeapi_region']:
            continue
        sl = t['slot'][e['encounter_slot_id']]
        raw = t['method'][sl['encounter_method_id']]
        method = POKEAPI_METHODS.get(raw)
        if not method and raw != 'bubbling-spots':
            continue
        conds = t['cond'].get(e['id'], set())
        seasons = conds & set(POKEAPI_SEASONS)
        weathers = conds & t['weathers']
        ignore = set(reg.get('ignore_conditions', ())) | set(reg.get('map_conditions', {}).get(mp, ()))
        if conds - seasons - weathers - ignore:
            continue
        dex = t['species'][e['pokemon_id']]
        if dex > len(DEX):
            sys.exit('gen_wild: PokeAPI species %d is past the dex' % dex)
        if dex in exclude:
            continue
        lo, hi = int(e['min_level']), int(e['max_level'])
        # Sun/Moon's fishing and SOS rows all start at level 10 however late
        # the map (Poni Gauntlet's read 10-59): the floor is PokeAPI's, the
        # top is the map's. Such a row is met at the top's spread instead.
        if reg.get('level_spread') and hi - lo > reg['level_spread']:
            lo = hi - reg['level_spread']
        # Seasons are averaged: a slot that holds in k of the four counts k/4
        # of its rate. Weathers are kept on the row (its 5th field) for
        # mix_band(): the firmware draws a weather a day per area, and averages
        # them only when the board's clock was never set.
        rate = int(sl['rarity']) * (len(seasons) / len(POKEAPI_SEASONS) if seasons else 1)
        row = (vids[e['version_id']], mp, (dex, lo, rate, ANY, frozenset(weathers) or None))
        if raw == 'bubbling-spots' and reg.get('bubbling') == 'fishing':
            out[row[0]].setdefault(mp, {}).setdefault('fishing', []).append(row[2])
            continue
        if raw == 'bubbling-spots':
            bubbling.append(row)
            continue
        out[row[0]].setdefault(mp, {}).setdefault(method, []).append(row[2])
    # 'bubbling-spots' in Sun/Moon is two different things under one name: the
    # rippling fishing rocks on water, and the rustling grass, dust clouds and
    # bird shadows on land (Route 2's Makuhita, Haina Desert's Sandile). A row
    # is fishing when the same map's rod catches that species, else it is a
    # phenomenon -- Route 7 has both, a fishing spot and Diglett's dust cloud.
    for v, mp, slot in bubbling:
        fished = {s[0] for s in out[v].get(mp, {}).get('fishing', [])}
        method = 'fishing' if slot[0] in fished else 'phenomenon'
        out[v].setdefault(mp, {}).setdefault(method, []).append(slot)
    SOURCE_MAPS[reg['source']] = set().union(*(set(v) for v in out.values()))
    return out


# PKHeX's AreaWeather9 bits -> WEATHERS. Paldea's mist is Galar's fog.
PALDEA_WEATHER = ((1, 'weather-normal'), (2, 'weather-overcast'), (4, 'weather-raining'),
                  (8, 'weather-thunderstorm'), (16, 'weather-fog'), (32, 'weather-snowing'),
                  (64, 'weather-snowstorm'), (128, 'weather-sandstorm'))
# pokedata_array's times of day -> our bands (dusk and night are both night).
PALDEA_TIME = ((MORN, ('morning',)), (DAY, ('noon',)), (NITE, ('evening', 'night')))


def paldea_tables(refresh=False):
    """PKHeX's wild slots by location id, its location names, and the spawn
    table's entries by National Dex number (internal species ids converted
    through PKHeX's own SpeciesConverter table, not a list of our own)."""
    pkl = fetch_bytes(PKHEX + 'Resources/legality/wild/Gen9/encounter_wild_paldea.pkl',
                      'pkhex_encounter_wild_paldea.pkl', refresh)
    names = fetch(PKHEX + 'Resources/text/locations/gen9/text_sv_00000_en.txt',
                  'pkhex_text_sv_00000_en.txt', refresh).splitlines()
    conv = fetch(PKHEX + 'PKM/Util/Conversion/SpeciesConverter.cs',
                 'pkhex_SpeciesConverter.cs', refresh)
    first = int(re.search(r'FirstUnalignedNational9\s*=\s*(\d+)', conv).group(1))
    table = [int(x) for x in re.findall(r'-?\d+', re.search(
        r'Table9InternalToNational =>\s*\[(.*?)\]', conv, re.S).group(1))]

    def national(raw):
        shift = raw - first
        return raw + table[shift] if 0 <= shift < len(table) else raw
    ids = {line.strip(): i for i, line in enumerate(
        fetch(SV_SPAWNS + 'pokemon_to_id.txt', 'sv_pokemon_to_id.txt', refresh).splitlines())}
    entries = {}
    for e in json.loads(fetch(SV_SPAWNS + 'pokedata_array_clean.json',
                              'sv_pokedata_array_clean.json', refresh))['values']:
        if e['devid'] not in ids:
            sys.exit('gen_wild: spawn table species %s has no id' % e['devid'])
        entries.setdefault(national(ids[e['devid']]), []).append(e)
    # BinLinker container (PKHeX's BinLinkerAccessor): 'sv', a count, then
    # start/end offsets; each area is location, -, cross-from, -, then 8-byte
    # slots (EncounterArea9.cs): species u16, form, gender, min, max, time, weather.
    if pkl[:2] != b'sv':
        sys.exit('gen_wild: encounter_wild_paldea.pkl is not a BinLinker "sv" file')
    slots = {}
    for i in range(struct.unpack_from('<H', pkl, 2)[0]):
        start, end = struct.unpack_from('<II', pkl, 4 + i * 4)
        area = pkl[start:end]
        loc, cross = area[0], area[2]
        if cross:       # a creature wandering in from the next zone counts at home
            continue
        for k in range((len(area) - 4) // 8):
            sp, _form, _gen, lo, _hi, tm, wx = struct.unpack_from('<HBBBBBB', area, 4 + k * 8)
            slots.setdefault(loc, []).append((sp, lo, tm, wx))
    return slots, names, entries


def load_paldea(reg, refresh=False):
    """Scarlet/Violet. WHICH creatures a zone has, their levels and weathers:
    PKHeX (from the game files). HOW OFTEN: each one's spawn weight in the
    game's own pokedata_array -- the highest of its entries that apply to the
    zone and the time of day (an entry applies when it names the zone's area,
    names no area at all -- most spawn wherever their biome is -- or, for Area
    Zero, names its fields). PKHeX decides membership: an entry allowed in an
    area still never spawns where its biome is missing. Each species carries
    its own weight; how much of a zone each biome covers is in neither source,
    and weighting by biome share let a zone's thin biomes swamp it (an oasis
    ruling Asado Desert), so it is not modelled. A version-exclusive entry
    counts half, as two averaged versions would."""
    slots, names, entries = paldea_tables(refresh)
    # The spawn table numbers its areas; PKHeX names locations. Area n is
    # location 2n + 4 (docs/explore-plan.md § 15.1: confirmed by species).
    area_of = lambda loc: (loc - 4) // 2 if 6 <= loc <= 48 and loc % 2 == 0 else None
    out = {}
    exclude = set(reg.get('exclude', ()))
    for loc, sl in slots.items():
        if loc >= reg['pkhex_max_location']:          # Kitakami, Blueberry: not Paldea's
            continue
        mp = names[loc]
        zero = mp == reg['area_zero']
        area = area_of(loc)

        def applies(e):
            if e['locationName']:
                return zero and e['locationName'].startswith('a_w23')
            if zero:
                return False
            listed = [a for a in e['area'].split(',') if a]
            return not listed or (area is not None and str(area) in listed)
        by_dex = {}
        for sp, lo, tm, wx in sl:
            if sp in exclude:
                continue
            d = by_dex.setdefault(sp, [255, set()])
            d[0] = min(d[0], lo)
            d[1] |= {w for bit, w in PALDEA_WEATHER if wx & bit} if wx else set(WEATHERS)
        rows = out.setdefault(mp, {}).setdefault('land', [])
        for sp, (lo, wxs) in by_dex.items():
            if sp > len(DEX):
                sys.exit('gen_wild: PKHeX species %d is past the dex' % sp)
            mine = [e for e in entries.get(sp, []) if applies(e)] or entries.get(sp, [])
            if not mine:
                sys.exit('gen_wild: %s has no spawn-table entry at all' % DEX[sp - 1][2])
            for band, keys in PALDEA_TIME:
                now = [e for e in mine if any(e['timetable'][k] for k in keys)]
                if not now:
                    continue
                def weight(e):
                    w = max([e['lotvalue%d' % k] for k in range(1, 5)
                             if e['biome%d' % k] != 'NONE'] or [e['lotvalue']])
                    return w / 2 if sum(e['versiontable'].values()) == 1 else w
                best = max(now, key=weight)
                # A spawn behind a story flag waits for the ladder position
                # the region's 'flag_gates' gives it, hidden like the rod --
                # only when every entry that could bring it is behind one.
                flags = {e['flagName'] for e in now}
                for f in flags - {''}:
                    if f not in reg['flag_gates']:
                        sys.exit('gen_wild: spawn flag %s has no gate in flag_gates' % f)
                gate = 0 if '' in flags else min(reg['flag_gates'][f] for f in flags)
                weathers = None if wxs >= set(WEATHERS) else frozenset(wxs)
                rows.append((sp, lo, weight(best), band, weathers, gate))
    SOURCE_MAPS[reg['source']] = set(out)
    return {'paldea': out}


def paldea_static_level(leg, refresh=False):
    """A Paldea legendary's level from PKHeX's static encounters
    (Encounters9.cs), at its location id."""
    text = fetch(PKHEX + 'Legality/Encounters/Data/Gen9/Encounters9.cs',
                 'pkhex_Encounters9.cs', refresh)
    lv = [int(m.group(1)) for m in re.finditer(
        r'Species = 0*%d, [^\n]*?Level = 0*(\d+), Location = 0*%d\b' % (leg['dex'], leg['location']),
        text)]
    if not lv:
        sys.exit('gen_wild: PKHeX has no static #%d at location %d' % (leg['dex'], leg['location']))
    return min(lv)


def pokeapi_static_level(reg, leg, refresh=False):
    """A legendary's level from PokeAPI's static encounters at its 'static'
    location area, in the region's versions -- or its 'method' there, for
    one the data lists as a walk-in (Sun/Moon's Ultra Beasts, Necrozma). A
    static that only happens when a previous game's legendary went uncaught
    is left out."""
    t = pokeapi_tables(refresh)
    vids = {t['version'][v] for v in reg['versions']}
    lv = [int(e['min_level']) for e in t['encounters']
          if e['version_id'] in vids and t['species'][e['pokemon_id']] == leg['dex']
          and t['area'][e['location_area_id']][0] == leg['static']
          and t['method'][t['slot'][e['encounter_slot_id']]['encounter_method_id']]
              == leg.get('method', 'static')
          and 'special-encounter-couldnt-capture-before' not in t['cond'].get(e['id'], set())]
    if not lv:
        sys.exit('gen_wild: PokeAPI has no static #%d at %s' % (leg['dex'], leg['static']))
    return min(lv)


def camel_to_const(name):
    """Crystal's map file names -> its map constants: MountMortar1FOutside ->
    MOUNT_MORTAR_1F_OUTSIDE. Every result is checked against the encounter
    tables' own constants by the caller, so a bad split fails loudly."""
    s = re.sub(r'(?<=[a-z])(?=[A-Z0-9])', '_', name)
    s = re.sub(r'(?<=[A-Z])(?=[A-Z][a-z])', '_', s)
    return s.upper()


def crystal_prob(text, label):
    """A cumulative percentage table from probabilities.asm -> per-slot rates."""
    block = text.split(label + ':')[1].split('assert_table_length')[0]
    cum = [int(x) for x in re.findall(r'mon_prob\s+(\d+),', block)]
    return [b - a for a, b in zip([0] + cum, cum)]


def crystal_wild(text, kind, rates):
    """johto_grass/kanto_grass (kind 'grass': morn/day/nite blocks of 7) or the
    water files (kind 'water': one block of 3) -> {map: [(dex, lvl, rate, when)]}."""
    out = {}
    for mp, body in re.findall(r'def_%s_wildmons (\w+)(.*?)end_%s_wildmons' % (kind, kind),
                               text, re.S):
        mons = re.findall(r'db\s+(\d+),\s*(\w+)', body)
        if kind == 'grass':
            n = len(rates)
            if len(mons) != 3 * n:
                sys.exit('gen_wild: %s has %d grass slots' % (mp, len(mons)))
            slots = []
            for b, when in enumerate(BANDS):
                for i in range(n):
                    lvl, sp = mons[b * n + i]
                    slots.append((dex_of(sp), int(lvl), rates[i], when))
        else:
            slots = [(dex_of(sp), int(lvl), rates[i], ANY) for i, (lvl, sp) in enumerate(mons)]
        out[mp] = slots
    return out


def crystal_fish(fish, maps_asm, water_maps):
    """The SUPER rod's table for each map with water, by its map's fish group.
    Time groups are day (Crystal's day covers morning too) or night."""
    group_of = {}
    for camel, grp in re.findall(r'^\s*map (\w+),.*?(FISHGROUP_\w+)\s*$', maps_asm, re.M):
        group_of[camel_to_const(camel)] = grp
    order = re.findall(r'fishgroup [^,]+,\s*\.(\w+)_Old', fish)
    time_rows = re.findall(r'db (\w+),\s*(\d+),\s*(\w+),\s*(\d+) ; \d+',
                           fish.split('TimeFishGroups:')[1])
    names = {}
    for i, base in enumerate(order):
        names['FISHGROUP_' + camel_to_const(base)] = base
    out = {}
    for mp in water_maps:
        grp = group_of.get(mp)
        if not grp or grp == 'FISHGROUP_NONE':
            continue
        base = names.get(grp)
        if base is None:
            sys.exit('gen_wild: %s uses fish group %s, not in fish.asm' % (mp, grp))
        block = fish.split('.%s_Super:' % base)[1].split('\n.')[0]
        prev, slots = 0, []
        for line in block.splitlines():
            m = re.match(r'\s*db\s+(\d+) percent(?: \+ 1)?,\s*(.*)$', line)
            if not m:
                continue
            cum, rest = int(m.group(1)), m.group(2)
            rate, prev = cum - prev, cum
            tg = re.match(r'time_group (\d+)', rest)
            if tg:
                dsp, dlv, nsp, nlv = time_rows[int(tg.group(1))]
                slots.append((dex_of(dsp), int(dlv), rate, MORN | DAY))
                slots.append((dex_of(nsp), int(nlv), rate, NITE))
            else:
                sp, lv = [x.strip() for x in rest.split(',')]
                slots.append((dex_of(sp), int(lv), rate, ANY))
        out[mp] = slots
    return out


def crystal_trees(treemons, set_name):
    """A headbutt tree set -> slots. Common and rare trees depend on the player's
    ID, so each counts half."""
    block = treemons.split('TreeMonSet_%s:' % set_name)[1].split('\nTreeMonSet_')[0]
    tables = block.split('db -1')
    slots = []
    lists = [t for t in tables if re.search(r'db\s+\d+,\s*\w+,\s*\d+', t)]
    for t in lists:
        for pct, sp, lv in re.findall(r'db\s+(\d+),\s*(\w+),\s*(\d+)', t):
            slots.append((dex_of(sp), int(lv), int(pct) / len(lists), ANY))
    return slots


def load_crystal(refresh=False, needed=()):
    """Crystal's grass, surf, super rod, Headbutt and Rock Smash tables, for the
    maps the area table names (`needed`)."""
    g = lambda p: fetch(CRYSTAL + p, 'crystal_' + p.replace('/', '_'), refresh)
    prob = g('data/wild/probabilities.asm')
    grass_r = crystal_prob(prob, 'GrassMonProbTable')
    water_r = crystal_prob(prob, 'WaterMonProbTable')
    grass, water = {}, {}
    for f in ('johto', 'kanto'):
        grass.update(crystal_wild(g('data/wild/%s_grass.asm' % f), 'grass', grass_r))
        water.update(crystal_wild(g('data/wild/%s_water.asm' % f), 'water', water_r))
    maps_asm = g('data/maps/maps.asm')
    fish = crystal_fish(g('data/wild/fish.asm'), maps_asm, set(water))
    treemons = g('data/wild/treemons.asm')
    # Two tables in one file, read the way the engine reads them: Headbutt
    # looks a map up in TreeMonMaps, Rock Smash in RockMonMaps (GetTreeMonSet
    # in engine/events/treemons.asm takes the first entry for the map).
    tm = g('data/wild/treemon_maps.asm')
    def first_sets(section):
        block = tm.split(section + ':')[1].split('\n\n')[0]
        sets = {}
        for mp, st in re.findall(r'treemon_map (\w+),\s*TREEMON_SET_(\w+)', block):
            sets.setdefault(mp, st)
        return sets
    tree_of, rock_of = first_sets('TreeMonMaps'), first_sets('RockMonMaps')
    out = {}
    for mp in needed:
        m = {}
        if mp in grass:
            m['land'] = grass[mp]
        if mp in water:
            m['water'] = water[mp]
        if mp in fish:
            m['fishing'] = fish[mp]
        if tree_of.get(mp, 'NONE') != 'NONE':
            m['headbutt'] = crystal_trees(treemons, tree_of[mp].capitalize())
        if rock_of.get(mp, 'NONE') != 'NONE':
            m['rock_smash'] = crystal_trees(treemons, rock_of[mp].capitalize())
        if not m:
            sys.exit('gen_wild: Crystal map %s has no encounters of any kind' % mp)
        out[mp] = m
    # Every map the source has encounters on, for verify_wild.py's coverage
    # check: the Johto tables, Johto's trees and rocks, and the Kanto-file maps
    # that are Johto's road to its Elite Four.
    johto = set(crystal_wild(g('data/wild/johto_grass.asm'), 'grass', grass_r))
    johto |= set(crystal_wild(g('data/wild/johto_water.asm'), 'water', water_r))
    johto |= {k for k, v in tree_of.items() if v != 'NONE' and not re.match(r'ROUTE_(\d|1\d|2[0-5])$', k)}
    johto |= {k for k, v in rock_of.items() if v != 'NONE'}
    SOURCE_MAPS['crystal'] = johto | {'ROUTE_26', 'ROUTE_27', 'ROUTE_28', 'TOHJO_FALLS', 'VICTORY_ROAD'}
    return {'Crystal': out}


def legend_level(src, leg, refresh=False):
    """The level a legendary is fought at, read from the game's own script."""
    dex = leg['dex']
    if src == 'emerald' and leg.get('roams'):
        # Latias and Latios roam from src/roamer.c, created at one level.
        text = fetch(EMERALD + 'src/roamer.c', 'emerald_src_roamer.c', refresh)
        names = re.findall(r'ROAMER->species = (SPECIES_\w+);', text)
        lvl = re.search(r'CreateMon\([^,]+, ROAMER->species, (\d+),', text)
        if lvl and dex in [dex_of(n) for n in names]:
            return int(lvl.group(1))
        sys.exit('gen_wild: #%d is not one of roamer.c\'s %s' % (dex, names))
    if src == 'platinum':
        if leg.get('roams'):
            # Mesprit and Cresselia roam from src/roaming_pokemon.c, which sets
            # each roamer's species and level side by side.
            text = fetch(PLATINUM + 'src/roaming_pokemon.c',
                         'platinum_src_roaming_pokemon.c', refresh)
            pairs = re.findall(r'species = (SPECIES_\w+);\s*level = (\d+);', text)
        else:
            text = fetch(PLATINUM + 'res/field/scripts/scripts_%s.s' % leg['script'],
                         'platinum_scripts_%s.s' % leg['script'], refresh)
            # Giratina's Distortion World fight has its own command; Turnback
            # Cave's, and every other legendary's, is StartLegendaryBattle.
            pairs = re.findall(r'Start(?:Legendary|GiratinaOrigin)Battle\s+(SPECIES_\w+),\s*(\d+)', text)
        for const, lvl in pairs:
            if dex_of(const) == dex:
                return int(lvl)
        sys.exit('gen_wild: no wild battle for #%d in %s' % (dex, leg.get('script', 'roaming_pokemon.c')))
    if 'script' not in leg and not leg.get('roams'):
        sys.exit('gen_wild: legend #%d needs the script it is fought in' % dex)
    if src in GEN3:
        text = fetch(GEN3[src] + 'data/maps/%s/scripts.inc' % leg['script'],
                     '%s_%s_scripts.inc' % (src, leg['script']), refresh)
        pat = r'setwildbattle\s+(SPECIES_\w+),\s*(\d+)'
    elif leg.get('roams'):
        # Raikou and Entei start roaming from InitRoamMons at one shared level.
        text = fetch(CRYSTAL + 'engine/overworld/wildmons.asm',
                     'crystal_engine_overworld_wildmons.asm', refresh)
        init = text.split('InitRoamMons:')[1].split('\n\n\n')[0]
        names = re.findall(r'ld a, (\w+)\s*\n\s*ld \[wRoamMon\dSpecies\]', init)
        lvl = re.search(r'; level\s*\n\s*ld a, (\d+)', init)
        if lvl and dex in [dex_of(n) for n in names]:
            return int(lvl.group(1))
        sys.exit('gen_wild: #%d is not one of InitRoamMons %s' % (dex, names))
    else:
        text = fetch(CRYSTAL + 'maps/%s.asm' % leg['script'],
                     'crystal_maps_%s.asm' % leg['script'], refresh)
        pat = r'loadwildmon\s+(\w+),\s*(\d+)'
    for const, lvl in re.findall(pat, text):
        if dex_of(const) == dex:
            return int(lvl)
    sys.exit('gen_wild: no wild battle for #%d in %s' % (dex, leg['script']))


def super_rod_gate(reg, refresh=False):
    """The ladder position the region's best rod is handed out at, after
    checking that the named script really is where the game gives it. A
    region with no rod to wait for (Paldea has no fishing) has none: 0."""
    if 'super_rod' not in reg:
        return 0
    rod = reg['super_rod']
    if rod['gate'] not in tuple(range(9)) + (WA.GATE_CHAMPION,):
        sys.exit('gen_wild: super rod gate %r' % rod['gate'])
    if 'versions' in reg:
        # No script to read: where the rod is handed out is the hand table's
        # claim, with its sources in 'note' (NOT VERIFIED, like the region).
        if not rod.get('note'):
            sys.exit('gen_wild: %s super rod needs a note saying where it comes from' % reg['source'])
        return rod['gate']
    if reg['source'] in GEN3:
        text = fetch(GEN3[reg['source']] + 'data/maps/%s/scripts.inc' % rod['script'],
                     '%s_%s_scripts.inc' % (reg['source'], rod['script']), refresh)
        pat = r'(?:give|add)item\s+ITEM_SUPER_ROD\b'
    elif reg['source'] == 'platinum':
        text = fetch(PLATINUM + 'res/field/scripts/scripts_%s.s' % rod['script'],
                     'platinum_scripts_%s.s' % rod['script'], refresh)
        pat = r'SetVar VAR_0x8004, ITEM_SUPER_ROD\s*\n\s*SetVar VAR_0x8005, \d+\s*\n\s*Common_GiveItem'
    else:
        text = fetch(CRYSTAL + 'maps/%s.asm' % rod['script'],
                     'crystal_maps_%s.asm' % rod['script'], refresh)
        pat = r'giveitem\s+SUPER_ROD\b'
    if not re.search(pat, text):
        sys.exit('gen_wild: %s does not give the Super Rod' % rod['script'])
    if rod['gate'] not in tuple(range(9)) + (WA.GATE_CHAMPION,):
        sys.exit('gen_wild: super rod gate %r' % rod['gate'])
    return rod['gate']


def water_gate(reg):
    """Where surfing waits for a key item, as the best rod waits for the rod:
    Galar's lakes need the Rotom Bike's water mode. 0 = no hidden gate (every
    other region: Surf is not gated, as it never was)."""
    w = reg.get('water')
    if not w:
        return 0
    if w['gate'] not in tuple(range(9)) + (WA.GATE_CHAMPION,) or not w.get('note'):
        sys.exit('gen_wild: water gate %r needs a gate and a note saying where it comes from' % w)
    return w['gate']


def load_source(reg, refresh=False):
    if reg['source'] == 'pkhex-sv':
        return load_paldea(reg, refresh)
    if reg['source'] in GEN3:
        return load_gen3(reg['source'], refresh)
    if reg['source'] == 'platinum':
        return load_platinum(refresh)
    if 'versions' in reg:
        return load_pokeapi(reg, refresh)
    if reg['source'] == 'crystal':
        needed = [mp for _n, _g, maps in reg['areas'] for mp in maps]
        return load_crystal(refresh, needed)
    sys.exit('gen_wild: unknown source %r' % reg['source'])


def pre_evolutions():
    """species -> the level its pre-evolution evolves at in THIS game, or None
    when the route there is not a level (pure trade evolutions)."""
    trade = {(a, b) for a, b, _ in TRADE_EVOS}
    pre = {}
    lvl_of = {n: lvl for n, _s, _d, _t, _e, lvl in DEX}
    for n, _s, _d, _t, evo, lvl in DEX:
        if evo:
            pre[evo] = None if (n, evo) in trade else lvl
    for b in EEVEE_BRANCHES:
        pre[b] = lvl_of[133]
    for a, b, _ in TRADE_EVOS:
        pre.setdefault(b, None)
    return pre


def row_weathers(slot):
    """A source row's weathers, or None for a row that holds in all of them
    (every loader but PokeAPI's and Paldea's emits 4-field rows)."""
    return slot[4] if len(slot) > 4 else None


def row_gate(slot):
    """A source row's own hidden gate (Paldea's story-flagged spawns), else 0."""
    return slot[5] if len(slot) > 5 else 0


def mix_band(data, versions, maps, when, gates=None, weather=None, area_gate=0):
    """One time band's distribution over an area (steps 1-3), keyed by
    (species, gate): a method with a hidden gate (the best rod's 'fishing',
    Galar's 'water') carries it, so a species both walked into and fished up
    splits into an open slot and a gated one. `weather` picks one weather's
    rows (with those that hold in every weather); None averages them all, a
    row in k of the n weathers counting k/n of its rate."""
    gates = gates or {}

    def rate(s):
        wx = row_weathers(s)
        if wx is None:
            return s[2]
        if weather is None:
            return s[2] * len(wx) / len(WEATHERS)
        return s[2] if weather in wx else 0
    mix = {}
    for v in versions:
        per_method = {}
        for method in WA.METHOD_WEIGHT:
            dists = []
            for mp in maps:
                slots = [s for s in data[v].get(mp, {}).get(method, [])
                         if s[3] & when and rate(s)]
                if not slots:
                    continue
                tot = sum(rate(s) for s in slots)
                dist = {}
                for s in slots:
                    key = (s[0], row_gate(s))
                    dist[key] = dist.get(key, 0) + rate(s) / tot
                dists.append(dist)
            if dists:
                avg = {}
                for dist in dists:
                    for dex, p in dist.items():
                        avg[dex] = avg.get(dex, 0) + p / len(dists)
                per_method[method] = avg
        if not per_method:
            continue
        wsum = sum(WA.METHOD_WEIGHT[m] for m in per_method)
        for method, dist in per_method.items():
            for (dex, rgate), p in dist.items():
                # A row's own gate holds back only past the area's own.
                gate = max(gates.get(method, 0), rgate if rgate > area_gate else 0)
                key = (dex, gate)
                mix[key] = mix.get(key, 0) + p * WA.METHOD_WEIGHT[method] / wsum / len(versions)
    return mix


def build(refresh=False):
    """-> (areas, legends) in emit order. Each area is a dict with name,
    region, gate, maps, band and slots [(dex, weight, when, floor)]; each legend
    a dict with dex, area (index), level, gate and roams."""
    pre = pre_evolutions()
    caps = ladder_caps()
    areas, legends = [], []
    for reg in WA.REGIONS:
        data = load_source(reg, refresh)
        rod = super_rod_gate(reg, refresh)
        hidden = {'fishing': rod, 'water': water_gate(reg)}
        versions = sorted(data)
        src_min = {}   # the lowest level each species is wild at in this game
        for v in versions:
            for methods in data[v].values():
                for slots in methods.values():
                    for dex, lv, *_rest in slots:
                        src_min[dex] = min(src_min.get(dex, 255), lv)

        def floor_of(dex):
            lvl = pre.get(dex)
            if lvl:
                return min(src_min[dex], lvl)
            return src_min[dex] if dex in pre else 0

        names = set()
        for name, gate, maps in reg['areas']:
            if name in names:
                sys.exit('gen_wild: area %r twice' % name)
            names.add(name)
            # A rod (or water mode) handed out at or before the area opens
            # holds nothing back.
            gates = {m: g for m, g in hidden.items() if g > gate}
            if len(set(gates.values())) > 1:
                # wildarea_test and verify_wild.py read ONE hidden gate an area.
                sys.exit('gen_wild: area %r has two hidden gates %s' % (name, gates))
            # The weathers this area has (Galar's Wild Area): the firmware
            # draws one of them a day. Each gets its own distribution, and the
            # average is kept for a board whose clock was never set.
            wxs = sorted({w for v in versions for mp in maps
                          for slots in data[v].get(mp, {}).values() for sl in slots
                          for w in (row_weathers(sl) or ())}, key=WEATHERS.index)
            contexts = [None] + wxs
            per_band = {}
            for when in BANDS:
                for wx in contexts:
                    mix = mix_band(data, versions, maps, when, gates, wx, gate)
                    if not mix:
                        sys.exit('gen_wild: area %r has no encounters at time %d, weather %s'
                                 % (name, when, wx))
                    # An area whose open creatures all lack art, or wait behind
                    # the rod, is still built (owner's call, 2026-10-21): the
                    # firmware greys it out as NO VALID SPRITES until the art is
                    # ingested or the gate opens. verify_wild.py lists them.
                    per_band[(when, wx)] = dict(scale(mix))

            def ctx_bit(wx):
                if not wxs:
                    return WX_ANY
                return WX_AVG if wx is None else 1 << WEATHERS.index(wx)
            # One slot per (species, gate, weight) and weather mask, with the
            # bands that share it.
            by_key = {}
            for (when, wx), dist in per_band.items():
                for key, w in dist.items():
                    m = by_key.setdefault(key + (w,), {})
                    m[when] = m.get(when, 0) | ctx_bit(wx)
            slots = {}
            for k, m in by_key.items():
                for when, wxm in m.items():
                    slots[k + (wxm,)] = slots.get(k + (wxm,), 0) | when
            ordered = sorted(slots.items(),
                             key=lambda kv: (-kv[0][2], kv[0][0], kv[0][1], kv[1], kv[0][3]))
            # What holds each gated slot back: the method's (the rod, the
            # water mode) or the row's own (Paldea's story-flagged spawns).
            held = {g: m for m, g in gates.items()}
            for (_d, g, _w, _x), _when in ordered:
                if g and g not in held:
                    held[g] = 'story'
            if len({g for (_d, g, _w, _x), _when in ordered if g}) > 1:
                # wildarea_test and verify_wild.py read ONE hidden gate an area.
                sys.exit('gen_wild: area %r has two hidden gates %s' % (name, held))
            areas.append({'name': name, 'region': reg['region'], 'gate': gate,
                          'maps': maps, 'band': band(caps[reg['region']], gate),
                          # A Safari area (v3.75): the same table, met with no
                          # team, Safari Balls and the game's own BAIT/ROCK.
                          'mode': 1 if name in reg.get('safari', ()) else 0,
                          'hidden': held,
                          'per_band': per_band,
                          'weathers': wxs,
                          'slots': [(dex, w, when, floor_of(dex), g)
                                    for (dex, g, w, _x), when in ordered],
                          # Each slot's weather mask, beside 'slots' so the
                          # 5-field slot every reader unpacks stays as it was.
                          'slot_wx': [x for (_d, _g, _w, x), _when in ordered]})
        for sname in reg.get('safari', ()):
            if sname not in names:
                sys.exit('gen_wild: safari names unknown area %r' % sname)
        for leg in reg['legends']:
            if leg['area'] not in names:
                sys.exit('gen_wild: legend #%d names unknown area %r' % (leg['dex'], leg['area']))
            if leg['area'] in reg.get('safari', ()):
                # A Safari encounter has no team, so a legendary's guaranteed
                # meeting there could only be thrown at -- never fought.
                sys.exit('gen_wild: legend #%d lives in Safari area %r' % (leg['dex'], leg['area']))
            idx = next(i for i, a in enumerate(areas) if a['name'] == leg['area']
                       and a['region'] == reg['region'])
            gate = leg.get('gate', areas[idx]['gate'])
            if gate not in tuple(range(9)) + (WA.GATE_CHAMPION,) or gate < areas[idx]['gate']:
                sys.exit('gen_wild: legend #%d gate %r is not at or after its area\'s'
                         % (leg['dex'], gate))
            game_level = (pokeapi_static_level(reg, leg, refresh) if 'versions' in reg
                          else paldea_static_level(leg, refresh) if reg['source'] == 'pkhex-sv'
                          else legend_level(reg['source'], leg, refresh))
            legends.append({'dex': leg['dex'], 'area': idx, 'gate': gate,
                            'roams': bool(leg.get('roams')),
                            # An owner's override still reads the script, so
                            # the game's own level stays checked and reported.
                            'level': leg.get('level', game_level),
                            'game_level': game_level})
    # 'needs': legendaries that must all be CAUGHT before this one appears
    # (Necrozma waits for every Ultra Beast, as in Sun/Moon). Resolved to
    # indices into WILD_LEGENDS once every region's legends are known.
    by_dex = {lg['dex']: i for i, lg in enumerate(legends)}
    for reg in WA.REGIONS:
        for leg in reg['legends']:
            need = []
            for d in leg.get('needs', ()):
                if d not in by_dex or d == leg['dex']:
                    sys.exit('gen_wild: legend #%d needs #%d, which has no home'
                             % (leg['dex'], d))
                need.append(by_dex[d])
            legends[by_dex[leg['dex']]]['needs'] = need
    order = [lg['dex'] for lg in legends]
    if order != WA.LEGEND_ORDER:
        sys.exit('gen_wild: legends %s do not follow LEGEND_ORDER %s -- that '
                 'list is APPEND-ONLY, it indexes the save' % (order, WA.LEGEND_ORDER))
    return areas, legends


WEEKDAYS = ['SUNDAY', 'MONDAY', 'TUESDAY', 'WEDNESDAY', 'THURSDAY', 'FRIDAY', 'SATURDAY']


def fixed_encounters(areas, refresh=False):
    """Explore's fixed one-offs (v3.77): each region's 'fixed' list, its level
    read from the game's own script exactly as a legendary's is. A weekday or
    a forced shiny is the script's own -- checked, never just typed: the
    script must name the weekday constant, or BATTLETYPE_FORCESHINY."""
    out = []
    for reg in WA.REGIONS:
        names = {a['name']: i for i, a in enumerate(areas) if a['region'] == reg['region']}
        for fx in reg.get('fixed', ()):
            if fx['area'] not in names:
                sys.exit('gen_wild: fixed #%d names unknown area %r' % (fx['dex'], fx['area']))
            if fx['area'] in reg.get('safari', ()):
                sys.exit('gen_wild: fixed #%d lives in Safari area %r' % (fx['dex'], fx['area']))
            idx = names[fx['area']]
            gate = fx.get('gate', areas[idx]['gate'])
            if gate not in tuple(range(9)) + (WA.GATE_CHAMPION,) or gate < areas[idx]['gate']:
                sys.exit('gen_wild: fixed #%d gate %r is not at or after its area\'s'
                         % (fx['dex'], gate))
            src = reg['source']
            if src not in GEN3 and src != 'crystal':
                sys.exit('gen_wild: fixed encounters from %r are not read yet' % src)
            level = legend_level(src, fx, refresh)
            if src in GEN3:
                text = fetch(GEN3[src] + 'data/maps/%s/scripts.inc' % fx['script'],
                             '%s_%s_scripts.inc' % (src, fx['script']), refresh)
            else:
                text = fetch(CRYSTAL + 'maps/%s.asm' % fx['script'],
                             'crystal_maps_%s.asm' % fx['script'], refresh)
            days = 0x7F
            if 'days' in fx:
                days = 0
                for d in fx['days']:
                    if d not in WEEKDAYS or not re.search(r'\b%s\b' % d, text):
                        sys.exit('gen_wild: fixed #%d: %s does not say %s'
                                 % (fx['dex'], fx['script'], d))
                    days |= 1 << WEEKDAYS.index(d)
            if fx.get('shiny') and 'BATTLETYPE_FORCESHINY' not in text:
                sys.exit('gen_wild: fixed #%d: %s does not force a shiny'
                         % (fx['dex'], fx['script']))
            out.append({'dex': fx['dex'], 'area': idx, 'gate': gate, 'level': level,
                        'shiny': bool(fx.get('shiny')), 'days': days})
    order = [f['dex'] for f in out]
    if order != WA.FIXED_ORDER:
        sys.exit('gen_wild: fixed encounters %s do not follow FIXED_ORDER %s -- that '
                 'list is APPEND-ONLY, it indexes the save' % (order, WA.FIXED_ORDER))
    return out


def swarm_tables(reg, data, refresh=False):
    """The game's swarms for one region, each as (map, method, dex, gate,
    data'): the region's encounter data with that swarm's day swapped in, the
    way the game swaps it. Read from the disassemblies, never typed:
      Crystal  data/wild/swarm_grass.asm (a phone call: the map's grass table
               is replaced) and GetFishGroupIndex in engine/events/fish.asm
               (the Qwilfish and Remoraid fish groups swap to their _Swarm
               groups).
      Emerald  src/tv.c's sPokeOutbreakSpeciesList: a TV bulletin; on that
               map DoMassOutbreakEncounterTest gives the outbreak species to
               outbreakPokemonProbability (50) % of LAND encounters.
      Platinum src/overlay006/swarm.c's sSwarmMapIdTable: the map's own
               `swarms` species replaces grass slots 0 and 1. Swarms start
               with the National Pokedex, so they wait for the champion.
    Other sources have none."""
    import copy
    out = []
    src = reg['source']
    (ver, maps), = data.items() if len(data) == 1 else ((None, None),)
    if src == 'crystal':
        g = lambda p: fetch(CRYSTAL + p, 'crystal_' + p.replace('/', '_'), refresh)
        grass_r = crystal_prob(g('data/wild/probabilities.asm'), 'GrassMonProbTable')
        text = g('data/wild/swarm_grass.asm')
        for name, mp, body in re.findall(r';\s*(\w+) swarm\s*\n\s*map_id (\w+)(.*?)(?=\n;\s*\w+ swarm|db -1)',
                                         text, re.S):
            fake = 'def_grass_wildmons %s%s\nend_grass_wildmons' % (mp, body)
            table = crystal_wild(fake, 'grass', grass_r)[mp]
            d = copy.deepcopy(data)
            d[ver].setdefault(mp, {})['land'] = table
            out.append((mp, 'land', dex_of(name.upper()), 0, d))
        eng = g('engine/events/fish.asm')
        maps_asm = g('data/maps/maps.asm')
        fish = g('data/wild/fish.asm')
        for grp in re.findall(r'cp (FISHGROUP_\w+)\s*\n\s*jr z, \.\w+', eng.split('GetFishGroupIndex:')[1]):
            swapped = grp + '_SWARM'
            if swapped.replace('FISHGROUP_', '') not in fish.upper().replace(' ', ''):
                sys.exit('gen_wild: %s has no swarm group in fish.asm' % grp)
            with_grp = {camel_to_const(m) for m in
                        re.findall(r'^\s*map (\w+),.*\b%s\s*$' % grp, maps_asm, re.M)}
            on = [mp for mp in maps if mp in with_grp]
            if not on:
                # Crystal's Remoraid swarm: the phone call names Route 44, but
                # Route 44's map header says FISHGROUP_POND, so the swap never
                # finds it and the swarm never happens in the game either.
                print('gen_wild: no map fishes from %s -- that swarm never happens' % grp)
            fake_maps = re.sub(r'\b%s\b' % grp, swapped, maps_asm)
            sw = crystal_fish(fish, fake_maps, set(on))
            for mp in on:
                d = copy.deepcopy(data)
                d[ver][mp]['fishing'] = sw[mp]
                dex = dex_of(grp.replace('FISHGROUP_', ''))
                out.append((mp, 'fishing', dex, 0, d))
    elif src == 'emerald':
        tv = fetch(EMERALD + 'src/tv.c', 'emerald_src_tv.c', refresh)
        wild = fetch(EMERALD + 'src/wild_encounter.c', 'emerald_src_wild_encounter.c', refresh)
        pct = re.search(r'massOutbreak\.probability = (\d+);', tv)
        if not pct or 'DoMassOutbreakEncounterTest() == TRUE && SetUpMassOutbreakEncounter' not in wild:
            sys.exit('gen_wild: Emerald\'s outbreak rule moved')
        share = int(pct.group(1)) / 100
        block = tv.split('sPokeOutbreakSpeciesList[] = {')[1].split('};')[0]
        for sp, mp in re.findall(r'\.species = (SPECIES_\w+),.*?\.location = MAP_NUM\(MAP_(\w+)\)',
                                 block, re.S):
            dex = dex_of(sp)
            land = maps.get(mp, {}).get('land')
            if not land:
                sys.exit('gen_wild: outbreak map %s has no land table' % mp)
            tot = sum(s[2] for s in land)
            d = copy.deepcopy(data)
            d[ver][mp]['land'] = [(s[0], s[1], s[2] * (1 - share), s[3]) for s in land] + \
                                 [(dex, land[0][1], tot * share, ANY)]
            out.append((mp, 'land', dex, 0, d))
    elif src == 'platinum':
        sw = fetch(PLATINUM + 'src/overlay006/swarm.c', 'platinum_src_overlay006_swarm.c', refresh)
        if 'encounterData.swarmEncounters[0]' not in sw:
            sys.exit('gen_wild: Platinum\'s swarm species rule moved')
        for mp in re.findall(r'MAP_HEADER_(\w+)', sw.split('sSwarmMapIdTable')[1].split('};')[0]):
            j = json.loads(fetch(PLATINUM + 'res/field/encounters/encounters_%s.json' % mp.lower(),
                                 'platinum_encounters_%s.json' % mp.lower(), refresh))
            dex = dex_of(j['swarms'][0])
            land = maps.get(mp, {}).get('land')
            if not land:
                sys.exit('gen_wild: swarm map %s has no land table' % mp)
            d = copy.deepcopy(data)
            d[ver][mp]['land'] = [((dex,) + s[1:]) if i < 2 else s for i, s in enumerate(land)]
            out.append((mp, 'land', dex, WA.GATE_CHAMPION, d))
    return out


def swarms(areas, refresh=False):
    """Every region's swarms (v3.78), each the extra share of its area's
    encounters the species takes on its day: with p the species' chance on an
    ordinary day and q on the swarm's, the firmware gives it the encounter
    with chance s = (q - p) / (1 - p) and otherwise draws as usual, which
    lands on exactly q. Averaged over the time bands, in per mille."""
    pre = pre_evolutions()
    out = []
    for reg in WA.REGIONS:
        if reg['source'] not in ('crystal', 'emerald', 'platinum'):
            continue
        data = load_source(reg, refresh)
        versions = sorted(data)
        rod = super_rod_gate(reg, refresh)
        hidden = {'fishing': rod, 'water': water_gate(reg)}
        idx_of = {}
        for i, a in enumerate(areas):
            if a['region'] == reg['region']:
                for mp in a['maps']:
                    idx_of[mp] = i
        for mp, method, dex, gate, d in swarm_tables(reg, data, refresh):
            if mp not in idx_of:
                print('gen_wild: swarm of #%d on %s, which no area holds -- left out' % (dex, mp))
                continue
            i = idx_of[mp]
            a = areas[i]
            if a['mode']:
                sys.exit('gen_wild: a swarm in Safari area %r' % a['name'])
            gates = {m: g for m, g in hidden.items() if g > a['gate']}
            gate = max(gate, gates.get(method, 0), a['gate'])
            shares = []
            for when in BANDS:
                p = sum(v for (dx, _g), v in mix_band(data, versions, a['maps'], when).items() if dx == dex)
                q = sum(v for (dx, _g), v in mix_band(d, versions, a['maps'], when).items() if dx == dex)
                if q <= p:
                    sys.exit('gen_wild: the %s swarm of #%d adds nothing' % (mp, dex))
                shares.append((q - p) / (1 - p))
            share = round(1000 * sum(shares) / len(shares))
            floor = pre.get(dex, 0) if dex in pre else 0
            out.append({'dex': dex, 'area': i, 'share': share, 'gate': gate,
                        'floor': floor or 0, 'map': mp})
    return out


# The games' item constants for the stones, by EVO_STONES name (v3.84).
STONE_CONST = {'FIRE_STONE': 'fire-stone', 'WATER_STONE': 'water-stone',
               'THUNDER_STONE': 'thunder-stone', 'THUNDERSTONE': 'thunder-stone',
               'LEAF_STONE': 'leaf-stone', 'MOON_STONE': 'moon-stone',
               'SUN_STONE': 'sun-stone', 'SHINY_STONE': 'shiny-stone',
               'DUSK_STONE': 'dusk-stone', 'DAWN_STONE': 'dawn-stone',
               'ICE_STONE': 'ice-stone'}


def fetch_all(jobs, refresh=False):
    """fetch() many (url, cache name) pairs at once; the map scans read hundreds."""
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(16) as ex:
        return list(ex.map(lambda j: fetch(j[0], j[1], refresh), jobs))


def stone_finds(src, refresh=False):
    """Every evolution stone a game leaves on its maps: (map, item constant,
    'ball' or 'hidden'). Gifts and prizes are not finds. Read from the maps'
    own data: Gen 3's map.json object events (an item ball's script is
    `finditem ITEM_X`) and hidden-item bg events; Crystal's `itemball` /
    `hiddenitem`; Platinum's visible-item scripts (VisibleItems_<Map>_<Item>)
    and its hidden-item table (FLAG_OBTAINED_HIDDEN_<MAP>_<ITEM>)."""
    out = []
    if src in GEN3:
        base = GEN3[src]
        groups = json.loads(fetch(base + 'data/maps/map_groups.json', src + '_map_groups.json', refresh))
        balls = fetch(base + 'data/scripts/item_ball_scripts.inc', src + '_item_balls.inc', refresh)
        ball_item = dict(re.findall(r'^(\w+)::\s*\n\s*finditem ITEM_(\w+)', balls, re.M))
        names = [n for g in groups['group_order'] for n in groups[g]]
        texts = fetch_all([(base + 'data/maps/%s/map.json' % n, '%s_map_%s.json' % (src, n))
                           for n in names], refresh)
        for text in texts:
            mj = json.loads(text)
            mp = mj['id'][len('MAP_'):]
            for o in mj.get('object_events') or []:
                it = ball_item.get(o.get('script', ''))
                if it in STONE_CONST:
                    out.append((mp, it, 'ball'))
            for b in mj.get('bg_events') or []:
                if b.get('type') == 'hidden_item' and b['item'][len('ITEM_'):] in STONE_CONST:
                    out.append((mp, b['item'][len('ITEM_'):], 'hidden'))
    elif src == 'crystal':
        maps_asm = fetch(CRYSTAL + 'data/maps/maps.asm', 'crystal_data_maps_maps.asm', refresh)
        names = sorted(set(re.findall(r'^\s*map (\w+),', maps_asm, re.M)))
        texts = fetch_all([(CRYSTAL + 'maps/%s.asm' % n, 'crystal_maps_%s.asm' % n)
                           for n in names], refresh)
        for n, text in zip(names, texts):
            for kind, it in re.findall(r'^\s*(itemball|hiddenitem) (\w+)', text, re.M):
                if it in STONE_CONST:
                    out.append((camel_to_const(n), it, 'ball' if kind == 'itemball' else 'hidden'))
    elif src == 'platinum':
        vis = fetch(PLATINUM + 'res/field/scripts/scripts_visible_items.s',
                    'platinum_visible_items.s', refresh)
        for label, it in re.findall(r'^VisibleItems_(\w+):\s*\n(?:.*\n){0,3}?\s*SetVar VAR_0x8008, ITEM_(\w+)',
                                    vis, re.M):
            if it in STONE_CONST:
                camel = label.rsplit('_', 1)[0]
                mp = re.sub(r'(?<=[0-9])(?=[A-Z][a-z])', '_', camel_to_const(camel))
                out.append((mp, it, 'ball'))
        hid = fetch(PLATINUM + 'include/data/field/hidden_items.h', 'platinum_hidden_items.h', refresh)
        for it, flag in re.findall(r'HIDDEN_ITEM_ENTRY\(ITEM_(\w+),[^)]*FLAG_OBTAINED_HIDDEN_(\w+)\)', hid):
            if it in STONE_CONST:
                if not flag.endswith('_' + it):
                    sys.exit('gen_wild: hidden %s flag %s does not end in its item' % (it, flag))
                out.append((flag[:-len(it) - 1], it, 'hidden'))
    return out


def decomp_stone_areas(areas, refresh=False):
    """{(area, stone): [where]} for the four decompiled regions (v3.84). A find
    on a map no area holds must be placed by the region's 'stones' table in
    tools/wild_areas.py -- an area name, or None with a reason -- or this
    refuses, so nothing is dropped by accident. A Safari area keeps its finds:
    there a stone comes with a catch (v3.85)."""
    found = {}
    for reg in WA.REGIONS:
        src = reg['source']
        if src not in GEN3 and src not in ('crystal', 'platinum'):
            continue
        names = {a['name']: i for i, a in enumerate(areas) if a['region'] == reg['region']}
        idx_of = {mp: i for i, a in enumerate(areas) if a['region'] == reg['region'] for mp in a['maps']}
        table = reg.get('stones', {})
        used = set()
        for mp, it, kind in stone_finds(src, refresh):
            if mp in table:
                used.add(mp)
                place = table[mp][0]
                if place is None:
                    continue
                if place not in names:
                    sys.exit('gen_wild: stones table names unknown area %r' % place)
                i = names[place]
            elif mp in idx_of:
                i = idx_of[mp]
            else:
                sys.exit('gen_wild: a %s on %s (%s), which no area holds: place it in %s\'s '
                         '\'stones\' table' % (it, mp, src, reg['source']))
            st = EVO_STONES.index(STONE_CONST[it])
            found.setdefault((i, st), []).append('%s %s' % (mp, kind))
        for mp in table:
            if mp not in used:
                sys.exit('gen_wild: stones table entry %s matches no find' % mp)
    return found


# Bulbapedia (v3.85): where each stone lies in the field, for the regions no
# decomp covers. Only the MediaWiki API answers scripted requests (the pages
# themselves return 403). Facts only -- place names -- never its prose.
BULBA = ('https://bulbapedia.bulbagarden.net/w/api.php?action=parse&page=%s'
         '&prop=wikitext&format=json&redirects=1')
BULBA_PAGE = {'fire-stone': 'Fire_Stone', 'water-stone': 'Water_Stone',
              'thunder-stone': 'Thunder_Stone', 'leaf-stone': 'Leaf_Stone',
              'moon-stone': 'Moon_Stone', 'sun-stone': 'Sun_Stone',
              'shiny-stone': 'Shiny_Stone', 'dusk-stone': 'Dusk_Stone',
              'dawn-stone': 'Dawn_Stone', 'ice-stone': 'Ice_Stone',
              'black-augurite': 'Black_Augurite'}
# A {{sup/N|TAG}} after a place says which versions have it there.
BULBA_TAG = {'C': {'C'}, 'DP': {'D', 'P'}, 'Pt': {'Pt'}, 'SM': {'S', 'M'},
             'USUM': {'US', 'UM'}, 'M': {'M'}, 'UM': {'UM'}, 'SUS': {'S', 'US'}}


def bulba_rows(text):
    """The rows of a stone page's acquisition tables: (games, field cell). The
    second column is where the item lies in the field (item balls and hidden
    items); the third (held items, Pickup, prizes) is never read."""
    out = []
    i = text.find('{{ItemAvailability/head')
    while i >= 0:
        ends = [x for x in (text.find('|}', i), text.find('{{ItemAvailability/foot', i)) if x >= 0]
        end = min(ends) if ends else len(text)
        for r in re.split(r'\n\|-[^\n]*', text[i:end])[1:]:
            cells = re.split(r'\n\|(?!\})', '\n' + r.strip('\n'))[1:]
            if len(cells) >= 2:
                out.append((tuple(re.findall(r'gameabbrev[0-9a-z]*\|([A-Za-z0-9]+)', cells[0])),
                            cells[1].strip()))
        i = text.find('{{ItemAvailability/head', end)
    return out


def split_top(seg):
    """Split a cell at its top-level commas and ' and ' (not inside [[ ]], {{ }}, ( ))."""
    parts, depth, cur, k = [], 0, '', 0
    while k < len(seg):
        c2 = seg[k:k + 2]
        if c2 in ('[[', '{{'):
            depth += 1; cur += c2; k += 2; continue
        if c2 in (']]', '}}'):
            depth -= 1; cur += c2; k += 2; continue
        if seg[k] == '(':
            depth += 1
        elif seg[k] == ')':
            depth -= 1
        if depth == 0 and (seg[k] == ',' or seg.startswith(' and ', k)):
            parts.append(cur)
            cur = ''
            k += 1 if seg[k] == ',' else 5
            continue
        cur += seg[k]
        k += 1
    parts.append(cur)
    return [p.strip() for p in parts if p.strip()]


def bulba_places(cell, versions, page):
    """The place names in a field cell that hold in `versions` (None = every
    version). A place with a note in brackets other than a count -- a gift, a
    reward -- is not a find, nor is a line of plain text."""
    out = []
    for seg in re.split(r'<br\s*/?>', cell):
        for part in split_top(seg):
            tags = re.findall(r'\{\{sup/\d\|([^}]*)\}\}', part)
            for t in tags:
                if t not in BULBA_TAG:
                    sys.exit('gen_wild: %s: unknown version tag %r' % (page, t))
            if tags and versions is not None and not set().union(*(BULBA_TAG[t] for t in tags)) & versions:
                continue
            bare = re.sub(r'\{\{sup/\d\|[^}]*\}\}', '', part)
            outside = re.sub(r'\[\[[^\]]*\]\]|\{\{[^}]*\}\}', '', bare)   # a link may hold brackets
            notes = re.findall(r'\(([^()]*)\)', outside)
            if any(not re.fullmatch(r'[\s×x0-9,]*', n) for n in notes):
                continue                          # (from Bill's grandfather), (reward for ...)
            for n in re.findall(r'\([^()]*\)', outside):
                bare = bare.replace(n, '')
            bare = bare.strip()
            m = (re.match(r'^(?:\[\[Route\]\]s )?\{\{rtn?\|(\d+)\|[^}]*\}\}$', bare) or
                 None)
            if m:
                out.append('Route ' + m.group(1)); continue
            m = re.match(r'^\{\{(?:ka|jo|ho|si|un|kl|al|ga|pa)\|([^}|]*)\}\}$', bare)
            if m:
                out.append(m.group(1)); continue
            m = re.match(r'^\{\{OBP\|([^}|]*)\|[^}]*\}\}$', bare) or re.match(r'^\{\{FB\|[^}|]*\|([^}|]*)\}\}$', bare)
            if m:
                out.append(m.group(1)); continue
            if re.match(r'^\{\{safari\|[^}]*\}\}$', bare):
                out.append('Safari Zone'); continue
            m = re.match(r'^\[\[([^\]|]*)(?:\|[^\]]*)?\]\]$', bare)
            if m:
                out.append(m.group(1)); continue
            if not bare.startswith(('[[', '{{')):
                continue                          # plain text: "Reward for registering ...", "Purchased by ..."
            sys.exit('gen_wild: %s: cannot read the place %r' % (page, part))
    return out


def norm_name(name):
    return re.sub(r'[^A-Z0-9]', '', name.upper().replace('É', 'E'))


def bulba_candidates(reg, areas, name):
    """The areas of `reg` whose maps a Bulbapedia place name names."""
    hits = set()
    slug = re.sub(r'[^a-z0-9]+', '-', name.lower().replace('é', 'e').replace("'", '')).strip('-')
    nn = norm_name(name)
    for i, a in enumerate(areas):
        if a['region'] != reg['region']:
            continue
        for mp in a['maps']:
            base = mp.split('/')[0]
            if reg['source'].startswith('pokeapi'):
                pre = base[:-len(slug) - 1] if base.endswith('-' + slug) else None
                if base == slug or pre in ('unova', 'kalos', 'alola', 'galar'):
                    hits.add(i)
            elif reg['source'] == 'pkhex-sv':
                if mp == name:
                    hits.add(i)
            else:
                mn = mp.replace('_', '')
                # ROUTE21 must not take ROUTE210; MTCORONET does take MTCORONET1FSOUTH
                if mn == nn or (mn.startswith(nn) and not (nn[-1].isdigit() and mn[len(nn)].isdigit())):
                    hits.add(i)
    return hits


def bulba_stone_areas(areas, refresh=False):
    """{region: {(area, stone): [place]}} from Bulbapedia, for every region with
    a 'bulba' entry. A place name that names no area, or more than one, must be
    placed by the entry's 'places' (an area name, a list of them, or None with a
    reason) or this refuses; an entry that matches nothing refuses too."""
    pages = {}
    for st, slug in enumerate(EVO_STONES):
        text = json.loads(fetch(BULBA % BULBA_PAGE[slug], 'bulba_%s.json' % BULBA_PAGE[slug],
                                refresh))['parse']['wikitext']['*']
        pages[st] = bulba_rows(text)
    out = {}
    for reg in WA.REGIONS:
        cfg = reg.get('bulba')
        if not cfg:
            continue
        names = {a['name']: i for i, a in enumerate(areas) if a['region'] == reg['region']}
        places = cfg.get('places', {})
        used = set()
        found = {}
        for st, rows in pages.items():
            for games, cell in rows:
                if games not in [tuple(g) for g in cfg['rows']]:
                    continue
                for name in bulba_places(cell, cfg.get('versions'), BULBA_PAGE[EVO_STONES[st]]):
                    key = name + '/' + EVO_STONES[st]       # one stone's spot in a big place
                    if key not in places:
                        key = name
                    if key in places:
                        used.add(key)
                        place = places[key][0]
                        if place is None:
                            continue
                        hit = set()
                        for pl in (place if isinstance(place, list) else [place]):
                            if pl not in names:
                                sys.exit('gen_wild: bulba places name unknown area %r' % pl)
                            hit.add(names[pl])
                    else:
                        hit = bulba_candidates(reg, areas, name)
                        if len(hit) != 1:
                            sys.exit('gen_wild: Bulbapedia\'s %s for %s names %d areas of region %d: '
                                     'place it in that region\'s bulba places'
                                     % (name, EVO_STONES[st], len(hit), reg['region']))
                    for i in hit:
                        found.setdefault((i, st), []).append(name)
        for name in places:
            if name not in used:
                sys.exit('gen_wild: bulba places entry %r matches no place' % name)
        out[reg['region']] = found
    return out


def stone_areas(areas, refresh=False):
    """(area, stone, [where]) for every area a stone is found in, sorted: the
    decomp's map scan for Kanto to Sinnoh, Bulbapedia for Unova onward (NOT
    VERIFIED). For the decomp regions Bulbapedia is read too and must agree,
    area for area, but for the differences each region's bulba 'known' lists
    with a reason -- that is what says the parser can be trusted elsewhere."""
    decomp = decomp_stone_areas(areas, refresh)
    bulba = bulba_stone_areas(areas, refresh)
    found = dict(decomp)
    for reg in WA.REGIONS:
        r = reg['region']
        if r not in bulba:
            continue
        b = bulba[r]
        if reg['source'] in GEN3 or reg['source'] in ('crystal', 'platinum'):
            d = {k for k in decomp if areas[k[0]]['region'] == r}
            known = reg['bulba'].get('known', {})
            seen = set()
            for k in sorted(d ^ set(b)):
                key = '%s %s' % (areas[k[0]]['name'], EVO_STONES[k[1]])
                if key not in known:
                    sys.exit('gen_wild: Bulbapedia and the decomp disagree on %s (%s): '
                             'fix the parser or list it in that region\'s bulba known'
                             % (key, 'decomp only' if k in d else 'Bulbapedia only'))
                seen.add(key)
            for key in known:
                if key not in seen:
                    sys.exit('gen_wild: bulba known %r is no longer a difference' % key)
        else:
            for k, where in b.items():
                found[k] = ['Bulbapedia: ' + w for w in where]
    return [(i, st, where) for (i, st), where in sorted(found.items())]


# The Safari rules each source plays by (wild.cpp's SAFARI_* enum, in order).
SAFARI_RULES = {'frlg': 0, 'emerald': 1, 'platinum': 2}


def safari_flee_rates(areas, refresh=False):
    """The games' own per-species Safari flee rates, for every species in a
    Safari area: FireRed's SpeciesInfo.safariZoneFleeRate (Kanto) and
    Platinum's safari_flee_rate (Sinnoh). Emerald has none -- its Safari starts
    every species alike. Returns [(dex, rules, rate)] for non-zero rates;
    anything missing reads 0 (FireRed's floor of 2, Platinum's rate 0)."""
    src_of = {r['region']: r['source'] for r in WA.REGIONS}
    want = {}
    for a in areas:
        if a['mode']:
            for dex, *_ in a['slots']:
                want.setdefault(src_of[a['region']], set()).add(dex)
    out = []
    if 'frlg' in want:
        text = fetch(FRLG + 'src/data/pokemon/species_info.h', 'frlg_species_info.h', refresh)
        rates = {}
        for m in re.finditer(r'\[SPECIES_(\w+)\]\s*=\s*\{(.*?)\n\s*\},', text, re.S):
            f = re.search(r'\.safariZoneFleeRate\s*=\s*(\d+)', m.group(2))
            if f and int(f.group(1)):
                rates[dex_of(m.group(1))] = int(f.group(1))
        if len(rates) < 20:
            sys.exit('gen_wild: only %d Safari flee rates in FireRed -- the parse broke' % len(rates))
        out += [(d, SAFARI_RULES['frlg'], rates[d]) for d in sorted(want['frlg']) if d in rates]
    if 'platinum' in want:
        for d in sorted(want['platinum']):
            slug = DEX[d - 1][1].replace('-', '_')
            data = json.loads(fetch(PLATINUM + 'res/pokemon/%s/data.json' % slug,
                                    'platinum_mon_%s.json' % slug, refresh))
            rate = data.get('safari_flee_rate')
            if rate is None:
                sys.exit('gen_wild: Platinum has no safari_flee_rate for %s' % slug)
            if rate:
                out.append((d, SAFARI_RULES['platinum'], rate))
    for src in want:
        if src not in SAFARI_RULES:
            sys.exit('gen_wild: a Safari area in %r, whose Safari rules are not ported' % src)
    return out


def scale(mix):
    """Probabilities -> integer weights summing to WEIGHT_TOTAL, largest
    remainder first, and never a present species rounded down to zero."""
    total = sum(mix.values())
    items = sorted(mix.items(), key=lambda kv: (-kv[1], kv[0]))
    raw = [(d, p / total * WEIGHT_TOTAL) for d, p in items]
    out = {d: max(1, int(x)) for d, x in raw}
    left = WEIGHT_TOTAL - sum(out.values())
    for d, x in sorted(raw, key=lambda dx: (-(dx[1] - int(dx[1])), dx[0])):
        if left <= 0:
            break
        out[d] += 1
        left -= 1
    while left < 0:   # only possible when many species were lifted to 1
        d = max(out, key=lambda k: (out[k], tuple(-x for x in k)))
        out[d] -= 1
        left += 1
    return sorted(out.items(), key=lambda kv: (-kv[1], kv[0]))


HIDDEN_LABEL = {'fishing': 'best rod', 'water': 'water mode', 'story': 'story lock'}
WHEN_NAME = {ANY: 'WILD_WHEN_ANY', MORN: 'WILD_WHEN_MORN', DAY: 'WILD_WHEN_DAY',
             NITE: 'WILD_WHEN_NITE', MORN | DAY: 'WILD_WHEN_MORN | WILD_WHEN_DAY',
             MORN | NITE: 'WILD_WHEN_MORN | WILD_WHEN_NITE',
             DAY | NITE: 'WILD_WHEN_DAY | WILD_WHEN_NITE'}


def emit(areas, legends, flee=(), fixed=(), swarm=(), stones=()):
    n_regions = len(DEX_REGIONS)
    o = []
    o.append('// GENERATED by tools/gen_wild.py -- do not edit. The hand-written half\n'
             '// is tools/wild_areas.py; the species, rates and floors come from the\n'
             '// games\' own data (the pret disassemblies). tools/verify_wild.py proves\n'
             '// this file still matches both. Design: docs/explore-plan.md.\n'
             '#pragma once\n#include <stdint.h>\n\n')
    o.append('#define WILD_WEIGHT_TOTAL %d   // each time band\'s weights in an area sum to this\n' % WEIGHT_TOTAL)
    o.append('#define WILD_GATE_CHAMPION %d  // ladder positions: 0 open, 1-8 badges, 13 champion\n' % WA.GATE_CHAMPION)
    o.append('#define WILD_WHEN_MORN 1\n#define WILD_WHEN_DAY 2\n#define WILD_WHEN_NITE 4\n'
             '#define WILD_WHEN_ANY 7\n')
    o.append('// Galar\'s weathers: one is drawn a day per area that has them (wildAreaWeather()).\n')
    for i, w in enumerate(WEATHERS):
        o.append('#define WILD_WX_%s %d\n' % (w[len('weather-'):].replace('-', '_').upper(), i))
    o.append('#define WILD_WX_COUNT %d\n' % len(WEATHERS))
    o.append('#define WILD_WX_AVG 0x%X   // WildSlot::wx bit: the all-weather average (no clock set)\n' % WX_AVG)
    o.append('#define WILD_WX_ANY 0x%X   // WildSlot::wx of an area without weather\n' % WX_ANY)
    o.append('#define WILD_LEGEND_ROAMS 1   // WildLegend::flags: met anywhere in its region\n')
    o.append('#define WILD_FIXED_SHINY 1    // WildFixed::flags: always shiny, repeats too\n')
    o.append('#define WILD_MODE_NORMAL 0    // WildArea::mode: a fight with your team\n')
    o.append('#define WILD_MODE_SAFARI 1    // no team: Safari Balls and the game\'s own items\n')
    o.append('#define WILD_REGIONS %d       // real regions, REGIONS order (no ALL)\n\n' % n_regions)
    o.append('struct WildSlot {\n'
             '  int16_t dex;       // NOT uint8_t -- see CLAUDE.md trap 2\n'
             '  uint16_t weight;   // share of WILD_WEIGHT_TOTAL in each band it is in\n'
             '  uint8_t when;      // WILD_WHEN_* bits\n'
             '  uint8_t floor;     // lowest level it may appear at, 0 = none\n'
             '  uint8_t gate;      // ladder position that lets it appear: the best rod, 0 = open\n'
             '  uint16_t wx;       // bit WILD_WX_* when met in that weather, WILD_WX_AVG in the average\n'
             '};\n'
             'struct WildArea {\n'
             '  const char *name;\n'
             '  uint8_t region;    // REGIONS index\n'
             '  uint8_t gate;      // ladder position that opens it\n'
             '  uint16_t first;    // into WILD_SLOTS\n'
             '  uint16_t count;    // NOT uint8_t: Glaseado Mountain alone has 300+\n'
             '  uint8_t lvMin, lvMax;  // the band, from the gym ladder (trainers.h)\n'
             '  uint16_t wxMask;   // the weathers it has (bit WILD_WX_*), 0 = none\n'
             '  uint8_t mode;      // WILD_MODE_*\n'
             '};\n'
             '// The games\' Safari flee rates for the species their Safari areas hold:\n'
             '// FireRed\'s safariZoneFleeRate, Platinum\'s safari_flee_rate.\n'
             'struct WildSafariFlee {\n'
             '  int16_t dex;\n'
             '  uint8_t rules;     // SAFARI_* (wild.h): whose rate it is\n'
             '  uint8_t rate;\n'
             '};\n'
             '// APPEND-ONLY: the save stores a legendary by its index here.\n'
             'struct WildLegend {\n'
             '  int16_t dex;\n'
             '  uint16_t area;     // its home, into WILD_AREAS -- NOT uint8_t: nine regions pass 255\n'
             '  uint8_t level;     // the level the game fights it at, read from its script\n'
             '  uint8_t gate;      // ladder position that lets it appear (at or after its area\'s)\n'
             '  uint8_t flags;     // WILD_LEGEND_ROAMS\n'
             '  uint8_t needFirst, needCount;  // WILD_LEGEND_NEEDS: all caught first\n'
             '};\n'
             '// APPEND-ONLY: the save stores a fixed one-off by its index here (v3.77).\n'
             'struct WildFixed {\n'
             '  int16_t dex;\n'
             '  uint16_t area;     // where it stands, into WILD_AREAS\n'
             '  uint8_t level;     // read from its script\n'
             '  uint8_t gate;      // ladder position that lets it appear\n'
             '  uint8_t flags;     // WILD_FIXED_SHINY\n'
             '  uint8_t days;      // weekdays it is there, bit 0 = Sunday; 0x7F = every day\n'
             '};\n'
             '// A region\'s swarms (v3.78): one a day, by the day hash. Not saved.\n'
             'struct WildSwarm {\n'
             '  int16_t dex;\n'
             '  uint16_t area;     // where it swarms, into WILD_AREAS\n'
             '  uint16_t share;    // per mille of that area\'s encounters it takes over\n'
             '  uint8_t gate;      // ladder position it waits for (the rod, the National Dex)\n'
             '  uint8_t floor;     // lowest level it may appear at, 0 = none\n'
             '};\n'
             '// Where the games leave an evolution stone (v3.84): an item ball or a\n'
             '// hidden item on a map of this area. Sorted by area; stone = EVO_STONES index.\n'
             'struct WildStone {\n'
             '  uint16_t area;\n'
             '  uint8_t stone;\n'
             '};\n\n')
    o.append('static const WildSlot WILD_SLOTS[] = {\n')
    first = 0
    spans = []
    for a in areas:
        o.append('  // %s\n' % a['name'])
        for (dex, w, when, floor, gate), wx in zip(a['slots'], a['slot_wx']):
            o.append('  { %d, %d, %s, %d, %d, %s },  // %s%s\n'
                     % (dex, w, WHEN_NAME[when], floor, gate,
                        'WILD_WX_ANY' if wx == WX_ANY else '0x%03X' % wx, DEX[dex - 1][2],
                        ', ' + HIDDEN_LABEL[a['hidden'][gate]] if gate else ''))
        spans.append((first, len(a['slots'])))
        first += len(a['slots'])
    o.append('};\n#define WILD_SLOT_COUNT %d\n\n' % first)
    o.append('static const WildArea WILD_AREAS[] = {\n')
    for a, (f, c) in zip(areas, spans):
        if c > 0xFFFF:
            sys.exit('gen_wild: area %r has %d slots, past uint16_t' % (a['name'], c))
        o.append('  { "%s", %d, %d, %d, %d, %d, %d, 0x%03X, %s },\n'
                 % (a['name'], a['region'], a['gate'], f, c, a['band'][0], a['band'][1],
                    sum(1 << WEATHERS.index(w) for w in a['weathers']),
                    'WILD_MODE_SAFARI' if a['mode'] else 'WILD_MODE_NORMAL'))
    if len(areas) >= 0xFFFF:
        sys.exit('gen_wild: %d areas -- 0xFFFF is the no-area sentinel' % len(areas))
    o.append('};\n#define WILD_AREA_COUNT %d\n\n' % len(areas))
    o.append('// Each region\'s slice of WILD_AREAS (first, count); count 0 = no areas yet,\n'
             '// and that region keeps the old region-wide pool.\n')
    o.append('static const uint16_t WILD_REGION_AREAS[WILD_REGIONS][2] = {\n')
    for r in range(n_regions):
        idx = [i for i, a in enumerate(areas) if a['region'] == r]
        if idx and idx != list(range(idx[0], idx[0] + len(idx))):
            sys.exit('gen_wild: region %d areas are not contiguous' % r)
        o.append('  { %d, %d },  // %s\n' % (idx[0] if idx else 0, len(idx), DEX_REGIONS[r][0]))
    o.append('};\n\n')
    needs, spans = [], []
    for lg in legends:
        spans.append((len(needs) if lg['needs'] else 0, len(lg['needs'])))
        needs += lg['needs']
    if len(needs) > 255:
        sys.exit('gen_wild: %d legend needs, past uint8_t' % len(needs))
    o.append('// Legendaries that must all be caught before another appears, by index\n'
             '// into WILD_LEGENDS (WildLegend::needFirst/needCount).\n')
    o.append('static const uint8_t WILD_LEGEND_NEEDS[] = {%s };\n'
             % (','.join(' %d' % i for i in needs) or ' 0'))
    o.append('#define WILD_LEGEND_NEEDS_COUNT %d\n\n' % len(needs))
    o.append('static const WildLegend WILD_LEGENDS[] = {\n')
    for lg, (nf, nc) in zip(legends, spans):
        o.append('  { %d, %d, %d, %d, %s, %d, %d },  // %s, %s%s%s\n'
                 % (lg['dex'], lg['area'], lg['level'], lg['gate'],
                    'WILD_LEGEND_ROAMS' if lg['roams'] else '0', nf, nc,
                    DEX[lg['dex'] - 1][2], areas[lg['area']]['name'],
                    ', roams' if lg['roams'] else '',
                    ', after %d caught' % nc if nc else ''))
    o.append('};\n#define WILD_LEGEND_COUNT %d\n\n' % len(legends))
    o.append('static const WildFixed WILD_FIXED[] = {\n')
    for f in fixed:
        o.append('  { %d, %d, %d, %d, %s, 0x%02X },  // %s, %s%s%s\n'
                 % (f['dex'], f['area'], f['level'], f['gate'],
                    'WILD_FIXED_SHINY' if f['shiny'] else '0', f['days'],
                    DEX[f['dex'] - 1][2], areas[f['area']]['name'],
                    ', shiny' if f['shiny'] else '',
                    '' if f['days'] == 0x7F else ', ' + '/'.join(
                        d for i, d in enumerate(WEEKDAYS) if f['days'] >> i & 1)))
    if not fixed:
        o.append('  { 0, 0, 1, 0, 0, 0 },\n')
    o.append('};\n#define WILD_FIXED_COUNT %d\n\n' % len(fixed))
    o.append('static const WildSwarm WILD_SWARMS[] = {\n')
    for s in swarm:
        o.append('  { %d, %d, %d, %d, %d },  // %s, %s (%s)\n'
                 % (s['dex'], s['area'], s['share'], s['gate'], s['floor'],
                    DEX[s['dex'] - 1][2], areas[s['area']]['name'], s['map']))
    if not swarm:
        o.append('  { 0, 0, 0, 0, 0 },\n')
    o.append('};\n#define WILD_SWARM_COUNT %d\n\n' % len(swarm))
    o.append('static const WildStone WILD_STONES[] = {\n')
    for a, st, where in stones:
        o.append('  { %d, %d },  // %s, %s (%s)\n'
                 % (a, st, areas[a]['name'], EVO_STONES[st].upper(), ', '.join(where)))
    if not stones:
        o.append('  { 0, 0 },\n')
    o.append('};\n#define WILD_STONE_COUNT %d\n\n' % len(stones))
    o.append('static const WildSafariFlee WILD_SAFARI_FLEE[] = {\n')
    for dex, rules, rate in flee:
        o.append('  { %d, %d, %d },  // %s\n' % (dex, rules, rate, DEX[dex - 1][2]))
    o.append('};\n#define WILD_SAFARI_FLEE_COUNT %d\n' % len(flee))
    return ''.join(o)


def check(areas):
    for a in areas:
        n = a['name']
        if len(n) > WA.NAME_MAX or not n.isascii() or n != n.upper():
            sys.exit('gen_wild: area name %r must be upper-case ASCII, <= %d'
                     % (n, WA.NAME_MAX))
        if a['gate'] not in tuple(range(9)) + (WA.GATE_CHAMPION,):
            sys.exit('gen_wild: area %r has gate %r' % (n, a['gate']))
        ctxs = [WX_AVG] + [1 << WEATHERS.index(w) for w in a['weathers']] if a['weathers'] else [WX_ANY]
        for when in BANDS:
            for c in ctxs:
                if sum(w for (_d, w, wh, _f, _g), x in zip(a['slots'], a['slot_wx'])
                       if wh & when and x & c) != WEIGHT_TOTAL:
                    sys.exit('gen_wild: area %r band %d weather %#x does not sum to %d'
                             % (n, when, c, WEIGHT_TOTAL))


def main():
    refresh = '--refresh' in sys.argv
    areas, legends = build(refresh)
    check(areas)
    fixed = fixed_encounters(areas, refresh)
    swarm = swarms(areas, refresh)
    stones = stone_areas(areas, refresh)
    text = emit(areas, legends, safari_flee_rates(areas, refresh), fixed, swarm, stones)
    with open(OUT, 'w') as f:
        f.write(text)
    print('wrote %s: %d areas, %d slots, %d legendaries, %d fixed, %d swarms, %d stone areas'
          % (os.path.relpath(OUT, ROOT), len(areas),
             sum(len(a['slots']) for a in areas), len(legends), len(fixed), len(swarm),
             len(stones)))


if __name__ == '__main__':
    main()
