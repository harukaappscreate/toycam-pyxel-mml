# AX3295B トイカメラ（3COINS）× Pocket Pyxel MML 開発メモ

対象実機を解析し、純正ファームウェアの SPI Flash バックアップ・RAM 実行・LCD/ボタン制御・MML/S3M リアルタイム合成（USB PCM ストリーミング再生）まで到達した際の技術知見と復旧・運用手順のまとめです。

---

## 1. 全体概要・対象ハードウェア・ディレクトリ構成

| 項目 | 実測値 / 仕様 |
|---|---|
| **実機** | 3COINS ミニトイカメラ（液晶あり・6ボタン・microSD スロットあり） |
| **SoC / CPU** | **Buildwin AX3295B**（OpenRISC 1000 / `or1knd` リトルエンディアン・**ディレイスロット無し**） |
| **純正ファームウェア** | `JPY-V3.0-0730-030A`（SDK テーブル SHA-256: `ede29dfd399e88d409b383d5daf124ae3a9e04280f2b8f4a5455c999fe61583a`） |
| **USB 識別子（MSC 時）** | `0219:3280` / Interface 4 (BOT) / Bulk IN `0x81`・OUT `0x01`（Variant-A ディスクリプタ `32 B`） |
| **SDRAM / SRAM / Boot ROM** | SDRAM **2 MiB** (`0x02000000..0x021fffff`) / SRAM `0x00000100..0x00007fff` / Boot ROM `0x00100000..0x00117fff` |
| **SPI Flash** | **8 MiB** (`8,388,608 B`, Zbit `ZB25VQ64`, `JEDEC 0x5e4017`), 使用領域 `1,859,584 B` (`1,816.0 KiB`) |
| **液晶 (LCD)** | **JD9853** `240×240` px（8-bit インデックス OSD レイヤ、`scan_mode = 5`） |
| **スピーカーハードウェア** | **本体スピーカー部品非実装**（3COINS 公式仕様でシャッター音・動画音声とも本体無音。SoC 内部の DAC 自体は存在する） |

### リポジトリ構成

- `core/` — 固定小数点 C99 製 Pyxel MML エンジン (`pyxel_mml.c`, `ui_240x240.c`, `songs_builtin.h`)
- `firmware/` — 実機 AX3295B (OR1K) 用シンセ＆ビジュアライザ (`cam_synth.c`), SPI Flash 読出スタブ (`spi_reader.c`), ハードウェア定義 (`ax3295b_hw.h`)
- `host/` — macOS IOKit USB `0xCD` ツール (`cam_tool.c`), USB ライブ音声再生ホスト (`pocket_mml_usb.c`), Mac 単体プレビュー/テスト (`mac_sdl_player.c`, `mac_test.c`)
- `tools/` — `.s3m`/`.mid`/`.mml` → `.pmml` 変換ツール (`convert_to_pmml.mjs`)
- `toolchain/` — Apple Silicon (macOS) 向け `or1kle-elf` クロスコンパイラ構築スクリプト
- `docs/` — 実機ハードウェア・ファームウェア解析メモ（このファイル）。実機で確かめた純正ファームウェアのアドレスは `firmware/ax3295b_hw.h` にまとめてあります

> **microSD カードについて**: **microSD カードは不要です！** 実機の SDRAM 内に `HW_MALLOC`（または USB RAMDisk `800 KiB`）を自動確保するため、SD カードを入れていなくてもそのまま動作します。

---

## 2. 吸い上げ手順（SPI Flash 完全バックアップ）

> [!IMPORTANT]
> **保存先は必ず `out/` の外（`backup/` 等）に置くこと**: `make clean` 等で消えない場所へ保存し、別途 Google Drive などの外部ストレージにも控えを残してください。

```sh
mkdir -p backup
sudo ./out/cam_tool backup-spi ./out/spi_reader.bin ./backup/spi_flash.bin
```

### 初回実機バックアップで検証済みの基準値

