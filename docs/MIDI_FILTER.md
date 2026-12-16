# MIDI filter（ルーティングへの Ruby の差し込み）

> **状態: 実装済み（2026-10-22）**。C のルート表はホストの単体テスト（`host_test/test_midi_route.c`）、
> Ruby 側はスタブを使ったホストテスト（`host_test/filter_test.rb`、CRuby / mruby 3.2）で確認。
> Tab5 / CoreS3 / Freenove のビルドは通る。実機で確認済み（2026-12、1.0.0 のリリース前）。Web シミュレーターでも `MIDI.on` とルートの filter を確認（`node sim/test/node_web_midi.mjs` ほか、2026-12-08）。

`MIDI.route` で張ったルートに、任意の Ruby のブロックを差し込む仕組み。`MIDI::Input#on` の後継。

- ルーティングは基本的に C の中で処理する（入力タスクが直接転送し、Ruby を通らない）。
  **filter を差し込んだときだけ**、その宛先へのメッセージが Ruby を通る
- 宛先を持たない filter が「Ruby で受け取るだけ」の受信口になり、`MIDI::Input#on` を置き換える
- UI::MIDIDevices の「選択に追従する入力」もこの仕組みで作っている（[UI_MIDI_DEVICES.md](UI_MIDI_DEVICES.md)）
- 実装: [midi_filter.rb](../mrbgems/picoruby-midi/mrblib/midi_filter.rb) /
  [midi_route.rb](../mrbgems/picoruby-midi/mrblib/midi_route.rb) /
  [midi_route.c](../mrbgems/picoruby-midi/src/midi_route.c) / ESP32 のキューは
  [ports/esp32/midi.c](../mrbgems/picoruby-midi/ports/esp32/midi.c)
- サンプル: [examples/midi_filter.rb](../examples/midi_filter.rb)
- 名前を付けて再利用する filter（`MIDI::Filter` / `register_filter` / `/sd/plugins` / MIDI Devices 画面での選択）は
  [MIDI_FILTER_REGISTRY.md](MIDI_FILTER_REGISTRY.md)。この上に作っている

## 決定事項

| 項目 | 決定 |
|------|------|
| ブロックの戻り値 | `MIDI::Message` なら送る / `Array` なら中身を順に送る / `nil`・`false` なら捨てる |
| `MIDI::Input#on` | **非推奨**。`MIDI.on` / 宛先のない `MIDI.filter` に置き換える |
| UI::MIDIDevices のタップ | `MIDI::TapInput` は作らず、**filter に統合** |

## 基本方針

- **filter を付けた宛先の分だけ Ruby を通す**。同じ送信元のほかの宛先は従来どおり C から直接送る
- **C 側で絞り込む**。`types:` と `channel:` を C で判定し、合うものだけを Ruby のキューに積む。
  合わないもの（例: クロック）は filter 付きの宛先にも C から直接送る。24ppq のクロックを Ruby に
  通さないためで、速さはここで決まる
- **filter はスクリプトの中だけで有効**。スクリプト終了時に `MIDI_route_clear()` がルートと一緒に
  消し、`MIDI_Filter_flush()` がキューに残った分を捨てる

## Ruby API

```ruby
kb  = MIDIDevices.usb_midi_host
syn = MIDIDevices.amy

# MIDI.route は MIDI::Route を返す（失敗時は false。従来の if MIDI.route(...) はそのまま動く）
route = MIDI.route(kb, syn)
h = route.filter(types: [:note_on, :note_off]) do |m|
  m.note += 12          # 1 オクターブ上げる
  m                     # 返したものが送られる
end
route.unfilter(h)       # この filter だけ外す / route.unfilter で全部 / route.unroute

# 和音にする（配列を返すと複数送る）。ルートが無ければ張ってから付ける
MIDI.filter(kb, syn, types: [:note_on, :note_off]) do |m|
  [m, m.with(note: m.note + 4), m.with(note: m.note + 7)]
end

# ベロシティカーブ。nil / false を返すと捨てる
MIDI.filter(kb, syn, types: :note_on, channel: 9) do |m|
  m.velocity < 10 ? nil : m.with(velocity: (m.velocity ** 0.7 * 3.3).to_i)
end

MIDI.unfilter(kb, syn)        # (kb → syn) の filter を外す（ルートは残る）
MIDI.unfilter(kb)             # kb からの全ルートの filter を外す（MIDI.on は残る）
MIDI.unroute(kb, syn)         # ルートごと外す（その filter も）
MIDI.unroute_all              # ルート・filter・listener を全部
MIDI.filter_stats             # => { overflows: キューに入らなかった件数 }
```

