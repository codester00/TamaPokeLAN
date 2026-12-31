#!/bin/bash
# Headless tests. They compile the REAL firmware sources against the emulator's
# hardware stubs, so they assert against Pet/Party/Combatant themselves rather
# than restating their rules -- a harness that re-implements a formula only
# proves the transcription.
#
#   bash tools/emu/tests/run.sh          # everything
#   bash tools/emu/tests/run.sh battle   # just the ones matching "battle"
#
# Two of these exist because nothing else can catch what they catch:
#   flush_test  -- a screen that never calls gfx->flush() leaves the panel
#                  frozen, and headless screenshots CANNOT see it: --shot reads
#                  gfx->buffer() straight out and never consults frameReady.
#                  The training submenu shipped frozen exactly this way.
#   i18n_test   -- STRINGS is positional; a short language row is zero-padded by
#                  the compiler with no diagnostic, silently shifting every
#                  string after the gap in that language only.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
EMU="$(cd "$HERE/.." && pwd)"
ROOT="$(cd "$EMU/../.." && pwd)"
FILTER="${1:-}"
SPRITE_DIR="$ROOT/tools/sdcard/mons"

command -v sdl2-config >/dev/null || { echo "SDL2 not found (brew install sdl2)" >&2; exit 1; }

# sketch.cpp + proto.h come from the normal build; this also proves the emulator
# still compiles before anything is tested against it
OUT="$(mktemp -d)"
OUT_FW="$OUT/firmware.log"
trap 'rm -rf "$OUT"' EXIT

bash "$EMU/build.sh" >/dev/null

# The emulator generates proto.h with every prototype at the top, so it will
# happily compile a sketch that arduino-cli rejects for using a function before
# it is declared. That shipped once. If arduino-cli is installed, the firmware
# build is the one that decides.
if command -v arduino-cli >/dev/null; then
  # arduino-cli needs the folder named after the .ino; any other name fails as
  # "main file missing", which the check below would report as broken code.
  if [ "$(basename "$ROOT")" != "TamaPoke" ]; then
    echo "=== the checkout is '$(basename "$ROOT")'; arduino-cli needs it named TamaPoke"
    echo "    rename it, or run through a symlink:  ln -s \"$ROOT\" ../TamaPoke"
    exit 1
  fi
  FQBN="esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB"
  # Compiled as "." from inside the folder: given an absolute path, arduino-cli
  # resolves symlinks, and a checkout reached through a TamaPoke symlink then
  # fails the folder-name rule all over again.
  if ! (cd "$ROOT" && arduino-cli compile --fqbn "$FQBN" .) >/dev/null 2>"$OUT_FW"; then
    echo "=== THE FIRMWARE DOES NOT COMPILE (the emulator does; that is not the same thing)"
    grep -i error "$OUT_FW" | head -5 || tail -5 "$OUT_FW"
    exit 1
  fi
fi

# The browser half of the save backup. It is JavaScript, so it cannot run in the
# C++ harness below -- and it went untested for exactly that reason while the
# firmware side had two suites. Gated on node being present, the same way the
# arduino-cli check above is, so a machine without it still runs everything else.
if command -v node >/dev/null; then
  echo "=== check_savefile (web/savefile.js)"
  node "$ROOT/tools/check_savefile.mjs" || { echo "    ^ check_savefile FAILED"; exit 1; }
else
  echo "=== check_savefile: SKIPPED (node not installed)"
fi

# The player's guide: its tables are generated from the firmware's own data, so
# a rule or a price that changed without re-running tools/gen_guide.py fails here.
echo "=== gen_guide --check (docs/players-guide)"
python3 "$ROOT/tools/gen_guide.py" --check || { echo "    ^ the guide is stale: python3 tools/gen_guide.py"; exit 1; }

# arrays, not a string: the sprite dir has to reach the compiler still quoted,
# and passing these through eval silently strips them
CORE=("$ROOT/gbsynth.cpp" "$ROOT/musicplay.cpp" "$ROOT/pet.cpp" "$ROOT/i18n.cpp" "$ROOT/party.cpp" "$ROOT/battle.cpp" "$ROOT/link.cpp" "$ROOT/trade.cpp" "$ROOT/save.cpp" "$ROOT/inventory.cpp" "$ROOT/wild.cpp" "$ROOT/pp.cpp" "$ROOT/gamecorner.cpp" "$ROOT/gauntlet.cpp" "$ROOT/tournament.cpp" "$ROOT/hall.cpp" "$ROOT/surf.cpp" "$ROOT/pcstore.cpp" "$EMU/pcfs_host.cpp" "$EMU/nvsinfo_stub.cpp")
FLAGS=(-std=c++17 -O1 -w -I"$EMU" -I"$ROOT" -DSPRITE_DIR="\"$SPRITE_DIR\"")

