#include <SDL.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../core/pyxel_mml.h"
#include "../core/songs_builtin.h"
#include "../core/ui_240x240.h"

typedef struct {
  PyMmlEngine eng;
  PyUiState ui;
  SDL_AudioDeviceID dev;
} AppState;

static void *read_file_buf(const char *path, size_t *out_len) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
  long sz = ftell(f);
  if (sz <= 0) { fclose(f); return NULL; }
  rewind(f);
  void *buf = malloc((size_t)sz);
  if (!buf) { fclose(f); return NULL; }
  size_t got = fread(buf, 1, (size_t)sz, f);
  fclose(f);
  if (got != (size_t)sz) { free(buf); return NULL; }
  *out_len = (size_t)sz;
  return buf;
}

static void audio_cb(void *userdata, Uint8 *stream, int len) {
  AppState *app = (AppState *)userdata;
  int samples = len / (int)sizeof(int16_t);
  int16_t *out = (int16_t *)stream;
  pm_render_pcm(&app->eng, out, samples);
  int32_t vol = (int32_t)app->ui.volume_pct;
  if (vol < 100) {
    for (int i = 0; i < samples; i++) {
      out[i] = (int16_t)(((int32_t)out[i] * vol) / 100);
    }
  }
}

static void open_audio(AppState *app, uint32_t sr) {
  if (app->dev) SDL_CloseAudioDevice(app->dev);
  SDL_AudioSpec want, have;
  SDL_zero(want);
  want.freq = (int)sr;
  want.format = AUDIO_S16LSB;
  want.channels = 1;
  want.samples = (sr >= 32000u) ? 1024 : 512;
  want.callback = audio_cb;
  want.userdata = app;
  app->dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
  if (app->dev) SDL_PauseAudioDevice(app->dev, 0);
}

int main(int argc, char **argv) {
  uint32_t sr = 32000u;
  const char *pmmlPath = NULL;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "16000") == 0) sr = 16000u;
    else if (strcmp(argv[i], "32000") == 0) sr = 32000u;
    else pmmlPath = argv[i];
  }

  PyMmlSongBank bank = pm_builtin_bank();
  void *fileBuf = NULL;
  size_t fileLen = 0;
  if (pmmlPath) {
    fileBuf = read_file_buf(pmmlPath, &fileLen);
    if (!fileBuf || !pm_load_pmml_buffer(&bank, fileBuf, fileLen)) {
      fprintf(stderr, "Failed to load PMML file: %s\n", pmmlPath);
      free(fileBuf);
      return 1;
    }
    printf("Loaded PMML: %s (%zu bytes, %u songs)\n", pmmlPath, fileLen, bank.song_count);
  }

  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
    fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    free(fileBuf);
    return 1;
  }

  AppState app;
  pm_init(&app.eng, &bank, sr);
  app.ui.full_scope = false;
  app.ui.volume_pct = 80u;
  app.dev = 0;

  SDL_Window *win = SDL_CreateWindow(
      "Pocket Pyxel MML (Mac Preview - 240x240)",
      SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
      UI_W * 2, UI_H * 2, SDL_WINDOW_SHOWN);
  SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, UI_W, UI_H);

  open_audio(&app, sr);

  uint8_t fb[UI_W * UI_H];
  uint32_t argb[UI_W * UI_H];
  bool running = true;

  while (running) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      if (ev.type == SDL_QUIT) running = false;
      else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
        SDL_Keycode k = ev.key.keysym.sym;
        SDL_LockAudioDevice(app.dev);
        if (k == SDLK_ESCAPE || k == SDLK_q) running = false;
        else if (k == SDLK_SPACE) app.eng.playing = !app.eng.playing;
        else if (k == SDLK_RIGHT || k == SDLK_n) {
          pm_load_song(&app.eng, (app.eng.cur_song + 1) % (int)app.eng.bank.song_count);
          app.eng.playing = true;
        } else if (k == SDLK_LEFT || k == SDLK_p) {
          pm_load_song(&app.eng, (app.eng.cur_song - 1 + (int)app.eng.bank.song_count) % (int)app.eng.bank.song_count);
          app.eng.playing = true;
        } else if (k == SDLK_m) {
          app.ui.full_scope = !app.ui.full_scope;
        } else if (k == SDLK_l || k == SDLK_BACKSPACE) {
          app.eng.loop_enabled = !app.eng.loop_enabled;
        } else if (k >= SDLK_1 && k <= SDLK_9) {
          int ch = (int)(k - SDLK_1);
          app.eng.ch_mute[ch] = !app.eng.ch_mute[ch];
        } else if (k == SDLK_0 || k == SDLK_a) {
          for (int i = 0; i < PM_MAX_VOICES; i++) app.eng.ch_mute[i] = false;
        } else if (k == SDLK_MINUS && app.ui.volume_pct >= 10u) {
          app.ui.volume_pct -= 10u;
        } else if ((k == SDLK_EQUALS || k == SDLK_PLUS) && app.ui.volume_pct <= 90u) {
          app.ui.volume_pct += 10u;
        } else if (k == SDLK_r) {
          sr = (sr == 32000u) ? 16000u : 32000u;
          pm_set_sample_rate(&app.eng, sr);
          SDL_UnlockAudioDevice(app.dev);
          open_audio(&app, sr);
          continue;
        }
        SDL_UnlockAudioDevice(app.dev);
      }
    }

    SDL_LockAudioDevice(app.dev);
    ui_render_240x240(fb, &app.eng, &app.ui);
    SDL_UnlockAudioDevice(app.dev);

    for (int i = 0; i < UI_W * UI_H; i++) {
      argb[i] = 0xFF000000u | PYXEL_PALETTE_RGB[fb[i] & 15u];
    }
    SDL_UpdateTexture(tex, NULL, argb, UI_W * 4);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, NULL, NULL);
    SDL_RenderPresent(ren);
    SDL_Delay(16);
  }

  if (app.dev) SDL_CloseAudioDevice(app.dev);
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  free(fileBuf);
  return 0;
}
