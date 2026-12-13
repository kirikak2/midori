# picoruby-midi 標準化計画

MIDoRI で開発してきた `picoruby-midi` と関連 mrbgem を、どの環境でも使える標準的な gem にするための方針とタスク。

最終更新: 2026-12-12

- **upstream に組み込まないまま標準化する**（2026-12-12 決定）。gem はそれぞれ外部リポジトリ（kirikak2/<gem 名>）で管理する。
  2026-05 までは upstream PicoRuby の標準 gem として提出する計画だった（「これまでの経緯」）
- 本家 picoruby には MIDI の薄い共通層 **`picoruby-midibase`**（HASUMI Hitoshi さん作）が入った。
  **各ドライバ gem を picoruby-midibase に対応させ、picoruby-midi を入れなくても素の picoruby の上で動くようにする**
- picoruby-midi は、ルート・filter・クロックを C で回したい環境（MIDoRI のような ESP32 + PSRAM）向けにこのまま保守する

## 方針

ドライバ gem（トランスポート）は 2 通りの使われ方をする。

| | picoruby-midi あり | picoruby-midi なし（picoruby-midibase） |
|---|---|---|
| 想定する環境 | ESP32 + PSRAM（MIDoRI） | PSRAM の無い ESP32、RP2040 / RP2350 など素の picoruby |
| Ruby から見た形 | picoruby-midi のトランスポート（`transport_id` / `send_packet` / `read_available` …）。`MIDI::Device.new(t)` / `MIDI.route` | MIDIBASE のトランスポート（`include MIDIBASE`、`getevent` / `putevent` / `handle`）。`MIDIBASE::Router` の送信元・宛先 |
| C の連携 | picoruby-midi の登録表に載り、入力タスクがルート・filter を処理 | なし（ドライバ自身のバッファを Ruby が読む） |

決めたこと：

1. **ドライバ gem は picoruby-midi なしでビルドでき、動く。** picoruby-midi があるときだけ、その登録表・入力タスクとつなぐ
2. **MIDIBASE アダプタは各ドライバ gem が持つ。** 雛形は picoruby-usb_midi_device の `mrblib_midibase/`
   （下記「MIDIBASE アダプタの形」）
3. **picoruby-midi 自身は MIDIBASE に合わせない。** 2026-10-23 の判断（「設計判断（MIDI クロック）」の 6）のとおり。
   picoruby-midi なしで動かす層は MIDIBASE にまかせる

### picoruby-midibase（upstream）

`components/midori-runtime/picoruby/mrbgems/picoruby-midibase`（2026-12 時点の picoruby master）。pure Ruby。

- `MIDIBASE` モジュール: トランスポートが `include` し、`initialize_midibase` を呼び、private の `midi_read_byte` /
  `midi_write_byte` を実装すると、ブロッキングの `getevent` と `putevent(command, *values)` が使える。
  受けたイベントは `[:note_on, ch, note, vel]` のような配列、チャンネルは 0 始まり
- `MIDIBASE::Parser` / `Clock`（MIDI クロックから BPM と小節位置）/ `VoiceAllocator` / `Router`（名前付きの送信元から宛先へ。
  暗黙の Thru はしない）/ `Session`（Ctrl-C などで資源を `stop` / `join`）
- 同じ層の upstream gem: `picoruby-midibase-mml` / `picoruby-midibase-looper` / `picoruby-uart-midi`（`UART::MIDI`）/
  `picoruby-usb-cdc-midi` / `picoruby-psg`（`PSG::Synth` が MIDIBASE のイベントを受ける）
- **どれも `spec.add_conflict 'picoruby-mrubyc'` で mruby 専用**。R2P2 で入っているのは `r2p2-picoruby-pico2*.rb`（mruby）だけで、
  RP2040（pico / pico_w）は femtoruby（mruby/c）しかビルドしない

### MIDIBASE アダプタの形

picoruby-usb_midi_device の `mrblib_midibase/usb_midi_device_midibase.rb`（2026-11-01）：

