# lead.rb -- a motif (rhythm + contour) played over the chords
# (docs/PROGRESSION.md §7)

module Progression
  class LeadState
    attr_accessor :rhythm, :contour, :span, :last_note, :low, :high, :density

    def initialize(low: 60, high: 84, density: 5)
      @rhythm = []      # [[step, length], ...] within the motif's span
      @contour = []     # Scale steps from the note before, one per rhythm entry
      @span = 16        # The motif's length in sixteenths (16 or 32)
      @last_note = nil
      @low = low
      @high = high
      @density = density
    end

    def copy
      c = LeadState.new(low: @low, high: @high, density: @density)
      c.rhythm = @rhythm.map { |x| x.dup }
      c.contour = @contour.dup
      c.span = @span
      c.last_note = @last_note
      c
    end
  end

  module Lead
    INSTRUCTIONS = [:rest, :keep, :variation, :new, :answer, :reroll]

    # How much a step wants a note: beats, eighths, sixteenths
    STEP_WEIGHT = [3.0, 0.6, 1.5, 0.6]

    module_function

    # @return [state, notes]
    def generate(state, instr, harmony, bars, rng)
      s = state.copy
      total = bars * 16
      case instr
      when :rest
        return [s, []]
      when :new, :reroll
        new_motif(s, total, rng)
      when :variation
        s.rhythm.empty? ? new_motif(s, total, rng) : vary(s, rng)
      when :answer
        if s.rhythm.empty?
          new_motif(s, total, rng)
        else
          s.contour = s.contour.map { |d| -d }
        end
      when :keep
        new_motif(s, total, rng) if s.rhythm.empty?
      else
        raise ArgumentError, "unknown lead instruction: #{instr.inspect}"
      end
      notes = realize(s, harmony, total, instr == :answer)
      [s, notes]
    end

    def new_motif(s, total, rng)
      s.span = total >= 32 && rng.chance(0.5) ? 32 : 16
      count = (2 + s.density * 0.8 * s.span / 16).to_i
      count = s.span / 2 if count > s.span / 2
      chosen = []
      while chosen.size < count
        weights = []
        i = 0
        while i < s.span
          weights << (chosen.include?(i) ? 0.0 : STEP_WEIGHT[i % 4])
          i += 1
        end
        k = rng.weighted_index(weights)
        break if k.nil?
        chosen << k
      end
      chosen = chosen.sort
      chosen.unshift(0) if !chosen.include?(0) && rng.chance(0.6)
      s.rhythm = []
      chosen.each_with_index do |st, j|
        nxt = j + 1 < chosen.size ? chosen[j + 1] : s.span
        len = nxt - st
        len = 4 if len > 4
        s.rhythm << [st, len]
      end
      # An arch: up through the first half, down after
      s.contour = []
      s.rhythm.each_with_index do |r, j|
        up = j < s.rhythm.size / 2
        pool = up ? [0, 1, 1, 2, -1, 3] : [0, -1, -1, -2, 1, -3]
        s.contour << (j == 0 ? 0 : rng.pick(pool))
      end
    end

    def vary(s, rng)
      s.contour = s.contour.map { |d| -d } if rng.chance(0.3)
      if rng.chance(0.4) && s.rhythm.size > 1
        j = 1 + rng.int(s.rhythm.size - 1)
        st, len = s.rhythm[j]
        if rng.chance(0.5)
          s.rhythm.delete_at(j)
          s.contour.delete_at(j)
        else
          s.rhythm[j] = [st, len > 1 ? len - 1 : len]
          free = st + 2
          if free < s.span && !s.rhythm.index { |x| x[0] == free }
            s.rhythm << [free, 1]
            s.contour << rng.pick([-1, 1, 2, -2])
          end
        end
        order = (0...s.rhythm.size).to_a.sort_by { |k| s.rhythm[k][0] }
        s.rhythm = order.map { |k| s.rhythm[k] }
        s.contour = order.map { |k| s.contour[k] }
      end
    end

    def chord_at(harmony, step)
      found = nil
      harmony.slots.each { |c, st, ln| found = c if step >= st && step < st + ln }
      found || (harmony.slots.empty? ? harmony.key.tonic_chord : harmony.slots[-1][0])
    end

    # Move `steps` along the key's scale from `note`
    def scale_step(key, note, steps)
      scale = key.scale
      n = note
      dir = steps > 0 ? 1 : -1
      k = steps.abs
      while k > 0
        n += dir
        n += dir until scale.include?(n % 12)
        k -= 1
      end
      n
    end

    def realize(s, harmony, total, answer)
      key = harmony.key
      notes = []
      prev = s.last_note || (s.low + s.high) / 2
      off = 0
      while off < total
        s.rhythm.each_with_index do |r, j|
          st = r[0] + off
          next if st >= total
          len = r[1]
          len = total - st if st + len > total
          target = scale_step(key, prev, s.contour[j] || 0)
          target -= 12 while target > s.high
          target += 12 while target < s.low
          chord = chord_at(harmony, st)
          last = answer && j == s.rhythm.size - 1 && off + s.span >= total
          pcs = last ? key.tonic_chord.pcs : (st % 4 == 0 ? chord.pcs : key.scale)
          best = nil
          pcs.each do |pc|
            n = Fifths.nearest(pc, target, s.low, s.high)
            best = n if best.nil? || (n - target).abs < (best - target).abs
          end
          notes << { pos: st, len: len, note: best, velocity: st % 4 == 0 ? 100 : 82 }
          prev = best
        end
        off += s.span
      end
      s.last_note = prev
      notes
    end
  end
end
