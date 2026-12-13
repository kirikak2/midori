# picoruby-midi 標準化計画

MIDoRI で開発してきた `picoruby-midi` と関連 mrbgem を、どの環境でも使える標準的な gem にするための方針とタスク。

最終更新: 2026-12-14（共通層 `picoruby-midi_transport` の採用を決定）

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
| C の連携 | `picoruby-midi_transport` の登録表に載り、picoruby-midi の入力タスクがルート・filter を処理 | `picoruby-midi_transport` に載るが、聞き手がいないので何も起きない（ドライバ自身のバッファを Ruby が読む） |

決めたこと：

1. **ドライバ gem は picoruby-midi なしでビルドでき、動く。** ドライバが依存するのは共通層 `picoruby-midi_transport` だけで、
   picoruby-midi はそこに聞き手として加わる（下記「picoruby-midi_transport」）
2. **MIDIBASE アダプタは各ドライバ gem が持つ。** 雛形は picoruby-usb_midi_device の `mrblib_midibase/`
   （下記「MIDIBASE アダプタの形」）
3. **picoruby-midi 自身は MIDIBASE に合わせない。** 2026-10-23 の判断（「設計判断（MIDI クロック）」の 6）のとおり。
   picoruby-midi なしで動かす層は MIDIBASE にまかせる
4. **共通層 `picoruby-midi_transport` を新しい gem として切り出す**（2026-12-14）。登録表を picoruby-midi から移し、
   ドライバと picoruby-midi の両方がそれに依存する。ビルド時の define で picoruby-midi を呼ぶ部分を外す案は採らない
   （アプリのビルドが gem ごとに define を渡すことになり、コードの経路も 2 通りになるため）
5. **BLE-MIDI のコーデックも共通層に入れる**（2026-12-14）。OS 非依存で、2 つの BLE gem が共有するため
6. **MIDIBASE アダプタは mruby だけ**（2026-12-14）。MIDIBASE が mruby 専用なのは upstream の方針なので、それに従う。
   mruby/c ではドライバの素の API（`send_packet` / `read_available` など）と picoruby-midi の経路だけを提供する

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
- 音源（amy）は送信元ではなく**宛先（sink）**なので、`include MIDIBASE` ではなく `handle` / `handle_midi(event, source, priority, timestamp_us)`
  を持たせる（upstream の `PSG::MIDIController` と同じ形）
- 時刻のある受信（BLE-MIDI）は private の `midi_read_timestamp_us` を上書きし、バイトごとの時刻を返す
  （upstream の `UART::MIDI` が `UART#last_read_timestamp_us` でしているのと同じ）

### picoruby-midi_transport（共通層 / 2026-12-14 決定）

ドライバと picoruby-midi の間に置く、OS 非依存の小さな gem（kirikak2/picoruby-midi_transport）。
タスクもタイマーも持たないので、picoruby-midi を入れないビルドでは登録表がただあるだけになる。

```mermaid
flowchart LR
  drv["ドライバ gem<br/>usb_midi_host / usb_midi_device / uart_midi<br/>ble_midi_* / amy"]
  mt["picoruby-midi_transport<br/>登録表・フラグ・イベント<br/>時刻つきリング・BLE コーデック・パケット詰め"]
  midi["picoruby-midi<br/>入力タスク・ルート・filter<br/>スケジューラ・クロック"]
  mb["picoruby-midibase（upstream）"]
  ad["ドライバの mrblib_midibase/<br/>（mruby だけ）"]
  drv -- "登録・通知" --> mt
  midi -- "聞き手を登録・送信" --> mt
  ad -- "include MIDIBASE / handle_midi" --> mb
  ad -. "同じ gem の Ruby" .- drv
```

中身（picoruby-midi などから移すもの）：

