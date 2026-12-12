# リリースの作り方

GitHub で Release を公開すると、GitHub Actions がボードごとのファームウェアをビルドしてその Release に
載せ、GitHub Pages の Web インストーラを最新版に更新する。

## 構成

| ファイル | 役割 |
|---------|------|
| [.github/workflows/firmware.yml](../.github/workflows/firmware.yml) | 配布する全ターゲットのビルド。main への push / PR でも走る（壊れたボードをタグの前に見つけるため） |
| [.github/workflows/release.yml](../.github/workflows/release.yml) | Release の公開（`release: published`）で firmware.yml を呼び、イメージをその Release に添付して pages.yml を呼ぶ。Release は作らない |
| [.github/workflows/pages.yml](../.github/workflows/pages.yml) | `site/` と最新リリースの `.bin`、シミュレーターを Pages へ。release.yml から呼ばれるか、`v*` タグの上で手動で走らせたときだけ（main への push では公開しない） |
| [tools/release/build.sh](../tools/release/build.sh) | 1 ターゲットのビルドと梱包（CI とローカル共用） |
| [tools/release/sd_card.sh](../tools/release/sd_card.sh) | microSD カード用 zip（examples と plugins/bundle.mrb） |
| [tools/release/make_manifests.py](../tools/release/make_manifests.py) | ESP Web Tools のマニフェストと `firmware/index.json` |
| [site/](../site/) | LP（`/`、`/ja/`）とインストールガイド（`/install/`、`/ja/install/`） |
| [tools/site_shots/](../tools/site_shots/) | LP と Reference の画面のスクリーンショット（`site/assets/shots/`）を Web シミュレーターで撮る。`sim/build.sh` の後に `tools/site_shots/run.sh`（場面は `scenes/`、Reference は各節のコード例を動かす `scenes/ref/`。画面やコード例を変えたら撮り直す） |

配布するターゲット（`firmware.yml` の matrix）:

| ボード | モード |
|-------|-------|
| freenove | host / midi_device |
| m5stack | host / midi_device |
| m5stack_tab5 | midi_device |
| m5stack_corep4x | midi_device |
| crowpanel | host / midi_device |

serial モードは開発用なので配らない。

## Release の中身

- `midori-<tag>-<board>-<mode>.bin` … 全体を 1 つにまとめたイメージ（0x0 に書く。Web インストーラもこれを使う）
- `midori-<tag>-<board>-<mode>.zip` … bootloader / パーティションテーブル / アプリと `flash_args`
- `midori-<tag>-sd-card.zip` … SD カードのルートに展開するもの
- `SHA256SUMS.txt`

バージョンは `MIDORI_VERSION`（CI ではタグ名）を `version.txt` に書いて ESP-IDF の
`PROJECT_VER` にする。設定画面の「Version」はそれを `esp_app_get_description()` で読む。
ローカルのビルドでは `version.txt` が無いので `git describe` の値になる。

## 最初に 1 回だけやること

1. **Settings → Pages → Build and deployment → Source を「GitHub Actions」**にする
2. **Settings → Environments → github-pages → Deployment branches and tags** を
   タグのルール `v*` **だけ**にする（2026-12-08 から。main からは公開しない。ブランチの上で走らせた
   pages.yml は deploy で「not allowed to deploy」になる）
3. （任意）リポジトリの About の Website に `https://kirikak2.github.io/midori/` を入れる

## Release を公開する前に

- [ ] サブモジュールの参照しているコミットがすべて push 済み（CI はクリーンなクローンから取る）
  - `components/midori-runtime/picoruby` は upstream の `picoruby/picoruby` の `master`（2026-12-08 から）。
    v1.0.0-rc は fork `kirikak2/picoruby` の `midori-ble` ブランチ、2026-12-05〜08 の PR #16 のコミットは同じ fork の
    `midori-main` を指している（v1.0.0-rc の当時の `.gitmodules` は `picoruby/picoruby` のままで、GitHub がフォークの
    コミットも親リポジトリ経由で取らせるので取得できた。2026-11-08 に確認）。
    **`midori-main` も `midori-ble` も消すと、それを指すタグ・コミットがビルドできなくなる**ので残しておく
  - `mrbgems/picoruby-amy` のネストした `lib/amy`（`kirikak2/amy` の `midori` ブランチ）も同様
- [ ] main の Firmware ワークフローが全ターゲットで緑
- [ ] Web シミュレーターとホストのテスト（Pages は main への push では走らないので、シミュレーターのビルドと
      スモークテストはタグを打つまで CI に出てこない）:
  ```bash
  sim/build.sh && for t in sim/test/node_*.mjs; do node "$t" >/dev/null || echo "FAIL $t"; done
  (cd mrbgems/picoruby-ui && for t in test/*_test.rb; do ruby "$t"; done)
  (cd mrbgems/picoruby-midi && for t in host_test/*_test.rb; do ruby "$t"; done) && make -C mrbgems/picoruby-midi/host_test
  (cd mrbgems/picoruby-amy && ruby host_test/parts_test.rb) && make -C main/ui/host_test
  ```
  picoruby サブモジュールを更新したら `rm -rf components/midori-runtime/picoruby/build/midori-sim` してから
  `sim/build.sh`（実機の `esp32-picoruby` と同じく、rake はサブモジュールの変更に気付かない）
