# M5Stack CoreP4X 対応（2026-12-12）

`./switch_board.sh m5stack_corep4x [serial|host|midi_device]`（既定 `serial`）。
画面・タッチ・UI・電源（USB-A / Port A の 5V）・SD・Port A（SAM2695 / I2C）・音声（AMY）・`midi_device`
（Debug の USB-C）まで入れ、2026-12-12 に実機で動作を確認した（§3）。BLE（Stamp-AddOn C6、`m5stack_corep4x_c6`）も
2026-12-20 に確認。残りは小さい画面のレイアウトの文字サイズの調整。

## 1. 結論：対応できる

SoC は Tab5 / CrowPanel と同じ ESP32-P4 系で、MIDoRI が使う周辺（MIPI-DSI の画面、
タッチ、USB HS ホスト、I2S、SD）はすべて揃っている。画面とタッチは M5GFX が
**0.2.28 以降**で自動判別する（`board_M5CoreP4X`、`Panel_ST7102`、CST3530、
`Light_M5CoreP4X`）。M5GFX は 0.2.36 に更新済み（§3）。

Tab5 との大きな違いは次の 3 つ。

- **チップリビジョンが v3.x**（ESP32-P4NRW32X）。Tab5 / CrowPanel（v1.x）の
  `CONFIG_ESP32P4_SELECTS_REV_LESS_V3` は使えない（v1 用のビルドは v3 では起動しない。逆も同じ）。
  ESP-IDF 5.5.5 は v3 を標準で扱う。最小リビジョンは M5Stack の工場出荷ファーム
  （M5CoreP4X-UserDemo）と同じ v3.0（`CONFIG_ESP32P4_REV_MIN_300`）にした
- **電源のほとんどが IO エキスパンダ M5IOE1 の先**にある（USB-A の 5V、Grove の 5V、
  SD / Ethernet / IR の 3V3_L3B、画面、スピーカーアンプ）。これを入れないと USB-A の機器に電源が来ない
- **USB の PHY が eFuse で入れ替わっている**（`USB_PHY_SEL = 1`、§2.2）

## 2. ハードウェア（公式ドキュメント・回路図より）

出典: https://docs.m5stack.com/en/core/CoreP4X 、
回路図 https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1302/CoreP4X_SCH_20261112.pdf 、
工場出荷ファーム https://github.com/m5stack/M5CoreP4X-UserDemo 。
LPGn は LP GPIO = GPIO n（P4 の GPIO 0〜15）。

### 2.1 概要

| 項目 | 内容 |
|------|------|
| SoC | ESP32-P4NRW32X（Stamp-P4X）、rev v3.x、Flash 16MB、PSRAM 32MB |
| 画面 | 2.64" 480x480、ST7102、MIPI-DSI 2 レーン。電源 / リセット / バックライト PWM は M5IOE1 |
| タッチ | CST3530（5 点）、I2C SDA = G11 / SCL = G9、INT = G1、RST = M5IOE1 |
| 内部 I2C | SDA = G11 / SCL = G9（M5IOE1 0x4F、M5PM1、ES8311、ES7210、タッチ、IMU、RTC） |
| microSD | **SPI**: SCK = G10 / MOSI = G7 / MISO = G8 / CS = G50。電源は 3V3_L3B（M5IOE1 PYG12）、検出 PYG13 |
| 音声 | ES8311（DAC）: MCLK = G2 / BCLK = G6 / WS = G4 / DOUT = G3。ES7210（マイク）DIN = G5。アンプ AW8737A |
| Port A | SDA = G18（黄）/ SCL = G16（白）。5V は M5IOE1 PYG5 |
| M5-Bus | UART0 TX = G37 / RX = G38 など |
| 無線 | なし（Stamp-AddOn C6 を付けると SDIO: CLK 43 / CMD 44 / D0〜D3 45〜48、C6 リセット 42） |

M5IOE1 のピン: PYG1 音声電源 / PYG2 USB-A 5V / PYG3 スピーカーアンプ / PYG4 USB-C Host 5V /
PYG5 Grove 5V / PYG6 充電状態 / PYG8 タッチ RST / PYG9 バックライト PWM / PYG10 LCD 電源 /
PYG11 LCD RST / PYG12 3V3_L3B / PYG13 SD 検出。