- ファイルは `mrblib/` ではなく `mrblib_midibase/` に置き、使うビルドが足す
  （`mrblib/` に置くと、MIDIBASE の無いビルド＝MIDoRI で `include ::MIDIBASE` が NameError になる）

  ```ruby
  conf.gem core: 'picoruby-usb_midi_device' do |spec|
    spec.add_dependency 'picoruby-midibase'
    spec.rbfiles << "#{spec.dir}/mrblib_midibase/usb_midi_device_midibase.rb"
  end
  ```

- C のバインディングに `_read_byte`（受けたパケットを 1 バイトずつ）と `_write_message`（1 メッセージをまとめてパケットに）を足す。
  `putevent` はパケットのトランスポートでは 1 バイトずつではなく、`MIDIBASE.encode` してまとめて送るよう上書きする
- `getevent` と `read_available` は同じバッファから取るので、どちらか一方だけを使う

## 星取表（2026-12-12）

凡例: ○ 対応済み / △ 実装はあるが未検証、または一部だけ / ✕ 無い / — 対象外

### ドライバ gem

| gem | picoruby-midi なしでビルド | MIDIBASE アダプタ | mruby | mruby/c | ESP32 | RP2040 | RP2350 |
|---|---|---|---|---|---|---|---|
| picoruby-usb_midi_device | ○ | ○（`mrblib_midibase/`） | ○ | △ ※1 | ○ | ○（R2P2） | ○（R2P2） |
| picoruby-uart_midi | ○ | ✕（upstream の `UART::MIDI` と重複） | ○ | △ | ○ | ✕ | ✕ |
| picoruby-sam2695 | ○（uart_midi に依存） | ✕ | ○ | △ | ○ | ✕ | ✕ |
| picoruby-usb_midi_host | ✕ ※2 | ✕ | ○ | △ | ○ | ✕ ※3 | ✕ ※3 |
| picoruby-ble_midi_device | ✕ ※2 | ✕ | ○ | △ | ○ | — | ✕（Pico 2 W） ※4 |
| picoruby-ble_midi_host | ✕ ※2 | ✕ | ○ | △ | ○ | — | ✕（Pico 2 W） ※4 |
| （参考）picoruby-amy | ✕ ※2 | ✕ | ○ | △ | ○（P4 のみ） | — | ✕（AMY 本体は Pico に対応） |

- ※1 mruby/c 版のバインディングには `_read_byte` / `_write_message` が無い（midibase が mruby 専用なので今は困らない）
- ※2 ESP32 の port が picoruby-midi の C 関数を直接呼ぶので、picoruby-midi が無いとリンクできない（課題 2）
  - usb_midi_host: `MIDI_transport_register` / `MIDI_Input_add_packet_source` / `MIDI_Input_start` / `_stop` / `_is_running` / `_was_started`
  - ble_midi_device / _host: 上に加えて `MIDI_Input_track_clock`、picoruby-midi にある BLE-MIDI コーデック（`ble_midi_encode` /
    `ble_midi_decode` / `ble_midi_sync_*`）と時刻つきリング（`midi_timed_ring_*`）
  - amy: `MIDI_transport_register`
- ※3 RP2040 / RP2350 のネイティブ USB は 1 ポートで、R2P2 は CDC コンソールのために Device 側で使っている。Host には PIO-USB などが要る
- ※4 自前の BLE-MIDI gem は picoruby-ble の ESP32 port の NimBLE 共有オーナー（`picoruby_nimble_acquire` など）が前提。
  picoruby-ble の rp2040 port は BTstack

### picoruby-midi 本体とその上の gem

| gem | mruby | mruby/c | ESP32 | RP2040 | RP2350 |
|---|---|---|---|---|---|
| picoruby-midi | ○ | △ ※5 | ○ | ✕ ※6 | ✕ ※6 |
| picoruby-midi-mml | ○ | △ | ○ | ✕（midi に依存） | ✕ |