| 部品 | 今の場所 | 共通層での形 |
|---|---|---|
| 登録表 | picoruby-midi `include/midi_transport.h` / `src/midi_transport_registry.c` | そのまま移す。`midi_transport_t`・`midi_tmask_t`（16 ビット）・`MIDI_transport_register` / `_register_at` / `_send` |
| 送信元の指定 | picoruby-midi の `MIDI_Input_add_packet_source` / `MIDI_Input_track_clock` | 登録時のフラグ: `MIDI_TRANSPORT_F_PACKET_SOURCE` / `MIDI_TRANSPORT_F_TRACK_CLOCK`。入力タスクは登録表のフラグから読む送信元を決める |
| 接続・切断・受信の知らせ | ドライバが `MIDI_Input_start` / `_stop` / `MIDI_Input_kick` を直接呼ぶ | イベント `MIDI_transport_notify(bit, MIDI_TRANSPORT_EV_CONNECTED / _DISCONNECTED / _DATA_READY)`。聞き手（関数ポインタ 1 つ）は picoruby-midi が登録し、いなければ何もしない |
| 時刻つきリング | picoruby-midi `ports/esp32/midi_timed_ring.c`（esp_timer で入力タスクを起こす） | 共通層の `ports/esp32` へ移す。時刻が来たら `MIDI_Input_kick` ではなく、作るときに受け取った関数を呼ぶ（BLE gem はそこで `DATA_READY` を通知する）。パケットごとに遅延を足さない時刻も持つ |
| BLE-MIDI コーデック | picoruby-midi `src/ble_midi_codec.c` | そのまま移す（ホストテストも） |
| メッセージをパケットに詰める | usb_midi_device の `_write_message` の中身 | C の関数にして、MIDIBASE アダプタの `putevent` が共有する |

固定ビット 0x01（USB Host のスロット 0）/ 0x02（UART）/ 0x04（USB Device）も、各ドライバが `MIDI_transport_register_at` で
自分を登録する。midi.c のラッパと 3 つのヘッダの include は消える（課題 3）。

## 星取表（2026-12-12）

凡例: ○ 対応済み / △ 実装はあるが未検証、または一部だけ / ✕ 無い / — 対象外

### ドライバ gem

| gem | picoruby-midi なしでビルド | MIDIBASE アダプタ | mruby | mruby/c | ESP32 | RP2040 | RP2350 |
|---|---|---|---|---|---|---|---|
| picoruby-usb_midi_device | ○ | ○（`mrblib_midibase/`） | ○ | △ ※1 | ○ | ○（R2P2） | ○（R2P2） |
| picoruby-uart_midi | ○ | ✕（upstream の `UART::MIDI` と重複） | ○ | △ | ○ | ✕ | ✕ |
| picoruby-sam2695 | ○（uart_midi に依存） | ✕ | ○ | △ | ○ | ✕ | ✕ |
| picoruby-usb_midi_host | ○（2026-12-14） | ○（2026-12-14） | ○ | △ | ○ | ✕ ※3 | ✕ ※3 |
| picoruby-ble_midi_device | ○（2026-12-14） | △（実装済み、実機で未確認） | ○ | △ | ○ | — | ✕（Pico 2 W） ※4 |
| picoruby-ble_midi_host | ○（2026-12-14） | △（実装済み、実機で未確認） | ○ | △ | ○ | — | ✕（Pico 2 W） ※4 |
| （参考）picoruby-amy | ○（2026-12-14） | ○（sink。2026-12-14） | ○ | △ | ○（P4 のみ） | — | ✕（AMY 本体は Pico に対応） |

- ※1 mruby/c 版のバインディングには `_read_byte` / `_write_message` が無い（midibase が mruby 専用なので今は困らない）
- ※2 ESP32 の port が picoruby-midi の C 関数を直接呼ぶので、picoruby-midi が無いとリンクできない（課題 2。2026-12-12 時点。
  2026-12-14 から picoruby-midi_transport に移している。タスクの 2〜4）
  - usb_midi_host: `MIDI_transport_register` / `MIDI_Input_add_packet_source` / `MIDI_Input_start` / `_stop` / `_is_running` / `_was_started`
  - ble_midi_device / _host: 上に加えて `MIDI_Input_track_clock`、picoruby-midi にある BLE-MIDI コーデック（`ble_midi_encode` /
    `ble_midi_decode` / `ble_midi_sync_*`）と時刻つきリング（`midi_timed_ring_*`）
  - amy: `MIDI_transport_register`（2026-12-14 に picoruby-midi_transport へ替えて解消）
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
| ESP32 | mruby/c | MIDIBASE | —（MIDIBASE は mruby 専用。upstream の方針で対象外） |
| RP2040（pico / pico_w） | mruby/c のみ | MIDIBASE | —（R2P2 の RP2040 は femtoruby だけで、MIDIBASE は mruby 専用。課題 1） |
| RP2350（pico2） | mruby | MIDIBASE | △（upstream の uart-midi / usb-cdc-midi と、usb_midi_device だけ） |
| RP2350（pico2） | mruby/c | MIDIBASE | —（同上） |

