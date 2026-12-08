#!/bin/bash
# Takes the site's screen shots (site/assets/shots/*.png) from the Web
# simulator: build it first (sim/build.sh). The scenes are in scenes/: a
# script and the actions (touches, MIDI in, when to shoot) for shoot.mjs.
# scenes/*.rb are the landing page's, scenes/ref/*.rb the reference's (each
# runs its section's code example). perform and filters load the bundled
# plugins from examples/plugins; home is UI mode's Home (sim/test/node_modes.mjs).
#   tools/site_shots/run.sh                 # every scene
#   tools/site_shots/run.sh keys ref/keys   # some
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$root/site/assets/shots"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$out"

scenes=("$@")
if [ ${#scenes[@]} -eq 0 ]; then
  scenes=(sequencer keys perform xypad tombola live filters patch
          ref/home ref/pads ref/knobs ref/xypad ref/keys ref/tempo ref/amy ref/layout ref/midi_devices ref/filters)
fi

for s in "${scenes[@]}"; do
  if [ "$s" = ref/home ]; then   # UI mode, not a script
    node "$root/sim/test/node_modes.mjs" ui "$out/ref-home.png" >/dev/null && echo "shot ref-home.png"
    continue
  fi
  name=$(basename "$s")
  case "$s" in
    perform)   # the bundled Perform layout, as UI mode loads it
      { echo '$midori_mode = :ui'
        echo 'UI::MIDIDevices.midi_out ||= MIDIDevices.amy || MIDIDevices.sam2695'
        cat "$root/examples/plugins/perform.rb" "$here/scenes/perform_tail.rb"; } > "$tmp/$name.rb" ;;
    filters)   # the bundled filters, chained with the site's velocity.rb
      cat "$root/examples/plugins/chord.rb" "$root/examples/plugins/arp.rb" \
          "$root/examples/plugins/channel.rb" "$here/scenes/filters_tail.rb" > "$tmp/$name.rb" ;;
    patch)     # a keyboard and a synth as Web MIDI ports, a computer on USB-C
      cat "$root/examples/plugins/chord.rb" "$here/scenes/patch.rb" > "$tmp/$name.rb" ;;
    *) cp "$here/scenes/$s.rb" "$tmp/$name.rb" ;;
  esac
  # Fake Web MIDI ports (PORTS) and the page's MIDI roles to connect
  # (CONNECT: 0 USB host = a keyboard, 1 USB device = a computer)
  env=(X=1)
  case "$s" in
    patch)            env=(PORTS='Keyboard:i,Synth:io' CONNECT=1) ;;
    ref/keys|ref/amy) env=(PORTS= CONNECT=0) ;;
    ref/tempo)        env=(PORTS= CONNECT=1) ;;
    ref/midi_devices) env=(PORTS= CONNECT=0,1) ;;
    ref/*)            env=(PORTS=) ;;
  esac
  (cd "$out" && env "${env[@]}" node "$here/shoot.mjs" tab5 "$tmp/$name.rb" "$here/scenes/$s.json") | grep -E 'error|Error|shot' || true
done
