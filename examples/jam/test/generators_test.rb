# ruby examples/jam/test/generators_test.rb
load File.join(File.dirname(__FILE__), "helper.rb")

P = Progression
F = P::Fifths

def rng(n)
  P::Rand.new(n)
end

def hstate(**opts)
  P::HarmonyState.new(key: F::Key.new(:C), **opts)
end

# --- Harmony ----------------------------------------------------------------
s0 = hstate(tension: 3, slot_len: 16)
s1 = P::Harmony.generate(s0, :start, 2, rng(1))
check "start: two slots in 2 bars", 2, s1.slots.size
check "start: tonic first", "C", s1.slots[0][0].name
check "start: positions", [[0, 16], [16, 16]], s1.slots.map { |_, st, ln| [st, ln] }
check "state not shared", 0, s0.slots.size

a = P::Harmony.generate(s1, :continue, 2, rng(5))
b = P::Harmony.generate(s1, :continue, 2, rng(5))
check "same seed same chords", a.slots.map { |c, _, _| c.name }, b.slots.map { |c, _, _| c.name }

k = P::Harmony.generate(s1, :keep, 4, rng(9))
check "keep tiles to 4 bars", %w[0 16 32 48], k.slots.map { |_, st, _| st.to_s }
check "keep same chords", s1.slots.map { |c, _, _| c.name } * 2, k.slots.map { |c, _, _| c.name }

# Every phrase ends on a cadence chord; over many seeds the last chord of a
# phrase is mostly the tonic
tonic_endings = 0
20.times do |seed|
  st = hstate(tension: 2, phrase_len: 2)
  st = P::Harmony.generate(st, :start, 2, rng(seed))      # phrase_pos 0
  st = P::Harmony.generate(st, :continue, 2, rng(seed + 100)) # phrase_pos 1 = last
  tonic_endings += 1 if st.slots[-1][0].root == 0
end
check_true "cadence mostly on the tonic (#{tonic_endings}/20)", tonic_endings >= 12

r = P::Harmony.generate(s1, :resolve, 2, rng(3))
check "resolve: phrase restarts next", 0, P::Harmony.generate(r, :continue, 2, rng(4)).phrase_pos

m = P::Harmony.generate(s1, :sharp, 4, rng(2))
check "sharp: key G", 7, m.key.tonic
names = m.slots.map { |c, _, _| c.name }
check "sharp: pivot, V7, I of G", %w[Am D7 G], names[0, 3]
check "flat: key F", 5, P::Harmony.generate(s1, :flat, 2, rng(2)).key.tonic
check "parallel: minor", 2, P::Harmony.generate(s1, :parallel, 2, rng(2)).key.brightness
# Brightness: the same tonic, one mode over; the colour chord, then the tonic
br = P::Harmony.generate(s1, :brighter, 2, rng(2))
check "brighter: C lydian", [0, 6], [br.key.tonic, br.key.brightness]
check "brighter: II (with F#), I", %w[D C], br.slots.map { |c, _, _| c.name }
dk = P::Harmony.generate(s1, :darker, 2, rng(2))
check "darker: C mixolydian", [0, 4], [dk.key.tonic, dk.key.brightness]
check "darker: bVII, I", %w[Bb C], dk.slots.map { |c, _, _| c.name(dk.key.flats?) }
dd = P::Harmony.generate(P::Harmony.generate(P::HarmonyState.new(key: F::Key.new(:D, :dorian)), :start, 2, rng(1)),
                         :darker, 2, rng(2))
check "dorian darker: D aeolian, bVI, i", [2, %w[Bb Dm]], [dd.key.brightness, dd.slots.map { |c, _, _| c.name(true) }]
up = P::Harmony.generate(dk, :brighter, 2, rng(3))
check "mixolydian brighter: ionian, V (the leading tone), I", [5, %w[G C]],
      [up.key.brightness, up.slots.map { |c, _, _| c.name }]