`from` / `to` は `MIDI.route` と同じく、トランスポート・`MIDI::Device`、または登録表のビット（Integer）。
`MIDI.filter` は登録したブロックを返す（`MIDI.unfilter(from, to, handler)` 用）。表が一杯なら false。

### オプション

| 引数 | 既定 | 意味 |
|------|------|------|
| `types:` | 全チャンネルメッセージ（`:note_on` `:note_off` `:control_change` `:program_change` `:pitch_bend` `:poly_aftertouch` `:channel_pressure`） | Ruby に回す種類。Symbol か配列。システムリアルタイム（`:clock` `:start` `:continue` `:stop` `:active_sensing` `:system_reset`）と `:sysex` は明示したときだけ |
| `channel:` | nil（全チャンネル） | 0..15 で絞る（チャンネルメッセージだけ。クロックや SysEx は絞られない） |
| `overflow:` | `:bypass` | キューが溢れたときの動作（後述） |

`:note_off` を指定すると、ベロシティ 0 の note on（CIN 9）も Ruby に回る（Ruby では `:note_off` として届く）。

### ブロックの約束事

| 戻り値 | 動作 |
|--------|------|
| `MIDI::Message` | そのメッセージを宛先へ送る |
| `Array` | 中身（`MIDI::Message`）を順に送る |
| `nil` / `false` | 捨てる |

- 同じルートに filter を複数付けると、付けた順につないで実行する。前の filter の戻り値が次の入力になる
  （`Array` なら要素ごとに次へ。空になったら打ち切り）。filter の `types` / `channel` に合わない
  メッセージはその filter を素通りする
- ブロックの中で別のデバイスに `dev.note_on` してもよい（宛先を増やす使い方）
- 例外が出たらそのメッセージを捨て、filter ごとに最初の 1 回だけ `[MIDI] filter error: ...` を出す。filter 自体は外さない
- 「何も返さなければ元のメッセージを送る」という約束にはしない。`m.note += 12` だけ書いて戻り値を
  忘れたときに、元の音が鳴ってしまうため

### MIDI::Message

| メソッド | 内容 |
|----------|------|
| `type` | `:note_on` / `:note_off` / `:control_change` / … / `:clock` などのリアルタイム / `:sysex` / それ以外のシステムメッセージは `:system` |
| `channel` | 0..15 |
| `note` / `velocity` | ノート系（`data1` / `data2`） |
| `cc` / `program` | `data1` の別名 |
| `value` | velocity / pressure / CC の値 / program。pitch bend は -8192..8191 |
| `raw` | `[cin, b1, b2, b3]`。データバイトは 0..127 に丸める（移調で範囲を出ても壊れたバイトは送らない）。SysEx は nil |
| `data` | SysEx のバイト列（`F0` から `F7` まで、Integer の Array）。書き換えるとそれが送られる。SysEx 以外は nil |
| `sysex?` | SysEx か |
| `sysex_bytes` | 送るときのバイト列（先頭 `F0`・末尾 `F7` を補い、間のバイトは 0..127 に丸める） |
| `MIDI::Message.sysex(bytes)` | SysEx を作る（`F0` / `F7` が無ければ付ける）。filter から返せば送られる |
| `source` | 受信元のキー Symbol（`:usb_host` / `:uart` / `:usb_dev`、UI::MIDIDevices で登録したもの） |
| `device` | 受信元の `MIDI::Device`（UI::MIDIDevices に登録済みなら。無ければ nil） |
| `with(type:, channel:, note:, velocity:, cc:, value:, program:, data:)` | 一部を変えたコピー（mruby/c でも動くように `**` ではなく明示的なキーワード。SysEx のバイト列も複製する） |

