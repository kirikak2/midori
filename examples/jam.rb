# jam.rb -- generate the next pattern and move the music on, by touch
# (docs/PROGRESSION.md)
#
# Copy this file to /sd/jam.rb and the folder examples/jam/ to /sd/jam/
# (the tests in jam/test/ are not needed there). Run it from the Scripts
# screen, or `load /sd/jam.rb` on the console.
#
# The Sequencer plays a song of its own while this runs (not autosaved):
# Save keeps it in /sd/patterns/, Quit (or Stop) goes back to yours.
# Patch the Sequencer to your synths on the MIDI Devices screen, or with
# MIDI.route below: lines go out on these channels (0-based).

require 'midi'
require 'ui'

%w[fifths harmony rhythm lead engine panel].each { |f| load "#{__dir__}/jam/#{f}.rb" }

# Drums on one channel (GM, ch10)...
drums = Progression::DrumMap.gm(channel: 9, only: [:kick, :snare, :chh, :ohh, :clap,
                                                    :tom_low, :tom_mid, :tom_high])
# ...or one channel per instrument (a drum machine with a channel each):
# drums = Progression::DrumMap.new(kick: [10, 36], snare: [11, 36], chh: [12, 36], ohh: [12, 38])

jam = Progression::Jam.new(
  key: :D, mode: :dorian, tension: 3,
  bars: 2,              # a pattern: 1 / 2 / 4 bars
  chord_every: 1,       # a chord: 0.5 / 1 / 2 bars
  phrase: 4,            # patterns to a cadence
  auto: true,           # move on every pattern by itself
  drums: drums,
  lead_channel: 0, bass_channel: 1, chord_channel: 2,
  bass_style: :eighth,  # :whole :quarter :eighth :root_fifth :octave :rhythm
  chord_style: :sustain, # :sustain :quarter :eighth :offbeat :arp_up :arp_updown
  rhythm_style: :backbeat) # :four :backbeat :half :break :euclid

seq = jam.sequencer
if MIDIDevices.sam2695
  MIDI.route(seq, MIDIDevices.sam2695, channel: [0, 1, 2, 9])
end

panel = Progression::Panel.new(jam).show
puts "Jam: press Play on Tempo to start"
jam.run(panel)
puts "Jam: bye"
