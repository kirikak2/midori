# Keys: three fingers down (cyan), notes from a keyboard lighting keys (orange)
kb = MIDIDevices.web_midi("keystation")
keys = UI::Keys.default
MIDI.route(kb, keys)
keys.show
sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