R2P2 の build_config・picoruby-machine の rp2040 port に PSRAM を使う構成は見当たらない（RP2350 + PSRAM のボードも MIDIBASE で扱う）。

## 課題

1. **mruby/c の環境（RP2040 を含む）には MIDIBASE の経路が無い。** MIDIBASE ファミリーは mruby 専用で、R2P2 の RP2040 は
   femtoruby だけ。→ **2026-12-14 決定: upstream の方針に従い、MIDIBASE アダプタは mruby だけにする。** mruby/c ではドライバの
   素の API と picoruby-midi の経路だけ。RP2040（R2P2）で MIDIBASE を使う道は、upstream が mruby/c に対応しない限り無い
2. **ドライバ gem の C が picoruby-midi に依存している**（星取表の ※2）。→ **2026-12-14 決定: 共通層 `picoruby-midi_transport`
   に依存先を移す**（「picoruby-midi_transport」）。usb_midi_host の登録・入力タスクの起動停止はフラグとイベントに、
   amy の登録は共通層の登録表に置き換わる
3. **picoruby-midi の ESP32 port がドライバを知っている。** `ports/esp32/midi.c` が usb_midi_host / usb_midi_device / uart_midi の
   ヘッダを include し、固定ビット 0x01 / 0x02 / 0x04 に登録している（逆向きの結合）。→ 共通層への移行と一緒に、各ドライバが
   `MIDI_transport_register_at` で自分を登録する形にする（[AMY_SYNTH.md](AMY_SYNTH.md) の登録 API の節で「将来は各トランスポート
   gem に所有を移す」としていたもの）
4. **BLE-MIDI のコーデックと時刻つきリングが picoruby-midi にある**（`src/ble_midi_codec.c`、`ports/esp32/midi_timed_ring.c`）。
   → **2026-12-14 決定: どちらも共通層へ移す。** リングは OS 非依存にし、時刻に入力タスクを起こすのは picoruby-midi の側で行う。
   picoruby-midi なし（MIDIBASE）では受信に遅延をかけず、送り手の時刻から復元した時刻を `midi_read_timestamp_us` で返す。
   そのため `ble_midi_sync_release` が返す放出時刻とは別に、遅延を足さない時刻もパケットごとに持つ
5. **MIDIBASE アダプタが usb_midi_device にしかない。** usb_midi_host（スロットごと）、ble_midi_device、ble_midi_host（接続先ごと）、
   amy（宛先として `handle_midi`）に足す。C には `_read_byte` / `_write_message` 相当（BLE は `_read_timestamp_us` も）が要る
6. **upstream の gem との重複**: picoruby-uart_midi（`UART_MIDI`）と picoruby-uart-midi（`UART::MIDI`）。MIDIBASE の世界では
   upstream の `UART::MIDI` が ESP32 / RP2040 / POSIX で動く（picoruby-uart の port）。uart_midi は picoruby-midi の世界
   （入力タスク・ルート）専用にするか、MIDIBASE アダプタも持たせるかを決める。sam2695 も同様
7. **RP 系のドライバ**: usb_midi_host は PIO-USB、ble_midi_* は BTstack の対応が要る
8. **検証の仕組みが無い。** 「picoruby-midi なし + picoruby-midibase」の picoruby（mruby）ビルドを CI に入れる。usb_midi_host /
   ble_midi_* / amy の port は ESP32 にしかないので、R2P2 ではなく ESP32 の素の picoruby（例: R2P2-ESP32）で確かめる。
   picoruby-midi の mruby/c 対応を言うなら femtoruby のビルドも要る。今のホストテストは picoruby-midi の C / Ruby だけ