書き換え可能。宛先ごと・呼び出しごとに新しいオブジェクトを作る（保持されても書き換わらないように）。

## 宛先のない filter（MIDI::Input#on の後継）

```ruby
MIDI.on(kb, :note_on) { |m| puts m.note }     # 戻り値は無視
MIDI.on(kb) { |m| ... }                       # :any = 全チャンネルメッセージ
MIDI.on(kb, :clock) { |m| ... }               # リアルタイムは明示したときだけ
MIDI.on(kb, :sysex) { |m| p m.data }          # SysEx も明示したときだけ。1 メッセージ丸ごと（F0..F7）
MIDI.on(kb, :control_change, channel: 0) { |m| ... }
MIDI.off(kb, :note_on)                        # その種類の listener / MIDI.off(kb) で全部 / MIDI.off(kb, nil, handler)
MIDI.external_bpm(kb)                         # 外部クロックの BPM（USB Host / UART / USB Device）
MIDI.reset_external_clock(kb)
MIDI.bpm_loop(120, sync_from: kb) { |c| ... } # input: / sync: の代わり（MIDI.start! も）
```

- `MIDI.filter(kb) { ... }`（宛先なし）と同じ。宛先は、ルート表の中だけで使う特別なビット
  `MIDI_ROUTE_DST_RUBY`（登録表のすぐ上のビット = 0x10000。2026-11-01 まで 0x100）で表し、
  トランスポート登録表の 16 枠を使わない
- 従来の `MIDI::Input` は受信キューを 2 本しか持たなかった（USB Host / UART）。filter は
  `MIDI_route_packet()` から分岐するので、**USB Device（PC）と `UI::Keys` からも受け取れる**
- 外部クロックの BPM は送信元のパーサが測る（USB Host / UART は従来のもの、USB Device には
  クロック計測用のパーサを足した）。画面の鍵盤はクロックを出さないので 0.0
- 測れるのは入力タスクがその送信元を読んでいる間だけ。ルートも filter も無い送信元を読ませるのが
  **watch**（`MIDI_route_set_watch()`。持ち主は 2 つ: アプリ = Tempo 画面、スクリプト = `sync_from:`）。
  `sync_from:` は指定した送信元を watch するので、ルートや `MIDI.on` が無くても同期できる
  （スクリプト終了時に `MIDI_route_clear()` が外す）。`MIDI.external_bpm(from)` を直接呼ぶだけでは watch しない

### MIDI::Input の非推奨化

- `MIDI::Input` は互換のため残し、`MIDI::Input.new` の初回に
  `[MIDI] MIDI::Input is deprecated; use MIDI.on(device, :note_on) { |m| ... }` を 1 回出す
- `MIDI::Input` は `MIDI.on` の上の薄い層（2026-12-14）。SysEx は `:sysex` のイベント（`data:` にバイト列）で届く（2026-12-16）
- **未対応（TODO）**: 既存の examples（`midi_monitor.rb` `dual_device.rb` `layout.rb` `amy_*.rb` など 8 本）の
  `MIDI.on` への書き換え。実機で動作を見ながら移したいので残してある。全部移したら 2 本のキューと
  `MIDI_Input_set_queueing()` ごと撤去を検討する
- mruby/c 版のバインディング（`src/mrubyc/midi.c`）にも C 関数は足した。mrblib は共通だが、
  mruby/c 上では動かしていない

## C 側の仕組み

