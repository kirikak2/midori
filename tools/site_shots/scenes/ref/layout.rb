# Reference, Layouts: the section's code (dev plays the SAM2695)
dev = MIDI::Device.new(MIDIDevices.sam2695)
perform = UI.layout("Perform", cols: 4, rows: 3) do
  areas <<~GRID
    xy xy xy k
    xy xy xy k
    p  p  p  p
  GRID
  xypad area: :xy, scale: [48, 50, 52, 55, 57, 60, 62, 64], y_cc: 74, device: dev
  grid area: :k, rows: 2 do
    knob row: 0, id: :cutoff, label: "Cutoff", color: :cyan, value: 64 do |v|
      dev.control_change(74, v.to_i)
    end
    knob row: 1, label: "Reso", color: :magenta, value: 20 do |v|
      dev.control_change(71, v.to_i)
    end
  end
  grid area: :p, cols: 4 do
    [["Kick", 36, :red], ["Snare", 38, :orange], ["HH", 42, :yellow], ["Clap", 39, :green]].each_with_index do |(name, note, color), i|
      pad col: i, label: name, color: color do
        dev.trigger(note, 120, channel: 9)
      end
    end
  end
end
perform.show
perform[:cutoff].value = 100     # a handle: also label=, color=

sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
