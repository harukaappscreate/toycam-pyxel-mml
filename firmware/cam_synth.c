#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ax3295b_hw.h"
#include "../core/pyxel_mml.h"
#include "../core/songs_builtin.h"
#include "../core/ui_240x240.h"
#include "proto.h"

extern uint32_t __bss_start;
extern uint32_t __bss_end;

typedef void *(*fn_hw_malloc_t)(uint32_t size, uint32_t align);
typedef void (*fn_hw_free_t)(void *ptr);
typedef int (*fn_pal_load_t)(void *dst1024);

#define HW_MALLOC         ((fn_hw_malloc_t)0x0202c6d0u)
#define HW_FREE           ((fn_hw_free_t)0x0202c7a0u)
#define HW_PAL_LOAD_RES19 ((fn_pal_load_t)0x02005630u)
#define HW_DE_WAIT        ((fn_void_t)0x02021b10u)
#define HW_RAMDISK_PTR    (*(volatile uint32_t *)0x02079568u)
#define HW_RAMDISK_SIZE   (*(volatile uint32_t *)0x0207956cu)
#define HW_ADKEY_TABLE    ((const volatile uint16_t *)0x0206daa8u)

static PyMmlEngine g_eng;
static PyUiState g_ui;
static uint8_t g_ui_fb[UI_W * UI_H];
static uint32_t g_pal_stock[256] __attribute__((aligned(32)));
static uint32_t g_pal_active[256] __attribute__((aligned(32)));
static uint8_t *g_osd_fb;
static uint8_t *g_song_buf;
static uint32_t g_song_buf_cap;
static uint32_t g_song_buf_owned;
static uint32_t g_ramdisk_used;
static uint32_t g_pal_mode;
static uint32_t g_seq;
static uint32_t g_prev_key;
static uint32_t g_inited;
static int g_pal_ok;

static void zero_mem(void *p, uint32_t bytes) {
  uint8_t *b = (uint8_t *)p;
  for (uint32_t i = 0; i < bytes; i++) {
    b[i] = 0u;
  }
}

static uint32_t clamp_u8(int32_t v) {
  if (v < 0) return 0u;
  if (v > 255) return 255u;
  return (uint32_t)v;
}

static uint32_t rgb_to_pal_word(uint32_t rgb, uint32_t mode) {
  uint32_t r = (rgb >> 16) & 0xffu;
  uint32_t g = (rgb >> 8) & 0xffu;
  uint32_t b = rgb & 0xffu;
  if (mode == PMML_PAL_RGB565) {
    return 0x001f0000u | ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
  }
  if (mode == PMML_PAL_BGR565) {
    return 0x001f0000u | ((b >> 3) << 11) | ((g >> 2) << 5) | (r >> 3);
  }
  /* BT.601 integer conversion -> 0xAA_YY_UU_VV */
  int32_t ri = (int32_t)r;
  int32_t gi = (int32_t)g;
  int32_t bi = (int32_t)b;
  int32_t y = (77 * ri + 150 * gi + 29 * bi) >> 8;
  int32_t u = ((-43 * ri - 85 * gi + 128 * bi) >> 8) + 128;
  int32_t v = ((128 * ri - 107 * gi - 21 * bi) >> 8) + 128;
  return 0xff000000u | (clamp_u8(y) << 16) | (clamp_u8(u) << 8) | clamp_u8(v);
}

static void apply_palette_mode(uint32_t mode) {
  g_pal_mode = mode % PMML_PAL_COUNT;
  for (int i = 0; i < 256; i++) {
    g_pal_active[i] = g_pal_stock[i];
  }
  if (g_pal_mode != PMML_PAL_STOCK) {
    for (int i = 0; i < 16; i++) {
      g_pal_active[i] = rgb_to_pal_word(PYXEL_PALETTE_RGB[i], g_pal_mode);
    }
  }
  if (g_pal_ok >= 0) {
    HW_DE_WAIT();
    HW_OSD_SET_PAL(0u, g_pal_active);
    HW_LCD_COMMIT();
  }
}

