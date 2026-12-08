# The site's Sequencer screen: pattern 1 playing and 2 queued, Lead armed, Pad muted
seq = UI::Sequencer.new
seq.name = "live-set"
seq.line(0, name: "Kick", channel: 9).pattern("x...x...x...x..x", notes: [36])
bass = seq.line(1, name: "Bass", channel: 1, steps: 16)
[[0, 36, 2], [3, 36, 1], [6, 43, 2], [10, 39, 1], [12, 41, 2]].each { |s, n, l| bass.set(s, notes: [n], length: l) }
lead = seq.line(2, name: "Lead", channel: 0, mode: :realtime, bars: 2)
[[48, 72, 60], [168, 79, 24], [288, 76, 48], [408, 84, 96], [552, 81, 48], [648, 79, 72]].each { |t, n, l| lead.add_event(pos: t, len: l, note: n) }
pad = seq.line(3, name: "Pad", channel: 2, steps: 16)
pad.set(0, notes: [48, 55, 60], length: 8); pad.set(8, notes: [46, 53, 58], length: 8)
pad.mute = true
seq.pattern(0).copy_to(1)
[7, 6, 5, 4].each { |i| seq.remove_line(i) }
seq.chord = [48, 52, 55]
lead.arm
seq.show
UI::Tempo.bpm = 120
UI::Tempo.start
$seq = seq
sm = ScriptManager.new
n = 0
until sm.stop_requested?
  UI.process
  MIDI.sleep_ms(10)
  n += 1
  seq.play_pattern = 1 if n == 100
end
