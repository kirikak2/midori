# Shared by the host tests (CRuby):  ruby examples/jam/test/<name>_test.rb
#
# Loads the library and gives a stand-in for UI::Sequencer that keeps the
# patterns in Ruby, so the engine can be run without the device.

dir = File.expand_path("..", File.dirname(__FILE__))
%w[fifths harmony rhythm lead engine].each { |f| load File.join(dir, "#{f}.rb") }

$passed = 0
$failed = 0

def check(name, expected, actual)
  if expected == actual
    $passed += 1
  else
    $failed += 1
    puts "FAIL #{name}: expected #{expected.inspect}, got #{actual.inspect}"
  end
end

def check_true(name, value)
  check(name, true, value ? true : false)
end

def check_raises(name, pattern)
  yield
  $failed += 1
  puts "FAIL #{name}: nothing raised"
rescue ArgumentError => e
  if e.message.include?(pattern)
    $passed += 1
  else
    $failed += 1
    puts "FAIL #{name}: raised #{e.message.inspect}, wanted #{pattern.inspect}"
  end
end

def finish
  puts "#{$passed} passed, #{$failed} failed"
  exit($failed == 0 ? 0 : 1)
end

# --- A Sequencer in Ruby ---------------------------------------------------

class FakeSeq
  TICKS_PER_BAR = 384

  class FakeLine
    attr_accessor :name, :mode, :channel, :mute, :rate, :steps, :notes

    def initialize
      @notes = []
      @rate = 16
      @steps = 16
      @mute = false
    end

    def copy
      l = FakeLine.new
      l.name = @name
      l.mode = @mode
      l.channel = @channel
      l.mute = @mute
      l.rate = @rate
      l.steps = @steps
      l.notes = @notes.map { |n| n.dup }
      l
    end

    def configure(name: nil, mode: nil, channel: nil)
      @name = name if name
      @mode = mode if mode
      @channel = channel if channel
      self
    end

    def mute=(on)
      @mute = on
    end

    def notes=(list)
      list.each do |n|
        raise "bad note #{n.inspect}" if n[:pos] < 0 || n[:len] < 1 || n[:pos] + n[:len] > 64
        raise "bad pitch #{n.inspect}" if n[:note] < 0 || n[:note] > 127
      end
      @notes = list.map { |n| n.dup }.sort_by { |n| [n[:pos], n[:note]] }
    end
  end

  class FakePattern
    attr_accessor :lines, :length, :used

    def initialize(count)
      @lines = Array.new(count) { FakeLine.new }
      @length = 0
      @used = false
    end

    def copy
      p = FakePattern.new(0)
      p.lines = @lines.map { |l| l.copy }
      p.length = @length
      p.used = @used
      p
    end
  end

  class PatternRef
    def initialize(seq, i)
      @seq = seq
      @i = i
    end

    def used?
      @seq.patterns[@i].used
    end

    def line(n)
      @seq.patterns[@i].used = true
      @seq.patterns[@i].lines[n]
    end

    def length=(bars)
      @seq.patterns[@i].length = bars
    end

    def ticks
      @seq.patterns[@i].length * TICKS_PER_BAR
    end

    def clear
      @seq.patterns[@i] = FakePattern.new(@seq.lines)
    end

    def copy_to(dst)
      @seq.copies << [@i, dst]
      raise "copy over the playing pattern while running" if dst == @seq.playing_pattern && @seq.running?
      @seq.patterns[dst] = @seq.patterns[@i].copy
    end
  end

  attr_accessor :running, :playing_pattern, :next_pattern, :tick, :copies, :patterns, :line_count

  def initialize(lines)
    @line_count = lines
    @patterns = Array.new(16) { FakePattern.new(lines) }
    @playing_pattern = 0
    @next_pattern = nil
    @running = false
    @tick = 0
    @copies = []
    @song = FakePattern.new(lines)   # Line settings (the song's)
  end

  def lines
    @line_count
  end

  def add_line
    return false if @line_count >= 16
    @line_count += 1
    @patterns.each { |p| p.lines << FakeLine.new }
    @song.lines << FakeLine.new
    @line_count - 1
  end

  def line(n, **opts)
    @song.lines[n].configure(**opts)
  end

  def running?
    @running
  end

  def pattern(i)
    PatternRef.new(self, i)
  end

  def play_pattern=(i)
    if @running
      @next_pattern = i
    else
      @playing_pattern = i
      @tick = 0
    end
  end

  def position
    { pattern: @playing_pattern, tick: @tick }
  end

  def save(name = nil)
    name || "SONG001"
  end

  # Plays on to the end of the pattern; switches if one is queued
  def finish_pattern
    @tick = 0
    if @next_pattern
      @playing_pattern = @next_pattern
      @next_pattern = nil
    end
  end

  def notes(pattern, line)
    @patterns[pattern].lines[line].notes
  end
end