static void present_rotated(void) {
  uint8_t *fb = g_osd_fb;
  if (!fb) return;
  for (int ty = 0; ty < UI_H; ty += 8) {
    int base_inv_y = (UI_H - 1) - ty;
    for (int tx = 0; tx < UI_W; tx += 8) {
      for (int dy = 0; dy < 8; dy++) {
        const uint8_t *src = g_ui_fb + (ty + dy) * UI_W + tx;
        int col_y = base_inv_y - dy;
        uint8_t *dst = fb + tx * UI_H + col_y;
        dst[0 * UI_H] = src[0];
        dst[1 * UI_H] = src[1];
        dst[2 * UI_H] = src[2];
        dst[3 * UI_H] = src[3];
        dst[4 * UI_H] = src[4];
        dst[5 * UI_H] = src[5];
        dst[6 * UI_H] = src[6];
        dst[7 * UI_H] = src[7];
      }
    }
  }
  void *disp = HW_OSD_GET_FREE_BUF(1u);
  if (disp) {
    HW_DE_DMA_COPY(disp, fb, (uint32_t)(UI_W * UI_H));
    HW_OSD_SWAP_BUF(1u, disp);
    HW_LCD_COMMIT();
  }
}

static uint32_t poll_keys_raw(uint32_t *out_adc) {
  uint32_t adc = HW_ADC_READ(3u);
  *out_adc = adc;
  if (HW_PWR_GPIO(1u, 1u) != 0u) {
    return 0x25u;
  }
  const volatile uint16_t *tbl = HW_ADKEY_TABLE;
  for (int i = 0; i < 6; i++) {
    uint32_t kid = tbl[i * 4 + 0];
    uint32_t kmin = tbl[i * 4 + 2];
    uint32_t kmax = tbl[i * 4 + 3];
    if (adc >= kmin && adc <= kmax) {
      return kid;
    }
  }
  return 0u;
}

static void fill_load_reply(PmmlLoadReply *rep, uint32_t ok, uint32_t song_count) {
  zero_mem(rep, (uint32_t)sizeof(*rep));
  rep->magic = PMML_MAGIC_LOAD;
  rep->ok = ok;
  rep->song_count = song_count;
  if (ok && g_eng.bank.songs && g_eng.cur_song >= 0 &&
      (uint32_t)g_eng.cur_song < g_eng.bank.song_count) {
    const PySongDef *s = &g_eng.bank.songs[g_eng.cur_song];
    rep->ch_count = s->chCount;
    rep->dur_ms = s->durMs;
    const uint8_t *t = (const uint8_t *)s->title;
    for (int i = 0; i < 5; i++) {
      int o = i * 4;
      rep->title_words[i] = (uint32_t)t[o] |
                            ((uint32_t)t[o + 1] << 8) |
                            ((uint32_t)t[o + 2] << 16) |
                            ((uint32_t)t[o + 3] << 24);
    }
  }
}

static void handle_init(void *dst, uint32_t sr_arg) {
  for (uint32_t *p = &__bss_start; p < &__bss_end; p++) {
    *p = 0u;
  }
  g_inited = 1u;

  uint32_t sr = (sr_arg == 16000u || sr_arg == 22050u || sr_arg == 32000u) ? sr_arg : 32000u;

  g_osd_fb = HW_OSD_GET_DRAW_BUF();
  int lcd_fd = (int)HW_BOARD_FDS[HW_FD_OFF_LCD];
  if (lcd_fd >= 0) {
    HW_DEV_IOCTL(lcd_fd, HW_IOCTL_LCD_BL, (void *)1u);
  }
  HW_OSD_ENABLE(0u, 1u);

  g_pal_ok = HW_PAL_LOAD_RES19(g_pal_stock);
  apply_palette_mode(PMML_PAL_RGB565);

  /* Acquire song buffer: try firmware heap first, else reuse USB RAMDisk (800 KiB) */
  static const uint32_t try_sizes[3] = {768u * 1024u, 640u * 1024u, 540u * 1024u};
  for (int i = 0; i < 3; i++) {
    void *p = HW_MALLOC(try_sizes[i], 64u);
    uintptr_t a = (uintptr_t)p;
    if (p && a >= 0x02088000u && a + try_sizes[i] <= 0x021d6000u) {
      g_song_buf = (uint8_t *)p;
      g_song_buf_cap = try_sizes[i];
      g_song_buf_owned = 1u;
      g_ramdisk_used = 0u;
      break;
    }
    if (p) {
      HW_FREE(p);
    }
  }
  if (!g_song_buf) {
    uint32_t rd_ptr = HW_RAMDISK_PTR;
    uint32_t rd_sz = HW_RAMDISK_SIZE;
    if (rd_ptr >= 0x02088000u && rd_sz >= 512u * 1024u && rd_ptr + rd_sz <= 0x021d6000u) {
      g_song_buf = (uint8_t *)(uintptr_t)rd_ptr;
      g_song_buf_cap = rd_sz;
      g_song_buf_owned = 0u;
      g_ramdisk_used = 1u;
    }
  }

  PyMmlSongBank bank = pm_builtin_bank();
  pm_init(&g_eng, &bank, sr);
  g_eng.loop_enabled = true;
  g_ui.full_scope = false;
  g_ui.volume_pct = 85u;

  ui_render_240x240(g_ui_fb, &g_eng, &g_ui);
  present_rotated();

  PmmlInitReply *rep = (PmmlInitReply *)dst;
  zero_mem(rep, (uint32_t)sizeof(*rep));
  rep->magic = PMML_MAGIC_INIT;
  rep->version = 1u;
  rep->song_buf_addr = (uint32_t)(uintptr_t)g_song_buf;
  rep->song_buf_cap = g_song_buf_cap;
  rep->sample_rate = g_eng.sample_rate;
  rep->pal_mode = g_pal_mode;
  rep->osd_fb = (uint32_t)(uintptr_t)g_osd_fb;
  rep->ramdisk_used = g_ramdisk_used;
  rep->stock_pal0 = g_pal_stock[0];
  rep->stock_pal1 = g_pal_stock[1];
  rep->stock_pal2 = g_pal_stock[2];
  rep->stock_pal15 = g_pal_stock[15];
  rep->stock_pal_f9 = g_pal_stock[0xf9];
}

