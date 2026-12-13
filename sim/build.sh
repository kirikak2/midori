#!/bin/bash
# Builds the simulator: PicoRuby (libmruby.a) + the C/C++ half
# (libmidori_sim.a) -> web/wasm/midori-sim-<board>.{js,wasm}
#
#   sim/build.sh                 # every board (tab5 cores3 corep4x); loads emsdk itself if emcc is not on PATH
#   BOARDS=cores3 sim/build.sh   # one board
#
# The screen's size and layout are compile-time (main/ui/ui_common.h), so each
# board is a wasm of its own; libmruby.a (the Ruby side) is shared.
set -euo pipefail

# Emscripten: use the one on PATH, else load emsdk ($EMSDK, then ~/emsdk)
if ! command -v emcc >/dev/null 2>&1; then
  for d in "${EMSDK:-}" "$HOME/emsdk"; do
    if [[ -n "$d" && -f "$d/emsdk_env.sh" ]]; then
      # shellcheck disable=SC1091
      source "$d/emsdk_env.sh" >/dev/null 2>&1
      break
    fi
  done
  command -v emcc >/dev/null 2>&1 || {
    echo "emcc not found: install emsdk (https://emscripten.org) or set EMSDK" >&2
    exit 1
  }
fi
SIM=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$SIM/.." && pwd)
BOARDS=${BOARDS:-${BOARD:-tab5 cores3 corep4x}}
PICORUBY=$ROOT/components/midori-runtime/picoruby
LIBMRUBY=$PICORUBY/build/midori-sim/lib/libmruby.a

# rake does not notice a changed gem mrblib (the same as the device build,
# CLAUDE.md): drop the build of a MIDoRI gem whose mrblib or binding is newer
# than libmruby.a, so rake makes it again
if [[ -f "$LIBMRUBY" ]]; then
  for gem in "$ROOT"/mrbgems/picoruby-*; do
    name=$(basename "$gem")
    [[ -d "$PICORUBY/build/midori-sim/mrbgems/$name" ]] || continue
    if [[ -n $(find "$gem/mrblib" "$gem/src" -newer "$LIBMRUBY" -type f 2>/dev/null | head -1) ]]; then
      rm -rf "$PICORUBY/build/midori-sim/mrbgems/$name"
    fi
  done
fi
(cd "$PICORUBY" && MRUBY_CONFIG=$SIM/build_config/midori-sim.rb rake -m -j8 "$LIBMRUBY" >/dev/null)
OUT=$SIM/web/wasm
mkdir -p "$OUT"
for BOARD in $BOARDS; do
  BOARD=$BOARD "$SIM/build_c.sh" >/dev/null

  EXPORTS='["_picorb_init","_picorb_create_task","_picorb_create_task_with_filename","_mrb_tick_wasm","_mrb_run_step","_mrb_run_step_status","_mrb_gc_scheduler_pending_wasm","_malloc","_free",
  "_sim_boot","_sim_frame","_sim_touch","_sim_rtos_poll","_sim_screen_width","_sim_screen_height",
  "_sim_midi_in","_sim_midi_connect","_web_midi_port","_web_midi_connected","_web_midi_in","_sim_amy_render","_sim_amy_running","_sim_amy_sample_rate","_sim_amy_block_size","_sim_scripts_clear","_sim_scripts_add","_sim_scripts_done","_sim_set_current_script"]'
  em++ -g0 -O2 \
    -fwasm-exceptions -sSUPPORT_LONGJMP=wasm \
    -sWASM=1 -sEXPORT_ES6=1 -sMODULARIZE=1 -sEXPORT_NAME=createMidoriSim \
    -sEXPORTED_RUNTIME_METHODS='["ccall","cwrap","UTF8ToString","stringToUTF8","lengthBytesUTF8","HEAPU8","HEAPU16","HEAP16","HEAP32","FS"]' \
    -sEXPORTED_FUNCTIONS="$(echo $EXPORTS | tr -d '\n ')" \
    -sINITIAL_MEMORY=64MB -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=2MB \
    -sENVIRONMENT=web,node -sWASM_ASYNC_COMPILATION=1 \
    -sERROR_ON_UNDEFINED_SYMBOLS=1 \
    --no-entry \
    -Wl,--whole-archive "$SIM/out/$BOARD/libmidori_sim.a" -Wl,--no-whole-archive "$LIBMRUBY" \
    -o "$OUT/midori-sim-$BOARD.js"
  # Ruby the page runs before the user's script: BoardConfig, the part of
  # main_task_base.rb shared with the device, the hardware gems' stand-ins
  # (sim_hardware.rb: mock GPIO pins and I2C bus, then picoruby-gpio's own
  # Ruby and the DFRobot encoder's own driver over them), then the
  # simulator's start-up
  MARK='# ---- The MIDoRI simulator (sim/build.sh) takes this file up to here'
  {
    cat "$SIM/mrblib/board_config_$BOARD.rb"
    sed "/^$(printf '%s' "$MARK" | sed 's/[][\/.*^$]/\\&/g')/q" "$ROOT/components/midori-runtime/mrblib/main_task_base.rb"
    cat "$SIM/mrblib/sim_hardware.rb"
    cat "$ROOT"/components/midori-runtime/picoruby/mrbgems/picoruby-gpio/mrblib/*.rb
    cat "$ROOT"/mrbgems/picoruby-dfrobot_rotary_encoder/mrblib/*.rb
    cat "$SIM/mrblib/sim_boot.rb"
  } > "$OUT/sim_boot-$BOARD.rb"
  grep -q "$MARK" "$OUT/sim_boot-$BOARD.rb" || { echo "marker not found in main_task_base.rb" >&2; exit 1; }
  for f in sim_ui.rb sim_script.rb sim_tail.rb; do cp "$SIM/mrblib/$f" "$OUT/$f"; done
done
# The page fetches every file with ?v=<this id> (web/device.js)
printf '{"id":"%s"}\n' "$(date +%Y%m%d%H%M%S)-$$" > "$OUT/build.json"

# The repository's plugins (examples/plugins, with lib/), loaded at every
# start as from the device's /sd/plugins unless the page starts with a
# connected MIDoRI's files (web/device.js). plugins.json lists the paths.
PL="$OUT/plugins"
rm -rf "$PL" && mkdir -p "$PL"
(cd "$SIM/../examples/plugins" && find . -name '*.rb' ! -name '_*' | sed 's|^\./||' | sort) > "$PL/list.txt"
while read -r f; do mkdir -p "$PL/$(dirname "$f")"; cp "$SIM/../examples/plugins/$f" "$PL/$f"; done < "$PL/list.txt"
ruby -rjson -e 'puts JSON.generate(File.readlines(ARGV[0], chomp: true))' "$PL/list.txt" > "$OUT/plugins.json"
rm "$PL/list.txt"
echo "plugins: $(ruby -rjson -e 'puts JSON.parse(File.read(ARGV[0])).size' "$OUT/plugins.json") -> $PL"

# The repository's examples for the page's Examples menu (web/examples/,
# index.json: file and title, the first comment line)
EX="$SIM/web/examples"
rm -rf "$EX" && mkdir -p "$EX"
cp "$SIM/../examples/"*.rb "$EX/"
ruby -rjson -e '
  list = Dir[File.join(ARGV[0], "*.rb")].sort.map do |f|
    first = File.foreach(f).find { |l| l.start_with?("#") } || ""
    { file: File.basename(f), title: first.sub(/\A#\s*/, "").strip }
  end
  File.write(File.join(ARGV[0], "index.json"), JSON.pretty_generate(list) + "\n")
