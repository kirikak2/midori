# seaboard.rb -- ROLI Seaboard BLOCK（Single Channel モード）の 5D を MPE 非対応の音源向けに変換する
#
# /sd/plugins/ に置くと起動時に読み込まれる（プラグイン）。MIDI Devices 画面で Seaboard → 音源の
# パッチを長押し → Filters タブで「Seaboard」を選ぶ。変換先は選んだ Seaboard をもう一度長押しして
# 出るパラメータ画面で変える。
#
# Seaboard BLOCK が Single Channel モードで送るもの（実機のログから）:
#   Strike  note on のベロシティ。弱く弾くと 2〜9 と非常に小さい
#   Press   チャンネルプレッシャー（D0）。note on の直後に 0、離しても 0 に戻さない
#   Glide   ピッチベンド（E0）。ベンドレンジ ±48 半音前提なので、±2 半音の音源ではほとんど動かない。
#           note on の直前に中央（0）へ戻す。押した瞬間に ±10 前後揺れる
#   Slide   CC74。鍵の上の位置そのもの（手前 0 〜 奥 127）で、note on の直前に触れた位置を送る
#   Lift    note off のベロシティ
#   複数の指で押さえると、Press / Glide / Slide は最後に押した指の値になる（チャンネルが 1 つなので）
#
# パラメータ（8 個）:
#   Strike      ベロシティカーブ。linear（そのまま）/ soft / softer（弱いタッチを持ち上げる）/
#               hard / fix64 / fix100 / fix127（固定）
#   Press       プレッシャーの送り先。thru（D0 のまま）/ cc1 / cc2 / cc7 / cc11 / cc74 /
#               poly（最後に押した鍵のポリフォニックアフタータッチ）/ off
#   Press Base  CC に送るときの起点。strike = 弾いた強さを起点に、押し込むほど 127 へ（CC7 / CC11 で
#               弾いた瞬間に無音にならない）/ zero = プレッシャーそのまま
#   Bend In     Seaboard のベンドレンジ（半音、既定 48。Dashboard の設定に合わせる）
#   Bend Out    音源のベンドレンジ（半音、既定 2）。0 で Glide を送らない。音源のレンジを超える分は端で止まる
#   Slide       Slide の送り先。cc74 / cc1 / cc2 / cc11 / cc71 / cc16 / off
#   Slide Mode  abs = 鍵の上の位置そのまま / rel = 触れた位置を 64 として上下 /
#               rel_up = 触れた位置を 0 として奥へ動かした分だけ（手前へは 0 のまま）
#   Lift        離す速さの送り先。off / cc72（リリースタイム）/ cc75 / cc16 / cc17。note off の直前に送る