static void handle_load_builtin(void *dst, uint32_t idx) {
  PyMmlSongBank bank = pm_builtin_bank();
  pm_set_song_bank(&g_eng, &bank);
  int si = (idx < bank.song_count) ? (int)idx : 0;
  pm_load_song(&g_eng, si);
  g_eng.playing = true;
  g_eng.loop_enabled = true;
  ui_render_240x240(g_ui_fb, &g_eng, &g_ui);
  present_rotated();
  fill_load_reply((PmmlLoadReply *)dst, 1u, bank.song_count);
}

static void handle_load_pmml(void *dst, uint32_t byte_len) {
  PmmlLoadReply *rep = (PmmlLoadReply *)dst;
  if (!g_song_buf || byte_len == 0u || byte_len > g_song_buf_cap) {
    fill_load_reply(rep, 0u, 0u);
    return;
  }
  HW_DCACHE_INV(g_song_buf, byte_len);
  PyMmlSongBank bank;
  if (!pm_load_pmml_buffer(&bank, g_song_buf, byte_len)) {
    fill_load_reply(rep, 0u, 0u);
    return;
  }
  pm_set_song_bank(&g_eng, &bank);
  pm_load_song(&g_eng, 0);
  g_eng.playing = true;
  g_eng.loop_enabled = true;
  ui_render_240x240(g_ui_fb, &g_eng, &g_ui);
  present_rotated();
  fill_load_reply(rep, 1u, bank.song_count);
}