### 2.2 USB

| コネクタ | つながり | MIDoRI での役割 |
|---------|---------|----------------|
| USB-A | HS（OTG2.0）の専用 PHY、5V 出力（PYG2） | 常に USB-MIDI Host（Tab5 の USB-A と同じ） |
| USB-C "Debug / USB Device" | G26 / G27 = **USB-Serial/JTAG**（eFuse `USB_PHY_SEL = 1`） | 書き込み・コンソール（`serial` モード） |
| USB-C "USB Host" | G24 / G25 = FS（OTG1.1）、5V 出力（PYG4） | 未使用（2 つ目のホストポートにできる） |

書き込み: Debug の USB-C をつなぎ、電源ボタンを長押し（緑の LED が点滅）でダウンロードモード。

ESP32-P4 の既定は「PHY0（G24/25）= USJ、PHY1（G26/27）= OTG1.1」で、Tab5 の `midi_device`
は OTG1.1 を PHY0 へ寄せている。CoreP4X は eFuse でこれが最初から逆なので、Debug の USB-C で
USB-MIDI Device にするには **OTG1.1 を PHY1 側に置く**。picoruby-usb_midi_device の設定を
「スワップするか」から「OTG1.1 をどちらの PHY に置くか」（`USB_MIDI_DEVICE_P4_OTG_PHY`: 0 / 1 / -1 = 触らない）に
変え、CoreP4X だけ 1 を渡す（Tab5 は既定の 0、HS の CrowPanel は -1。旧名の `USB_MIDI_DEVICE_P4_PHY_SWAP` も効く）。
LP_SYS の切り替えはソフトウェア制御を立てるので eFuse より優先される

## 3. 残作業

1. ~~M5GFX / M5Unified の更新~~（2026-12-12 済み）: M5GFX 0.2.24 → **0.2.36**、M5Unified 0.2.11 → **0.2.29**
   （0.2.x の最後の組。M5Unified 0.2.29 は M5GFX 0.2.35 以上が要る。CoreP4X の電源・ピン表も入っている）。
   0.3.x は回転の既定値などの破壊的変更があり M5Unified 0.3 とセットなので見送り。
   `main/idf_component.yml` の直接の依存はすべて版を固定した（esp_tinyusb 2.2.1 も）。
   Tab5（midi_device）・CrowPanel（host）・CoreS3（host + BLE）のビルドと、Web シミュレーター
   （tab5 / cores3）のビルド・`node sim/test/*.mjs` を確認。
   M5GFX 0.2.30 からソースが `.inl` をまとめるハブ（`lgfx_v1*.cpp`）になったので、シミュレーターの
   ソース一覧（`sim/build_c.sh`）を差し替え、SDL のパネルを除くプラットフォーム部分は
   `sim/port/lgfx_platform_sim.cpp` で取り込む
2. ~~UI・電源~~（2026-12-12 済み）: Kconfig の `USB_MIDI_UI_ENABLED` と `main/CMakeLists.txt`（`platform_m5stack.cpp`）。
   起動時に `M5.Power.setExtOutput(true, ext_USB | ext_PA)` で USB-A（G2）と Port A（G5）の 5V を入れる
   （M5Unified の `setUsbOutput()` は CoreP4X では出力値を書くだけで方向を設定しない）。
   3V3_L3B（G12、SD）は `M5.begin()` が入れる
3. ~~UI のジオメトリ~~（2026-12-12 済み）: `ui_common.h` に 480x480 の節。**小さい画面のレイアウト**
   （`UI_LAYOUT_LARGE` なし）に載せ、ボードごとの値（バー 30 / 56、パッドとノブは 3x3 = 9 個）だけ広げた。
   大きい画面のレイアウトは固定の寸法が幅 1024 以上を前提にしていて（例: 設定画面のスライダー X 250 + 幅 500）
   480 からはみ出すため。画面の中の小さいレイアウト用の定数（文字サイズ 1 など）は CoreS3 のままなので、
   約 257 ppi では文字が小さい。実機を見て調整する（中くらいの段を作るかどうかも）。
   M5GFX は CoreP4X のパネルに `offset_rotation = 2` を付ける（上下逆に実装されている）ので、
   `ui_fb.cpp` の直接コピーはオフセットを足した内部の回転で計算するようにした（Tab5 はオフセット 0 で変化なし）
