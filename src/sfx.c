// Horizon Launcher - interface sound effects, mixed on their own low-latency audio port.
#include "common.h"

#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SFX_RATE 48000
#define SFX_GRAIN 256
#define VOICES 8

static const char *NAMES[SFX_COUNT] = {"nav", "tab", "confirm", "back", "fav", "open", "launch", "startup"};
static int16_t *s_data[SFX_COUNT];
static int s_len[SFX_COUNT];

typedef struct {
  int id;
  int pos;
} Voice;
static Voice s_voices[VOICES];
static SceUID s_mutex = -1, s_thread = -1;
static volatile bool s_quit, s_enabled = true;

static uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Loads a mono 16-bit wav fully into memory. */
static int16_t *load_wav(const char *path, int *samples) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  uint8_t hdr[12];
  int16_t *out = NULL;
  if (fread(hdr, 1, 12, f) != 12 || memcmp(hdr, "RIFF", 4) || memcmp(hdr + 8, "WAVE", 4))
    goto done;
  for (;;) {
    uint8_t ch[8];
    if (fread(ch, 1, 8, f) != 8)
      goto done;
    uint32_t len = le32(ch + 4);
    if (memcmp(ch, "data", 4) == 0) {
      if (len > 4 * 1024 * 1024)
        goto done;
      out = malloc(len);
      if (out && fread(out, 1, len, f) != len) {
        free(out);
        out = NULL;
      }
      *samples = (int)(len / 2);
      goto done;
    }
    fseek(f, (long)(len + (len & 1)), SEEK_CUR);
  }
done:
  fclose(f);
  return out;
}

static int sfx_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  static int16_t out[SFX_GRAIN * 2];
  int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, SFX_GRAIN, SFX_RATE, SCE_AUDIO_OUT_MODE_STEREO);
  if (port < 0)
    return 0;
  int vol[2] = {SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB};
  sceAudioOutSetVolume(port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);
  while (!s_quit) {
    int32_t mix[SFX_GRAIN];
    memset(mix, 0, sizeof(mix));
    bool any = false;
    sceKernelLockMutex(s_mutex, 1, NULL);
    for (int v = 0; v < VOICES; v++) {
      Voice *vc = &s_voices[v];
      if (vc->id < 0)
        continue;
      any = true;
      const int16_t *src = s_data[vc->id];
      int len = s_len[vc->id];
      for (int i = 0; i < SFX_GRAIN && vc->pos < len; i++)
        mix[i] += src[vc->pos++];
      if (vc->pos >= len)
        vc->id = -1;
    }
    sceKernelUnlockMutex(s_mutex, 1);
    if (!any) {
      /* Nothing playing: idle without holding the hardware busy. */
      sceKernelDelayThread(4000);
      continue;
    }
    for (int i = 0; i < SFX_GRAIN; i++) {
      int32_t s = mix[i];
      if (s > 32767)
        s = 32767;
      if (s < -32768)
        s = -32768;
      out[i * 2] = out[i * 2 + 1] = (int16_t)s;
    }
    sceAudioOutOutput(port, out);
  }
  sceAudioOutReleasePort(port);
  return 0;
}

void sfx_init(void) {
  for (int i = 0; i < SFX_COUNT; i++) {
    char path[96];
    snprintf(path, sizeof(path), "app0:assets/sfx_%s.wav", NAMES[i]);
    s_data[i] = load_wav(path, &s_len[i]);
    if (!s_data[i])
      s_len[i] = 0;
  }
  for (int v = 0; v < VOICES; v++)
    s_voices[v].id = -1;
  s_quit = false;
  s_mutex = sceKernelCreateMutex("hz_sfx_mtx", 0, 0, NULL);
  s_thread = sceKernelCreateThread("hz_sfx", sfx_thread, 0x10000100 - 10, 0x4000, 0, 0, NULL);
  if (s_thread >= 0)
    sceKernelStartThread(s_thread, 0, NULL);
}

void sfx_shutdown(void) {
  if (s_thread < 0)
    return;
  s_quit = true;
  sceKernelWaitThreadEnd(s_thread, NULL, NULL);
  sceKernelDeleteThread(s_thread);
  s_thread = -1;
}

void sfx_set_enabled(bool on) {
  s_enabled = on;
}

void sfx_play(SfxId id) {
  if (!s_enabled || id < 0 || id >= SFX_COUNT || !s_data[id] || s_thread < 0)
    return;
  sceKernelLockMutex(s_mutex, 1, NULL);
  int slot = -1;
  for (int v = 0; v < VOICES; v++) {
    if (s_voices[v].id == (int)id && id == SFX_NAV) { /* restart a repeating tick, don't stack it */
      slot = v;
      break;
    }
    if (s_voices[v].id < 0 && slot < 0)
      slot = v;
  }
  if (slot < 0)
    slot = 0;
  s_voices[slot].id = (int)id;
  s_voices[slot].pos = 0;
  sceKernelUnlockMutex(s_mutex, 1);
}