- **JEDEC ID**: `0x5e4017`（検出サイズ `8,388,608 B` / `8192 KiB`）
- **2 回連続読み出しベリファイ SHA-256**: `cab8312a1cb5c547bd34ddd4b3177c3a9915f0360e7cf2b7719f4f95eda89d62`
- **先頭ヘッダ**: `BLDR`（`00000200424c4452...`）
- **ファームウェア実使用サイズ**: 末尾の非 `0xFF` まで `1,859,584 B`（約 6.2 MiB は未使用空き領域）

### 補足：メモリダンプ採取

本リポジトリには実機のダンプ（`boot_rom_*.bin` / `sram_*.bin` / `ram_*.bin` / `spi_flash.bin`）は含めていません。SPI Flash のバックアップには上記の `cam_tool backup-spi` を使用してください。

---

## 3. 復旧の仕方（リカバリ・トラブルシュート）

### 3.1 RAM 実行中（`cam_synth.bin` / `spi_reader.bin`）の復帰
- **Flash 書き換えは一切行っていない**ため、実機側の挙動がおかしくなったりハングしても **USB ケーブルを抜いて電源を切り、再起動するだけ** で 100% 純正状態に戻ります。
- `cam_tool` や `pocket_mml_usb` 終了後に Finder 上で `/Volumes/TOYCAM`（または `/Volumes/NO NAME`）が自動再マウントされない場合や、`Expected 1 device 0219:3280, found 0` が出る場合は、**USB ケーブルを一度抜いて挿し直してください**（カメラがストレージ待機に戻るか、電源オフからの再接続で復帰します）。

### 3.2 万が一将来 SPI Flash を書き換えて文鎮化した場合の復旧 3 段階

> [!WARNING]
> **この 3.2 節は未検証です。** 作者は実際に文鎮化させて復旧を試したことはありません。解析から考えた手順の候補として読んでください（本リポジトリのツールは Flash を書き換えないので、通常の使い方で文鎮化することはありません）。

1. **第1手段: microSD ルート `DestBin.bin` 公式アップデータ**
   - ブート可能な範囲が残っていれば、FAT32 フォーマット済み microSD（例: `TOYCAM`）のルートへ純正バイナリを `DestBin.bin` として配置し起動します（ファームウェア内 `0x02012c78` 付近に `"DestBin.bin"` 参照あり）。
2. **第2手段: Boot ROM 内蔵 USB ローダー (`1908:3319`)**
   - Flash ヘッダ異常時や強制ローダー遷移時は Boot ROM（`BuildWinVideo050Loader 1.00.1.00 Thunder`）が VID:PID `1908:3319` で待機するため、対応ローダーツールから `spi_flash.bin` を再書き込みできます。
3. **第3手段: 基板分解 + SOIC-8 クリップ（最終手段・確実）**
   - 基板上の 8 MiB SPI Flash IC（`ZB25VQ64` 等）に CH341A 等の安価なプログラマ＋SOIC-8 テストクリップを接続し、バックアップ済みの `8,388,608 B` 版 `spi_flash.bin` を丸ごと書き戻します。

---

## 4. 実機ハードウェア・ファームウェア知見まとめ

### 4.1 CPU / Apple Silicon 上での `or1kle` ツールチェーン構築
- CPU は **OR1K リトルエンディアン・ディレイスロットなし (`or1knd`)**。macOS ARM64 上で `binutils-2.43.1` + `gcc-14.2.0`（C のみ + `libgcc`）をビルドして `toolchain/or1kle` に配置。
- macOS SDK (`_stdio.h`) と同梱 `zlib/zutil.h` の `fdopen` マクロ衝突回避のため `--with-system-zlib` が必須。
- `--program-prefix=or1kle-elf-` 使用時、`collect2` が `ld` を見失うため `libexec/gcc/or1k-elf/14.2.0/real-ld -> ../../../../or1k-elf/bin/ld` のシンボリックリンクと `-B.../or1k-elf/bin/` 指定が必要。
- 必須ビルドフラグ: `-O2 -fno-pic -mhard-div -mhard-mul -ffreestanding -nostdlib -Wall -Wextra -Werror -std=c99`（ソフト浮動小数点シンボル `__addsf3` 等を一切混ぜないこと）。

