# harmony.rb -- bass & chord: the progression and how it is played
# (docs/PROGRESSION.md §5)
#
# A slot is [chord, start, length] in sixteenths from the pattern's top.
# Notes are { pos:, len:, note:, velocity: } in sixteenths (the lines' rate).

module Progression
  class HarmonyState
    attr_accessor :key, :tension, :slots, :history, :phrase_pos, :phrase_len,
                  :plan, :slot_len, :bass_style, :chord_style,
                  :bass_low, :bass_high, :chord_low, :chord_high,
                  :last_bass, :last_voicing

    def initialize(key: Fifths::Key.new(0), tension: 3, phrase_len: 4, slot_len: 16,
                   bass_style: :eighth, chord_style: :sustain,
                   bass_low: 28, bass_high: 48, chord_low: 55, chord_high: 76)
      @key = key
      @tension = tension
      @slots = []
      @history = []
      @phrase_pos = -1      # The pattern before the first is "before the phrase"
      @phrase_len = phrase_len
      @plan = []            # Chords that must come next (a resolution, a modulation)
      @slot_len = slot_len
      @bass_style = bass_style
      @chord_style = chord_style
      @bass_low = bass_low
      @bass_high = bass_high
      @chord_low = chord_low
      @chord_high = chord_high
      @last_bass = nil
      @last_voicing = nil
    end

    def copy
      c = HarmonyState.new
      c.key = @key
      c.tension = @tension
      c.slots = @slots.dup
      c.history = @history.dup
      c.phrase_pos = @phrase_pos
      c.phrase_len = @phrase_len
      c.plan = @plan.dup
      c.slot_len = @slot_len
      c.bass_style = @bass_style
      c.chord_style = @chord_style
      c.bass_low = @bass_low
      c.bass_high = @bass_high
      c.chord_low = @chord_low
      c.chord_high = @chord_high
      c.last_bass = @last_bass
      c.last_voicing = @last_voicing ? @last_voicing.dup : nil
      c
    end

    def last_chord
      @slots.empty? ? nil : @slots[-1][0]
    end
  end

  module Harmony
    INSTRUCTIONS = [:start, :keep, :continue, :resolve, :sharp, :flat, :parallel,
                    :brighter, :darker, :tension_up, :tension_down, :reroll]
    BASS_STYLES  = [:whole, :quarter, :eighth, :root_fifth, :octave, :rhythm]
    CHORD_STYLES = [:sustain, :quarter, :eighth, :offbeat, :arp_up, :arp_updown]

    # How a chord's function likes to move
    FUNCTION_MOVES = {
      t:  { t: 0.6, sd: 1.3, d: 1.0, x: 0.8 },
      sd: { t: 0.7, sd: 0.6, d: 1.5, x: 0.8 },
      d:  { t: 1.8, sd: 0.3, d: 0.5, x: 0.6 },
      x:  { t: 1.0, sd: 1.0, d: 1.0, x: 0.5 },
    }

    # Root motion on the circle: (new - old) positions mod 12
    MOTION = { 11 => 3.0, 1 => 1.2, 3 => 1.0, 9 => 1.0, 2 => 0.8, 10 => 0.8, 0 => 0.1 }

    # A degree whose chord gives the mode its colour (brightness => degree)
    COLOUR = { 6 => 1, 4 => 6, 3 => 3, 2 => 5, 1 => 1 }

    module_function

    # A new state for the next pattern, with its slots. `instr`: one of
    # INSTRUCTIONS. `melody`: pitch classes to lean towards (or nil).
    def generate(state, instr, bars, rng, melody: nil)
      s = state.copy
      total = bars * 16
      s.phrase_pos = (s.phrase_pos + 1) % s.phrase_len

      if instr == :keep && !s.slots.empty?
        s.slots = tile(s.slots, total)
        return s
      end

      case instr
      when :tension_up   then s.tension = (s.tension + 2) > 10 ? 10 : s.tension + 2
      when :tension_down then s.tension = (s.tension - 2) < 0 ? 0 : s.tension - 2
      when :parallel     then s.key = s.key.parallel
      when :sharp, :flat then plan_modulation(s, instr == :sharp ? 1 : -1)
      when :brighter, :darker then plan_brightness(s, instr == :brighter ? 1 : -1)
      end

      len = s.slot_len > total ? total : s.slot_len
      n = total / len
      last = instr == :resolve || s.phrase_pos == s.phrase_len - 1
      s.phrase_pos = s.phrase_len - 1 if instr == :resolve

      chords = []
      prev = instr == :start ? nil : s.last_chord
      i = 0
      while i < n
        chord = nil
        if prev.nil?
          chord = s.key.tonic_chord
        elsif !s.plan.empty?
          chord = s.plan.shift
        elsif last && i == n - 1
          chord = cadence_final(s, prev, rng)
        elsif last && i == n - 2
          chord = cadence_before(s, rng)
        else
          chord = choose(s, prev, rng, melody)
        end
        chords << chord
        s.history << chord
        s.history.shift while s.history.size > 6
        prev = chord
        i += 1
      end
      s.slots = []
      chords.each_with_index { |c, k| s.slots << [c, k * len, len] }
      s
    end

    # Slots repeated (or cut) to fill `total` sixteenths
    def tile(slots, total)
      return [] if slots.empty?
      span = slots[-1][1] + slots[-1][2]
      out = []
      off = 0
      while off < total
        slots.each do |c, st, ln|
          pos = off + st
          next if pos >= total
          l = pos + ln > total ? total - pos : ln
          out << [c, pos, l]
        end
        off += span
      end
      out
    end

    # Pivot -> V7 -> I of the key one step around the circle
    def plan_modulation(s, dir)
      to = s.key.shift(dir)
      pivot = nil
      [1, 3, 5].each do |d|
        c = to.diatonic(d)
        if pivot.nil? && s.key.diatonic?(c)
          pivot = c
        end
      end
      five = Fifths::Chord.dom7(to.scale[4])
      s.plan = []
      s.plan << pivot if pivot
      s.plan << five
      s.plan << to.tonic_chord
      s.key = to
    end

    # The same tonic, a mode one step brighter (+1) or darker (-1): the new
    # mode's colour chord, then its tonic, so that the note that changed is
    # heard (a chord holding it goes in between when neither does). Nothing
    # past lydian or locrian. Returns whether the key changed.
    def plan_brightness(s, dir)
      b = s.key.brightness + dir
      return false if b < 0 || b >= Fifths::MODES.size
      to = s.key.with_brightness(b)
      changed = nil
      to.scale.each { |pc| changed = pc unless s.key.in_scale?(pc) }
      tonic = to.tonic_chord
      s.plan = []
      d = COLOUR[b]
      colour = d ? to.diatonic(d) : nil
      s.plan << colour if colour
      unless (colour && colour.include_pc?(changed)) || tonic.include_pc?(changed)
        holder = nil
        [4, 3, 1, 5, 2, 6].each do |i|
          c = to.diatonic(i)
          next if holder || !c.include_pc?(changed) || c.suffix == "dim"
          holder = c
        end
        s.plan << holder if holder
      end
      s.plan << tonic
      s.key = to
      true
    end

    def dominant_of(key, sevenths)
      sevenths ? Fifths::Chord.dom7(key.scale[4]) : key.diatonic(4)
    end

    def cadence_before(s, rng)
      t = s.tension
      r = rng.float
      if r < 0.15 + t * 0.01
        s.key.diatonic(3)                     # IV (plagal)
      elsif r < 0.3
        s.key.diatonic(1, t >= 3 ? 4 : 3)     # ii (-> V or half cadence)
      else
        dominant_of(s.key, t >= 2)
      end
    end

    def cadence_final(s, prev, rng)
      t = s.tension
      r = rng.float
      if prev && prev.root == s.key.scale[3] && r < 0.7
        s.key.tonic_chord                     # IV -> I
      elsif r < t * 0.04
        s.key.diatonic(5)                     # deceptive
      elsif r < t * 0.04 + 0.15 && !prev.dominant? && prev.root != s.key.scale[4]
        dominant_of(s.key, t >= 2)            # half (not right after a dominant)
      else
        s.key.tonic_chord
      end
    end

    def candidates(s)
      key = s.key
      list = []
      key.diatonic_chords.each_with_index do |c, d|
        next if c.suffix == "dim" && s.tension < 5
        list << [c, 1.0, nil]
      end
      if s.tension >= 3
        key.diatonic_chords.each_with_index do |target, d|
          next if d == 0 || target.suffix == "dim"
          v = Fifths::Chord.dom7(Fifths.pc(Fifths.pos(target.root) + 1))
          next if key.diatonic?(v)
          list << [v, 0.12 * (s.tension - 2), target]
        end
      end
      if s.tension >= 4
        par = key.parallel
        par.diatonic_chords.each do |c|
          next if c.suffix == "dim" || key.diatonic?(c)
          list << [c, 0.1 * (s.tension - 3), nil]
        end
      end
      list
    end

    def choose(s, prev, rng, melody)
      key = s.key
      cands = candidates(s)
      fp = key.function(prev)
      weights = cands.map do |c, base, _target|
        w = base * FUNCTION_MOVES[fp][key.function(c)]
        step = (Fifths.pos(c.root) - Fifths.pos(prev.root)) % 12
        w *= MOTION[step] || (0.3 + 0.07 * s.tension)
        s.history.last(4).each { |h| w *= 0.45 if h.root == c.root && h.tones == c.tones }
        w *= 1.5 if COLOUR[key.brightness] && key.degree(c.root) == COLOUR[key.brightness]
        if melody && !melody.empty?
          hit = 0
          melody.each { |p| hit += 1 if c.include_pc?(p) }
          w *= 1.0 + 0.5 * hit
        end
        w
      end
      i = rng.weighted_index(weights) || 0
      chord, _base, target = cands[i]
      s.plan << target if target
      enrich(s, chord, rng)
    end

    # Sevenths, tritone substitutes, inversions, as the tension allows
    def enrich(s, chord, rng)
      key = s.key
      t = s.tension
      c = chord
      if c.size == 3 && rng.chance(0.08 * t)
        d = key.degree(c.root)
        if d && key.diatonic?(c)
          c = key.diatonic(d, 4)
        elsif c.suffix == ""
          c = Fifths::Chord.dom7(c.root)
        end
      end
      if t >= 6 && c.dominant? && rng.chance(0.25)
        c = Fifths::Chord.new(c.root + 6, c.tones)
      end
      if t >= 2 && c.size >= 3 && rng.chance(0.05 * t)
        third = c.interval?(4) ? 4 : (c.interval?(3) ? 3 : nil)
        c = c.with_bass(c.root + third) if third
      end
      c
    end

    # --- Notes ---------------------------------------------------------------

    # The Bass line. kicks: steps the rhythm's kick hits (for :rhythm).
    def bass_notes(s, kicks = [])
      notes = []
      prev = s.last_bass || (s.bass_low + 7)
      s.slots.each do |chord, start, len|
        root = Fifths.nearest(chord.bass, prev, s.bass_low, s.bass_high)
        fifth = Fifths.nearest(chord.bass + 7, root + 7, s.bass_low, s.bass_high)
        up = root + 12 <= s.bass_high ? root + 12 : root
        case s.bass_style
        when :whole
          notes << note(start, len, root, 110)
        when :quarter, :root_fifth
          k = 0
          while k < len
            n = s.bass_style == :root_fifth && (k / 4).odd? ? fifth : root
            notes << note(start + k, len - k < 3 ? len - k : 3, n, k == 0 ? 110 : 95)
            k += 4
          end
        when :octave
          k = 0
          while k < len
            notes << note(start + k, 1, (k / 2).odd? ? up : root, k == 0 ? 110 : 90)
            k += 2
          end
        when :rhythm
          hits = kicks.select { |h| h >= start && h < start + len }
          hits.unshift(start) unless hits.include?(start)
          hits.each_with_index do |h, j|
            nxt = j + 1 < hits.size ? hits[j + 1] : start + len
            l = nxt - h
            l = 4 if l > 4
            notes << note(h, l, root, h == start ? 110 : 95)
          end
        else # :eighth
          k = 0
          while k < len
            notes << note(start + k, 1, root, k == 0 ? 110 : 90)
            k += 2
          end
        end
        prev = root
      end
      s.last_bass = prev
      notes
    end

    # The Chord line
    def chord_notes(s)
      notes = []
      prev = s.last_voicing
      s.slots.each do |chord, start, len|
        v = Fifths.voice(chord, low: s.chord_low, high: s.chord_high, prev: prev,
                         avoid_pc: chord.bass)
        case s.chord_style
        when :sustain
          v.each { |n| notes << note(start, len, n, 90) }
        when :quarter, :eighth, :offbeat
          step = s.chord_style == :quarter ? 4 : 2
          k = s.chord_style == :offbeat ? 2 : 0
          step = 4 if s.chord_style == :offbeat
          while k < len
            v.each { |n| notes << note(start + k, 1, n, k % 4 == 0 ? 95 : 80) }
            k += step
          end
        when :arp_up, :arp_updown
          seq = v.dup
          if s.chord_style == :arp_updown && v.size > 2
            seq = v + v[1, v.size - 2].reverse
          end
          k = 0
          while k < len
            notes << note(start + k, 1, seq[k % seq.size], k % 4 == 0 ? 95 : 75)
            k += 1
          end
        end
        prev = v
      end
      s.last_voicing = prev
      notes
    end

    def note(pos, len, n, vel)
      { pos: pos, len: len < 1 ? 1 : len, note: n, velocity: vel }
    end
  end
end