課題 1・2・4 は 2026-12-14 に方針が決まった。残る判断は課題 6（uart_midi の位置づけ）。

## picoruby-midi とドライバの接続

2026-12-13 時点のコードから起こした**現状**（共通層 `picoruby-midi_transport` に移す前）。つながり方には 2 つの向きがある。

- **picoruby-midi がドライバを名指しで包む**（USB Device・UART・USB Host の 1 台目）: ドライバは picoruby-midi を知らないので、単独でビルドできる
- **ドライバが自分から picoruby-midi を呼ぶ**（USB Host の 2 台目以降・BLE-MIDI・AMY）: picoruby-midi が無いとリンクできない（課題 2）

ふつうの送信（`note_on` など）はどちらの向きでも picoruby-midi の C を通らない。依存が生まれているのは登録・受信・抜き差しの 3 か所。
下のシーケンス図では、ドライバが picoruby-midi を呼ぶ部分（＝ picoruby-midi なしでビルドできない理由）を色付きの枠で囲んだ。
共通層への移行後は、この枠の中が `picoruby-midi_transport` への登録（フラグ付き）と `MIDI_transport_notify` に置き換わる。

```mermaid
flowchart LR
  subgraph wrapped["名指しで包まれる（単独でビルドできる）"]
    dev["usb_midi_device<br/>固定ビット 0x04"]
    uart["uart_midi（sam2695 も）<br/>固定ビット 0x02"]
    host0["usb_midi_host スロット 0<br/>固定ビット 0x01"]
  end
  subgraph midi["picoruby-midi（ports/esp32 + src）"]
    reg["登録表（16 ビット）"]
    input["入力タスク"]
    route["ルート表 / filter"]
    sched["ノートスケジューラ"]
    clock["MIDI::Clock"]
    ble["BLE コーデック・時刻つきリング"]
  end
  subgraph self["自分から呼ぶ（picoruby-midi が要る）"]
    hostn["usb_midi_host スロット 1〜3"]
    bled["ble_midi_device / ble_midi_host"]
    amy["picoruby-amy"]
  end
  midi -- "ラッパが C API を直接呼ぶ" --> dev
  midi -- "同上" --> uart
  midi -- "同上" --> host0
  hostn -- "register / add_packet_source<br/>Input_start / stop" --> midi
  bled -- "register / add_packet_source / track_clock<br/>コーデック・リング" --> midi
  amy -- "register" --> midi
  classDef dep stroke:#c8371e,stroke-width:2px
  class hostn,bled,amy dep
  linkStyle 3,4,5 stroke:#c8371e,stroke-width:2px
```

### 1. 起動時の登録

app_main より前に midi.c の constructor が、USB Host・UART・USB Device のラッパと MIDI::Clock（最初の動的ビット 0x08）を登録表に入れる。
ラッパ（`g_usb_transport` など）は midi.c の中にあり、`USB_MIDI_HOST_*` / `UART_MIDI_*` / `USB_MIDI_DEVICE_*` を名指しで呼ぶ（課題 3）。

```mermaid
sequenceDiagram
  participant L as ローダ（constructor）
  participant M as midi.c
  participant R as 登録表
  participant D as ドライバ gem（host / UART / device）
  participant A as アプリ / Ruby
  Note over L,R: app_main より前
  L->>M: register_builtin_transports()
  M->>R: register_at(0x01, USB Host のラッパ)
  M->>R: register_at(0x02, UART のラッパ)
  M->>R: register_at(0x04, USB Device のラッパ)
  L->>M: register_clock_transport()
  M->>R: register(MIDI::Clock) → 0x08
  Note over R,A: 起動後
  A->>D: USB_MIDI_HOST_start_driver()（app_main）
  A->>D: UART_MIDI_init()（UART_MIDI.new）
  A->>D: USB_MIDI_DEVICE_init()（USB_MIDI_DEVICE.instance）
```

### 2. USB Host の接続（usb_midi_host）

