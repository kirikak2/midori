# engine.rb -- Progression::Jam: writes the next pattern, switches to it
# (docs/PROGRESSION.md §1, §3, §8)
#
# Slots: 0 / 1 play in turn (one plays while the other is written), 2 is the
# draft (generated there, then copied whole with Pattern#copy_to), 3..15 hold
# the patterns kept. Only UI::Sequencer's Ruby API is used.

module Progression
  # Everything the generators carry from one pattern to the next
  class Snapshot
    attr_accessor :harmony, :rhythm, :lead, :serial, :bars

    def initialize(harmony, rhythm, lead, bars)
      @harmony = harmony
      @rhythm = rhythm
      @lead = lead
      @bars = bars
      @serial = 0
    end

    def copy
      c = Snapshot.new(@harmony.copy, @rhythm.copy, @lead.copy, @bars)
      c.serial = @serial
      c
    end
  end

  class Jam
    SLOT_A = 0
    SLOT_B = 1
    DRAFT = 2
    KEEP_FIRST = 3
    MAX_PATTERNS = 16
    DEADLINE = 48              # Ticks before the end after which a write waits
    LEAD_LINE = 0
    BASS_LINE = 1
    CHORD_LINE = 2
    DRUM_LINE = 3              # The first drum line
    PARTS = [:harmony, :rhythm, :lead]
    DEFAULTS = { harmony: :continue, rhythm: :keep, lead: :variation }
    BARS = [1, 2, 4]
    CHORD_LENGTHS = { 0.5 => 8, 1 => 16, 2 => 32 }

    attr_reader :sequencer, :drums, :committed, :pending, :next_slot, :playing,
                :last_write_ms, :status
    attr_accessor :auto

    def initialize(sequencer: nil, key: :C, mode: :ionian, tension: 3, bars: 2, phrase: 4,
                   chord_every: 1, auto: true, drums: DrumMap.gm(channel: 9),
                   lead_channel: 0, bass_channel: 1, chord_channel: 2,
                   bass_style: :eighth, chord_style: :sustain, rhythm_style: :backbeat,
                   density: 5, lead_density: 5, lead_range: [64, 84], bass_range: [28, 48],
                   chord_range: [55, 76], seed: nil)
      raise ArgumentError, "bars must be one of #{BARS.inspect}" unless BARS.include?(bars)
      slot_len = CHORD_LENGTHS[chord_every]
      raise ArgumentError, "chord_every must be 0.5, 1 or 2 (bars)" unless slot_len
      @drums = drums
      @channels = { lead: lead_channel, bass: bass_channel, chord: chord_channel }
      @seq = sequencer || UI::Sequencer.new(lines: DRUM_LINE + drums.channels.size, autosave: false)
      @sequencer = @seq
      @seed = seed || Jam.random_seed
      @bars = bars
      @auto = auto
      @pending = {}
      @rerolls = { harmony: 0, rhythm: 0, lead: 0 }
      @slot_snap = {}
      @status = nil
      @quit = false
      @last_write_ms = 0

      harmony = HarmonyState.new(key: Fifths::Key.new(key, mode), tension: tension,
                                 phrase_len: phrase, slot_len: slot_len,
                                 bass_style: bass_style, chord_style: chord_style,
                                 bass_low: bass_range[0], bass_high: bass_range[1],
                                 chord_low: chord_range[0], chord_high: chord_range[1])
      rhythm = RhythmState.new(style: rhythm_style, density: density)
      lead = LeadState.new(low: lead_range[0], high: lead_range[1], density: lead_density)
      @committed = Snapshot.new(harmony, rhythm, lead, bars)

      setup_lines
      warn_overlaps
      # The first pattern, then the one after it
      @playing = SLOT_A
      @next_slot = SLOT_B
      first = build({ harmony: :start, rhythm: :new, lead: :new }, @committed, nil)
      write(first, SLOT_A, nil)
      @committed = first[:snap]
      @slot_snap[SLOT_A] = first[:snap]
      @seq.play_pattern = SLOT_A
      @dirty = true
      @written = false
      @go = false
      @was_running = false
    end

    def self.random_seed
      Object.const_defined?(:RNG) ? RNG.random_int : 12345
    rescue
      12345
    end

    # --- What the panel and scripts call -----------------------------------

    # Instructions for the next pattern: harmony: / rhythm: / lead:
    def next(harmony: nil, rhythm: nil, lead: nil)
      instruct(:harmony, harmony) if harmony
      instruct(:rhythm, rhythm) if rhythm
      instruct(:lead, lead) if lead
      self
    end

    # One part's instruction (:reroll draws again with the same one)
    def instruct(part, instr)
      raise ArgumentError, "unknown part: #{part.inspect}" unless PARTS.include?(part)
      check(part, instr)
      if instr == :reroll
        @rerolls[part] += 1
      else
        @pending[part] = instr
      end
      @dirty = true
      self
    end

    # The instruction each part will get (pending or the default)
    def instruction(part)
      @pending[part] || DEFAULTS[part]
    end

    # Queue the next pattern
    def go
      @go = true
      self
    end

    def bars
      @bars
    end

    def bars=(n)
      raise ArgumentError, "bars must be one of #{BARS.inspect}" unless BARS.include?(n)
      @bars = n
      @dirty = true
    end

    # Settings that change from the next pattern on
    def set(key: nil, mode: nil, tension: nil, bass_style: nil, chord_style: nil,
            rhythm_style: nil, density: nil, lead_density: nil)
      @overrides ||= {}
      @overrides[:key] = key unless key.nil?
      @overrides[:mode] = mode unless mode.nil?
      @overrides[:tension] = tension unless tension.nil?
      @overrides[:bass_style] = bass_style unless bass_style.nil?
      @overrides[:chord_style] = chord_style unless chord_style.nil?
      @overrides[:rhythm_style] = rhythm_style unless rhythm_style.nil?
      @overrides[:density] = density unless density.nil?
      @overrides[:lead_density] = lead_density unless lead_density.nil?
      @dirty = true
      self
    end

    # Copy the playing pattern to the first free slot from 3 up
    # @return [Integer, nil] the slot
    def keep
      i = KEEP_FIRST
      while i < MAX_PATTERNS
        unless @seq.pattern(i).used?
          @seq.pattern(@playing).copy_to(i)
          @status = "Kept as #{i + 1}"
          return i
        end
        i += 1
      end
      @status = "No free pattern"
      nil
    end

    def save(name = nil)
      n = @seq.save(name)
      @status = "Saved #{n}"
      n
    rescue => e
      @status = "Save failed"
      UI.log("Jam: save failed: #{e.message}") if defined?(UI) && UI.respond_to?(:log)
      nil
    end

    def quit
      @quit = true
    end

    def quit?
      @quit
    end

    # The playing / next pattern's chord names
    def chords(which = :playing)
      snap = which == :playing ? @committed : (@written ? @slot_snap[@next_slot] : nil)
      return [] unless snap
      flats = snap.harmony.key.flats?
      snap.harmony.slots.map { |c, _, _| c.name(flats) }
    end

    def key_name(which = :playing)
      snap = which == :playing ? @committed : (@slot_snap[@next_slot] || @committed)
      snap.harmony.key.name
    end

    # Whether the instructions given so far are in the next pattern already
    def written?
      @written && !@dirty
    end

    # --- The loop ------------------------------------------------------------

    # Call often (every 10 ms or so)
    def tick
      running = @seq.running?
      p = @seq.playing_pattern
      switched(p) if p != @playing
      if running && !@was_running
        @go = true if @auto
      end
      @was_running = running
      try_write if @dirty
      if @go && @written && !@dirty
        if running
          if @seq.next_pattern.nil?
            @seq.play_pattern = @next_slot
            @go = false
          end
        else
          @seq.play_pattern = @next_slot   # Stopped: switches now
          @go = false
        end
      end
    end

    # UI.process + tick until Quit or the script is asked to stop
    def run(panel = nil)
      sm = Object.const_defined?(:ScriptManager) ? ScriptManager.new : nil
      until @quit
        UI.process
        tick
        panel.refresh if panel
        break if sm && sm.stop_requested?
        MIDI.sleep_ms(10)
      end
    end

    # --- Inside --------------------------------------------------------------

    private

    def check(part, instr)
      list = case part
             when :harmony then Harmony::INSTRUCTIONS
             when :rhythm  then Rhythm::INSTRUCTIONS
             else Lead::INSTRUCTIONS
             end
      raise ArgumentError, "#{part}: unknown instruction #{instr.inspect}" unless list.include?(instr)
    end

    def setup_lines
      line(LEAD_LINE, "Lead", @channels[:lead])
      line(BASS_LINE, "Bass", @channels[:bass])
      line(CHORD_LINE, "Chord", @channels[:chord])
      @drum_lines = {}
      @drums.channels.each_with_index do |ch, i|
        line(DRUM_LINE + i, @drums.line_name(ch), ch)
        @drum_lines[ch] = DRUM_LINE + i
      end
    end

    def line(index, name, channel)
      while @seq.lines <= index
        break unless @seq.add_line
      end
      @seq.line(index, name: name, mode: :grid, channel: channel)
    end

    def warn_overlaps
      melodic = @channels.values
      @drums.channels.each do |ch|
        next unless melodic.include?(ch)
        msg = "Jam: drums on ch#{ch + 1} share a channel with lead / bass / chord"
        @status = msg
        puts msg
      end
    end

    def switched(p)
      if p == @next_slot && @slot_snap[p]
        @committed = @slot_snap[p]
        @next_slot = p == SLOT_A ? SLOT_B : SLOT_A
        # Instructions that made it into the pattern now playing are done;
        # ones that did not wait for the next
        @pending = {} if @written && !@dirty
      else
        # Picked by hand (a kept pattern): carry on from what we last played
        @next_slot = p == SLOT_A ? SLOT_B : SLOT_A
      end
      @playing = p
      @written = false
      @dirty = true
      @go = true if @auto
    end

    def apply_overrides(snap)
      o = @overrides
      return unless o
      h = snap.harmony
      if o[:key] || o[:mode]
        k = h.key
        h.key = Fifths::Key.new(o[:key] || k.tonic, o[:mode] || k.brightness)
      end
      h.tension = o[:tension] if o[:tension]
      h.bass_style = o[:bass_style] if o[:bass_style]
      h.chord_style = o[:chord_style] if o[:chord_style]
      snap.rhythm.style = o[:rhythm_style] if o[:rhythm_style]
      snap.rhythm.density = o[:density] if o[:density]
      snap.lead.density = o[:lead_density] if o[:lead_density]
    end

    def rng(snap, part)
      Rand.new(Rand.mix(@seed, snap.serial, PARTS.index(part), @rerolls[part]))
    end

    # Generates a pattern from `base` (a Snapshot) with `instr`.
    # @return [Hash] { snap:, lines: { line => notes or :keep }, bars: }
    def build(instr, base, base_bars)
      snap = base.copy
      snap.serial += 1
      apply_overrides(snap)
      bars = @bars
      snap.bars = bars
      lines = {}

      r_instr = instr[:rhythm]
      snap.rhythm, hits = Rhythm.generate(snap.rhythm, r_instr, bars, rng(snap, :rhythm))
      if r_instr == :keep && base_bars
        @drum_lines.each_value { |l| lines[l] = :keep }
      else
        by_channel = @drums.notes(hits)
        by_channel.each { |ch, notes| lines[@drum_lines[ch]] = notes }
      end

      h_instr = instr[:harmony]
      snap.harmony = Harmony.generate(snap.harmony, h_instr, bars, rng(snap, :harmony))
      if h_instr == :keep && base_bars
        lines[BASS_LINE] = :keep
        lines[CHORD_LINE] = :keep
      else
        lines[BASS_LINE] = Harmony.bass_notes(snap.harmony, Rhythm.kick_steps(hits))
        lines[CHORD_LINE] = Harmony.chord_notes(snap.harmony)
      end

      l_instr = instr[:lead]
      snap.lead, lead_notes = Lead.generate(snap.lead, l_instr, snap.harmony, bars, rng(snap, :lead))
      lines[LEAD_LINE] = l_instr == :keep && base_bars ? :keep : lead_notes

      { snap: snap, lines: lines, bars: bars }
    end

    # Writes a generated pattern into `slot` (straight, or through the draft
    # when `base` -- the pattern it continues -- is given)
    def write(result, slot, base)
      bars = result[:bars]
      target = base.nil? ? slot : DRAFT
      if base.nil?
        @seq.pattern(slot).clear
      else
        @seq.pattern(base).copy_to(DRAFT)
      end
      pat = @seq.pattern(target)
      base_bars = base.nil? ? bars : (@slot_snap[base] ? @slot_snap[base].bars : bars)
      result[:lines].each do |index, notes|
        l = pat.line(index)
        if notes == :keep
          next if base_bars == bars
          notes = tile(l.notes, base_bars * 16, bars * 16)
        end
        l.rate = 16
        l.steps = bars * 16
        l.notes = notes
      end
      pat.length = bars
      return true if base.nil?
      return false unless writable?
      @seq.pattern(DRAFT).copy_to(slot)
      true
    end

    # Never over the pattern playing; nor so close to the switch that the
    # copy could land after it (the instructions then wait for the next one)
    def writable?
      p = @seq.playing_pattern
      return false if p != @playing || p == @next_slot
      return true unless @seq.running?
      @seq.pattern(p).ticks - @seq.position[:tick] >= DEADLINE
    end

    def tile(notes, from_steps, to_steps)
      out = []
      off = 0
      while off < to_steps
        notes.each do |n|
          pos = n[:pos] + off
          next if pos >= to_steps
          len = n[:len]
          len = to_steps - pos if pos + len > to_steps
          out << { pos: pos, len: len, note: n[:note], velocity: n[:velocity] }
        end
        off += from_steps
      end
      out
    end

    def try_write
      return unless writable?
      t0 = Jam.now_ms
      instr = {}
      PARTS.each { |part| instr[part] = instruction(part) }
      result = build(instr, @committed, @committed.bars)
      if write(result, @next_slot, @playing)
        @slot_snap[@next_slot] = result[:snap]
        @written = true
        @dirty = false
      end
      @last_write_ms = Jam.now_ms - t0
    end

    def self.now_ms
      Object.const_defined?(:Machine) && Machine.respond_to?(:uptime_us) ? Machine.uptime_us / 1000 : 0
    rescue
      0
    end
  end
end
