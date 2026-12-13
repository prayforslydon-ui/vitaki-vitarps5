// Horizon Launcher - application scan, param.sfo parsing, favorites and history
#include "common.h"

#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define FAVORITES_FILE LAUNCHER_DIR "/favorites.txt"
#define HISTORY_FILE LAUNCHER_DIR "/history.txt"

void ensure_dirs(void) {
  sceIoMkdir("ux0:data", 0777);
  sceIoMkdir(LAUNCHER_DIR, 0777);
  sceIoMkdir(LAUNCHER_MUSIC_DIR, 0777);
}

static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd16(const uint8_t *p) {
  return (uint16_t)(p[0] | (p[1] << 8));
}

/* Reads one UTF-8 string value from a param.sfo. Returns true when found. */
static bool sfo_get_string(const char *path, const char *key, char *out, size_t out_size) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return false;
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (size < 20 || size > 64 * 1024) {
    fclose(f);
    return false;
  }
  uint8_t *buf = malloc((size_t)size);
  if (!buf) {
    fclose(f);
    return false;
  }
  bool ok = false;
  if (fread(buf, 1, (size_t)size, f) == (size_t)size && memcmp(buf, "\0PSF", 4) == 0) {
    uint32_t key_table = rd32(buf + 8);
    uint32_t data_table = rd32(buf + 12);
    uint32_t entries = rd32(buf + 16);
    for (uint32_t i = 0; i < entries; i++) {
      const uint8_t *e = buf + 20 + i * 16;
      if ((long)(e + 16 - buf) > size)
        break;
      uint16_t key_off = rd16(e);
      uint32_t data_len = rd32(e + 4);
      uint32_t data_off = rd32(e + 12);
      if (key_table + key_off >= (uint32_t)size)
        continue;
      const char *k = (const char *)buf + key_table + key_off;
      if (strncmp(k, key, (size_t)size - (key_table + key_off)) != 0)
        continue;
      if (data_table + data_off + data_len > (uint32_t)size || data_len == 0)
        break;
      size_t n = data_len < out_size - 1 ? data_len : out_size - 1;
      memcpy(out, buf + data_table + data_off, n);
      out[n] = '\0';
      /* Some titles carry a line break (two-line LiveArea names): keep it on one line. */
      for (char *c = out; *c; c++)
        if (*c == '\n' || *c == '\r')
          *c = ' ';
      ok = out[0] != '\0';
      break;
    }
  }
  free(buf);
  fclose(f);
  return ok;
}

static bool starts_with(const char *s, const char *prefix) {
  return strncmp(s, prefix, strlen(prefix)) == 0;
}

static Category classify(const char *id) {
  static const char *vita_prefixes[] = {"PCS", "VCAS", "VCJS", "VCKS", "VLAS", "VLJM", "VLJS", "VLKS"};
  static const char *psp_prefixes[] = {"UL", "UC", "NPU", "NPE", "NPJ", "NPH", "NPZ", "PSPEMU",
                                       "SLUS", "SCUS", "SLES", "SCES", "SLPS", "SLPM", "SCPS"};
  for (size_t i = 0; i < sizeof(vita_prefixes) / sizeof(vita_prefixes[0]); i++)
    if (starts_with(id, vita_prefixes[i]))
      return CAT_VITA;
  for (size_t i = 0; i < sizeof(psp_prefixes) / sizeof(psp_prefixes[0]); i++)
    if (starts_with(id, psp_prefixes[i]))
      return CAT_PSP;
  return CAT_HOMEBREW;
}

const char *apps_kind_label(Category kind) {
  switch (kind) {
    case CAT_VITA:
      return "Jeu PS Vita";
    case CAT_PSP:
      return "PSP / PS1";
    case CAT_HOMEBREW:
      return "Homebrew";
    default:
      return "";
  }
}

