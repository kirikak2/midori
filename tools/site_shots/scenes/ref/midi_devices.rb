# Reference, MIDI Devices: the section's code; run.sh connects the USB-MIDI
# host and device roles (a keyboard and a computer)
md = UI::MIDIDevices
md.patch(MIDIDevices.usb_midi_host, MIDIDevices.amy)
md.patch(MIDIDevices.usb_midi_device, MIDIDevices.sam2695, channel: [0, 9, :clock])
out = md.output            # play into Script: goes wherever Script is patched
md.input.on(:note_on) { |m| out.note_on(m.note + 12, m.velocity) }
UI.show(:midi_devices)

sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