top = P::Harmony.generate(br, :brighter, 2, rng(4))
check "nothing past lydian", 6, top.key.brightness
low = P::Harmony.generate(P::HarmonyState.new(key: F::Key.new(:B, :locrian)), :darker, 2, rng(4))
check "nothing past locrian", 0, low.key.brightness
check_true "brighter / darker are instructions",
           P::Harmony::INSTRUCTIONS.include?(:brighter) && P::Harmony::INSTRUCTIONS.include?(:darker)
check "tension up", 5, P::Harmony.generate(s1, :tension_up, 2, rng(2)).tension
check "tension clamps", 0, P::Harmony.generate(hstate(tension: 1), :tension_down, 1, rng(2)).tension

# Chromatic chords only appear with tension
plain = 0
30.times do |seed|
  st = P::Harmony.generate(hstate(tension: 0), :start, 4, rng(seed))
  st = P::Harmony.generate(st, :continue, 4, rng(seed + 50))
  st.slots.each { |c, _, _| plain += 1 unless st.key.diatonic?(c) }
end
check "tension 0 stays diatonic", 0, plain

half = P::Harmony.generate(hstate(slot_len: 8), :start, 1, rng(1))
check "chord every half bar", 2, half.slots.size

# Notes
st = P::Harmony.generate(hstate(bass_style: :eighth), :start, 2, rng(1))
bass = P::Harmony.bass_notes(st)
check "bass eighths", 16, bass.size
check_true "bass in range", bass.all? { |n| n[:note] >= 28 && n[:note] <= 48 }
check_true "bass plays the bass note", bass.all? { |n| st.slots.any? { |c, s, l| n[:pos] >= s && n[:pos] < s + l && n[:note] % 12 == c.bass } }
st.bass_style = :rhythm
rb = P::Harmony.bass_notes(st, [0, 6, 10, 16, 26])
check "bass follows kicks", [0, 6, 10, 16, 26], rb.map { |n| n[:pos] }
st.bass_style = :whole
check "bass whole", [[0, 16], [16, 16]], P::Harmony.bass_notes(st).map { |n| [n[:pos], n[:len]] }

st.chord_style = :sustain
ch = P::Harmony.chord_notes(st)
check_true "chord in range", ch.all? { |n| n[:note] >= 55 && n[:note] <= 76 }
check "chord sustain starts", [0, 16], ch.map { |n| n[:pos] }.uniq
st.chord_style = :arp_up
check "arp one note a sixteenth", 32, P::Harmony.chord_notes(st).size
st.chord_style = :offbeat
check "offbeat on the off eighths", [2, 6, 10, 14, 18, 22, 26, 30], P::Harmony.chord_notes(st).map { |n| n[:pos] }.uniq

# --- DrumMap -------------------------------------------------------------------
gm = P::DrumMap.gm(channel: 9)
check "gm: one line", [9], gm.channels
check "gm: kick 36", 36, gm[:kick][:note]
split = P::DrumMap.new(kick: [10, 36], snare: [11, 36], chh: [12, 36], ohh: [12, 38])
check "split: a line per channel", [10, 11, 12], split.channels
check "split: names", %w[Kick Snare Drums13], split.channels.map { |c| split.line_name(c) }
check "fallback clap -> snare", :snare, split.resolve(:clap)
check "fallback tom -> snare", :snare, split.resolve(:tom_low)
check "no perc", nil, split.resolve(:perc1)
check_raises("bad drum", "unknown drum") { P::DrumMap.new(cowbell: [9, 56]) }
check_raises("bad channel", "channel 0..15") { P::DrumMap.new(kick: [16, 36]) }
many = {}
P::DrumMap::INSTRUMENTS.each_with_index { |inst, i| many[inst] = [i, 36] }
check "13 lines fit", 13, P::DrumMap.new(many).channels.size
notes = split.notes({ kick: [[0, 110]], clap: [[4, 100]], chh: [[2, 80]], perc1: [[3, 90]] })
check "notes per channel", { 10 => [0], 11 => [4], 12 => [2] }, notes.map { |c, l| [c, l.map { |n| n[:pos] }] }.to_h
vel = P::DrumMap.new(kick: [9, 36, { vel: 0.5, length: 2 }]).notes({ kick: [[0, 100]] })[9][0]
check "map velocity / length", [50, 2], [vel[:velocity], vel[:len]]

