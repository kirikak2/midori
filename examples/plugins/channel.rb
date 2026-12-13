# channel.rb -- チャンネル変換（docs/MIDI_FILTER_REGISTRY.md）
#
# /sd/plugins/ に置くと起動時に読み込まれる（プラグイン）。MIDI Devices 画面でパッチを長押し →
# Filters タブで「Ch Map」を選ぶと、受けたチャンネルメッセージのチャンネルを
# 書き換えて送る（例: ch5 → ch1）。
#
# 入力チャンネル 1〜16 のそれぞれに「送り先のチャンネルの集合」を持つ（パラメータ
# In1〜In16、種類は :channels）。初期値は素通し（In1 → 1、In2 → 2 …）。集合が空なら
# そのチャンネルは捨てる。2 つ以上なら全部へ送る（レイヤー）。
#
# 設定は Home に出るパネルで変える。左の 4x4 で入力チャンネルを選び、右の 4x4 で
# その送り先をトグルする。左のパッドには行き先が出る（"5"＝素通し、"5>1"、
# "5>-"＝捨てる、"5>1+"＝複数）。下の段は Reset（全部素通し）/ Clear（全部捨てる。
# 必要なチャンネルだけ足していく）と、選んでいる入力の Thru / Drop。
# 選んだ Ch Map をもう一度長押しして出るパラメータ画面でも、In ごとに 16 個の
# トグルで変えられる。
#
# NoteMap で note off を note on と同じチャンネルへ送るので、押さえている間に
# 行き先を変えても、離したときは押したときのチャンネルの音が止まる。

class ChannelMap < MIDI::Filter
  label "Ch Map"
  # types は宣言しない（全チャンネルメッセージ。クロックなどは C から直接）

  INS = []
  16.times do |ch|
    INS << :"in#{ch + 1}"
    param INS[ch], :channels, default: [ch], label: "In#{ch + 1}"
  end

  # 3 本の規則だった頃のパラメータ（from1..3 / to1..3 / other）を読み替える
  def instantiate(params = nil)
    return super unless params && params.key?(:from1)
    f = super(ChannelMap.migrate(params))
    f.migrated!
    f
  end

  # { from1:, to1:, ..., other: } -> { in1: mask, ... }（値は画面と NVS の整数）
  def self.migrate(old)
    drop = old[:other].to_i == 1
    sets = []
    16.times { |ch| sets << (drop ? [] : [ch]) }
    touched = []
    3.times do |i|
      from = old[:"from#{i + 1}"]
      next if from.nil? || from < 0 || from > 15
      unless touched.include?(from)
        sets[from] = []
        touched << from
      end
      to = old[:"to#{i + 1}"]
      sets[from] << to if to && to >= 0 && to <= 15 && !sets[from].include?(to)
    end
    out = {}
    16.times { |ch| out[INS[ch]] = sets[ch] }
    out
  end

  def migrated!
    @migrated = true
  end

  def setup
    @map = MIDI::NoteMap.new
    @sel = 0
    # 読み替えた値を画面と保存にも反映する
    if @migrated && @chain
      @chain._param_set(self, INS[0])
      @migrated = false
    end
  end

  def call(m)
    if m.type == :note_on || m.type == :note_off
      @map.apply(m) { |x| remap(x) }
    else
      remap(m)
    end
  end

  # m を行き先のチャンネルへ。Message / Array / nil（捨てる）
  def remap(m)
    outs = params[INS[m.channel]]
    return nil if outs.empty?
    if outs.size == 1
      return m if outs[0] == m.channel
      return m.with(channel: outs[0])
    end
    outs.map { |ch| m.with(channel: ch) }
  end

  # --- パネルから ---

  def choose(ch)
    old = @sel
    @sel = ch
    paint_in(old)
    paint_in(ch)
    paint_outs
  end

  def toggle(out)
    list = params[INS[@sel]].dup
    if list.include?(out)
      list.delete(out)
    else
      list << out
    end
    set_param(INS[@sel], list)
  end

  def thru_selected
    set_param(INS[@sel], [@sel])
  end

  def drop_selected
    set_param(INS[@sel], [])
  end

  def reset_all
    16.times { |ch| set_param(INS[ch], [ch]) }
  end

  def clear_all
    16.times { |ch| set_param(INS[ch], []) }
  end

  # パネル: 左 4x4 = 入力チャンネル（タップで選ぶ）、右 4x4 = 選んだ入力の送り先
  # （タップでトグル）、下の段に Reset / Clear と選んだ入力の Thru / Drop
  def layout(ui)
    f = self
    @panel = ui.layout(cols: [2, 2, 2, 2, 1, 2, 2, 2, 2], rows: 5) do
      16.times do |ch|
        pad(col: ch % 4, row: ch / 4, id: :"i#{ch}",
            label: f.in_label(ch), color: f.in_color(ch)) { f.choose(ch) }
        pad(col: 5 + ch % 4, row: ch / 4, id: :"o#{ch}",
            label: (ch + 1).to_s, color: f.out_color(ch)) { f.toggle(ch) }
      end
      pad(col: 0..1, row: 4, label: "Reset") { f.reset_all }
      pad(col: 2..3, row: 4, label: "Clear") { f.clear_all }
      pad(col: 5..6, row: 4, id: :thru, label: f.thru_label, color: :cyan) { f.thru_selected }
      pad(col: 7..8, row: 4, id: :drop, label: f.drop_label, color: :red) { f.drop_selected }
    end
  end

  # "5"（素通し）/ "5>1" / "5>-"（捨てる）/ "5>1+"（複数）
  def in_label(ch)
    outs = params[INS[ch]]
    n = (ch + 1).to_s
    return "#{n}>-" if outs.empty?
    return n if outs.size == 1 && outs[0] == ch
    return "#{n}>#{outs[0] + 1}" if outs.size == 1
    "#{n}>#{outs[0] + 1}+"
  end

  # 選んでいる入力はオレンジ。ほかは素通し = 灰、変換 = 水色、捨てる = 赤
  def in_color(ch)
    return :orange if ch == @sel
    outs = params[INS[ch]]
    return :red if outs.empty?
    return :gray if outs.size == 1 && outs[0] == ch
    :cyan
  end

  def out_color(ch)
    params[INS[@sel]].include?(ch) ? :green : :gray
  end

  def thru_label
    "Thru #{@sel + 1}"
  end

  def drop_label
    "Drop #{@sel + 1}"
  end

  def param_changed(name, value)
    ch = INS.index(name)
    return unless ch
    paint_in(ch)
    paint_outs if ch == @sel
  end

  private

  def paint_in(ch)
    return unless @panel
    pad = @panel[:"i#{ch}"]
    return unless pad
    pad.label = in_label(ch)
    pad.color = in_color(ch)
  end

  def paint_outs
    return unless @panel
    16.times do |ch|
      pad = @panel[:"o#{ch}"]
      pad.color = out_color(ch) if pad
    end
    t = @panel[:thru]
    t.label = thru_label if t
    d = @panel[:drop]
    d.label = drop_label if d
  end
end

MIDI.register_filter(:chmap, ChannelMap.new)
