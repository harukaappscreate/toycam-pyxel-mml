#ifndef UI_240X240_H
#define UI_240X240_H

#include <stdbool.h>
#include <stdint.h>
#include "pyxel_mml.h"

#define UI_W 240
#define UI_H 240

/* Pyxel 16-color palette in 0x00RRGGBB */
extern const uint32_t PYXEL_PALETTE_RGB[16];

typedef struct {
  bool full_scope;
  uint8_t volume_pct;
} PyUiState;

void ui_render_240x240(uint8_t *fb, const PyMmlEngine *eng, const PyUiState *ui);

/* Low-level drawing primitives exposed for boot/probe diagnostics */
void ui_clear(uint8_t *fb, uint8_t col);
void ui_fill_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t col);
void ui_draw_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t col);
void ui_draw_line(uint8_t *fb, int x0, int y0, int x1, int y1, uint8_t col);
void ui_draw_text(uint8_t *fb, int x, int y, const char *s, uint8_t fg, int scale);

#endif /* UI_240X240_H */