- ※5 mruby/c のバインディングは mruby 版と同じメソッドを持つ（2026-12-12 に定義の一覧で比較）。`mrblib/midi_filter_class.rb` は
  mruby/c のビルドから外している。MIDoRI は 2026-10-11 から mruby/c をビルドしないので、それ以降は未確認
- ※6 port は `ports/esp32` だけで、PSRAM を前提にする。RP2040 / RP2350 では picoruby-midi は使わず MIDIBASE で動かす。
  midi-mml の役は upstream の picoruby-midibase-mml が受け持つ

### 環境ごとの経路

| 環境 | VM | 経路 | 現状 |
|---|---|---|---|
| ESP32-S3 / P4 + PSRAM | mruby | picoruby-midi | ○（MIDoRI で実機確認済み） |
| ESP32-S3 / P4 + PSRAM | mruby/c | picoruby-midi | △（バインディングはあるが、実ビルドは 2026-05 が最後） |
| ESP32 | mruby | MIDIBASE | △（アダプタがあるのは usb_midi_device だけ） |
| ESP32 | mruby/c | MIDIBASE | ✕（MIDIBASE は mruby 専用） |
| RP2040（pico / pico_w） | mruby/c のみ | MIDIBASE | ✕（MIDIBASE が mruby 専用で、R2P2 の RP2040 は femtoruby だけ。課題 1） |
| RP2350（pico2） | mruby | MIDIBASE | △（upstream の uart-midi / usb-cdc-midi と、usb_midi_device だけ） |
| RP2350（pico2） | mruby/c | MIDIBASE | ✕ |

R2P2 の build_config・picoruby-machine の rp2040 port に PSRAM を使う構成は見当たらない（RP2350 + PSRAM のボードも MIDIBASE で扱う）。

## 課題

1. **mruby/c の環境（RP2040 を含む）には MIDIBASE の経路が無い。** MIDIBASE ファミリーは mruby 専用で、R2P2 の RP2040 は
   femtoruby だけ。選択肢:
   - MIDIBASE を mruby/c で動くようにする（upstream の gem なので HASUMI さんに相談）
   - mruby/c ではドライバの素の API（`send_packet` / `read_available` など）だけを提供し、MIDIBASE 対応は mruby に限る
   - mruby/c をサポート対象から外す
2. **ドライバ gem の C が picoruby-midi に依存している**（星取表の ※2）。picoruby-midi があるときだけつなぐ形にする。
   案: ビルド時の define（例: `<GEM>_WITH_PICORUBY_MIDI`。picoruby-midi の mrbgem.rake か利用側のビルド設定で立てる）、
   weak シンボル、picoruby-midi 側がドライバの登録関数を呼ぶ形（逆向き）のどれか。ESP-IDF のビルドは利用側が port を
   コンパイルする（MIDoRI は `components/midori-runtime/CMakeLists.txt`）ので、define の受け渡しも利用側の仕事になる
3. **picoruby-midi の ESP32 port がドライバを知っている。** `ports/esp32/midi.c` が usb_midi_host / usb_midi_device / uart_midi の
   ヘッダを include し、固定ビット 0x01 / 0x02 / 0x04 に登録している（逆向きの結合）。2 と合わせて、登録を各ドライバへ移す
   （[AMY_SYNTH.md](AMY_SYNTH.md) の登録 API の節で「将来は各トランスポート gem に所有を移す」としていたもの）
4. **BLE-MIDI のコーデックと時刻つきリングが picoruby-midi にある**（`src/ble_midi_codec.c`、`ports/esp32/midi_timed_ring.c`）。
   ble_midi_* を picoruby-midi なしで動かすなら、ble 側（または両 ble gem が共有する小さな gem）へ移す。受信の間隔を戻す
   処理は今 picoruby-midi の入力タスクに頼っているので、picoruby-midi なしでの受信の出し方も決める
