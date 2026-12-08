# The MIDI Devices screen of the site's "Pick your MIDI devices" section:
# a keyboard to a synth on channel 1 through a chord filter, to the drums
# (SAM2695) on channel 10 and to the computer (PC); the computer to the synth;
# the on-screen keys to AMY; Tempo's clock to the synth and the drums.
# run.sh names the Web MIDI ports Keyboard / Synth and connects the USB device (PC).
require 'midi'
require 'ui'
kb    = MIDIDevices.web_midi("keyboard")
synth = MIDIDevices.web_midi("synth")
drums = MIDIDevices.sam2695
pc    = MIDIDevices.usb_midi_device
MIDI.unroute_all
MIDI.route(kb, synth, channel: 0).chain(:chord)
MIDI.route(kb, drums, channel: 9)
MIDI.route(kb, pc)
MIDI.route(pc, synth)
MIDI.route(UI::Keys.default, MIDIDevices.amy)
MIDI.route(UI::Tempo, synth, channel: :clock)
MIDI.route(UI::Tempo, drums, channel: :clock)
UI.show(:midi_devices)
sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
