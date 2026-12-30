# fifths.rb -- the circle of fifths, keys, modes and chords (docs/PROGRESSION.md §4)
#
# Pure Ruby: no MIDI, no UI, no Sequencer. Runs on the device (mruby) and on
# the host (CRuby) for the tests in test/.

module Progression
  # A small deterministic random source (xorshift32). The device's mruby has
  # no Random, and the tests want the same results from the same seed.
  class Rand
    def initialize(seed)
      @s = seed.to_i & 0xFFFFFFFF
      @s = 0x9E3779B9 if @s == 0
    end

    def next_u32
      x = @s
      x ^= (x << 13) & 0xFFFFFFFF
      x ^= x >> 17
      x ^= (x << 5) & 0xFFFFFFFF
      @s = x & 0xFFFFFFFF
    end

    # 0.0 <= f < 1.0
    def float
      next_u32 / 4294967296.0
    end

    # 0...n
    def int(n)
      n <= 0 ? 0 : next_u32 % n
    end

    def chance(p)
      float < p
    end

    def pick(list)
      list[int(list.size)]
    end

    # An index of `weights` (Floats >= 0), or nil when they are all 0
    def weighted_index(weights)
      total = 0.0
      weights.each { |w| total += w if w > 0 }
      return nil if total <= 0
      r = float * total
      i = 0
      while i < weights.size
        w = weights[i]
        if w > 0
          return i if r < w
          r -= w
        end
        i += 1
      end
      weights.size - 1
    end

    # A seed from several numbers (FNV-1a over their low 32 bits)
    def self.mix(*nums)
      h = 2166136261
      nums.each do |n|
        h = ((h ^ (n.to_i & 0xFFFFFFFF)) * 16777619) & 0xFFFFFFFF
      end
      h
    end
  end

  module Fifths
    SHARP_NAMES = %w[C C# D D# E F F# G G# A A# B]
    FLAT_NAMES  = %w[C Db D Eb E F Gb G Ab A Bb B]
    LETTERS = { "C" => 0, "D" => 2, "E" => 4, "F" => 5, "G" => 7, "A" => 9, "B" => 11 }

    # Index = brightness (darkest first)
    MODES = [:locrian, :phrygian, :aeolian, :dorian, :mixolydian, :ionian, :lydian]
    MODE_LABELS = %w[Locrian Phrygian Aeolian Dorian Mixolyd Ionian Lydian]

    # Position on the circle of a pitch class, and back (7 * 7 = 1 mod 12)
    def self.pos(pc)
      (pc * 7) % 12
    end

    def self.pc(pos)
      (pos * 7) % 12
    end

    # Steps between two positions (0..6)
    def self.distance(a, b)
      d = (a - b) % 12
      d > 6 ? 12 - d : d
    end

    # A pitch class from "C", "Eb", "F#", :Bb or 0..11
    def self.pc_of(name)
      return name % 12 if name.is_a?(Integer)
      s = name.to_s
      raise ArgumentError, "not a note name: #{name.inspect}" if s.empty?
      base = LETTERS[s[0].upcase]
      raise ArgumentError, "not a note name: #{name.inspect}" unless base
      rest = s[1, s.size - 1] || ""
      rest.each_char do |c|
        if c == "#" || c == "s"
          base += 1
        elsif c == "b"
          base -= 1
        else
          raise ArgumentError, "not a note name: #{name.inspect}"
        end
      end
      base % 12
    end

    def self.name_of(pc, flats = false)
      (flats ? FLAT_NAMES : SHARP_NAMES)[pc % 12]
    end

    def self.brightness_of(mode)
      return mode if mode.is_a?(Integer) && mode >= 0 && mode < MODES.size
      i = MODES.index(mode.to_sym) if mode.respond_to?(:to_sym)
      i = 5 if mode.to_s == "major"
      i = 2 if mode.to_s == "minor"
      raise ArgumentError, "unknown mode: #{mode.inspect}" unless i
      i
    end

    # The note nearest `target` with pitch class `pc` inside low..high
    # (the one nearest the range when none fits)
    def self.nearest(pc, target, low, high)
      best = nil
      n = low + ((pc - low) % 12)
      while n <= high
        best = n if best.nil? || (n - target).abs < (best - target).abs
        n += 12
      end
      return best if best
      n = low + ((pc - low) % 12)
      n -= 12 while n > high && n - 12 >= 0
      n
    end

    # --- Chords --------------------------------------------------------------

    # root: a pitch class. tones: bit n set = the note n semitones above the
    # root (bit 0 always set). bass: the pitch class in the bass.
    class Chord
      SUFFIXES = {
        0b0000_1001_0001 => "",      0b0000_1000_1001 => "m",     0b0000_0100_1001 => "dim",
        0b0001_0001_0001 => "aug",   0b0000_1010_0001 => "sus4",  0b0000_1000_0101 => "sus2",
        0b0100_1001_0001 => "7",     0b1000_1001_0001 => "maj7",  0b0100_1000_1001 => "m7",
        0b0100_0100_1001 => "m7b5",  0b0010_0100_1001 => "dim7",  0b0010_1001_0001 => "6",
        0b0010_1000_1001 => "m6",    0b0000_1001_0101 => "add9",  0b0100_1001_0101 => "9",
        0b1000_1001_0101 => "maj9",  0b0100_1000_1101 => "m9",    0b0100_1010_0001 => "7sus4",
        0b1000_1000_1001 => "mmaj7", 0b0100_1001_0011 => "7b9",
      }

      attr_reader :root, :tones, :bass

      def initialize(root, tones, bass = nil)
        @root = root % 12
        @tones = (tones | 1) & 0xFFF
        @bass = (bass || root) % 12
      end

      def self.from_pcs(root, pcs, bass = nil)
        mask = 1
        pcs.each { |p| mask |= 1 << ((p - root) % 12) }
        new(root, mask, bass)
      end

      def self.major(root)
        new(root, 0b0000_1001_0001)
      end

      def self.minor(root)
        new(root, 0b0000_1000_1001)
      end

      def self.dom7(root)
        new(root, 0b0100_1001_0001)
      end

      # "Dm7", "C/E", "F#m7b5", "Bb"
      def self.parse(text)
        s = text.to_s
        main = s
        bass = nil
        slash = s.index("/")
        if slash
          main = s[0, slash]
          bass = Fifths.pc_of(s[slash + 1, s.size - slash - 1])
        end
        raise ArgumentError, "not a chord: #{text.inspect}" if main.empty?
        n = 1
        n = 2 if main.size > 1 && (main[1] == "#" || main[1] == "b")
        root = Fifths.pc_of(main[0, n])
        suffix = main[n, main.size - n] || ""
        tones = nil
        SUFFIXES.each { |mask, sfx| tones = mask if sfx == suffix }
        raise ArgumentError, "unknown chord: #{text.inspect}" unless tones
        new(root, tones, bass)
      end

      # Semitones above the root, ascending
      def intervals
        list = []
        i = 0
        while i < 12
          list << i if (@tones >> i) & 1 == 1
          i += 1
        end
        list
      end

      # Pitch classes, root first
      def pcs
        intervals.map { |i| (@root + i) % 12 }
      end

      def include_pc?(pc)
        (@tones >> ((pc - @root) % 12)) & 1 == 1
      end

      def interval?(i)
        (@tones >> i) & 1 == 1
      end

      def size
        intervals.size
      end

      def with_bass(pc)
        Chord.new(@root, @tones, pc)
      end

      def with_tones(mask)
        Chord.new(@root, mask, @bass == @root ? nil : @bass)
      end

      # A major third and a minor seventh
      def dominant?
        interval?(4) && interval?(10) && !interval?(3)
      end

      def same?(other)
        other && other.root == @root && other.tones == @tones && other.bass == @bass
      end

      def suffix
        SUFFIXES[@tones]
      end

      def name(flats = false)
        sfx = suffix
        n = Fifths.name_of(@root, flats)
        n += sfx ? sfx : "(" + intervals.join(",") + ")"
        n += "/" + Fifths.name_of(@bass, flats) if @bass != @root
        n
      end

      def inspect
        "#<Chord #{name}>"
      end
      alias to_s name
    end

    # --- Keys ---------------------------------------------------------------

    # A tonic (pitch class) and a brightness (0 locrian .. 6 lydian)
    class Key
      attr_reader :tonic, :brightness

      def initialize(tonic, mode = :ionian)
        @tonic = Fifths.pc_of(tonic)
        @brightness = Fifths.brightness_of(mode)
      end

      def mode
        MODES[@brightness]
      end

      def major?
        @brightness >= 4
      end

      # The parent major's position on the circle
      def parent_pos
        (Fifths.pos(@tonic) + @brightness - 5) % 12
      end

      # Spell with flats (the parent major is on the flat side: F Bb Eb Ab Db)
      def flats?
        parent_pos >= 7
      end

      # The scale's pitch classes from the tonic up
      def scale
        pcs = []
        i = -1
        while i <= 5
          pcs << Fifths.pc(parent_pos + i)
          i += 1
        end
        pcs.sort_by { |p| (p - @tonic) % 12 }
      end

      def in_scale?(pc)
        scale.include?(pc % 12)
      end

      # 0..6, or nil when not in the scale
      def degree(pc)
        scale.index(pc % 12)
      end

      # Degree `i`'s chord from the scale: thirds stacked `notes` deep
      # (3 triad, 4 seventh)
      def diatonic(i, notes = 3)
        s = scale
        pcs = []
        k = 0
        while k < notes
          pcs << s[(i + 2 * k) % 7]
          k += 1
        end
        Chord.from_pcs(s[i % 7], pcs)
      end

      def diatonic_chords(notes = 3)
        (0..6).map { |i| diatonic(i, notes) }
      end

      def tonic_chord
        diatonic(0)
      end

      # :t / :sd / :d by the root's degree; :x when it is not in the scale
      def function(chord)
        d = degree(chord.root)
        return :x if d.nil?
        return :t if d == 0 || d == 2 || d == 5
        return :sd if d == 1 || d == 3
        :d
      end

      def diatonic?(chord)
        chord.pcs.all? { |p| in_scale?(p) }
      end

      # The same tonic, one step around the circle (+1 sharp side, -1 flat side)
      def shift(steps)
        Key.new(Fifths.pc(Fifths.pos(@tonic) + steps), @brightness)
      end

      def with_brightness(b)
        Key.new(@tonic, b)
      end

      # Major <-> minor on the same tonic
      def parallel
        Key.new(@tonic, major? ? 2 : 5)
      end

      def name
        Fifths.name_of(@tonic, flats?) + " " + MODE_LABELS[@brightness]
      end

      def same?(other)
        other && other.tonic == @tonic && other.brightness == @brightness
      end

      def inspect
        "#<Key #{name}>"
      end
    end

    # --- Voicing ------------------------------------------------------------

    # Notes for `chord` inside low..high: close voicings (every inversion),
    # the one that moves least from `prev` (or sits nearest the middle).
    # avoid_pc: a pitch class not to put at the bottom (the bass's).
    def self.voice(chord, low:, high:, prev: nil, avoid_pc: nil, max: 5)
      pcs = chord.pcs
      while pcs.size > max
        # Drop the fifth first, then the highest extension
        five = (chord.root + 7) % 12
        if pcs.size > 3 && pcs.include?(five)
          pcs.delete(five)
        else
          pcs.pop
        end
      end
      cands = []
      r = 0
      while r < pcs.size
        rot = pcs.rotate(r)
        start = low + ((rot[0] - low) % 12)
        while start <= high
          notes = [start]
          ok = true
          k = 1
          while k < rot.size
            n = notes[-1] + 1 + ((rot[k] - notes[-1] - 1) % 12)
            if n > high
              ok = false
              break
            end
            notes << n
            k += 1
          end
          cands << notes if ok
          start += 12
        end
        r += 1
      end
      if cands.empty?
        return pcs.map { |p| nearest(p, (low + high) / 2, low, high) }.uniq.sort
      end
      mid = (low + high) / 2.0
      best = nil
      best_cost = nil
      cands.each do |c|
        cost = 0.0
        if prev && !prev.empty?
          c.each { |n| cost += prev.map { |p| (p - n).abs }.min }
        else
          mean = c.inject(0) { |a, n| a + n } / c.size.to_f
          cost = (mean - mid).abs
        end
        cost += 4 if avoid_pc && c[0] % 12 == avoid_pc
        if best.nil? || cost < best_cost
          best = c
          best_cost = cost
        end
      end
      best
    end
  end
end
