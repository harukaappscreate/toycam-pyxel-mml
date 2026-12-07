# toycam-pyxel-mml — Pocket Pyxel MML for Buildwin AX3295B Toy Camera

Turn a cheap (~3,000 JPY) **Buildwin AX3295B** toy camera (such as the 3COINS mini toy camera, `JPY-V3.0-0730-030A`) into a live **Pyxel MML / S3M chiptune synthesizer & 240×240 visualizer** — running **100% in SDRAM over USB** with **zero flash writes**, **no soldering**, **no `libusb`**, and **no microSD card required**.

[日本語版 README はこちら (README.ja.md)](README.ja.md)

## Features

- **Zero-dependency Fixed-Point C99 Synth Engine (`core/`)**:
  - Pure integer / fixed-point Pyxel-compatible MML + S3M/MIDI audio engine (`pyxel_mml.c`) and 240×240 8-bit visualizer (`ui_240x240.c`) ported from [`cardputer-pyxel-mml`](https://github.com/harukaappscreate/cardputer-pyxel-mml).
  - Zero `float`, zero `libm`, zero `libc` required on target; tuned for 32-bit OpenRISC (`or1knd`) so complex 14-channel `.pmml` tracks stream smoothly without stutter.
- **Runs Without a microSD Card & Without Modifying Flash**:
  - Uploads cleanly into unused SDRAM (`0x021d8000`) via USB vendor SCSI `0xCD` commands; unplugging USB or power-cycling restores stock camera firmware cleanly.
  - Automatically allocates song buffers via firmware `malloc` or reuses the camera's built-in 800 KiB USB RAMDisk (`0x0210d640`), so it works **with or without a microSD card inserted**.
- **Native macOS Host via `IOKit` + `SDL2` (`host/`)**:
  - `pocket_mml_usb`: Streams synthesized PCM audio from the camera's CPU to your Mac's speakers (3COINS mini toy camera omits a physical speaker component on PCB) while rendering the live upright 240×240 Pyxel 16-color UI on the `JD9853` LCD (`0x001f_RGB565`, 8×8 tiled 90° rotation) and reading the camera's physical buttons.
  - `cam_tool`: Read-only 8 MiB SPI Flash backup (`backup-spi`) with 2-pass SHA-256 verification + RAM execution tool.
  - `mac_sdl_player` & `mac_test`: Standalone Mac preview & offline WAV/PPM regression test harness.
- **`.s3m` / `.mid` / `.mml` / `.py` → `.pmml` Converter (`tools/`)**:
  - Node.js converter packing multi-channel songs into zero-copy `.pmml` binary banks.
- **macOS ARM64 `or1kle-elf` Toolchain Scripts (`toolchain/`)**:
  - Reproducible scripts to build a little-endian, **no-delay-slot** (`or1knd`) OpenRISC GCC 14.2 + Binutils 2.43.1 cross-compiler on Apple Silicon.

## Repository Layout

```text
.
├── core/         # Freestanding fixed-point C99 synth, 240x240 UI renderer & built-in songs
├── firmware/     # AX3295B (OR1K) live synth payload & read-only SPI Flash dumper
├── host/         # macOS IOKit USB host player, SPI backup tool, SDL2 preview & tests
├── tools/        # Node.js .s3m / .mid / .mml -> .pmml converter + MIT parsers
├── toolchain/    # macOS ARM64 little-endian no-delay-slot OR1K cross-compiler scripts
├── docs/         # Hardware & firmware reverse-engineering notes (Japanese)
├── Makefile
├── LICENSE       # MIT (haruka_apps)
└── README.md / README.ja.md
```

## Prerequisites (macOS)

- Xcode Command Line Tools (`clang`, `make`)
- [Homebrew](https://brew.sh/) `sdl2` (`brew install sdl2`) and `node` (optional, for `.pmml` conversion)
- Apple Silicon / macOS build tools for GCC (`gmp`, `mpfr`, `libmpc` downloaded automatically by `./contrib/download_prerequisites`, plus `zlib`, `bison`, `flex`, `texinfo` if needed)

## Quick Start

### 1. Build the `or1kle-elf` Cross-Compiler (First Time Only)

```sh
./toolchain/download_sources.sh
./toolchain/build_or1kle.sh
```

> Or pass an existing toolchain install via `make OR1K_DIR=/path/to/or1kle`.

### 2. Build & Self-Test

```sh
make all test
```

Outputs `out/cam_synth.bin`, `out/spi_reader.bin`, `out/pocket_mml_usb`, `out/cam_tool`, `out/mac_sdl_player`, and `out/mac_test`.

### 3. (Recommended) Back Up Your Camera's SPI Flash First

Connect the camera via USB (choose Mass Storage / PC Camera mode if prompted, or connect powered on):

```sh
./out/cam_tool check          # Verify USB VID:PID 0219:3280 without sudo
mkdir -p backup
sudo ./out/cam_tool backup-spi ./out/spi_reader.bin ./backup/spi_flash.bin
```

### 4. Play Built-In Songs or Your `.pmml` Live on the Camera

No microSD card needed!

```sh
# Built-in chiptune tracks (NEON DRIFT & SKYLINE PULSE)
sudo ./out/pocket_mml_usb

# Convert your own .s3m / .mid / .mml and play it live on camera hardware
node tools/convert_to_pmml.mjs out/song.pmml /path/to/song.s3m
sudo ./out/pocket_mml_usb out/song.pmml
```

Options:
- `--rate <16000|22050|32000>` — Sample rate in Hz (default `22050`)
- `--check` — Check camera USB descriptor without `sudo`

## Controls

| Action | Mac Keyboard | Camera Physical Key ID |
|---|---|---|
| Play / Pause | `Space` | `0x22` |
| Next / Previous Track | `n` / `p` (`→` / `←`) | `0x1e` / `0x23` |
| Toggle Tracker / Full-Scope View | `v` | `0x1d` |
| Cycle LCD Palette (`RGB565`/`BGR565`/`AYUV`/`STOCK`) | `c` | `0x1b` / `0x1f` |
| Restart Track / Volume | `r` / `+` `-` | — |
| Quit Cleanly | `q` / `Ctrl-C` | `0x25` (Power) |

## Hardware Findings (AX3295B / `JPY-V3.0-0730-030A`)

Detailed notes are documented in [docs/HARDWARE_NOTES.ja.md](docs/HARDWARE_NOTES.ja.md) (Japanese; its recovery section 3.2 is untested). The stock firmware addresses verified on the device are in [`firmware/ax3295b_hw.h`](firmware/ax3295b_hw.h):

- **Watchdog**: `0x0201b3bc` (`SPR 0x880c`) must be cleared periodically during long loops or USB resets.
- **OSD Enable in USB Mode**: Stock firmware calls `0x02029274(0, 0)` on USB connect; calling `0x02029274(0, 1)` + backlight IOCTL `0x20000004` (`fd` at `0x02077f90 + 0x14`) re-enables the `JD9853` 240×240 OSD.
- **Orientation & Palette**: `scan_mode = 5` maps `(x, y)` to `fb[x * 240 + (239 - y)]`. Hardware OSD LUT (`0x00050000`, set via `0x020224a0`) uses **`0x00_AA_RGB565`** (`0x001f0000 | RGB565`, transparent index `0xf9`).

## Safety Notice

- **Unofficial project.** Not affiliated with or endorsed by 3COINS (PAL GROUP) or Buildwin. Product names are used only to identify the supported hardware.
- **No warranty, use at your own risk.** Although nothing is disassembled or flashed, this is not a manufacturer-supported use. The author is not responsible for any damage to your camera or loss of data.
- This project **never erases or writes SPI Flash** — everything executes strictly in volatile SDRAM.
- Always back up your SPI Flash (`cam_tool backup-spi`) before experimenting with any custom firmware tools. Keep backups, stock dumps, and copyrighted music files out of version control (already excluded by `.gitignore`).

## License

MIT License — Copyright (c) 2026 `haruka_apps`. See [LICENSE](LICENSE).
Parser modules in `tools/vendor/` are derived from MIT-licensed [`harukaappscreate/cardputer-pyxel-mml`](https://github.com/harukaappscreate/cardputer-pyxel-mml).
The synthesizer is a port of [Pyxel](https://github.com/kitao/pyxel) 3.0.5 (MIT, Copyright (c) 2018-2026 Takashi Kitao); see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