5. **MIDIBASE アダプタが usb_midi_device にしかない。** usb_midi_host（スロットごと）、ble_midi_device、ble_midi_host、
   amy（宛先として `handle` / `putevent`）に足す。C には `_read_byte` / `_write_message` 相当が要る
6. **upstream の gem との重複**: picoruby-uart_midi（`UART_MIDI`）と picoruby-uart-midi（`UART::MIDI`）。MIDIBASE の世界では
   upstream の `UART::MIDI` が ESP32 / RP2040 / POSIX で動く（picoruby-uart の port）。uart_midi は picoruby-midi の世界
   （入力タスク・ルート）専用にするか、MIDIBASE アダプタも持たせるかを決める。sam2695 も同様
7. **RP 系のドライバ**: usb_midi_host は PIO-USB、ble_midi_* は BTstack の対応が要る
8. **検証の仕組みが無い。** 「picoruby-midi なし + picoruby-midibase」の picoruby（mruby）ビルドと、femtoruby（mruby/c）のビルドを
   CI に入れる。今のホストテストは picoruby-midi の C / Ruby だけ

課題 1 の結論で、mruby/c 向けの作業（バインディングの `_read_byte` など）の要否が決まる。課題 2〜5 は 1 と独立に進められる。

## picoruby-midi の現在の構成

2026-12-12 にコードで確認した内容。

### C（OS 非依存のコア: `src/`）

| ファイル | 内容 |
|---|---|
| `src/midi_parser.c` | バイト列 / USB-MIDI パケットのパーサ、SysEx、外部クロックの BPM 計測。`midi_parser_new(source)` でインスタンスごとに状態を持つ |
| `src/midi_scheduler.c` | `trigger` のノートオフスケジューラ（`midi_scheduler_tick(now_us)` で駆動） |
| `src/midi_clock_gen.c` | 24 PPQN のクロック生成（`midi_clock_gen_tick(now_us)` で駆動） |
| `src/midi_route.c` | ルート表（32 件）、通すものの集合（チャンネル / クロック）、仮想ポート、外したときの All Notes Off |
| `src/midi_transport_registry.c` | トランスポート登録表（16 ビット、`midi_tmask_t`） |
| `src/ble_midi_codec.c` | BLE-MIDI のパケットの符号化・復号（ble_midi_device / _host が使う） |

ホストテスト（`make -C host_test`）はパーサ・登録表とルート・BLE-MIDI コーデックを gcc / clang + libc だけでビルドして走らせる。

### C（ESP32 の port: `ports/esp32/`）

OS 依存はここに集まっている。`midi.c` は 1363 行で、中身は次のとおり。

| 部分 | 使っているもの |
|---|---|
| 固定ビットのトランスポート（USB Host 0x01 / UART 0x02 / USB Device 0x04）の登録 | 3 gem の C API を直接呼ぶラッパ + `__attribute__((constructor))` |
| `MIDI::Clock`（プロセスに 1 つ） | `esp_timer` の周期タイマ |
| 入力タスク（受信・ルートの転送・外部 BPM） | FreeRTOS のタスク（優先度 4）とキュー。`MIDI_INPUT_POLLED` でタスクなしの poll 版（Web シミュレーター用） |
| filter のキュー（`MIDI.filter` / `MIDI.on`） | FreeRTOS のキュー / セマフォ |
| ノートスケジューラの駆動 | 1 ms の `esp_timer` |

`midi_timed_ring.c`（BLE-MIDI の受信を送り手のタイムスタンプの間隔で流すリング）も ESP32 の port にある（`heap_caps_*`、`esp_timer`）。

### バインディング

`src/mruby/midi.c`（803 行）と `src/mrubyc/midi.c`（883 行）は同じメソッドを定義している。
どちらも `ports/esp32/midi.c` にしか無い関数（約 40 個）を直接呼ぶので、port なしではリンクできない。

### Ruby（`mrblib/`、3312 行）

