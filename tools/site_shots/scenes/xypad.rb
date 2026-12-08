# Two fingers sliding on the XY pad: X a note of the scale, Y CC74
pad = UI::XYPad.default(scale: [48, 50, 52, 55, 57, 60, 62, 64, 67, 69, 72], glide_range: 2, y_cc: 74,
                        device: MIDIDevices.amy || MIDIDevices.sam2695)
pad.show
sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
