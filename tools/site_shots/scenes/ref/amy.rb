# Reference, AMY: the section's code, then the AMY panel (UI mode's AMY tile)
amy = MIDIDevices.amy
fm  = amy.add_fm(channel: 0, patch: 128)      # DX7 preset
syn = amy.add_synth(channel: 1, patch: 5)     # Juno-60 preset
syn.cutoff = 900
MIDI.route(MIDIDevices.usb_midi_host, amy)    # play it from a keyboard
panel = UI::AMYPanel.new(engine: Proc.new { MIDIDevices.amy })
panel.show
sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  UI::AMYPanel._poll
  MIDI.sleep_ms(10)
end
