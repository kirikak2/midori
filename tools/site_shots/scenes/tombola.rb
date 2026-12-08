# Three balls in a spinning hexagon
t = UI::Tombola.new(sides: 6, rotation: 12, gravity: 0.5, gravity_mode: :down, bounce: 0.8,
                    spin_transfer: 0.3, channel: 9, duration: 120, velocity_range: 40..127,
                    device: MIDIDevices.amy || MIDIDevices.sam2695)
t.scale = [36, 38, 42, 45, 46, 49]
t.add_ball(color: :red)
t.add_ball(color: :cyan)
t.add_ball(color: :yellow, velocity_scale: 0.7)
t.start
t.show
sm = ScriptManager.new
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
end
