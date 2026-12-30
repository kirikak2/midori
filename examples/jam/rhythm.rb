# rhythm.rb -- drums by instrument name, and the map to channels / notes
# (docs/PROGRESSION.md §6)
#
# Hits are { instrument => [[step, velocity], ...] } in sixteenths from the
# pattern's top. The generator never sees a channel or a note number: the
# DrumMap turns instruments into lines (one per channel) and notes.

module Progression
  class DrumMap
    INSTRUMENTS = [:kick, :snare, :rim, :clap, :chh, :ohh, :ride, :crash,
                   :tom_low, :tom_mid, :tom_high, :perc1, :perc2]
    GM = { kick: 36, snare: 38, rim: 37, clap: 39, chh: 42, ohh: 46, ride: 51, crash: 49,
           tom_low: 45, tom_mid: 47, tom_high: 50, perc1: 56, perc2: 54 }
    # What stands in for an instrument the map does not have
    FALLBACK = { ohh: [:chh], clap: [:snare], rim: [:snare], ride: [:chh],
                 crash: [:ride, :ohh], tom_low: [:tom_mid, :tom_high, :snare],
                 tom_mid: [:tom_low, :tom_high, :snare], tom_high: [:tom_mid, :tom_low, :snare],
                 perc1: [], perc2: [], kick: [], snare: [], chh: [] }
    MAX_LINES = 13

    attr_reader :entries

    # GM notes on one channel (0-based: 9 = ch10)
    def self.gm(channel: 9, only: nil)
      h = {}
      (only || GM.keys).each { |i| h[i] = [channel, GM[i]] }
      new(h)
    end

    # entries: { kick: [channel, note], snare: [channel, note, { vel: 0.9, length: 2 }], ... }
    def initialize(entries)
      @entries = {}
      entries.each do |inst, spec|
        raise ArgumentError, "unknown drum: #{inst.inspect}" unless INSTRUMENTS.include?(inst)
        ch, nt, opts = spec
        opts ||= {}
        if !ch.is_a?(Integer) || ch < 0 || ch > 15 || !nt.is_a?(Integer) || nt < 0 || nt > 127
          raise ArgumentError, "drum #{inst}: [channel 0..15, note 0..127]"
        end
        @entries[inst] = { channel: ch, note: nt, vel: (opts[:vel] || 1.0).to_f,
                           length: (opts[:length] || 1).to_i }
      end
      raise ArgumentError, "a drum map needs at least one instrument" if @entries.empty?
      raise ArgumentError, "a drum map makes at most #{MAX_LINES} lines" if channels.size > MAX_LINES
    end

    # The channels, in the order their first instrument was given: one line each
    def channels
      list = []
      @entries.each_value { |e| list << e[:channel] unless list.include?(e[:channel]) }
      list
    end

    def instruments_on(channel)
      list = []
      @entries.each { |i, e| list << i if e[:channel] == channel }
      list
    end

    def line_name(channel)
      insts = instruments_on(channel)
      if insts.size == 1
        n = insts[0].to_s
        n[0].upcase + n[1, n.size - 1]
      else
        "Drums#{channel + 1}"
      end
    end

    # The instrument that plays `inst` (itself, a stand-in, or nil)
    def resolve(inst)
      return inst if @entries[inst]
      (FALLBACK[inst] || []).each { |f| return f if @entries[f] }
      nil
    end

    def [](inst)
      @entries[inst]
    end

    # { channel => [note hashes] } for hits (instrument names as generated)
    def notes(hits)
      out = {}
      channels.each { |c| out[c] = [] }
      hits.each do |inst, list|
        real = resolve(inst)
        next unless real
        e = @entries[real]
        list.each do |step, vel|
          v = (vel * e[:vel]).to_i
          v = 1 if v < 1
          v = 127 if v > 127
          out[e[:channel]] << { pos: step, len: e[:length], note: e[:note], velocity: v }
        end
      end
      out
    end
  end

  class RhythmState
    attr_accessor :style, :density, :hits

    def initialize(style: :backbeat, density: 5)
      @style = style
      @density = density
      @hits = {}        # The pattern's, without a one-shot fill
    end

    def copy
      c = RhythmState.new(style: @style, density: @density)
      h = {}
      @hits.each { |k, v| h[k] = v.map { |x| x.dup } }
      c.hits = h
      c
    end
  end

  module Rhythm
    INSTRUCTIONS = [:keep, :variation, :fill, :build, :break, :new, :reroll]
    STYLES = [:four, :backbeat, :half, :break, :euclid]

    # One bar per instrument, a digit a sixteenth: chance 0..9 (9 = always,
    # an anchor Variation keeps)
    TABLES = {
      four: {
        kick:  "9000900090009000",
        snare: "0000900000009000",
        chh:   "1090109010901090",
        ohh:   "0020002000200020",
        clap:  "0000300000003000",
      },
      backbeat: {
        kick:  "9000002090200010",
        snare: "0000900100009001",
        chh:   "9050905090509050",
        ohh:   "0000000000000020",
      },
      half: {
        kick:  "9000000000300000",
        snare: "0000000090000000",
        chh:   "9030903090309030",
        rim:   "0000001000000010",
      },
      break: {
        kick:  "9000000090300100",
        snare: "0000900300009030",
        chh:   "9393939393939393",
        ohh:   "0000000000000030",
      },
    }
    FILL = {
      snare:    "0000000066778899",
      tom_high: "0000000000009000",
      tom_mid:  "0000000000000900",
      tom_low:  "0000000000000099",
      kick:     "9000000000000000",
    }

    module_function

    # The hits for the next pattern and the new state
    # @return [state, hits]
    def generate(state, instr, bars, rng)
      s = state.copy
      total = bars * 16
      case instr
      when :keep
        s.hits = tile(s.hits, total) unless s.hits.empty?
        s.hits = fresh(s, bars, rng) if s.hits.empty?
        return [s, s.hits]
      when :new, :reroll
        s.hits = fresh(s, bars, rng)
      when :variation
        s.hits = s.hits.empty? ? fresh(s, bars, rng) : vary(tile(s.hits, total), total, rng)
      when :build
        s.density = s.density + 2 > 10 ? 10 : s.density + 2
        s.hits = build(s.hits.empty? ? fresh(s, bars, rng) : tile(s.hits, total), s, bars, rng)
      when :break
        s.density = s.density - 3 < 0 ? 0 : s.density - 3
        s.hits = sparse(s.hits.empty? ? fresh(s, bars, rng) : tile(s.hits, total))
      when :fill
        base = s.hits.empty? ? fresh(s, bars, rng) : tile(s.hits, total)
        s.hits = base
        return [s, fill(base, total, rng)]
      else
        raise ArgumentError, "unknown rhythm instruction: #{instr.inspect}"
      end
      [s, s.hits]
    end

    def chance_of(digit, density, anchor)
      p = digit / 9.0
      return p if anchor
      p *= 0.4 + density * 0.12
      p > 0.95 ? 0.95 : p
    end

    def velocity(step, digit)
      return 112 if digit == 9 && step % 4 == 0
      return 100 if digit == 9
      return 55 if digit <= 2
      step % 2 == 0 ? 88 : 72
    end

    def fresh(s, bars, rng)
      return euclid(s, bars, rng) if s.style == :euclid
      table = TABLES[s.style] || TABLES[:backbeat]
      hits = {}
      bar = {}
      table.each do |inst, row|
        list = []
        i = 0
        while i < 16
          d = row[i].to_i
          if d > 0 && rng.chance(chance_of(d, s.density, d == 9))
            list << [i, velocity(i, d)]
          end
          i += 1
        end
        bar[inst] = list
      end
      b = 0
      while b < bars
        bar.each do |inst, list|
          hits[inst] ||= []
          src = b == 0 ? list : flip(list, table[inst], s.density, rng, 1)
          src.each { |st, v| hits[inst] << [st + b * 16, v] }
        end
        b += 1
      end
      hits
    end

    # Bjorklund-style: k hits spread over n steps, rotated
    def euclid_steps(k, n, rot)
      out = []
      i = 0
      while i < n
        out << ((i + rot) % n) if ((i * k) % n) < k
        i += 1
      end
      out.sort
    end

    def euclid(s, bars, rng)
      d = s.density
      spec = { kick: [3 + d / 4, 0], snare: [2, 4], chh: [5 + d / 2, 0], perc1: [3 + rng.int(3), rng.int(4)] }
      hits = {}
      spec.each do |inst, kr|
        k = kr[0]
        rot = kr[1]
        list = []
        b = 0
        while b < bars
          euclid_steps(k, 16, rot).each { |st| list << [st + b * 16, st % 4 == 0 ? 105 : 80] }
          b += 1
        end
        hits[inst] = list
      end
      hits
    end

    # Some non-anchor steps added or taken away (one bar's row as the guide)
    def flip(list, row, density, rng, count)
      out = list.map { |x| x.dup }
      c = 0
      tries = 0
      while c < count && tries < 16
        tries += 1
        st = rng.int(16)
        d = row ? row[st].to_i : 0
        next if d == 9
        have = out.index { |x| x[0] % 16 == st }
        if have
          out.delete_at(have)
        elsif d > 0 || rng.chance(0.2)
          out << [st, velocity(st, d > 0 ? d : 2)]
        else
          next
        end
        c += 1
      end
      out.sort_by { |x| x[0] }
    end

    def tile(hits, total)
      span = 16
      hits.each_value { |l| l.each { |st, _| span = (st / 16 + 1) * 16 if st >= span } }
      out = {}
      hits.each do |inst, list|
        l = []
        off = 0
        while off < total
          list.each { |st, v| l << [st + off, v] if st + off < total }
          off += span
        end
        out[inst] = l
      end
      out
    end

    def vary(hits, total, rng)
      out = {}
      n = 1 + rng.int(3)
      insts = hits.keys
      hits.each { |k, v| out[k] = v.map { |x| x.dup } }
      n.times do
        inst = insts[rng.int(insts.size)]
        list = out[inst]
        st = rng.int(total)
        anchor = (inst == :kick && st % 16 == 0) || (inst == :snare && st % 8 == 4)
        next if anchor
        have = list.index { |x| x[0] == st }
        if have
          list.delete_at(have)
        else
          list << [st, velocity(st, 3)]
        end
        out[inst] = list.sort_by { |x| x[0] }
      end
      out
    end

    def build(hits, s, bars, rng)
      out = {}
      hits.each { |k, v| out[k] = v.map { |x| x.dup } }
      extra = fresh(s, bars, rng)
      extra.each do |inst, list|
        out[inst] ||= []
        list.each do |st, v|
          out[inst] << [st, v] unless out[inst].index { |x| x[0] == st }
        end
        out[inst] = out[inst].sort_by { |x| x[0] }
      end
      out
    end

    def sparse(hits)
      out = {}
      hits.each do |inst, list|
        case inst
        when :kick then out[inst] = list.select { |st, _| st % 16 == 0 }
        when :chh  then out[inst] = list.select { |st, _| st % 4 == 2 }
        else out[inst] = []
        end
      end
      out
    end

    def fill(hits, total, rng)
      from = total >= 16 ? total - 16 : 0
      half = total < 16 ? total / 2 : 8
      out = {}
      hits.each do |inst, list|
        out[inst] = list.select { |st, _| st < from + half || inst == :chh || inst == :kick }
      end
      FILL.each do |inst, row|
        l = out[inst] || []
        i = half
        while i < 16 && from + i < total
          d = row[i].to_i
          if d > 0 && rng.chance(d / 9.0) && !l.index { |x| x[0] == from + i }
            l << [from + i, 70 + i * 3]
          end
          i += 1
        end
        out[inst] = l.sort_by { |x| x[0] }
      end
      out
    end

    def kick_steps(hits)
      (hits[:kick] || []).map { |st, _| st }
    end
  end
end
