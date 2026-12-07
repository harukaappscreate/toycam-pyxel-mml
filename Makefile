CC_HOST ?= clang
SDL2_PREFIX ?= $(shell brew --prefix sdl2 2>/dev/null || echo /opt/homebrew/opt/sdl2)
CFLAGS_HOST = -O2 -Wall -Wextra -Werror -std=c99
CFLAGS_SDL  = $(CFLAGS_HOST) -I$(SDL2_PREFIX)/include/SDL2
LDFLAGS_SDL = -L$(SDL2_PREFIX)/lib -Wl,-rpath,$(SDL2_PREFIX)/lib -lSDL2
LDFLAGS_USB = -framework IOKit -framework CoreFoundation

OR1K_DIR ?= $(abspath toolchain/or1kle)
OR1K_PREFIX ?= $(OR1K_DIR)/bin/or1kle-elf-
CC_OR1K = $(OR1K_PREFIX)gcc
OBJCOPY_OR1K = $(OR1K_PREFIX)objcopy
SIZE_OR1K = $(OR1K_PREFIX)size
NM_OR1K = $(OR1K_PREFIX)nm
CFLAGS_OR1K = -B$(OR1K_DIR)/or1k-elf/bin/ -O2 -fno-pic -mhard-div -mhard-mul -ffreestanding -nostdlib -Wall -Wextra -Werror -std=c99

CORE_SRCS = core/pyxel_mml.c core/ui_240x240.c

.PHONY: all host or1k test clean

all: host or1k

host: out/mac_test out/mac_sdl_player out/cam_tool out/pocket_mml_usb

or1k: out/spi_reader.bin out/cam_synth.bin

out/mac_test: host/mac_test.c $(CORE_SRCS)
	@mkdir -p out
	$(CC_HOST) $(CFLAGS_HOST) host/mac_test.c $(CORE_SRCS) -lm -o $@

out/mac_sdl_player: host/mac_sdl_player.c $(CORE_SRCS)
	@mkdir -p out
	$(CC_HOST) $(CFLAGS_SDL) host/mac_sdl_player.c $(CORE_SRCS) $(LDFLAGS_SDL) -o $@

out/cam_tool: host/cam_tool.c
	@mkdir -p out
	$(CC_HOST) $(CFLAGS_HOST) host/cam_tool.c $(LDFLAGS_USB) -o $@

out/pocket_mml_usb: host/pocket_mml_usb.c firmware/proto.h
	@mkdir -p out
	$(CC_HOST) $(CFLAGS_SDL) host/pocket_mml_usb.c $(LDFLAGS_SDL) $(LDFLAGS_USB) -o $@

out/spi_reader.elf: firmware/spi_reader.c firmware/ax3295b_hw.h firmware/link_spi.ld
	@mkdir -p out
	$(CC_OR1K) $(CFLAGS_OR1K) -T firmware/link_spi.ld firmware/spi_reader.c -o $@

out/spi_reader.bin: out/spi_reader.elf
	$(OBJCOPY_OR1K) -O binary $< $@
	$(SIZE_OR1K) $<

out/cam_synth.elf: firmware/cam_synth.c firmware/proto.h firmware/ax3295b_hw.h firmware/link_synth.ld $(CORE_SRCS)
	@mkdir -p out
	$(CC_OR1K) $(CFLAGS_OR1K) -T firmware/link_synth.ld firmware/cam_synth.c $(CORE_SRCS) -lgcc -o $@

out/cam_synth.bin: out/cam_synth.elf
	$(OBJCOPY_OR1K) -O binary $< $@
	$(SIZE_OR1K) $<

test: host
	./out/mac_test

clean:
	rm -rf out
