# Reference, XYPad: the section's code
dev = MIDI::Device.new(MIDIDevices.sam2695)
fx = dev
pad = UI::XYPad.new(scale: [36, 38, 40, 41, 43, 45, 47, 48],
                    glide_range: 2, y_cc: 74, device: dev)
pad.slot(5, x_mode: :cc, x_cc: 70, y_cc: 71, device: fx)   # the 5th finger only
UI.pad(1, label: "Hold", type: :toggle) { |on| pad.hold = on }
pad.show

sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