- [ ] 実機での確認（下の「実機チェック」）

## Release を公開する

GitHub の **Releases → Draft a new release** で:

1. **Choose a tag** に `v1.1.0` などを入れて「Create new tag on publish」（main の先頭に打たれる）。
   先に push したタグを選んでもよい
2. リリースノートを書く（「Generate release notes」で PR から作れる）
3. pre-release なら「Set as a pre-release」、安定版なら「Set as the latest release」
4. **Publish release**

公開すると release.yml が走り、全ターゲットをそのタグからビルドして、`.bin` / `.zip` / SD カードの zip /
`SHA256SUMS.txt` をその Release に添付し、Pages を更新する（数十分）。Release・ノート・pre-release かどうかは
GitHub で決めたままで、ワークフローはファイルを足すだけ。

- **タグを push しただけでは何も起きない**（2026-12-12 から。それまでは `v*` タグの push で走り、Release も
  ワークフローが作っていた。GitHub で Release を作ると先に Release ができるので、`gh release create` が
  「a release with the same tag name already exists」で失敗し、v1.0.1 はイメージなしで公開された）
- 下書き（draft）で保存しただけでは走らない。公開したときに走る
- ワークフローが失敗した、あとからイメージを作り直したいときは **Actions → Release → Run workflow** で、
  `tag` に既存の Release のタグを入れる。そのタグからビルドして `--clobber` で添付し直す。
  main の上で走らせたときは Pages はデプロイできない（github-pages 環境は `v*` タグだけ）ので、続けて
  Actions → Pages → Run workflow を **Use workflow from にそのタグを選んで**走らせる
- バージョンは SemVer。`v1.1.0-rc.1` のように `-` を含むタグは **pre-release** になり、
  Pages（Web インストーラ）は最新の安定版を配る。安定版がまだ 1 つも無い間だけ、
  最新の pre-release を配る（1.0.0 の前に RC を Web インストーラで試せるように）
- 特定のリリースを配り直すときは Actions → Pages → Run workflow で、**Use workflow from に `v*` タグを選び**、`tag` を指定する
  （ブランチを選ぶと deploy が拒否される。サイトとシミュレーターは選んだタグの中身で作られる）
- サイトやシミュレーターだけを直したときも、公開は次のタグで（main への push では公開されない）
- Release ごとやり直すなら消して作り直す: `gh release delete v1.0.0 --cleanup-tag`

## ローカルでビルドする

ESP-IDF の環境で:

```bash
MIDORI_VERSION=v1.0.0-local tools/release/build.sh m5stack host dist
tools/release/sd_card.sh dist
python3 tools/release/make_manifests.py dist v1.0.0-local
```

`build.sh` は `switch_board.sh` を呼ぶので、作業ツリーの `sdkconfig` / `build/` は消える。

CI と同じ環境（`espressif/idf:v5.5.5` に `ruby` と `rake` を足したもの）で試すなら、
スクラッチのクローンを Docker に渡す:

```bash
docker run --rm -v "$PWD":/work -w /work espressif/idf:v5.5.5 bash -c '
  apt-get update && apt-get install -y ruby rake &&
  git config --global --add safe.directory "*" &&
  git submodule update --init --recursive --depth 1 &&
  . $IDF_PATH/export.sh && tools/release/build.sh m5stack host dist'
```

## Web インストーラ

- [ESP Web Tools](https://esphome.github.io/esp-web-tools/) 10.4.0（ESP32-S3 / ESP32-P4 対応）を unpkg から読む
- Release のアセットは CORS ヘッダが付かずブラウザから読めないので、pages.yml が最新リリースの
  `.bin` を `site/firmware/` にコピーして同じオリジンから配る
- CoreS3 と Freenove はどちらも ESP32-S3 でチップだけでは区別できないので、マニフェストは
  ボード × モードごとに 1 つ（`firmware/<board>-<mode>.json`）。ページは `firmware/index.json` を読んで選択肢を有効にする
- 初回は「Erase device」を勧める（`new_install_prompt_erase`）。別のビルドの NVS（パッチ・設定）を持ち越さないため

ページをローカルで見る:

```bash
mkdir -p site/firmware && cp dist/*.bin site/firmware/
python3 tools/release/make_manifests.py site/firmware v1.0.0-local
python3 -m http.server -d site 8000   # http://localhost:8000/install/（localhost は Web Serial が使える）
```

`site/firmware/` はコミットしない（.gitignore 済み）。

## 実機チェック

Web インストーラで書いたもの（= Release のイメージそのもの）で確かめる。

| ボード | モード | 書き込み | 起動・Home | USB MIDI | BLE-MIDI | 音 |
|-------|-------|---------|-----------|---------|---------|----|
| CoreS3 | host | | | | | SAM2695 |
| CoreS3 | midi_device | | | | | |
| Tab5 | midi_device | | | USB-A / USB-C | | AMY |
| CoreP4X | midi_device | | | USB-A / USB-C | — | AMY |
| CrowPanel | host | | | | — | AMY |
| CrowPanel | midi_device | | | | — | AMY |
| Freenove | host | | シリアル | | | |
| Freenove | midi_device | | シリアル | | | |

あわせて、インストールガイドのボードごとの手順（ダウンロードモードの入り方、ポートの名前）が
実物と合っているかを確かめる。