# --- Rhythm ---------------------------------------------------------------------
rs = P::RhythmState.new(style: :backbeat, density: 5)
rs1, hits = P::Rhythm.generate(rs, :new, 2, rng(1))
check_true "kick on 1", hits[:kick].any? { |st, _| st == 0 }
check_true "kick on bar 2", hits[:kick].any? { |st, _| st == 16 }
check_true "snare backbeats", [4, 12, 20, 28].all? { |b| hits[:snare].any? { |st, _| st == b } }
check_true "inside 2 bars", hits.values.flatten(1).all? { |st, _| st >= 0 && st < 32 }
_, keep = P::Rhythm.generate(rs1, :keep, 2, rng(2))
check "keep same", hits, keep
_, keep4 = P::Rhythm.generate(rs1, :keep, 4, rng(2))
check "keep tiles", hits[:kick].size * 2, keep4[:kick].size
_, v = P::Rhythm.generate(rs1, :variation, 2, rng(3))
check_true "variation keeps anchors", v[:kick].any? { |st, _| st == 0 } && [4, 12, 20, 28].all? { |b| v[:snare].any? { |st, _| st == b } }
rf, f = P::Rhythm.generate(rs1, :fill, 2, rng(4))
check_true "fill only in the last half bar", (f[:snare] - hits[:snare]).all? { |st, _| st >= 24 }
check "fill is one-shot", hits, rf.hits
rb2, b2 = P::Rhythm.generate(rs1, :build, 2, rng(5))
check "build raises density", 7, rb2.density
check_true "build adds", b2.values.flatten(1).size >= hits.values.flatten(1).size
_, br = P::Rhythm.generate(rs1, :break, 2, rng(6))
check "break: no snare", [], br[:snare]
eu = P::RhythmState.new(style: :euclid, density: 4)
_, e = P::Rhythm.generate(eu, :new, 1, rng(1))
check "euclid kick count", 4, e[:kick].size
check "euclid steps", [0, 4, 8, 12], P::Rhythm.euclid_steps(4, 16, 0)
check "euclid 3 of 8", 3, P::Rhythm.euclid_steps(3, 8, 0).size

# --- Lead -----------------------------------------------------------------------
hs = P::Harmony.generate(hstate, :start, 2, rng(1))
ls = P::LeadState.new(low: 64, high: 84, density: 5)
ls1, lead = P::Lead.generate(ls, :new, hs, 2, rng(1))
check_true "lead has notes", lead.size > 0
check_true "lead in range", lead.all? { |n| n[:note] >= 64 && n[:note] <= 84 }
check_true "lead in 2 bars", lead.all? { |n| n[:pos] >= 0 && n[:pos] + n[:len] <= 32 }
strong = lead.select { |n| n[:pos] % 4 == 0 }
check_true "strong beats on chord tones", strong.all? { |n| P::Lead.chord_at(hs, n[:pos]).include_pc?(n[:note] % 12) }
check_true "weak beats in the scale", lead.all? { |n| hs.key.in_scale?(n[:note] % 12) }
_, rest = P::Lead.generate(ls1, :rest, hs, 2, rng(2))
check "rest", [], rest
ls2, var = P::Lead.generate(ls1, :variation, hs, 2, rng(3))
check_true "variation keeps most of the rhythm", (var.map { |n| n[:pos] } & lead.map { |n| n[:pos] }).size >= lead.size / 2
_, ans = P::Lead.generate(ls1, :answer, hs, 2, rng(4))
check "answer: same rhythm", lead.map { |n| n[:pos] }, ans.map { |n| n[:pos] }
check_true "answer ends on the tonic chord", hs.key.tonic_chord.include_pc?(ans[-1][:note] % 12)

finish
