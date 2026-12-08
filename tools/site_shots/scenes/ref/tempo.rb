# Reference, Tempo: the section's code, then the Tempo screen
MIDI.route(UI::Tempo, MIDIDevices.usb_midi_device)   # clock to the DAW
UI::Tempo.bpm = 128
UI::Tempo.start                                      # .stop / .tap / .sync = true
UI::Tempo.on_change { |bpm| UI.knob_set(1, bpm, notify: false) }
UI.tempo

sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
