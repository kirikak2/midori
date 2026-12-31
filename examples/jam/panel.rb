# panel.rb -- the Jam layout: instructions for the next pattern, Go, Keep...
# (docs/PROGRESSION.md §9)

module Progression
  class Panel
    SELECTED = :cyan
    WAITING = :orange      # Chosen, not in the next pattern yet
    IDLE = :gray
    INFO = :purple

    # [part, [[instruction, label], ...]] per row (a part may take two rows)
    ROWS = [
      [:lead,    "Lead",   [[:rest, "Rest"], [:keep, "Keep"], [:variation, "Vary"], [:new, "New"], [:answer, "Answer"]]],
      [:harmony, "Chords", [[:keep, "Keep"], [:continue, "Cont"], [:resolve, "Resolve"], [:flat, "Key b"], [:sharp, "Key #"]]],
      [:harmony, nil,      [[:darker, "Bright -"], [:brighter, "Bright +"], [:parallel, "Paral"],
                            [:tension_down, "Tens -"], [:tension_up, "Tens +"]]],
      [:rhythm,  "Rhythm", [[:keep, "Keep"], [:variation, "Vary"], [:fill, "Fill"], [:build, "Build"], [:break, "Break"]]],
    ]
    MUTE_LINES = { lead: [Jam::LEAD_LINE], harmony: [Jam::BASS_LINE, Jam::CHORD_LINE] }

    attr_reader :layout

    def initialize(jam, title: "Jam")
      @jam = jam
      @cache = {}
      @ids = {}      # [part, instr] => pad id
      panel = self
      j = jam
      ids = @ids
      rows = ROWS
      idle = IDLE
      info = INFO
      bars = Jam::BARS
      # A block with an argument: the builder is passed in (no instance_eval),
      # so the locals and constants here are plain closures
      @layout = UI.layout(title, cols: 7, rows: 5) do |ui|
        rows.each_with_index do |row, r|
          part = row[0]
          if row[1]
            ui.pad(col: 0, row: r, id: :"mute_#{part}", label: row[1], color: :white,
                   type: :toggle) { |on| panel.mute(part, on) }
          end
          row[2].each_with_index do |pair, c|
            instr = pair[0]
            id = :"#{part}_#{instr}"
            ids[[part, instr]] = id
            ui.pad(col: c + 1, row: r, id: id, label: pair[1], color: idle) { j.instruct(part, instr) }
          end
        end
        ui.pad(col: 6, row: 0, id: :now, label: "-", color: info)
        ui.pad(col: 6, row: 1, id: :upnext, label: "...", color: info)
        ui.pad(col: 6, row: 2, id: :key, label: "", color: info)
        ui.pad(col: 6, row: 3, id: :rhythm_new, label: "New", color: idle) { j.instruct(:rhythm, :new) }
        # (Under the Chords heading, where the second row has none)
        ui.pad(col: 0, row: 2, id: :harmony_reroll, label: "Reroll", color: idle) { j.instruct(:harmony, :reroll) }
        ui.pad(col: 0..1, row: 4, id: :go, label: "GO", color: :green) { j.go }
        ui.pad(col: 2, row: 4, id: :auto, label: "Auto", color: :yellow) { j.auto = !j.auto }
        ui.pad(col: 3, row: 4, id: :bars, label: "", color: :blue) do
          j.bars = bars[(bars.index(j.bars) + 1) % bars.size]
        end
        ui.pad(col: 4, row: 4, id: :keep, label: "Keep pat", color: :magenta) { j.keep }
        ui.pad(col: 5, row: 4, id: :save, label: "Save", color: :magenta) { j.save }
        ui.pad(col: 6, row: 4, id: :quit, label: "Quit", color: :red) { j.quit }
      end
      ids[[:rhythm, :new]] = :rhythm_new
      ids[[:harmony, :reroll]] = :harmony_reroll
      refresh
    end

    def show
      @layout.show
      self
    end

    def mute(part, on)
      lines = MUTE_LINES[part]
      if part == :rhythm
        lines = []
        @jam.drums.channels.each_with_index { |_, i| lines << Jam::DRUM_LINE + i }
      end
      lines.each { |l| @jam.sequencer.line(l).mute = on }
    end

    # Colours and labels from the Jam's state (call from the loop)
    def refresh
      written = @jam.written?
      @ids.each do |pair, id|
        part = pair[0]
        instr = pair[1]
        chosen = @jam.pending[part]
        color = IDLE
        if chosen == instr
          color = written ? SELECTED : WAITING
        elsif chosen.nil? && Jam::DEFAULTS[part] == instr
          color = SELECTED
        end
        set(id, :color, color)
      end
      set(:auto, :color, @jam.auto ? :yellow : IDLE)
      set(:bars, :label, "#{@jam.bars} bar")
      now = @jam.chords(:playing)
      set(:now, :label, now.empty? ? "-" : now.join(" "))
      up = @jam.chords(:next)
      set(:upnext, :label, up.empty? ? "..." : "> " + up.join(" "))
      set(:key, :label, @jam.key_name(:next))
      st = @jam.status
      if st != @last_status
        @last_status = st
        @status_until = Jam.now_ms + 3000
      end
      set(:go, :label, st && Jam.now_ms < @status_until ? st : "GO")
    end

    private

    def set(id, what, value)
      k = [id, what]
      return if @cache[k] == value
      @cache[k] = value
      pad = @layout[id]
      return unless pad
      if what == :color
        pad.color = value
      else
        pad.label = value
      end
    end
  end
end