| API | 内容 |
|---|---|
| `MIDI::Device` | 送信（`note_on` / `trigger` / `trigger_batch` / `send_sysex` など）。送信先は `transport.transport_id` |
| `MIDI.route` / `MIDI::Route` | C の入力タスクが直接転送するルート。`channel:` は数値・`:clock`・配列 |
| `MIDI.filter` / `MIDI.on` / `MIDI::Message` | ルートに Ruby のブロックを挟む / 宛先なしで受ける。C で types / channel を絞ってからキューへ |
| `MIDI::Filter` / `MIDI.register_filter` / `Route#chain` | 名前付き filter とチェーン（`midi_filter_class.rb`、**mruby 専用**） |
| `MIDI::Clock` | クラスメソッドがプロセスに 1 つのクロック（送信専用のトランスポート兼ルートの送信元） |
| `MIDI.start!` / `MIDI.bpm_loop` | クロックに合わせてブロックを呼ぶループ。`bpm_loop` は別実装のまま残している（非推奨の警告なし） |
| `MIDI.sleep_ms` / `MIDI.run_filters` / `MIDI.on_bpm_change` | filter を回しながら寝る / BPM 変化の通知 |
| `MIDI::Input` | 非推奨（初回の `new` で警告）。後継は `MIDI.on` |

`MIDI::Clock.hardware?`（`respond_to?(:_bit)`）が偽なら Ruby の計時で動く分岐が mrblib にはあるが、C 側が port なしで
ビルドできないので今は使えない。

Ruby のホストテスト（gem ディレクトリで `ruby host_test/clock_test.rb` / `filter_test.rb` / `filter_class_test.rb`）。
2026-12-12 に C・Ruby とも全件通ることを確認。

### 整理したいところ

外部リポジトリで保守していくうえで残っているもの（2026-12-12 にコードで確認）。

- **トランスポートのクラス名の決め打ち**: `MIDI::Input#determine_queue_type` などが `"SAM2695"` / `"UART_MIDI"` を見る。
  `MIDI::Device#_get_transport_mask` は `transport_id` を持たないトランスポート向けに旧クラス名（`"USB_MIDI"` など）の
  フォールバックを持つ。`MIDI.usb_host_device` / `MIDI.sam2695_device` は特定の gem を require する
- **レガシー API**: `MIDI::Input` の `external_bpm_usb` / `_sam`、`reset_external_clock_usb` / `_sam` と、C の `_usb` / `_sam` 版。
  `MIDI::Input` 自体も非推奨のまま同梱
- **`sig/midi.rbs` が古い**: 2026-10-18 から更新が無く、`MIDI::Route` / `filter` / `on` / `Message` / `Filter` が無い
  （`route` の戻り値も `bool` のまま。実際は `Route` か false）。usb_midi_device / ble_midi_device / ble_midi_host には
  `sig/` と `example/` が無い
- **uart_midi は UART 1 本・1 インスタンス**（`UART_MIDI_UART_NUM`、既定 `UART_NUM_2`）
- **`MIDI::Filter` は mruby 専用**（キーワードの splat とクラスレベルの宣言を使う）
- 2026-05 に「SysEx 入力時のクラッシュ」としていたものは、SysEx とは無関係の mruby/c のクロージャの use-after-free だった
  （[MRUBYC_CLOSURE_FIX.md](MRUBYC_CLOSURE_FIX.md)、2026-05-10。修正は mrubyc 側）。その修正が upstream の mruby/c に入っているかは未確認

## ドライバ gem の現状

- **picoruby-usb_midi_host**: USB Host スタック（`ports/esp32/usb_host_driver.c`）を gem 内に持ち、MIDoRI の
  `main/usb_midi_host.c` は 91 行。ハブ越しに最大 4 台（スロットごとに picoruby-midi の登録表のビット）。ESP32 の port だけ
- **picoruby-usb_midi_device**: TinyUSB。ESP32 の port（esp_tinyusb 2.x、P4 の FS / HS ポートの選択）と、R2P2 用の
  RP2040 / RP2350 の port（picoruby-machine の TinyUSB に相乗り）。製品名などはビルド時の define。MIDIBASE アダプタあり
