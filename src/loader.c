// Horizon Launcher - asynchronous PNG loading.
// File reading and PNG decoding (the slow parts) run on a worker thread; the main thread only
// copies the decoded pixels into a texture, so scrolling never stalls on the memory card.
#include "common.h"

#include <png.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ICON_QUEUE 64
#define RESULT_QUEUE 32
#define MAX_PATH_LEN 192
#define MAX_PIXELS (1280 * 1088)

typedef struct {
  int app;
  uint32_t gen;
  char path[MAX_PATH_LEN];
} IconJob;

typedef struct {
  bool pending;
  int app;
  uint32_t gen;
  int count;
  char paths[4][MAX_PATH_LEN];
} BgJob;

static IconJob s_icons[ICON_QUEUE];
static int s_icon_head, s_icon_count;
static BgJob s_bg;
static LoadResult s_results[RESULT_QUEUE];
static int s_res_head, s_res_count;

static SceUID s_mutex = -1, s_sema = -1, s_thread = -1;
static volatile bool s_quit;

static void lock(void) {
  sceKernelLockMutex(s_mutex, 1, NULL);
}

static void unlock(void) {
  sceKernelUnlockMutex(s_mutex, 1);
}

static uint8_t *decode_png(const char *path, int *w, int *h) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (size <= 8 || size > 8 * 1024 * 1024) {
    fclose(f);
    return NULL;
  }
  uint8_t *file = malloc((size_t)size);
  if (!file) {
    fclose(f);
    return NULL;
  }
  size_t got = fread(file, 1, (size_t)size, f);
  fclose(f);
  if (got != (size_t)size) {
    free(file);
    return NULL;
  }

  png_image img;
  memset(&img, 0, sizeof(img));
  img.version = PNG_IMAGE_VERSION;
  uint8_t *out = NULL;
  if (png_image_begin_read_from_memory(&img, file, (size_t)size)) {
    img.format = PNG_FORMAT_RGBA;
    if ((uint64_t)img.width * img.height <= MAX_PIXELS) {
      out = malloc(PNG_IMAGE_SIZE(img));
      if (out && !png_image_finish_read(&img, NULL, out, 0, NULL)) {
        free(out);
        out = NULL;
      }
    }
    png_image_free(&img);
  }
  free(file);
  if (out) {
    *w = (int)img.width;
    *h = (int)img.height;
  }
  return out;
}

static void push_result(const LoadResult *r) {
  lock();
  if (s_res_count < RESULT_QUEUE) {
    s_results[(s_res_head + s_res_count) % RESULT_QUEUE] = *r;
    s_res_count++;
    unlock();
  } else {
    unlock();
    free(r->rgba);
  }
}

static int loader_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  while (!s_quit) {
    sceKernelWaitSema(s_sema, 1, NULL);
    if (s_quit)
      break;
    BgJob bg;
    IconJob icon;
    bool have_bg = false, have_icon = false;
    lock();
    if (s_bg.pending) { /* backgrounds first: they are what the user is looking at */
      bg = s_bg;
      s_bg.pending = false;
      have_bg = true;
    } else if (s_icon_count > 0) {
      icon = s_icons[s_icon_head];
      s_icon_head = (s_icon_head + 1) % ICON_QUEUE;
      s_icon_count--;
      have_icon = true;
    }
    unlock();

    LoadResult r;
    memset(&r, 0, sizeof(r));
    if (have_bg) {
      r.app = bg.app;
      r.kind = LOAD_BG;
      r.gen = bg.gen;
      for (int i = 0; i < bg.count && !r.rgba; i++)
        r.rgba = decode_png(bg.paths[i], &r.w, &r.h);
      push_result(&r);
    } else if (have_icon) {
      r.app = icon.app;
      r.kind = LOAD_ICON;
      r.gen = icon.gen;
      r.rgba = decode_png(icon.path, &r.w, &r.h);
      push_result(&r);
    }
  }
  return 0;
}

void loader_start(void) {
  s_quit = false;
  s_mutex = sceKernelCreateMutex("hz_loader_mtx", 0, 0, NULL);
  s_sema = sceKernelCreateSema("hz_loader_sema", 0, 0, 4096, NULL);
  s_thread = sceKernelCreateThread("hz_loader", loader_thread, 0x10000100 + 20, 0x10000, 0, 0, NULL);
  if (s_thread >= 0)
    sceKernelStartThread(s_thread, 0, NULL);
}

void loader_stop(void) {
  if (s_thread < 0)
    return;
  s_quit = true;
  sceKernelSignalSema(s_sema, 1);
  sceKernelWaitThreadEnd(s_thread, NULL, NULL);
  sceKernelDeleteThread(s_thread);
  s_thread = -1;
  LoadResult r;
  while (loader_poll(&r))
    free(r.rgba);
  sceKernelDeleteSema(s_sema);
  sceKernelDeleteMutex(s_mutex);
}

bool loader_request_icon(int app, uint32_t gen, const char *path) {
  bool ok = false;
  lock();
  if (s_icon_count < ICON_QUEUE) {
    IconJob *j = &s_icons[(s_icon_head + s_icon_count) % ICON_QUEUE];
    j->app = app;
    j->gen = gen;
    snprintf(j->path, sizeof(j->path), "%s", path);
    s_icon_count++;
    ok = true;
  }
  unlock();
  if (ok)
    sceKernelSignalSema(s_sema, 1);
  return ok;
}

void loader_request_bg(int app, uint32_t gen, const char *const *paths, int count) {
  lock();
  bool was_pending = s_bg.pending;
  s_bg.pending = true; /* the newest request replaces an older one still waiting */
  s_bg.app = app;
  s_bg.gen = gen;
  s_bg.count = count > 4 ? 4 : count;
  for (int i = 0; i < s_bg.count; i++)
    snprintf(s_bg.paths[i], MAX_PATH_LEN, "%s", paths[i]);
  unlock();
  if (!was_pending)
    sceKernelSignalSema(s_sema, 1);
}

bool loader_poll(LoadResult *out) {
  bool ok = false;
  lock();
  if (s_res_count > 0) {
    *out = s_results[s_res_head];
    s_res_head = (s_res_head + 1) % RESULT_QUEUE;
    s_res_count--;
    ok = true;
  }
  unlock();
  return ok;
}

vita2d_texture *texture_from_rgba(const uint8_t *rgba, int w, int h) {
  vita2d_texture *t = vita2d_create_empty_texture((unsigned int)w, (unsigned int)h);
  if (!t)
    return NULL;
  uint8_t *dst = vita2d_texture_get_datap(t);
  unsigned int stride = vita2d_texture_get_stride(t);
  for (int y = 0; y < h; y++)
    memcpy(dst + (size_t)y * stride, rgba + (size_t)y * (size_t)w * 4, (size_t)w * 4);
  vita2d_texture_set_filters(t, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
  return t;
}