int apps_scan(App *apps, int max) {
  int count = 0;
  SceUID dir = sceIoDopen("ux0:app");
  if (dir < 0)
    return 0;
  SceIoDirent ent;
  memset(&ent, 0, sizeof(ent));
  while (count < max && sceIoDread(dir, &ent) > 0) {
    if (!SCE_S_ISDIR(ent.d_stat.st_mode) || ent.d_name[0] == '.')
      goto next;
    if (strlen(ent.d_name) >= sizeof(apps[0].titleid) || strcmp(ent.d_name, LAUNCHER_TITLEID) == 0)
      goto next;
    App *a = &apps[count];
    memset(a, 0, sizeof(*a));
    strcpy(a->titleid, ent.d_name);
    char path[256];
    snprintf(path, sizeof(path), "ux0:app/%s/sce_sys/param.sfo", a->titleid);
    if (!sfo_get_string(path, "TITLE", a->title, sizeof(a->title)) &&
        !sfo_get_string(path, "STITLE", a->title, sizeof(a->title)))
      snprintf(a->title, sizeof(a->title), "%s", a->titleid);
    a->kind = classify(a->titleid);
    count++;
  next:
    memset(&ent, 0, sizeof(ent));
  }
  sceIoDclose(dir);
  return count;
}

static App *find_app(App *apps, int count, const char *id) {
  for (int i = 0; i < count; i++)
    if (strcmp(apps[i].titleid, id) == 0)
      return &apps[i];
  return NULL;
}

void apps_load_user_data(App *apps, int count) {
  char line[128];
  FILE *f = fopen(FAVORITES_FILE, "r");
  if (f) {
    while (fgets(line, sizeof(line), f)) {
      line[strcspn(line, "\r\n ")] = '\0';
      App *a = find_app(apps, count, line);
      if (a)
        a->favorite = true;
    }
    fclose(f);
  }
  f = fopen(HISTORY_FILE, "r");
  if (f) {
    while (fgets(line, sizeof(line), f)) {
      char id[32];
      unsigned long long when = 0;
      if (sscanf(line, "%31s %llu", id, &when) == 2) {
        App *a = find_app(apps, count, id);
        if (a)
          a->last_played = (uint64_t)when;
      }
    }
    fclose(f);
  }
}

void apps_save_user_data(const App *apps, int count) {
  FILE *f = fopen(FAVORITES_FILE, "w");
  if (f) {
    for (int i = 0; i < count; i++)
      if (apps[i].favorite)
        fprintf(f, "%s\n", apps[i].titleid);
    fclose(f);
  }
  f = fopen(HISTORY_FILE, "w");
  if (f) {
    for (int i = 0; i < count; i++)
      if (apps[i].last_played)
        fprintf(f, "%s %llu\n", apps[i].titleid, (unsigned long long)apps[i].last_played);
    fclose(f);
  }
}

static const App *s_sort_apps;
static SortMode s_sort_mode;

static int cmp_title(const App *a, const App *b) {
  const char *x = a->title, *y = b->title;
  while (*x && *y) {
    int cx = tolower((unsigned char)*x), cy = tolower((unsigned char)*y);
    if (cx != cy)
      return cx - cy;
    x++;
    y++;
  }
  return (unsigned char)*x - (unsigned char)*y;
}

static int cmp_view(const void *pa, const void *pb) {
  const App *a = &s_sort_apps[*(const int *)pa];
  const App *b = &s_sort_apps[*(const int *)pb];
  if (s_sort_mode == SORT_RECENT && a->last_played != b->last_played)
    return a->last_played > b->last_played ? -1 : 1;
  if (s_sort_mode == SORT_KIND && a->kind != b->kind)
    return (int)a->kind - (int)b->kind;
  return cmp_title(a, b);
}

int apps_build_view(const App *apps, int count, Category cat, SortMode sort, int *view, int max) {
  int n = 0;
  for (int i = 0; i < count && n < max; i++) {
    const App *a = &apps[i];
    bool keep = cat == CAT_ALL || (cat == CAT_FAVORITES ? a->favorite : a->kind == cat);
    if (keep)
      view[n++] = i;
  }
  s_sort_apps = apps;
  s_sort_mode = sort;
  qsort(view, (size_t)n, sizeof(int), cmp_view);
  return n;
}