- **picoruby-uart_midi**: `UART_MIDI.new(tx_pin, rx_pin, baud = 0)`（0 は 31250）。ESP32 の port だけ
- **picoruby-sam2695**: pure Ruby の 43 行。`SAM2695.new(tx_pin, rx_pin = -1, baud)` が `UART_MIDI` を作って委譲する
- **picoruby-ble_midi_device / _host**: upstream picoruby-ble の ESP32 port の NimBLE 共有オーナー（picoruby/picoruby#604）の
  クライアント。受信はタイムスタンプで間隔を戻す。詳細は [BLE_MIDI.md](BLE_MIDI.md)

## picoruby-midi の設計

### OS 依存の分離

コア（`src/`）は OS に依存せず、OS 依存は port に置く。PSRAM の無い環境は MIDIBASE で扱うことにしたので、
picoruby-midi に RP2040 などの port を足す予定は今は無い。2026-05 の時点では「port が無ければ Ruby がコアを回す」
二層構成を考えていて、分け直すならそのときの抽象が使える：

| 用途 | ESP32 の port | 抽象 |
|---|---|---|
| クロック生成 | `esp_timer` の周期タイマ | `midi_clock_gen_tick(now_us)`（コアにある） |
| ノートオフ | 1 ms の `esp_timer` | `midi_scheduler_tick(now_us)`（コアにある） |
| 受信・ルートの転送 | FreeRTOS のタスク | poll 1 回分の関数（`MIDI_INPUT_POLLED` の分岐が原型） |
| filter のキュー | FreeRTOS のキュー / セマフォ | リング + ロック |
| BLE の受信タイミング | `esp_timer` で入力タスクを起こす | 時刻つきリング + poll で取り出す |
| 時刻 | `esp_timer_get_time()` | 単調時刻 |

### トランスポート

`include/midi_transport.h` の `midi_transport_t`（`send_packet` / `read_bytes` / `bytes_available` / `is_connected` /
`transport_id`）を登録表（16 ビット）に載せる。USB Host 0x01 / UART 0x02 / USB Device 0x04 は互換のための固定ビット、
新しいトランスポートは `MIDI_transport_register()` で 0x08 以降を得て、それを Ruby の `transport_id` として返す。
Ruby 側のトランスポートは `transport_id` / `send_packet` / `bytes_available` / `read_available` / `connected?` を持つ。

## 設計判断（決定済）

### `MIDI.start!`（2026-05、実装済み）

```ruby
def start!(bpm: nil, output: nil, sync: nil, sync_from: nil, subdivisions: 24, &block)
```

1. `subdivisions` は残し、既定を 24 PPQN にする（`bpm_loop` の既定は 1 のまま）
2. `on_tick` のようなフックは picoruby-midi に入れない。アプリ（MIDoRI の `main_task_base.rb`）が `start!` を包む。
   その後 filter のために `MIDI.run_filters` を足し、`MIDI.sleep_ms` / クロックのループが呼ぶ
3. ブロックがなくても `output:` があればクロックを送る
4. `bpm_loop` は残す（非推奨の警告は出さない）。当初は alias にする予定だったが、別実装のまま
5. MML は `picoruby-midi-mml` に分ける

### MIDI クロック（2026-10-23）

MIDoRI の `UI::Tempo` が独自のタイマでクロックを送るようになり、送信元が 3 つになったのを整理した。
マスタークロックは gem が持ち、Tempo はその上の UI とする。

1. **クロックはプロセスに 1 つ。** `MIDI::Clock`（クラスメソッド）がそれで、送信専用のトランスポート兼ルートの送信元。
   送り先は `MIDI.route(MIDI::Clock, dev)`。`MIDI::Clock.new(device)` / `MIDI.clock(device)` は同じクロックを操作するハンドル
2. **F8 はルートで送る。** クロックからのルートがある間ずっと送り、Start / Continue / Stop は別。クリーンアップはアプリが呼ぶ
   （`MIDI_Clock_reset()`）。USB Host の切断でクロックを止める処理は削除