```
 入力タスク（USB Host / UART / USB Device） / UI タスク（UI::Keys）
   └ MIDI_route_packet(src, ...)  = MIDI_route_dispatch(src, MIDI_route_targets(src, ...), ...)
        filter 表から (src, 宛先) が合い、CIN が types に入り、チャンネルが合うものを divert に
        MIDI_transport_send(dst_mask & ~divert, ...)          ← 従来の経路
        divert があれば sink（キュー）へ {dst = divert, src, cin, b1..b3} を push（待たない）
          入らなければ overflow: :bypass の宛先へはそのまま送る
        SysEx のパケット（CIN 4..7）は送信元ごとに集め、F7 で 1 件 {sysex = ヒープのバッファ} を push
                                            │
 Ruby VM: MIDI.run_filters ←────────────────┘  （MIDI_Filter_pop）
   └ 宛先ビットごとに (src, dst) の filter を順に実行 → 戻り値を MIDI._transport_send(dst)
      dst が MIDI_ROUTE_DST_RUBY なら MIDI.on のハンドラを呼ぶだけ
      その (src, dst) の filter が積まれた後に外れていたら、元のまま送る
      SysEx は 7 番目の要素（バイト列の Array）で届き、MIDI._transport_send_sysex で送る
```

- filter は**ルート表とは別の表**（`MIDI_FILTER_MAX` = 16 件、1 件 = 送信元 1 ビット × 宛先 1 ビット）。
  同じ (src, dst) に Ruby の filter が複数あっても C には 1 件で、types は和集合、channel は全員が
  同じときだけ絞る、overflow は全員 `:drop` のときだけ drop（`MIDI._filter_apply`）
- キューは port 側（ESP32 では FreeRTOS のキュー 64 件、`MIDI_Filter_init()` で初回に作る）。
  `midi_route.c` は OS を知らず、`MIDI_route_set_filter_sink()` で渡された関数に積むだけ
- `UI::Keys` は自分で送る送信元なので、`MIDI_route_dispatch()` を呼ぶよう変えた（note on と note off の両方）
- 入力タスクが USB Device を読む条件 `MIDI_route_from()` は filter（listener 含む）も数える。
  `MIDI_route_active()` も同様
- filter の `channel` はチャンネルメッセージだけを絞る（2026-12-16 まで C ではシステムメッセージも
  外していたので、`channel: 0, types: [:clock]` の filter はクロックを受け取れなかった。Ruby 側は以前から通していた）

### SysEx（2026-12-16）

- **ルート**: 全チャンネルのルート（`MIDI_ROUTE_SEL_ALL`）に加えて、選択に `MIDI_ROUTE_SEL_SYSEX`（`1 << 18`）を足した。
  Ruby は `channel: :sysex` / `channel: [0, :sysex]`、MIDI Devices の長押しメニューは `SysEx`（セルの表示は `sx`、
  NVS は `sysex`）。パケットは来たまま 1 つずつ転送する（長さの制限なし）
- **UART（DIN）からの入力**: バイト列をパケットに直すのを picoruby-midi_transport の `midi_packet_parse_byte()` にした。
  それまでの「解析してイベント → パケットに戻す」では SysEx・クロック（F8）・System Common（ソングポジションなど）が
  転送されていなかった。SysEx は 3 バイト届くごとに 1 パケットで流す
- **filter / listener**: type の `:sysex` は C では CIN 4 のビット（`MIDI_FILTER_TYPE_SYSEX`）で、SysEx のパケット全部
  （CIN 4 / 6 / 7 と F7 で終わる CIN 5）を表す。`midi_route.c` が送信元ごとに集め（ヒープ、64 バイトから倍々）、
  F7 が来たら丸ごと 1 件のイベントにする（`midi_filter_event_t.sysex` / `sysex_len`）。どの宛先がキューから受け取るかは
  F0 の時点で決め、そのメッセージの間は変えない（途中で filter が付け外しされても半端に分かれない）
- バッファはキューが持ち、取り出した側が `MIDI_route_sysex_free()` で返す（`MIDI_Filter_flush()` も返す）。
  ESP32 は PSRAM を優先して確保する（`MIDI_route_set_sysex_alloc()`）
- **溢れ**: `MIDI_ROUTE_SYSEX_MAX`（8192 バイト）より長いもの、`MIDI_ROUTE_SYSEX_PENDING`（4 件）がキューで待っている
  ときに来たもの、キューが一杯のときに終わったものは overflow として数える。`overflow: :bypass` の宛先にはそのまま送る
  （長すぎた場合は、それまで集めた分を先に送り、残りは来たまま送る）。`:drop` の宛先と listener には届かない