### 4.2 SDRAM メモリマップと曲データ用バッファ確保
- 純正本体コード/BSS: `0x02000000..0x02088040`
- OSD/フレームバッファ群: `0x02088740..0x0210ce80`（DRAW バッファ: `0x020fed80`、表示ピンポン: `0x020e2b80` / `0x020f0c80`）
- USB RAMDisk (microSD 未挿入時): `*(0x02079568) = 0x0210d640`, `*(0x0207956c) = 819,200 B` (`800 KiB`)
- USB モード時の安全コードロード窓: **`0x021d6000..0x021fc000`**（`cam_synth.bin` は `0x021d8000` ロード、`SCRATCH_XFER` は `0x021fa000`、スタックは `0x021fec00..0x02200000`）
- **`cam_synth.c` の動的バッファ戦略**: `HW_MALLOC(0x0202c6d0)` で `768 KiB -> 640 KiB -> 540 KiB` の順に確保し、失敗時は `0x02079568` の 800 KiB RAMDisk を再利用（`malloc` / RAMDisk とも `0x02088000..0x021d6000` 境界チェック必須）。これにより **microSD の有無に関係なく `511 KiB` 級の `.pmml` を展開可能**。

### 4.3 USB ベンダ SCSI `0xCD` プロトコル & キャッシュ制御
- `0x00000110` (`0x020342b8`, OUT): ホスト→デバイス転送後、コールバックに **`0x0201a784` (`dcache_wb`)** を渡すと自動で D-cache をライトバック。
- `0x00000118` (`0x02034240`, IN): コールバック `(r3=addr, r4=len, r5=param24)` を実行後、デバイス→ホスト転送。`cb = 0x0201a740` で I-cache 全無効化。
- IOKit (`IOUSBLib.h`) だけで macOS の `IOUSBMassStorageDriver` を一時切り離し（`USBDeviceReEnumerate(..., kUSBReEnumerateCaptureDeviceMask)`）して直接叩ける（`libusb` 不要）。実測スループット約 800 KB/s。

### 4.4 ハードウェア Watchdog (`WDT`)
- **`void hal_wdt_clear(void)` @ `0x0201b3bc`**（`SPR 0x880c` の bit4 を見て `0x00050006` を書き込む）。
- 数秒以上の処理や連続ループでは必ず定期的にキックしないと **WDT リセットが発動して USB が強制切断（`0xe00002ed`）** される。`cam_synth.c` では `0xCD` ディスパッチ冒頭で毎回クリアしている。

### 4.5 LCD (`JD9853` 240×240) / OSD レイヤ / ハードウェアパレット
- **USB モード中の OSD 無効化**: USB 突入時（`0x0200c1fc`）に純正が `0x020035b8(1)` → `0x02029274(0, 0)` で OSD レイヤ 0 を OFF にしている。自作コードからは **`HW_OSD_ENABLE(0, 1)` (`0x02029274(0, 1)`)** が必須。
- **デバイステーブルオフセット (`0x02077f90`)**:
  - `+0x13` = `led`（`fd=5`、`ioctl 0x20000015` = `PB5` 制御）
  - **`+0x14` = `lcd`**（`fd=3`、`ioctl 0x20000004` = バックライト。第 3 引数はポインタではなく **即値 `1`** を渡す）
  - `+0x15` = `ad-key`（`fd=7`）
- **画面回転 (`scan_mode = 5`)**: `jd9853` 記述子 (`0x02088080+38`) は 90°時計回り設定。論理 `(x, y)` は物理 **`fb[x * 240 + (239 - y)]`** へマップされる（8×8 タイルブロック転置でキャッシュミス削減）。
- **ハードウェア OSD パレット RAM (`0x00050000`, `HW_OSD_SET_PAL(0, pal)` @ `0x020224a0`)**:
  - 純正リソース 19 (`0x02005630`) の実測値 `00008410 / 001ff800 / 001fffff / 00000000` から、フォーマットは **`0x00_AA_RGB565`（bits 20:16 に 5-bit Alpha `0x00..0x1f`、bits 15:0 に 16-bit RGB565）** と確定。インデックス `0xf9` は透明キー用に純正値 `0x00000000` を維持する。

