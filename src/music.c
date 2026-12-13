// Horizon Launcher - background music (16-bit PCM .wav files from ux0:data/HZLAUNCH/music/)
#include "common.h"

#include <psp2/audioout.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TRACKS 64
#define GRAIN 1024

static char s_tracks[MAX_TRACKS][128];
static int s_track_count = 0;
static SceUID s_thread = -1;
static volatile bool s_quit = false;
static volatile bool s_enabled = true;
static volatile int s_volume = 6;
static volatile bool s_volume_dirty = true;
static volatile bool s_duck = false;
static float s_cur_gain = 0.0f; /* 0..1, ramps toward the target for fades */

static bool ends_with_wav(const char *name) {
  size_t n = strlen(name);
  if (n < 4)
    return false;
  const char *e = name + n - 4;
  return (e[0] == '.') && (e[1] == 'w' || e[1] == 'W') && (e[2] == 'a' || e[2] == 'A') &&
         (e[3] == 'v' || e[3] == 'V');
}

static void list_tracks(void) {
  s_track_count = 0;
  SceUID dir = sceIoDopen(LAUNCHER_MUSIC_DIR);
  if (dir < 0)
    return;
  SceIoDirent ent;
  memset(&ent, 0, sizeof(ent));
  while (s_track_count < MAX_TRACKS && sceIoDread(dir, &ent) > 0) {
    if (!SCE_S_ISDIR(ent.d_stat.st_mode) && ends_with_wav(ent.d_name) &&
        strlen(ent.d_name) + sizeof(LAUNCHER_MUSIC_DIR) + 2 < sizeof(s_tracks[0])) {
      snprintf(s_tracks[s_track_count], sizeof(s_tracks[0]), "%s/%s", LAUNCHER_MUSIC_DIR,
               ent.d_name);
      s_track_count++;
    }
    memset(&ent, 0, sizeof(ent));
  }
  sceIoDclose(dir);
}

int music_track_count(void) {
  return s_track_count;
}

static uint32_t le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t le16(const uint8_t *p) {
  return (uint16_t)(p[0] | (p[1] << 8));
}

typedef struct {
  FILE *f;
  int channels;
  int rate;
  uint32_t data_left;
} Wav;

/* Opens a PCM 16-bit wav and positions the file at the start of the samples. */
static bool wav_open(const char *path, Wav *w) {
  memset(w, 0, sizeof(*w));
  w->f = fopen(path, "rb");
  if (!w->f)
    return false;
  uint8_t hdr[12];
  if (fread(hdr, 1, 12, w->f) != 12 || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0)
    goto fail;
  bool have_fmt = false;
  for (;;) {
    uint8_t ch[8];
    if (fread(ch, 1, 8, w->f) != 8)
      goto fail;
    uint32_t len = le32(ch + 4);
    if (memcmp(ch, "fmt ", 4) == 0) {
      uint8_t fmt[16];
      if (len < 16 || fread(fmt, 1, 16, w->f) != 16)
        goto fail;
      if (le16(fmt) != 1 || le16(fmt + 14) != 16) /* PCM, 16 bits */
        goto fail;
      w->channels = le16(fmt + 2);
      w->rate = (int)le32(fmt + 4);
      if (len > 16)
        fseek(w->f, (long)(len - 16 + (len & 1)), SEEK_CUR);
      have_fmt = true;
    } else if (memcmp(ch, "data", 4) == 0) {
      if (!have_fmt || (w->channels != 1 && w->channels != 2))
        goto fail;
      w->data_left = len;
      return true;
    } else {
      fseek(w->f, (long)(len + (len & 1)), SEEK_CUR);
    }
  }
fail:
  fclose(w->f);
  w->f = NULL;
  return false;
}

static bool rate_supported(int rate) {
  static const int rates[] = {8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000};
  for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
    if (rates[i] == rate)
      return true;
  return false;
}

/* Called once per grain (~23 ms): eases the port volume toward the target, so the music fades
 * in at start-up, fades out when a game launches and never jumps. */
static void apply_volume(int port) {
  float target = s_duck ? 0.0f : (float)s_volume / 10.0f;
  float step = 0.035f;
  if (s_cur_gain < target)
    s_cur_gain = s_cur_gain + step > target ? target : s_cur_gain + step;
  else if (s_cur_gain > target)
    s_cur_gain = s_cur_gain - step < target ? target : s_cur_gain - step;
  /* perceptual curve */
  int v = (int)(s_cur_gain * s_cur_gain * (float)SCE_AUDIO_VOLUME_0DB);
  int vol[2] = {v, v};
  sceAudioOutSetVolume(port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);
  s_volume_dirty = false;
}

static int music_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  static int16_t in[GRAIN * 2];
  static int16_t out[GRAIN * 2];
  int port = -1;
  int port_rate = 0;
  int track = 0;

  while (!s_quit) {
    if (!s_enabled) {
      if (port >= 0) {
        sceAudioOutReleasePort(port);
        port = -1;
        port_rate = 0;
      }
      sceKernelDelayThread(100 * 1000);
      continue;
    }
    Wav w;
    const char *path = s_track_count > 0 ? s_tracks[track % s_track_count] : BUNDLED_MUSIC;
    if (!wav_open(path, &w) || !rate_supported(w.rate)) {
      if (w.f)
        fclose(w.f);
      track++;
      sceKernelDelayThread(200 * 1000);
      continue;
    }
    if (port < 0 || port_rate != w.rate) {
      if (port >= 0)
        sceAudioOutReleasePort(port);
      port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, GRAIN, w.rate, SCE_AUDIO_OUT_MODE_STEREO);
      port_rate = port >= 0 ? w.rate : 0;
      s_cur_gain = 0.0f; /* new port: fade in */
    }
    if (port < 0) {
      fclose(w.f);
      sceKernelDelayThread(500 * 1000);
      continue;
    }
    while (!s_quit && s_enabled && w.data_left > 0) {
      apply_volume(port);
      size_t want = (size_t)GRAIN * (size_t)w.channels * sizeof(int16_t);
      if (want > w.data_left)
        want = w.data_left;
      size_t got = fread(in, 1, want, w.f);
      if (got == 0)
        break;
      w.data_left -= (uint32_t)got;
      size_t frames = got / ((size_t)w.channels * sizeof(int16_t));
      for (size_t i = 0; i < GRAIN; i++) {
        int16_t l = 0, r = 0;
        if (i < frames) {
          l = in[i * (size_t)w.channels];
          r = w.channels == 2 ? in[i * 2 + 1] : l;
        }
        out[i * 2] = l;
        out[i * 2 + 1] = r;
      }
      sceAudioOutOutput(port, out);
    }
    fclose(w.f);
    track++;
  }
  if (port >= 0)
    sceAudioOutReleasePort(port);
  return 0;
}

void music_start(void) {
  list_tracks();
  s_quit = false;
  s_thread = sceKernelCreateThread("hz_music", music_thread, 0x10000100 + 30, 0x10000, 0, 0, NULL);
  if (s_thread >= 0)
    sceKernelStartThread(s_thread, 0, NULL);
}

void music_stop(void) {
  if (s_thread < 0)
    return;
  s_quit = true;
  sceKernelWaitThreadEnd(s_thread, NULL, NULL);
  sceKernelDeleteThread(s_thread);
  s_thread = -1;
}

void music_duck(bool duck) {
  s_duck = duck;
}

void music_set_enabled(bool on) {
  s_enabled = on;
}

void music_set_volume(int level) {
  if (level < 0)
    level = 0;
  if (level > 10)
    level = 10;
  s_volume = level;
  s_volume_dirty = true;
}