static void handle_step(void *dst, uint32_t len, uint32_t flags) {
  uint32_t adc = 0u;
  uint32_t k_held = poll_keys_raw(&adc);
  uint32_t k_edge = (k_held != 0u && k_held != g_prev_key) ? k_held : 0u;
  g_prev_key = k_held;

  uint8_t vol = (uint8_t)((flags >> PMML_STEP_VOL_SHIFT) & PMML_STEP_VOL_MASK);
  if (vol > 0u && vol <= 100u) {
    g_ui.volume_pct = vol;
  }
  if (flags & PMML_STEP_TOGGLE_PAUSE) {
    g_eng.playing = !g_eng.playing;
  }
  if (flags & PMML_STEP_TOGGLE_SCOPE) {
    g_ui.full_scope = !g_ui.full_scope;
  }
  if (flags & PMML_STEP_RESTART) {
    pm_load_song(&g_eng, g_eng.cur_song);
    g_eng.playing = true;
  }

  uint32_t max_samples = (len > sizeof(PmmlStepHeader)) ? ((len - (uint32_t)sizeof(PmmlStepHeader)) / 2u) : 0u;
  if (max_samples > PMML_STEP_SAMPLES) max_samples = PMML_STEP_SAMPLES;

  int16_t *pcm = (int16_t *)((uint8_t *)dst + sizeof(PmmlStepHeader));
  uint32_t peak = 0u;
  if (g_eng.playing && max_samples > 0u) {
    pm_render_pcm(&g_eng, pcm, (int)max_samples);
    for (uint32_t i = 0; i < max_samples; i++) {
      int32_t s = pcm[i];
      uint32_t a = (uint32_t)(s < 0 ? -s : s);
      if (a > peak) peak = a;
    }
  } else {
    for (uint32_t i = 0; i < max_samples; i++) {
      pcm[i] = 0;
    }
  }

  if (flags & PMML_STEP_REDRAW) {
    ui_render_240x240(g_ui_fb, &g_eng, &g_ui);
    present_rotated();
  }

  uint32_t mask = 0u;
  for (int i = 0; i < PM_MAX_VOICES; i++) {
    if (g_eng.ch_level[i] > 0u) mask |= (1u << (uint32_t)i);
  }
  uint32_t dur_ms = 0u;
  if (g_eng.bank.songs && g_eng.cur_song >= 0 && (uint32_t)g_eng.cur_song < g_eng.bank.song_count) {
    dur_ms = g_eng.bank.songs[g_eng.cur_song].durMs;
  }

  PmmlStepHeader *hdr = (PmmlStepHeader *)dst;
  zero_mem(hdr, (uint32_t)sizeof(*hdr));
  hdr->magic = PMML_MAGIC_STEP;
  hdr->seq = ++g_seq;
  hdr->sample_count = max_samples;
  hdr->key_edge = k_edge;
  hdr->key_held = k_held;
  hdr->adc_raw = adc;
  hdr->playing = g_eng.playing ? 1u : 0u;
  hdr->full_scope = g_ui.full_scope ? 1u : 0u;
  hdr->elapsed_ms = pm_elapsed_ms(&g_eng);
  hdr->dur_ms = dur_ms;
  hdr->peak_abs = peak;
  hdr->active_mask = mask;
  hdr->pal_mode = g_pal_mode;
}

static void handle_pal_mode(void *dst, uint32_t mode) {
  apply_palette_mode(mode);
  ui_render_240x240(g_ui_fb, &g_eng, &g_ui);
  present_rotated();
  uint32_t *out = (uint32_t *)dst;
  zero_mem(out, 64u);
  out[0] = PMML_MAGIC_INIT;
  out[1] = g_pal_mode;
}

static void handle_shutdown(void *dst) {
  if (g_pal_ok >= 0) {
    HW_DE_WAIT();
    HW_OSD_SET_PAL(0u, g_pal_stock);
    HW_LCD_COMMIT();
  }
  if (g_osd_fb) {
    ui_clear(g_osd_fb, 0xf9u);
    void *disp = HW_OSD_GET_FREE_BUF(1u);
    if (disp) {
      HW_DE_DMA_COPY(disp, g_osd_fb, (uint32_t)(UI_W * UI_H));
      HW_OSD_SWAP_BUF(1u, disp);
      HW_LCD_COMMIT();
    }
  }
  if (g_song_buf && g_song_buf_owned) {
    HW_FREE(g_song_buf);
  }
  g_song_buf = NULL;
  g_song_buf_cap = 0u;
  g_song_buf_owned = 0u;
  g_inited = 0u;

  uint32_t *out = (uint32_t *)dst;
  zero_mem(out, 64u);
  out[0] = PMML_MAGIC_SHUT;
}

__attribute__((section(".text.entry")))
void _start(void *dst, uint32_t len, uint32_t param24) {
  HW_WDT_CLEAR();
  uint32_t op = (param24 >> 20) & 0xfu;
  uint32_t arg = param24 & 0xfffffu;

  if (op == PMML_OP_INIT || !g_inited) {
    if (op == PMML_OP_INIT) {
      handle_init(dst, arg);
    } else {
      zero_mem(dst, (len < 64u) ? len : 64u);
    }
  } else if (op == PMML_OP_LOAD_BUILTIN) {
    handle_load_builtin(dst, arg);
  } else if (op == PMML_OP_LOAD_PMML) {
    handle_load_pmml(dst, arg);
  } else if (op == PMML_OP_STEP) {
    handle_step(dst, len, arg);
  } else if (op == PMML_OP_PAL_MODE) {
    handle_pal_mode(dst, arg);
  } else if (op == PMML_OP_SHUTDOWN) {
    handle_shutdown(dst);
  } else {
    zero_mem(dst, (len < 64u) ? len : 64u);
  }

  HW_DCACHE_WB(dst, len);
}