### 4.6 オーディオ関連（DAC 実証と本体仕様）
- `SPR 0x9100..0x9120` (IRQ `0x12`) は **マイク ADC**、スピーカー DAC は **`SPR 0x9140..0x9158` (IRQ `0x06`)**。
- `0x02026aec` (`48k/44.1k/32k/24k/22.05k/16k/12k/11.025k/8k Hz` 対応)、ISR (`flag & 1` で `0x0201f574`, `flag & 2` で `0x02026c28`)、`PB5` (`0x20000015`) まで実機上でエラーゼロ (`dac_rc=0`, `isr_count=128`) で駆動できたが、**3COINS ミニトイカメラはスピーカー部品未実装** のため本体単体では鳴らない。
- Step 4 ではこれを逆手に取り、OR1K 実機 CPU でシンセ＋ビジュアライザを回しつつ **生成済み PCM (2016 samples / 4096 B パケット) を USB `0xCD` 経由で Mac SDL2 へストリーミング再生** する構成で解決。

### 4.7 6 ボタン入力 (`ad-key` + Power GPIO)
- 純正の `HW_ADKEY_POLL(0x02002ba0)` はデバウンス中（最初の 2 回）に **`0xffffffff` (`-1`)** を返し、単発タップを取りこぼしやすい。
- `HW_ADC_READ(3)` (`0x02026900`) を直接読み、ADC テーブル (`0x0206daa8`: 6 エントリ × `{key_id, mid, min, max}`) と `HW_PWR_GPIO(1, 1)` (`0x02026eec` → `0x25`) で立ち上がりエッジ判定すると遅延・取りこぼしゼロで反応する。
- 実測済みキー ID:
  - ADC 系: `0x22` (adc=0), `0x1d` (181), `0x23` (285), `0x1e` (415), `0x1b` / `0x1f`
  - 電源ボタン GPIO: `0x25`（アイドル時 ADC = `1023`）

### 4.8 14ch リアルタイム合成の高速化知見（OR1K 向け）
- ソフト 64-bit 乗算やサンプル毎の `/ 1431`・`diff == 0` エンベロープ除算を排除し、休符チャンネルは時間だけ進める高速パス化 + `8×8` タイル回転 + デフォルト `22,050 Hz` + **音声バッファ 420 ms 維持・余裕時 (`Q >= 250 ms`) のみ LCD 約 9 FPS 更新** にすることで、14ch・406 秒の S3M 曲でも音飛びなしで安定再生を達成。

---

## 5. 日常コマンド早見表

### A. `.s3m` / `.mid` / `.mml` → `.pmml` への変換

```sh
node tools/convert_to_pmml.mjs out/my_song.pmml /path/to/my_song.s3m
```

### B. Mac 単体プレビュー（カメラ不要・デバッグ用）

```sh
./out/mac_sdl_player out/my_song.pmml
```

### C. カメラ実機 USB シンセ＆ビジュアライザ起動（カメラ接続後・microSD 不要）

```sh
# 組み込み曲 (NEON DRIFT / SKYLINE PULSE) をそのまま再生する場合
sudo ./out/pocket_mml_usb

# 変換した .pmml を実機へ送って再生する場合
sudo ./out/pocket_mml_usb out/my_song.pmml
```
- 音レート変更: `--rate 16000` / `--rate 22050` (既定) / `--rate 32000`
- 接続チェックのみ（`sudo` 不要）: `./out/pocket_mml_usb --check`
- 主な操作: `Space`(再生/停止), `n`/`p` or `←`/`→`(曲切替), `v`(Tracker/Scope 切替), `c`(パレット切替), `+`/`-`(音量), `q`/`電源ボタン`(終了)