2 台目以降のスロットは機器が来るまで存在しないので、gem が自分でビットを取る。接続・切断で入力タスクを動かし直す・止める処理も gem にある。

```mermaid
sequenceDiagram
  participant U as usb_host_driver.c
  participant H as usb_midi_host.c
  participant R as 登録表（picoruby-midi）
  participant I as 入力タスク（picoruby-midi）
  Note over U,I: 機器がつながる
  U->>H: USB_MIDI_HOST_pick_slot(vid, pid)
  H->>H: register_slot(slot)（スロット 1〜3）
  rect rgba(200, 55, 30, 0.15)
    H->>R: MIDI_transport_register(&d->transport)
    R-->>H: ビット
    H->>I: MIDI_Input_add_packet_source(bit)
  end
  U->>H: USB_MIDI_HOST_notify_connected(slot, info)
  rect rgba(200, 55, 30, 0.15)
    H->>I: MIDI_Input_was_started() / _is_running()
    H->>I: MIDI_Input_start()（前に動いていたら）
  end
  Note over U,I: 抜ける
  U->>H: USB_MIDI_HOST_notify_disconnected(slot)
  rect rgba(200, 55, 30, 0.15)
    H->>I: MIDI_Input_stop()（スロット 0 のとき）
  end
```

### 3. BLE-MIDI と AMY

ble_midi_device は初期化で自分を登録し、受信では picoruby-midi のコーデックと時刻つきリングを使う。ble_midi_host も同じ形。
AMY は `AMY_GEM_start()` で `MIDI_transport_register()` を呼ぶだけ（受信はしない）。

```mermaid
sequenceDiagram
  participant N as NimBLE
  participant B as ble_midi_device.c
  participant T as 時刻つきリング（picoruby-midi）
  participant R as 登録表（picoruby-midi）
  participant I as 入力タスク（picoruby-midi）
  Note over B,I: BLE_MIDI_DEVICE_init()（app_main、BLE-MIDI が有効なとき）
  rect rgba(200, 55, 30, 0.15)
    B->>T: midi_timed_ring_new()
    B->>R: MIDI_transport_register() → ビット
    B->>I: MIDI_Input_add_packet_source(bit)
    B->>I: MIDI_Input_track_clock(bit)（外部 BPM）
  end
  Note over N,I: 受信
  N->>B: BLE-MIDI パケット（通知 / 書き込み）
  rect rgba(200, 55, 30, 0.15)
    B->>B: ble_midi_decode()（picoruby-midi のコーデック）
    B->>T: midi_timed_ring_push() / _commit()
  end
  T->>I: 送り手の時刻に MIDI_Input_kick()（esp_timer）
  I->>B: ops->read_bytes()（t_read）
  rect rgba(200, 55, 30, 0.15)
    B->>T: midi_timed_ring_bytes_due()
  end
```

### 4. ルートと受信

`MIDI.route` がルート表に載せて送信元の読み取りを始める。入力タスクは登録表のラッパ経由で送信元を読み、ルート表が filter・仮想ポート・宛先へ配る。
受信・転送は Ruby を通らない（filter があるときだけ、その分が Ruby のキューへ）。ドライバはどちらの端でも呼ばれるだけ。

```mermaid
sequenceDiagram
  participant Rb as Ruby（MIDI.route）
  participant Bd as バインディング
  participant Rt as ルート表（src/midi_route.c）
  participant I as 入力タスク（midi.c）
  participant S as 送信元ドライバ
  participant D as 宛先ドライバ
  Rb->>Bd: MIDI.route(from, to)
  Bd->>Rt: _route_add → MIDI_route_add()
  Bd->>I: _route_start → MIDI_route_start_source(src)
  I->>S: UART_MIDI_Input_start()（UART のときだけ）
  I->>I: MIDI_Input_start_routing() → タスクを起動
  loop 1 パスごとに最低 1 tick 寝る
    I->>S: ops->read_bytes()（登録表のラッパ経由）
    S-->>I: USB-MIDI パケット / バイト列
    I->>Rt: MIDI_route_packet(src, cin, b1, b2, b3)
    Rt->>Rt: MIDI_route_dispatch(): filter → Ruby のキュー / 仮想ポート
    Rt->>D: MIDI_transport_send(dst) → ops->send_packet()
  end
```

