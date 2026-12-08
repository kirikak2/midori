# The layout of the site's /sd/plugins/live.rb (site/index.html, "Lay out the screen your way").
# The simulator has no J-6, so both devices are the SAM2695; the knobs start at
# a value so their arcs show.
syn = MIDI::Device.new(MIDIDevices.sam2695)
drm = MIDI::Device.new(MIDIDevices.sam2695)

l = UI.layout("Live", cols: 4, rows: [2, 1]) do
  knob col: 0..1, row: 0, label: "Cutoff", value: 83 do |v|
    syn.control_change(74, v.to_i)
  end
  knob col: 2..3, row: 0, label: "Reverb", value: 57 do |v|
    drm.control_change(91, v.to_i, channel: 9)
  end
  [["Kick", 36], ["Snare", 38], ["HH", 42], ["Clap", 39]].each_with_index do |(name, note), i|
    pad col: i, row: 1, label: name do
      drm.trigger(note, 120, channel: 9)
    end
  end
end
l.show
sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