3. **`bpm_loop` / `start!` はクロックに委譲する。** port があって `output:` が登録済みトランスポートなら、ループの間だけ
   クロックを `output` へルートし、ブロックはクロックの tick に合わせて呼ぶ。そうでなければ Ruby のループが F8 を送る。
   `bpm` を省略したら現在のクロックのテンポに従う
4. ブロックに渡す clock count はループに入った時点を 0 とする
5. ループの形は決めない。クロックは C で動くので、`MIDI.start!`・`MIDI.bpm_loop`・`loop do ... MIDI.sleep_ms ... end`・
   `MIDIBASE::Session` のどれでも同じクロックが出る
6. **picoruby-midi は picoruby-midibase とはアラインしない。** トランスポート gem を MIDIBASE から使えるようにすることは
   当時保留にしていたが、2026-12-12 にやると決めた（「方針」）

### 関連 gem

- **A. sam2695 と uart_midi の 2 gem 体制**: SAM2695 の port には SAM2695 固有のコードが無く、実体は UART MIDI だった。
  汎用の `picoruby-uart_midi` に移し、`picoruby-sam2695` は SAM2695 の既定値と将来の固有コマンドの置き場として薄く残す
- **B. USB Host スタックは gem が持つ**: example だけで動く gem にする。RP2040 などでは別実装（TinyUSB Host / PIO-USB）
- **C. 改名の後方互換は持たない**: `USB_MIDI` → `USB_MIDI_HOST` など、MIDoRI 側を書き換えた
- **D. USB Host と USB Device は別 gem**: USB スタックとライフサイクルが違うため。Tab5 などでは同時に使える。
  ESP32-S3 のように USB の PHY が 1 つのボードでは、どちらを使うかをビルド時に選ぶ（MIDoRI の USB ポートモード）
- **E. BLE-MIDI は Peripheral と Central の 2 gem**（当初の「1 gem で role を切り替える」案から変更）。NimBLE の共有オーナーは
  upstream の picoruby-ble に入れた（#604）。タイムスタンプはトランスポートの中で扱う

## タスク

- [ ] 課題 1 の方針を決める（mruby/c をどう扱うか）
- [ ] ドライバ gem の C を picoruby-midi なしでビルドできるようにする（課題 2・3）。順番は usb_midi_host → amy → ble_midi_*（課題 4 も）
- [ ] MIDIBASE アダプタを足す（課題 5）: usb_midi_host → ble_midi_device / _host → amy
- [ ] uart_midi / sam2695 と upstream の `UART::MIDI` の関係を決める（課題 6）
- [ ] picoruby-midi なし + picoruby-midibase のビルドを CI に入れる（課題 8）。ESP32 と RP2350（mruby）
- [ ] 各 gem の README に「picoruby-midi なし（MIDIBASE）で使う」節を書く（usb_midi_device の README の
  "picoruby-midibase transport" が雛形）
- [ ] picoruby-midi の整理（「整理したいところ」）

## これまでの経緯

### upstream 提出を前提にした計画（〜2026-05-05）

当初は upstream PicoRuby の標準 gem として提出するつもりで、Phase 1〜8 の計画を立てて Phase 7 まで進めた。コミットは各 gem のリポジトリのもの。
コード中のコメントの「Phase 5 of the standardization plan」などはこの番号。

- **Phase 1 内部リファクタリング**: パーサ・スケジューラ・クロック生成を `src/` の OS 非依存コアに抽出
  （`aae01c40` / `1e63c2bf` / `dc86f8f0`）。`midi_transport_t` を導入し送信を経由させる（`1defcbbf`）、入力タスクも
  トランスポート経由に（`42e28e84`）。`picoruby_esp32_*` への直接依存を削除（`0f3745da`）