- F0 の後に F7 が来ないまま次の F0 が来たら、集めていた分は捨てる
- 宛先が仮想ポート（Script）なら、`MIDI.on(port, :sysex)` が聞いているときだけ Ruby へ（`MIDI_route_set_virtual_listen` の CIN 4 のビット）
- **宛先の AMY**: `AMY_GEM_send_packet()` が SysEx を集め、AMY の製造者 ID（`F0 00 03 45 <ワイヤメッセージの文字列> F7`）なら
  `AMY_GEM_send_message()` へ（AMY 自身の MIDI 入力と同じ。AMYboard 用の `zB` / `zI` は無視）。それ以外の SysEx は無視
- 宛先の USB Host / USB Device / BLE-MIDI / Web MIDI（シミュレーター）はもともとパケットのまま運べる
- 1 つの宛先に複数の送信元から同時に送ると、SysEx の途中に別のメッセージが挟まり得る（DIN の受け手では SysEx が壊れる）。
  ルートは送信元ごとに独立して転送するため

### 仮想ポート（Script、2026-11-01）

登録表のビットを 1 つ「仮想ポート」に指定できる（`MIDI_route_set_virtual(bit)`。Midori では MIDI Devices の
`Script`、docs/UI_MIDI_DEVICES.md）。**そのビットへ送る = そこからの出力**（トランスポートの `send_packet` が
`MIDI_route_packet(bit, ...)` を呼ぶ）、**そのビットへのルート = Ruby への入力**:
`MIDI_route_dispatch()` は宛先の仮想ポートを `MIDI_transport_send()` から外し、Ruby が聞いている CIN
（`MIDI_route_set_virtual_listen(types)`、`MIDI.on(port)` が設定）なら `MIDI_ROUTE_DST_VIRTUAL`（0x20000）を
付けてキューへ積む。キューが溢れたときの bypass も仮想ポートへは送らない。

- Ruby: `MIDI.on(port, ...)` / `MIDI.off(port)` は C の filter 表を使わず listen の CIN だけを設定する
  （`_filter_apply` / `_filter_store`）。`run_filters` は `DST_VIRTUAL` の付いたイベントを port のリスナーへ
  （`Message#source` は元の送信元）。filter の結果やチェーンの出力の宛先が port のときも `MIDI._deliver` が
  リスナーへ渡す（`_transport_send` すると出力になってしまう）
- `MIDI._route_virtual` / `MIDI._route_virtual_listen(types)`。`MIDI_route_clear()` は listen を 0 に戻す
- `MIDI::Clock._attach` は仮想ポートを断る（クロックをルートすると入力になる）。`MIDI.start!(output: port)` は
  Ruby の計時で port へ F8 を送る

### C API

