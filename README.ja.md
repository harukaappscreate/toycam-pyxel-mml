# toycam-pyxel-mml — Pocket Pyxel MML for Buildwin AX3295B トイカメラ

3COINS 等の格安トイカメラ（**Buildwin AX3295B** / ファームウェア `JPY-V3.0-0730-030A`）を、**Flash 書換えゼロ・ハンダ付け不要・`libusb` 不要・microSD カード不要** で、**Pyxel MML / S3M チップチューン実機シンセ＋240×240 ビジュアライザ** 化するプロジェクトです。

[English README is here (README.md)](README.md)

## 特長

- **依存ゼロ・完全固定小数点 C99 音源＆UI エンジン (`core/`)**:
  - [`cardputer-pyxel-mml`](https://github.com/harukaappscreate/cardputer-pyxel-mml) 互換の MML / S3M / MIDI 固定小数点シンセ (`pyxel_mml.c`) と 240×240 8-bit ビジュアライザ (`ui_240x240.c`)。
  - `float` / `libm` / `libc` 不使用。32-bit OpenRISC (`or1knd`) 向けに最適化済みで、14 チャンネル級の `.pmml` も音飛びなく再生します。
- **microSD 不要＆Flash 非破壊（RAM 実行のみ）**:
  - USB ベンダ SCSI `0xCD` コマンドで未使用 SDRAM (`0x021d8000`) へ転送実行するため、USB を抜くか電源を切れば 100% 純正カメラに戻ります。
  - 曲バッファはファームウェア内 `malloc` または内蔵 800 KiB USB RAMDisk (`0x0210d640`) を自動確保するため、**microSD カードなしでもそのまま動作** します。
- **macOS ネイティブ `IOKit` + `SDL2` コンパニオン (`host/`)**:
  - `pocket_mml_usb`: 実機 CPU で合成した PCM 音声を USB 経由で Mac スピーカーからリアルタイム再生しつつ（3COINS ミニトイカメラは基板にスピーカー非実装のため）、実機の `JD9853` 240×240 液晶（`0x001f_RGB565`・8×8 タイル 90°回転描画）へビジュアライザを描画し、本体ボタン操作も受け付けます。
  - `cam_tool`: 読み取り専用の 8 MiB SPI Flash 完全バックアップ（2 パス SHA-256 照合付き）＆ RAM 実行ツール。
  - `mac_sdl_player` / `mac_test`: カメラ不要の Mac 単体プレビュー＆自動回帰テスト。
- **`.s3m` / `.mid` / `.mml` → `.pmml` 変換ツール (`tools/`)**:
  - Node.js 製コンバータにより、ゼロコピー `.pmml` バイナリバンクを生成可能。
- **Apple Silicon (macOS) 用 `or1kle-elf` ツールチェーン構築スクリプト (`toolchain/`)**:
  - リトルエンディアン・**ディレイスロット無し (`or1knd`)** 仕様の GCC 14.2 + Binutils 2.43.1 を構築するスクリプト一式を同梱。

## ディレクトリ構成

```text
.
├── core/         # フリースタンディング固定小数点 C99 シンセ・240x240 UI・内蔵サンプル曲
├── firmware/     # AX3295B (OR1K) 実機側シンセ＆ビジュアライザ・読み取り専用 SPI ダンプスタブ
├── host/         # macOS IOKit USB 再生ホスト・SPI バックアップツール・Mac SDL2 プレビュー/テスト
├── tools/        # .s3m / .mid / .mml -> .pmml 変換スクリプト & MIT パーサ群
├── toolchain/    # macOS ARM64 向け or1kle-elf クロスコンパイラ構築スクリプト
├── docs/         # 実機解析・吸い上げ・復旧メモ & メモリマップ
├── Makefile
├── LICENSE       # MIT (haruka_apps)
└── README.md / README.ja.md
```

## 必要なもの (macOS)

- Xcode Command Line Tools (`clang`, `make`)
- [Homebrew](https://brew.sh/) 製の `sdl2` (`brew install sdl2`)、`node`（`.pmml` 変換を使う場合）

## クイックスタート

### 1. `or1kle-elf` クロスコンパイラの構築（初回のみ）

```sh
./toolchain/download_sources.sh
./toolchain/build_or1kle.sh
```

> 既に構築済みのツールチェーンを使う場合は `make OR1K_DIR=/path/to/or1kle` を指定してください。

### 2. ビルド＆セルフテスト

```sh
make all test
```

`out/` 配下に `cam_synth.bin` / `spi_reader.bin` / `pocket_mml_usb` / `cam_tool` / `mac_sdl_player` / `mac_test` が生成されます。

### 3. （推奨）SPI Flash の事前バックアップ

カメラを USB 接続した状態で実行してください（Storage モード選択が出る場合はストレージ側）：

```sh
./out/cam_tool check          # sudo なしで USB 0219:3280 認識確認
mkdir -p backup
sudo ./out/cam_tool backup-spi ./out/spi_reader.bin ./backup/spi_flash.bin
```

### 4. カメラ実機で再生する（microSD 不要！）

```sh
# 組み込みサンプル曲 (NEON DRIFT / SKYLINE PULSE) を実機で再生
sudo ./out/pocket_mml_usb

# 手持ちの .s3m / .mid / .mml を .pmml に変換して実機で再生
node tools/convert_to_pmml.mjs out/song.pmml /path/to/song.s3m
sudo ./out/pocket_mml_usb out/song.pmml
```

主なオプション:
- `--rate <16000|22050|32000>`: サンプリングレート指定（既定 `22050` Hz）
- `--check`: `sudo` なしで USB 接続チェックのみ実行

## 操作一覧

| 操作 | Mac キーボード | カメラ実機キー ID |
|---|---|---|
| 再生 / 一時停止 | `Space` | `0x22` |
| 次の曲 / 前の曲 | `n` / `p`（または `→` / `←`） | `0x1e` / `0x23` |
| 表示切替（Tracker+Scope ⇄ Full-Scope） | `v` | `0x1d` |
| LCD パレット切替 (`RGB565`/`BGR565`/`AYUV`/`STOCK`) | `c` | `0x1b` / `0x1f` |
| 曲頭出し / 音量調整 | `r` / `+` `-` | — |
| 安全終了 | `q` / `Ctrl-C` | `0x25`（電源ボタン） |

## ハードウェア知見＆復旧手順ドキュメント

- [実機ハードウェア解析・吸い上げ・復旧メモ (docs/HARDWARE_NOTES.ja.md)](docs/HARDWARE_NOTES.ja.md)（3.2 の復旧手順は未検証）
- 実機で確かめた純正ファームウェアのアドレス: [`firmware/ax3295b_hw.h`](firmware/ax3295b_hw.h)

## 注意事項

- **非公式プロジェクトです。** 3COINS（パル）・Buildwin とは関係ありません。製品名は対象機種を示すためだけに使っています。
- **無保証・自己責任です。** 分解しない・Flash を書き換えない作りですが、メーカーの想定外の使い方です。カメラの故障やデータの消失について、作者は責任を負いません。
- 本リポジトリのツールは **SPI Flash への書き込み・消去を一切行いません**（すべて揮発性の SDRAM 上で動作します）。
- 著作権保護の観点から、商用・他者作の楽曲ファイル（`*.s3m`, `*.mid`, `*.pmml`）およびカメラ純正ファームウェアダンプ（`*.bin`）は `.gitignore` で除外して運用してください。

## ライセンス

MIT License — Copyright (c) 2026 `haruka_apps`（[LICENSE](LICENSE)）  
`tools/vendor/` 内のパーサ群は MIT ライセンスの [`harukaappscreate/cardputer-pyxel-mml`](https://github.com/harukaappscreate/cardputer-pyxel-mml) 由来のコードを使用しています。  
シンセは [Pyxel](https://github.com/kitao/pyxel) 3.0.5（MIT, Copyright (c) 2018-2026 Takashi Kitao）の移植です。[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を見てください。
