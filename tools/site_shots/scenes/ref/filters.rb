# Reference, Filters: the section's code, then the Filters tab of the Keys > SAM2695 cell
dev = MIDI::Device.new(MIDIDevices.sam2695)
class Transpose < MIDI::Filter
  label "Transpose"
  types :note_on, :note_off
  param :semitones, :int, range: -24..24, default: 12, label: "Semi"

  def call(m)
    m.note = (m.note + params[:semitones]).clamp(0, 127)
    m
  end
end

MIDI.register_filter(:transpose, Transpose.new)
MIDI.register_filter(:fifth, Transpose.new(semitones: 7), label: "Fifth")
MIDI.route(UI::Keys.default, dev).chain(:transpose, :fifth)
UI.show(:midi_devices)
sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
