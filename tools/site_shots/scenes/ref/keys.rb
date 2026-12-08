# Reference, Keys: the section's code; run.sh connects the USB-MIDI host
# role and plays notes into it (the orange keys), fingers press others (cyan)
keys = UI::Keys.new(octaves: 2, low: 48, velocity: :position, device: MIDIDevices.amy)
MIDI.route(MIDIDevices.usb_midi_host, keys)   # light keys from an external keyboard
keys.set_color([48, 52, 55], :blue)           # show a chord or scale
keys.show

sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
