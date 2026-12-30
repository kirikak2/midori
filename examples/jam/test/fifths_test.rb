# ruby examples/jam/test/fifths_test.rb
load File.join(File.dirname(__FILE__), "helper.rb")

F = Progression::Fifths
Key = F::Key
Chord = F::Chord

# --- The circle -------------------------------------------------------------
check "pos C", 0, F.pos(0)
check "pos G", 1, F.pos(7)
check "pos F", 11, F.pos(5)
check "pos/pc inverse", (0..11).to_a, (0..11).map { |p| F.pc(F.pos(p)) }
check "distance C-F#", 6, F.distance(F.pos(0), F.pos(6))
check "distance C-F", 1, F.distance(F.pos(0), F.pos(5))
check "pc_of Eb", 3, F.pc_of("Eb")
check "pc_of :F#", 6, F.pc_of(:"F#")
check "pc_of Cb", 11, F.pc_of("Cb")
check_raises("pc_of bad", "not a note") { F.pc_of("H") }

# --- Modes ------------------------------------------------------------------
check "C ionian", [0, 2, 4, 5, 7, 9, 11], Key.new(:C, :ionian).scale
check "C lydian", [0, 2, 4, 6, 7, 9, 11], Key.new(:C, :lydian).scale
check "C mixolydian", [0, 2, 4, 5, 7, 9, 10], Key.new(:C, :mixolydian).scale
check "D dorian", [2, 4, 5, 7, 9, 11, 0], Key.new(:D, :dorian).scale
check "A aeolian", [9, 11, 0, 2, 4, 5, 7], Key.new(:A, :aeolian).scale
check "E phrygian", [4, 5, 7, 9, 11, 0, 2], Key.new(:E, :phrygian).scale
check "minor alias", 2, Key.new(:C, :minor).brightness
check "flats F", true, Key.new(:F).flats?
check "sharps G", false, Key.new(:G).flats?
check "flats C aeolian (Eb)", true, Key.new(:C, :aeolian).flats?

c = Key.new(:C)
check "C diatonic names", %w[C Dm Em F G Am Bdim], c.diatonic_chords.map { |x| x.name }
check "C sevenths", %w[Cmaj7 Dm7 Em7 Fmaj7 G7 Am7 Bm7b5], c.diatonic_chords(4).map { |x| x.name }
check "D dorian names", %w[Dm Em F G Am Bdim C], Key.new(:D, :dorian).diatonic_chords.map { |x| x.name }
check "F names flats", %w[F Gm Am Bb C Dm Edim],
      Key.new(:F).diatonic_chords.map { |x| x.name(Key.new(:F).flats?) }
check "function I", :t, c.function(Chord.major(0))
check "function ii", :sd, c.function(Chord.minor(2))
check "function V", :d, c.function(Chord.major(7))
check "function bVII", :x, c.function(Chord.major(10))
check "shift +1", 7, c.shift(1).tonic
check "shift -1", 5, c.shift(-1).tonic
check "parallel", 2, c.parallel.brightness
check "parallel back", 5, Key.new(:C, :aeolian).parallel.brightness

# --- Chords -----------------------------------------------------------------
check "suffix table unique", Chord::SUFFIXES.size, Chord::SUFFIXES.values.uniq.size
check "parse Dm7", [2, 0b0100_1000_1001, 2], (x = Chord.parse("Dm7"); [x.root, x.tones, x.bass])
check "parse C/E", "C/E", Chord.parse("C/E").name
check "parse F#m7b5", "F#m7b5", Chord.parse("F#m7b5").name
check "parse Bb", "Bb", Chord.parse("Bb").name(true)
check_raises("parse bad", "unknown chord") { Chord.parse("Cfoo") }
check "unknown name", "C(0,1,7)", Chord.new(0, 0b0000_1000_0011).name
check "dominant", true, Chord.dom7(7).dominant?
check "not dominant", false, Chord.parse("Cmaj7").dominant?
check "pcs", [7, 11, 2, 5], Chord.dom7(7).pcs

# --- Voicing ----------------------------------------------------------------
v = F.voice(Chord.major(0), low: 55, high: 76)
check "voice in range", true, v.all? { |n| n >= 55 && n <= 76 }
check "voice pcs", [0, 4, 7], v.map { |n| n % 12 }.sort
w = F.voice(Chord.major(5), low: 55, high: 76, prev: v)
moved = w.inject(0) { |a, n| a + v.map { |p| (p - n).abs }.min }
check "voice leading small", true, moved <= 4
check "voice drops fifth over max", 4, F.voice(Chord.parse("G9"), low: 48, high: 84, max: 4).size
check "nearest", 62, F.nearest(2, 60, 48, 72)
check "nearest in range", 50, F.nearest(2, 40, 48, 72)

# --- Rand -------------------------------------------------------------------
r1 = Progression::Rand.new(42)
r2 = Progression::Rand.new(42)
check "rand repeatable", (1..5).map { r1.next_u32 }, (1..5).map { r2.next_u32 }
r = Progression::Rand.new(7)
check "weighted skips 0", true, (1..50).all? { r.weighted_index([0, 1.0, 0]) == 1 }
check "weighted none", nil, r.weighted_index([0, 0])
check "mix differs", true, Progression::Rand.mix(1, 2) != Progression::Rand.mix(2, 1)

finish