class Seaboard < MIDI::Filter
  label "Seaboard"
  types :note_on, :note_off, :control_change, :channel_pressure, :pitch_bend

  SLIDE_CC = 74
  BEND_MAX = 8191
  # 押した瞬間のベンドの揺れを消す幅（セント）。超えた分だけ動かすので、境目で飛ばない
  GLIDE_DEADZONE_CENTS = 8

  param :strike, :enum, choices: [:linear, :soft, :softer, :hard, :fix64, :fix100, :fix127],
                        default: :linear, label: "Strike"
  param :press, :enum, choices: [:thru, :cc1, :cc2, :cc7, :cc11, :cc74, :poly, :off],
                       default: :cc11, label: "Press"
  param :press_base, :enum, choices: [:strike, :zero], default: :strike, label: "Press Base"
  param :bend_in, :int, range: 1..96, default: 48, label: "Bend In"
  param :bend_out, :int, range: 0..48, default: 2, label: "Bend Out"
  param :slide, :enum, choices: [:cc74, :cc1, :cc2, :cc11, :cc71, :cc16, :off],
                       default: :cc74, label: "Slide"
  param :slide_mode, :enum, choices: [:abs, :rel, :rel_up], default: :abs, label: "Slide Mode"
  param :lift, :enum, choices: [:off, :cc72, :cc75, :cc16, :cc17], default: :off, label: "Lift"

  def setup
    @held = []          # 押さえている鍵 [note, 送ったベロシティ]（押した順。最後が Press / Glide / Slide の持ち主）
    @slide_raw = 64     # 最後に受けた CC74
    @slide_origin = 64  # 最後の note on のときの CC74（rel / rel_up の起点）
  end

  def call(m)
    case m.type
    when :note_on          then note_on(m)
    when :note_off         then note_off(m)
    when :channel_pressure then press(m)
    when :pitch_bend       then glide(m)
    when :control_change   then m.cc == SLIDE_CC ? slide(m) : m
    else m
    end
  end

  # --- Strike ---------------------------------------------------------------

  def note_on(m)
    vel = strike_velocity(m.velocity)
    @held.delete_if { |h| h[0] == m.note }
    @held << [m.note, vel]
    @slide_origin = @slide_raw
    out = []
    # 前の鍵のプレッシャー・Slide を引き継いだまま鳴り始めないよう、note on より先に起点の値を送る
    cc = cc_of(params[:press])
    out << cc_msg(m.channel, cc, press_value(0)) if cc
    s = slide_start(m.channel)
    out << s if s
    out << m.with(velocity: vel)
    out
  end

  def strike_velocity(v)
    x = v / 127.0
    out =
      case params[:strike]
      when :linear then return v
      when :soft   then 127 * Math.sqrt(x)
      when :softer then 127 * Math.cbrt(x)
      when :hard   then 127 * x * x
      when :fix64  then 64
      when :fix100 then 100
      when :fix127 then 127
      end
    clamp7(out.round, 1)
  end

  # --- Lift -----------------------------------------------------------------

  def note_off(m)
    @held.delete_if { |h| h[0] == m.note }
    cc = cc_of(params[:lift])
    return m unless cc
    [cc_msg(m.channel, cc, m.velocity), m]
  end

  # --- Press ----------------------------------------------------------------

  def press(m)
    target = params[:press]
    case target
    when :thru then m
    when :off  then nil
    when :poly
      return nil if @held.empty?
      MIDI::Message.new(:poly_aftertouch, m.channel, @held.last[0], m.value)
    else
      cc_msg(m.channel, cc_of(target), press_value(m.value))
    end
  end

  # Press Base が strike なら、最後に押した鍵のベロシティから 127 までをプレッシャーで動かす
  def press_value(pressure)
    base = (params[:press_base] == :strike && !@held.empty?) ? @held.last[1] : 0
    clamp7(base + pressure * (127 - base) / 127)
  end

  # --- Glide ----------------------------------------------------------------

  def glide(m)
    out_range = params[:bend_out]
    return nil if out_range == 0
    in_range = params[:bend_in]
    v = m.value
    dz = 8192 * GLIDE_DEADZONE_CENTS / (in_range * 100)
    if v.abs <= dz
      v = 0
    else
      v -= v > 0 ? dz : -dz
    end
    # 半音で同じだけ動くように: v [Seaboard の単位] * in_range / out_range
    v = v * in_range / out_range
    v = BEND_MAX if v > BEND_MAX
    v = -8192 if v < -8192
    r = m.with(type: :pitch_bend)
    r.value = v
    r
  end

  # --- Slide ----------------------------------------------------------------

  def slide(m)
    @slide_raw = m.value
    cc = cc_of(params[:slide])
    return nil unless cc
    mode = params[:slide_mode]
    # rel / rel_up: 鍵に触れる前の CC74（触れた位置）は起点になるだけ。値は note on で送る
    return nil if mode != :abs && @held.empty?
    cc_msg(m.channel, cc, slide_value(@slide_raw))
  end

  # note on のときに送る Slide（abs は note on の前の CC74 で送り済み）
  def slide_start(ch)
    cc = cc_of(params[:slide])
    return nil if cc.nil? || params[:slide_mode] == :abs
    cc_msg(ch, cc, slide_value(@slide_raw))
  end

  def slide_value(raw)
    case params[:slide_mode]
    when :abs then raw
    when :rel then clamp7(64 + raw - @slide_origin)
    else
      room = 127 - @slide_origin
      d = raw - @slide_origin
      return 0 if d <= 0 || room <= 0
      clamp7(d * 127 / room)
    end
  end

  # --- Helpers --------------------------------------------------------------

  # :cc11 -> 11、それ以外（:off など）-> nil
  def cc_of(sym)
    s = sym.to_s
    s.start_with?("cc") ? s[2..-1].to_i : nil
  end

  def cc_msg(ch, cc, value)
    MIDI::Message.new(:control_change, ch, cc, value)
  end

  def clamp7(v, min = 0)
    v < min ? min : (v > 127 ? 127 : v)
  end
end

MIDI.register_filter(:seaboard, Seaboard.new)
