#!/bin/bash
# Takes the site's screen shots (site/assets/shots/*.png) from the Web
# simulator: build it first (sim/build.sh). The scenes are in scenes/: a
# script and the actions (touches, MIDI in, when to shoot) for shoot.mjs.
# perform and filters load the bundled plugins from examples/plugins.
#   tools/site_shots/run.sh            # every scene
#   tools/site_shots/run.sh keys live  # some
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$root/site/assets/shots"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$out"

scenes=("$@")
[ ${#scenes[@]} -eq 0 ] && scenes=(sequencer keys perform xypad tombola live filters patch)

for s in "${scenes[@]}"; do
  case "$s" in
    perform)   # the bundled Perform layout, as UI mode loads it
      { echo '$midori_mode = :ui'
        echo 'UI::MIDIDevices.midi_out ||= MIDIDevices.amy || MIDIDevices.sam2695'
        cat "$root/examples/plugins/perform.rb" "$here/scenes/perform_tail.rb"; } > "$tmp/$s.rb" ;;
    filters)   # the bundled filters, chained with the site's velocity.rb
      cat "$root/examples/plugins/chord.rb" "$root/examples/plugins/arp.rb" \
          "$root/examples/plugins/channel.rb" "$here/scenes/filters_tail.rb" > "$tmp/$s.rb" ;;
    patch)     # a keyboard and a synth as Web MIDI ports, a computer on USB-C
      cat "$root/examples/plugins/chord.rb" "$here/scenes/patch.rb" > "$tmp/$s.rb" ;;
    *) cp "$here/scenes/$s.rb" "$tmp/$s.rb" ;;
  esac
  env=()
  [ "$s" = patch ] && env=(PORTS='Keyboard:i,Synth:io' CONNECT=1)
  (cd "$out" && env "${env[@]}" node "$here/shoot.mjs" tab5 "$tmp/$s.rb" "$here/scenes/$s.json") | grep -E 'error|Error|shot' || true
done