# these drive setup()/loop()/render(), so they need the sketch itself
needs_sketch() { case "$1" in musicui_test|touch_test|lantap_test|flush_test|joy_test|anim_test|swipe_test|lan_test|console_test|hit_test|starter_test|release_test|focus_test|explore_test|uid_test|tradeevo_test|cord_test|trade_ui_test|catch_test|minigame_test|avatar_test|blackout_test|legendui_test|gymdiff_test|tm_test|pp_test|gamecorner_ui_test|surfui_test|lanfight_test|trainscale_test|codes_test|cheats_test|pcmig_test|pcui_test|indoor_test|pcdown_test|sketch_test|pickorder_test|battlebag_test|levelbar_test|safari_test|fixed_test|swarm_test|prize_test|gender_test|stone_test|branch_test|stonedrop_test|timerwrap_test|dexnav_test|dexfill_test|sell_test|items_test|ppup_test|learnhide_test|league_test|cleanup_test|rimswipe_test|plaza_test|faintpick_test|lanpick_test|zone_test|gauntlet_test|aiswitch_test|tour_test|bhall_test|zoneprize_test|zonetune_test|hpbar_test|runloss_test|chargemove_test|clockday_test|runaway_ui_test|party6_test|masterask_test|oneoff_test|martqty_test|pickpp_test|btlether_test) return 0;; *) return 1;; esac; }

# and these are standalone: gbsynth.cpp has no Arduino dependency at all, which
# is the point of it -- linking the game core in would only demand stubs for
# symbols the test never calls.
standalone() { case "$1" in synth_test|palette_test|surf_test|music_test) return 0;; *) return 1;; esac; }

# sprite_test drives PmdMon straight off the sprite directory, so it needs the
# host's SD stubs but none of the sketch
needs_host() { case "$1" in sprite_test) return 0;; *) return 1;; esac; }

pass=0; fail=0; skip=0
for src in "$HERE"/*_test.cpp; do
  name="$(basename "$src" .cpp)"
  [ -n "$FILTER" ] && [[ "$name" != *"$FILTER"* ]] && continue
  if [ "$name" = sprite_test ] && [ ! -d "$SPRITE_DIR" ]; then
    echo "=== sprite_test: SKIPPED (generate tools/sdcard/mons with tools/pack_pmd.py)"
    skip=$((skip+1))
    continue
  fi
  extra=()
  needs_sketch "$name" && extra=("$EMU/sketch.cpp" "$EMU/host_impl.cpp" "$EMU/font.cpp" "$EMU/clock.cpp")
  needs_host "$name" && extra=("$EMU/host_impl.cpp" "$EMU/font.cpp")
  srcs=("${CORE[@]}")
  standalone "$name" && srcs=("$ROOT/gbsynth.cpp" "$ROOT/musicplay.cpp" "$ROOT/surf.cpp")
  # every test starts from a clean NVS so one cannot leak state into the next
  rm -f "$OUT/tamapoke.nvs"
  if ! g++ "${FLAGS[@]}" -o "$OUT/$name" "$src" "${srcs[@]}" "${extra[@]}" 2>"$OUT/$name.log"; then
    echo "=== $name: DID NOT COMPILE"; tail -5 "$OUT/$name.log"; fail=$((fail+1)); continue
  fi
  echo "=== $name"
  # pipefail matters: piping the test through grep would otherwise report
  # grep's exit status and every failure would be counted as a pass
  if (cd "$OUT" && set -o pipefail && "./$name" 2>&1 | grep -vE '^(TamaPoke fw|emu:|RTC )'); then
    pass=$((pass+1))
  else
    echo "    ^ $name FAILED"
    fail=$((fail+1))
  fi
done

echo
echo "suites passed: $pass, failed: $fail, skipped: $skip"
[ "$fail" -eq 0 ]