4. ~~ピン~~（2026-12-12 済み）: `components/midori-runtime/CMakeLists.txt` の節。SD は SPI2（SCK 10 / MISO 8 /
   MOSI 7 / CS 50）、SAM2695 は Port A（TX = 18 / RX = 16、Tab5 と同じ向き）、PRIMARY_I2C は同じピンで I2C0
   （M5Unified の内部バスは I2C1）。USB の名前は `Midori CoreP4X`、コンソールのボード ID は `corep4x`
   （Web シミュレーターのボード表には無いので、つないだときは既定のボードで動く）
5. ~~AMY~~（2026-12-12 済み）: `board_audio.cpp` の CoreP4X の節。I2S0（MCLK 2 / BCLK 6 / WS 4 /
   DOUT 3、MCLK = 256 × fs）→ ES8311（内部 I2C 0x18）→ AW8737A。電源は M5IOE1 の G1（コーデックとマイク）を入れて
   20 ms 待ち、レジスタを書いてからアンプ（G3）を入れる（ポップ音を増幅しないため）。止めるときはアンプと DAC 音量だけ
   落とし、G1 はマイクと共有なので入れたまま（M5Unified と同じ）。マスターボリューム（設定画面のスピーカー）は
   ES8311 の DAC デジタル音量 reg 0x32（1 % = -48 dB 〜 100 % = 0 dB。0 dB より上はデジタルで AMY の
   フルスケールがクリップするので使わない）。ヘッドホン端子は無い。
6. ~~`midi_device`~~（2026-12-12 済み）: §2.2。USB-A のホストと Debug の USB-C のデバイスが同時に動く
   （Tab5 と同じ）。コンソールは CDC に移るので、書き込みはダウンロードモード（電源ボタンの長押し）で。
7. ~~Logs 画面~~（2026-12-12 済み）: 小さい画面のレイアウトで表示行数（11）と 1 行の文字数（54）が CoreS3 の値の
   決め打ちだったので、`screen_log.h` で画面の大きさから求めるようにした（CoreP4X は 24 行 × 78 文字。CoreS3 は
   11 行のまま、文字数は右端から 2 px はみ出していた 53 を 52 に）
8. ~~BLE~~（2026-12-20 済み）: Stamp-AddOn C6 があれば Tab5 と同じ ESP-Hosted で（ピンは §2.1。C6 は ESP-Hosted 2.x）。
   設定は `./switch_board.sh m5stack_corep4x_c6 [serial|host|midi_device]`（2026-12-20、実機で確認）:
   `sdkconfig.defaults.ble` + `sdkconfig.defaults.ble.m5stack_corep4x`（SDIO: CLK 43 / CMD 44 / D0〜D3 45〜48、
   リセット 42、SDMMC スロット 1。SD は SPI なので競合しない）。リセットは esp_hosted の `ACTIVE_HIGH`（Low でリセット、
   M5CoreP4X-UserDemo と同じ。Tab5 も同じ。1.4.0 はこの設定を見ていなかった。docs/BLE_MIDI.md §10.1）。
   最初は Bluetooth 画面は出るが Device / Host とも動かず（2026-12-20）、ログでは `Received INIT event` まで出ていた。
   モジュールの C6 は ESP-Hosted 2.x で BT コントローラが既定で止まっており、HCI に応答がなかった（`NimBLE host did not sync`）。
   ホストを M5 のデモと同じ esp-hosted-mcu 2.12.9 に上げ、`board_ble.c` がコントローラを入れるようにした（docs/BLE_MIDI.md §10.2）。
   `CONFIG_USB_MIDI_COREP4X_STAMP_C6` が立つと `main/idf_component.yml` が esp_hosted / esp_wifi_remote を入れる。
   モジュールなしでこのビルドを焼くと C6 とつながらず BLE-MIDI だけ動かない（`board_ble.c` がログを出して止める。
   以前は esp_hosted の `ESP_ERROR_CHECK` で落ちた）。無いときは `m5stack_corep4x` のままでよい。
   C6 の電源は特に入れなくても動いた