' "$EX"
echo "examples: $(ls "$EX"/*.rb | wc -l) -> $EX"

# The licenses of what the pages carry (web/licenses.txt): from the files in
# the tree and in Emscripten (its runtime, musl and libc++ are in the wasm);
# LovyanGFX's and CodeMirror's texts are kept in sim/licenses/
ROOT="$SIM/.."
EMDIR=$(dirname "$(command -v emcc)")
section() {   # title, file
  [ -f "$2" ] || { echo "license file missing: $2" >&2; exit 1; }
  printf '\n\n==============================================================================\n%s\n==============================================================================\n\n' "$1"
  cat "$2"
}
{
  echo "The MIDoRI simulator and designer, and what they are built from."
  echo "Each part below is under its own license."
  section "MIDoRI (the simulator, main/ui, the MIDoRI gems)" "$ROOT/LICENSE"
  section "PicoRuby" "$ROOT/components/midori-runtime/picoruby/LICENSE"
  section "mruby" "$ROOT/components/midori-runtime/picoruby/mrbgems/picoruby-mruby/lib/mruby/LICENSE"
  section "M5GFX" "$ROOT/managed_components/m5stack__m5gfx/LICENSE"
  section "LovyanGFX" "$SIM/licenses/LovyanGFX.txt"
  section "Adafruit GFX fonts (in M5GFX: src/lgfx/Fonts/GFXFF; glyphs from GNU FreeFont)" "$ROOT/managed_components/m5stack__m5gfx/src/lgfx/Fonts/GFXFF/license.txt"
  section "AMY" "$ROOT/mrbgems/picoruby-amy/lib/amy/LICENSE"
  section "CodeMirror 6 (web/vendor/codemirror.js; packages and versions in its header)" "$SIM/licenses/CodeMirror.txt"
  section "Emscripten (the runtime)" "$EMDIR/LICENSE"
  section "musl libc (in Emscripten)" "$EMDIR/system/lib/libc/musl/COPYRIGHT"
  section "libc++ (in Emscripten)" "$EMDIR/system/lib/libcxx/LICENSE.TXT"
  section "libc++abi (in Emscripten)" "$EMDIR/system/lib/libcxxabi/LICENSE.TXT"
  section "compiler-rt (in Emscripten)" "$EMDIR/system/lib/compiler-rt/LICENSE.TXT"
} > "$SIM/web/licenses.txt"
echo "licenses: $SIM/web/licenses.txt"
ls -la "$OUT"/midori-sim-*.wasm "$OUT"/sim_*.rb
