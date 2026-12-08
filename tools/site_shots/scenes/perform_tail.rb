
perform[:cutoff].value = 100
perform.show
sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