### 5. 送信

`MIDI::Device` のふつうの送信はトランスポートの Ruby メソッド `send_packet` を呼ぶだけで、picoruby-midi の C を通らない
（MIDIBASE の `putevent` も同じ形になる）。`trigger` はノートオフを C のスケジューラにまかせるので、送信先を登録表のビット（`transport_id`）で引く。

```mermaid
sequenceDiagram
  participant Dv as Ruby（MIDI::Device）
  participant Tr as トランスポートの Ruby（ドライバ gem）
  participant Bd as バインディング（picoruby-midi）
  participant Sc as スケジューラ（midi.c + src）
  participant R as 登録表
  participant C as ドライバ C
  Note over Dv,C: note_on / control_change など
  Dv->>Tr: @transport.send_packet(cable, cin, b1, b2, b3)
  Tr->>C: ドライバのバインディング → USB_MIDI_HOST_send_packet() など
  Note over Dv,C: trigger(note, duration:)
  Dv->>Bd: MIDI._trigger(transport_id, ch, note, vel, dur)
  Bd->>Sc: MIDI_Note_trigger() → midi_scheduler_trigger()
  Sc->>R: note on: MIDI_transport_send(mask)
  R->>C: ops->send_packet()
  Sc->>Sc: 1 ms の esp_timer → midi_scheduler_tick()
  Sc->>R: note off: MIDI_transport_send(mask)
  R->>C: ops->send_packet()
```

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

`include/midi_transport.h`（`picoruby-midi_transport` へ移す予定）の `midi_transport_t`（`send_packet` / `read_bytes` / `bytes_available` / `is_connected` /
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

共通層 `picoruby-midi_transport` を軸に、次の順で進める（2026-12-14）。各段階の後も MIDoRI の動作は変わらないこと。
テストかシミュレーターで確かめられた段階はそのままコミットする。実機でしか確かめられない部分（USB Host・BLE）は、
ビルドが通るところまで進めて実機での確認を待つ。

1. **picoruby-midi_transport を作る**（kirikak2/picoruby-midi_transport、MIDoRI の `mrbgems/` にサブモジュールで追加）
   - [x] 登録表・`midi_transport.h`・BLE-MIDI コーデックを picoruby-midi から移す（ホストテストも）
   - [x] 登録時のフラグ（`PACKET_SOURCE` / `TRACK_CLOCK`）とイベント（`REGISTERED` / `UNREGISTERED` / `CONNECTED` / `DISCONNECTED` /
     `DATA_READY`）、聞き手の登録（登録済みのものを `REGISTERED` で再送する）
   - [x] メッセージを USB-MIDI パケットに詰める関数とその逆（`midi_packet.h`）
   - [x] picoruby-midi を共通層に依存させ、ESP32 port に聞き手（`transport_listener`）を置く。この段階ではドライバはまだ
     `MIDI_Input_*` を直接呼ぶので、動作は変わらない
   - [x] MIDoRI のビルド（`picoruby_gems.rb` / `CMakeLists.txt`）と Web シミュレーター（`sim/build_config` / `sim/build_c.sh`）に足す
2. **amy**（2026-12-14 完了）: port が picoruby-midi から使っていたのは登録表だけだったので、依存を picoruby-midi_transport に
   替えただけで picoruby-midi なしでビルドできる。sink アダプタ（`mrblib_midibase/amy_midibase.rb`、`handle` / `handle_midi` /
   `putevent`）と、それが使う `AMY._write_message`（mruby だけ）を足した。シミュレーターのビルドに入れ（picoruby-wasm が
   picoruby-midibase を持つ）、`sim/test/node_amy_midibase.mjs` で確かめた