- **Phase 2 API 整理**: `MIDI.start!` を追加（`d3313412`）、`_get_transport_mask` を `transport_id` 経由に（`c6ec44fb`）、
  `send_midi_batch` → `trigger_batch`（`87434ce8`）、`MIDI.on_tick` ではなく `MIDI.on_bpm_change` を採用（`d73994f8`）
- **Phase 3 mruby バインディング**: mruby/c 版と同等に（`96d60da8`）
- **Phase 4 スコープ整理**: MML を `picoruby-midi-mml` に分離（`4b709ef5`）、`UI.bpm` / `ScriptManager` への参照を除去（`d73994f8`）
- **Phase 5 関連 gem**: `picoruby-usb_midi` → `picoruby-usb_midi_host`（`4e844e96`）、USB Host スタックを gem へ（`71bc801b`）、
  `picoruby-uart_midi` を新設（`d7eeee7b`）、`picoruby-sam2695` を pure Ruby のラッパに（`698c82e0`）
- **Phase 6 規約準拠**: 5 gem に README / sig / example（`9f8886c5`）、mrbgem.rake のメタデータ
- **Phase 7 テスト**: パーサのホストテスト（`fc53c5ac`）、OS 非依存コアが POSIX + libc だけでビルドできることを確認、
  mruby/c のビルドを MIDoRI（Tab5）で確認、SAM2695 + MML（`bach_air.rb`）を実機で再生
- **Phase 8 upstream 提出**: 2026-12-12 に取りやめ。upstream に組み込まず、外部リポジトリの gem のまま標準化を続ける

### その後（2026-10〜12）

MIDoRI の機能として入れたもので、picoruby-midi ファミリーに影響したもの。詳細は CLAUDE.md と各 docs。

| 日付 | 変更 |
|---|---|
| 2026-10-03 | トランスポート登録表（`MIDI_transport_register()`、動的ビット） |
| 2026-10-04 | `MIDI.route`（C の入力タスクによる MIDI Thru） |
| 2026-10-07 / 10-11 | MIDoRI が mruby VM に移行し、mruby/c のビルドを撤去（gem の mruby/c バインディングは保守を続ける） |
| 2026-10-22 | `MIDI.filter` / `MIDI.on`、`MIDI::Input` を非推奨に（[MIDI_FILTER.md](MIDI_FILTER.md)） |
| 2026-10-23 | クロックを `MIDI::Clock` に一本化（「設計判断（MIDI クロック）」） |
| 2026-10-24 | 名前付き filter（`MIDI::Filter` / `register_filter`、mruby 専用。[MIDI_FILTER_REGISTRY.md](MIDI_FILTER_REGISTRY.md)） |
| 2026-11-01 | 登録表を 16 ビットに、仮想ポート（MIDoRI の Script デバイス）、ルートを外すと宛先の音を止める。usb_midi_device に RP2040 / RP2350 の port と MIDIBASE アダプタ |
| 2026-11-04 | usb_midi_host がハブ越しの複数台に対応 |
| 2026-11-07 | ble_midi_device / ble_midi_host（[BLE_MIDI.md](BLE_MIDI.md)） |
| 2026-12-12 | upstream に組み込まずに標準化する方針に。ドライバ gem を picoruby-midibase に対応させる |

## 参考: コード規模（2026-12-12）

テストと example を除く行数。

| gem | mrblib | src（コア + バインディング） | ports | include |
|---|---|---|---|---|
| picoruby-midi | 3312 | 3174（バインディング 803 + 883） | 1556 | 1077 |
| picoruby-midi-mml | 676 | — | — | — |
| picoruby-usb_midi_host | 117 | 444 | 1597 | 226 |
| picoruby-usb_midi_device | 50（+ midibase 54） | 276 | 1254（esp32 + rp2040） | 420 |
| picoruby-uart_midi | 85 | 344 | 348 | 141 |
| picoruby-sam2695 | 43 | — | — | — |
| picoruby-ble_midi_device | 118 | 363 | 786 | 197 |
| picoruby-ble_midi_host | 223 | 528 | 1394 | 220 |