```c
/* midi_route.h（OS 非依存） */
/* midi_transport.h: トランスポートの集合（1 ビット = 1 トランスポート、16 個） */
typedef uint16_t midi_tmask_t;
#define MIDI_TMASK_ALL       0xFFFF

/* midi_route.h（OS 非依存） */
#define MIDI_ROUTE_DST_RUBY  (1u << MIDI_TRANSPORT_REGISTRY_SIZE)   /* 0x10000 */
#define MIDI_ROUTE_DST_ALL   (MIDI_TMASK_ALL | MIDI_ROUTE_DST_RUBY)
#define MIDI_FILTER_MAX      16
#define MIDI_FILTER_OVERFLOW_BYPASS 0
#define MIDI_FILTER_OVERFLOW_DROP   1
typedef struct { uint32_t dst; midi_tmask_t src; uint8_t cin, b1, b2, b3; } midi_filter_event_t;
void     MIDI_route_set_filter_sink(midi_filter_sink_t sink);
int      MIDI_route_set_filter(midi_tmask_t src_bit, uint32_t dst_mask, uint16_t types, int channel, uint8_t overflow);
int      MIDI_route_clear_filter(midi_tmask_t src_bit, uint32_t dst_mask);   /* MIDI_ROUTE_DST_ALL で全部 */
uint32_t MIDI_route_filtered(midi_tmask_t src_bit);                          /* 画面の f 表示 */
uint32_t MIDI_route_filter_overflows(void);
void     MIDI_route_dispatch(midi_tmask_t src_bit, midi_tmask_t dst_mask, uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3);
bool     MIDI_route_get(int i, midi_tmask_t *src_bit, midi_tmask_t *dst_mask, int *channel);
void     MIDI_route_set_watch(int owner, midi_tmask_t src_mask);   /* MIDI_WATCH_APP / MIDI_WATCH_SCRIPT */
midi_tmask_t MIDI_route_watched(void);

/* midi.h（port） */
int  MIDI_Filter_init(void);
bool MIDI_Filter_pop(uint32_t *dst, midi_tmask_t *src, uint8_t *cin, uint8_t *b1, uint8_t *b2, uint8_t *b3);
bool MIDI_Filter_wait(uint32_t timeout_ms);
void MIDI_Filter_flush(void);
float MIDI_Input_get_external_bpm_from(midi_tmask_t src_bit);
void  MIDI_Input_reset_external_clock_from(midi_tmask_t src_bit);
int   MIDI_route_start_source(midi_tmask_t src_bit);
```

## Ruby をいつ実行するか（遅延）

- `MIDI.run_filters` が実行する。呼ばれるのは `MIDI.process_all_inputs`（`MIDI.sleep_ms` /
  `bpm_loop` / `MIDI.start!` の中）と、Midori では `UI.process`（`main_task_base.rb` で包んでいる）。
  自前のループならそこで `MIDI.run_filters` を呼ぶ
- filter があるときの待ち（`MIDI._idle_ms`）は **filter キューを待ちながら寝る**（`MIDI_Filter_wait()`
  = `xQueuePeek` にタイムアウト）。`MIDI.sleep_ms` やクロックループの中で寝ていれば、メッセージが
  来た瞬間に起きて実行するので、遅延は数 ms + ブロックの実行時間。filter が無ければ従来の `Kernel.sleep_ms`
- 素の `sleep_ms`（Kernel）で寝ているスクリプトでは実行されない。重い計算で VM を長く占有しても遅れる
- `run_filters` の先頭で `$__midi_filter_hooks__` を呼ぶ（UI::MIDIDevices.input が選択に追従するため）

## キューが溢れたとき（overflow:）

| 値 | 動作 |
|----|------|
| `:bypass`（既定） | Ruby を通さず元のメッセージをそのまま宛先へ送る。音は止まらないが変換が抜ける |
| `:drop` | 捨てる。変換していない音を鳴らしたくないとき |

既定を `:bypass` にしたのは、note off が捨てられて音が鳴りっぱなしになる被害の方が大きいため。
listener（`MIDI.on`）はどちらでも捨てられる。

## 注意点

- **音程を変える filter は note on と note off に同じ変換をすること**。固定の移調なら自然にそうなる。
  ランダムやスケールの切り替えのように毎回違う変換には `MIDI::NoteMap` を使う：

  ```ruby
  map = MIDI::NoteMap.new
  MIDI.filter(kb, syn, types: [:note_on, :note_off]) do |m|
    map.apply(m) { |x| x.note = scale.sample; x }   # note on だけがブロックを通る
  end
  # filter を替える前に、押さえている音を止める
  map.release_all.each { |x| syn_dev.note_off(x.note, channel: x.channel) }
  ```

  note on の変換結果を (チャンネル, ノート) ごとに覚え、note off をそれに対する note off に置き換える
- filter を通る宛先は、直接転送される宛先より遅れて届く。同じ音を 2 つの音源で重ねると厳密には揃わない
- SysEx は 1 メッセージ丸ごとで filter を通るので、届くのは F7 を受け取ってから（直接転送される宛先より遅れる）
- UI::MIDIDevices の画面では filter 付きのパッチの右上に `f` を出す。filter は NVS に保存しない
