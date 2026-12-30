# ruby examples/jam/test/engine_test.rb
load File.join(File.dirname(__FILE__), "helper.rb")

P = Progression

def jam(**opts)
  seq = FakeSeq.new(4)
  j = P::Jam.new(sequencer: seq, seed: 7, **opts)
  [j, seq]
end

# --- Start -------------------------------------------------------------------
j, seq = jam(bars: 2)
check "lines: lead bass chord drums", 4, seq.lines
check "line names", %w[Lead Bass Chord Drums10], (0..3).map { |i| seq.line(i).name }
check "drums on ch10", 9, seq.line(3).channel
check "A is playing", 0, seq.playing_pattern
check "A has notes", true, seq.notes(0, 3).size > 0
check "A length", 2, seq.patterns[0].length
check "A steps", 32, seq.patterns[0].lines[0].steps
check "A rate 1/16", 16, seq.patterns[0].lines[1].rate

j.tick
check "B written while stopped", true, j.written?
check "B through the draft", [[0, 2], [2, 1]], seq.copies.last(2)
check "B has notes", true, seq.notes(1, 1).size > 0
check "next chords known", 2, j.chords(:next).size
check "nothing queued while stopped", nil, seq.next_pattern

# --- Running: auto queues B, the switch makes A the next ------------------------
seq.running = true
j.tick
check "auto queues B", 1, seq.next_pattern
before_next = j.chords(:next)
seq.finish_pattern
j.tick
check "B playing", 1, seq.playing_pattern
check "committed = B", before_next, j.chords(:playing)
check "next slot A", 0, j.next_slot
check "A rewritten", true, j.written?
j.tick
check "A queued", 0, seq.next_pattern

# --- Instructions ----------------------------------------------------------------
seq.tick = 0
lead_before = seq.notes(0, 0).map { |n| n[:note] }
j.next(lead: :rest)
check "pending", :rest, j.instruction(:lead)
check "dirty until written", false, j.written?
j.tick
check "rest: no lead in next", [], seq.notes(0, 0)
check "other parts untouched by a lead change", true, seq.notes(0, 3).size > 0
drums = seq.notes(0, 3)
j.next(rhythm: :keep)
j.tick
check "rhythm keep keeps the drums", drums, seq.notes(0, 3)
seq.finish_pattern
j.tick
check "instructions done after the switch", :variation, j.instruction(:lead)

# --- The deadline -------------------------------------------------------------------
seq.finish_pattern     # A plays, B is next
j.tick
copies = seq.copies.size
seq.tick = 384 * 2 - 10      # 10 ticks before the end of a 2-bar pattern
j.next(lead: :new)
j.tick
check "too late: not copied", copies, seq.copies.size
check "too late: still waiting", false, j.written?
seq.finish_pattern
j.tick
check "waited instruction kept for the next", :new, j.instruction(:lead)
check "written after the switch", true, j.written?

# --- Manual (no auto) ---------------------------------------------------------------
j2, seq2 = jam(auto: false)
seq2.running = true
j2.tick
check "manual: not queued", nil, seq2.next_pattern
j2.go
j2.tick
check "go queues", 1, seq2.next_pattern

# --- Bars change: Keep tiles the old pattern -------------------------------------
j3, seq3 = jam(bars: 1)
j3.tick
seq3.running = true
j3.tick
seq3.finish_pattern
j3.tick
one_bar = seq3.notes(1, 3)
j3.bars = 2
j3.next(rhythm: :keep)
j3.tick
two = seq3.notes(0, 3)
check "keep over 2 bars doubles the drums", one_bar.size * 2, two.size
check "length follows bars", 2, seq3.patterns[0].length

# --- Keep / split drums -------------------------------------------------------------
check "keep pattern goes to 3", 3, j3.keep
check "then 4", 4, j3.keep
split = P::DrumMap.new(kick: [10, 36], snare: [11, 38], chh: [12, 42])
j4, seq4 = jam(drums: split)
check "split drums: 3 lines added", 6, seq4.lines
check "split channels", [10, 11, 12], (3..5).map { |i| seq4.line(i).channel }
check "kick line has only kicks", [36], seq4.notes(0, 3).map { |n| n[:note] }.uniq
j5, _ = jam(drums: P::DrumMap.new(kick: [1, 36]))
check "overlap warned", true, j5.status.to_s.include?("share a channel")

# --- Settings ---------------------------------------------------------------------
j6, seq6 = jam
j6.set(key: :E, mode: :aeolian)
j6.tick
check "key change next", "E Aeolian", j6.key_name(:next)
check_raises("bad instruction", "unknown instruction") { j6.next(rhythm: :nope) }
check_raises("bad bars", "bars must be") { j6.bars = 3 }

finish