3. **usb_midi_host**:
   - [x] MIDIBASE アダプタ（`mrblib_midibase/usb_midi_host_midibase.rb`、スロットごと）と `_read_byte` / `_write_message`。
     シミュレーターのスロット 0 で確かめた（`sim/test/node_usb_host_midibase.mjs`）
   - [x] port: スロット 1〜3 の登録をフラグ付きの `MIDI_transport_register_with` に、接続・切断（送信中の切断も）を
     `MIDI_transport_notify` に。picoruby-midi の聞き手が同じことをする。port のオブジェクトが参照する外部の MIDI シンボルは
     picoruby-midi_transport のものだけ。Tab5 の実機でハブ越しの 2 台目が認識されることを確認（2026-12-14）。
     抜き差し後の `MIDI::Input` の再開・停止は未確認
   - 実機確認の途中で、2 台目のパイプ（記述子リスト。内部 RAM の DMA 領域から 512 バイト境界で取る）が `ESP_ERR_NO_MEM` で
     取れなかった。時刻つきリングのバッファを PSRAM へ移し、P4 のボードで `CONFIG_USB_HOST_DWC_DMA_CAP_MEMORY_IN_PSRAM` を
     有効にして解消（USB の DMA 用メモリも PSRAM へ）。2026-11-07 に Tab5 へ BLE（ESP-Hosted）が入ってから内部 RAM の
     余裕が無かったと見ている
4. **ble_midi_device / ble_midi_host**（実装済み。Tab5 の実機で Host / Device とも接続を確認、2026-12-14）:
   - 登録はフラグ付き（`PACKET_SOURCE | TRACK_CLOCK`）、接続（subscribe / 接続完了）・切断を `MIDI_transport_notify` に
   - 時刻つきリングを picoruby-midi_transport の `ports/esp32` へ移した。時刻が来たら作るときに受け取った関数を呼ぶ
     （BLE gem は `DATA_READY` を通知し、picoruby-midi が入力タスクを起こす）。パケットごとに送られた時刻も持ち、
     `midi_timed_ring_pop_now` で時刻を待たずに取り出せる
   - コーデックの同期に `ble_midi_sync_sent_us`（送り手が送った時刻をローカルの時計で。遅延を足さない）を足した（ホストテストあり）
   - MIDIBASE アダプタ（`mrblib_midibase/`）: `getevent` は届いたものをすぐに返し、`midi_read_timestamp_us` は送られた時刻
     （`MIDIBASE::Clock` の BPM 計測に BLE のタイムスタンプが効く）
   - picoruby-midi への依存を外した。ビルドは通り、port のオブジェクトが参照する外部の MIDI シンボルは picoruby-midi_transport のものだけ
   - 未確認: BLE-MIDI Device / Host の受信が送り手の間隔で流れること（rx_latency）、Tempo の BLE 同期、接続前に張ったルートが
     接続後に流れること、MIDIBASE アダプタ（picoruby-midi なしのビルドが要る）
   - 実機確認の途中で一度、ESP-Hosted の `sdio_write` タスクが `assert failed: sdio_write_task sdio_drv.c:394 (sendbuf)` で
     落ちた（コアダンプで確認）。C6 へ送るバッファ（約 1.6 KB、送受信の待ち行列が各 20）を内部 RAM の DMA 領域から取れなかった。
     再現しないこともある。内部 RAM を空けるため、UI のストリップを Tab5 / CrowPanel で 32 行に縮めた（Tab5 で内部 DMA 領域の空きが 20 KB → 91 KB。2026-12-14、CLAUDE.md）
5. **固定ビットの登録を各ドライバへ移す**（課題 3）: usb_midi_device / uart_midi / usb_midi_host（スロット 0）が `register_at` する。
   UART は登録のほかに入力タスクの起動（`UART_MIDI_Input_start` など）でも midi.c とつながっているので、その分の op も要る。
   シミュレーターでは `sim/port/sim_devices.c` が 3 つを登録する。実機で確認が要る
6. **picoruby-midi なし + picoruby-midibase の ESP32 ビルドを CI に入れる**（課題 8）
- [ ] uart_midi / sam2695 と upstream の `UART::MIDI` の関係を決める（課題 6）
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
| 2026-12-14 | 共通層 `picoruby-midi_transport` を切り出す、BLE コーデックもそこへ、MIDIBASE アダプタは mruby だけ、と決定 |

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
