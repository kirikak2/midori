
# The filter of the site's velocity.rb
class FixedVelocity < MIDI::Filter
  label "Velocity"
  types :note_on
  param :value, :int, range: 1..127, default: 100, label: "Vel"

  def call(m)
    m.velocity = params[:value]   # same strength every time
    m
  end
end
MIDI.register_filter(:velocity, FixedVelocity.new)

synth = MIDIDevices.web_midi("synth")
MIDI.route(UI::Keys.default, synth).chain(:chord, :velocity)
UI.show(:midi_devices)
sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
