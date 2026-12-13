// Horizon Launcher - settings file and theme palette
#include "common.h"

#include <stdio.h>
#include <string.h>

#define SETTINGS_FILE LAUNCHER_DIR "/settings.txt"

typedef struct {
  const char *name;
  unsigned char r, g, b;
} Accent;

static const Accent ACCENTS[] = {
    {"Bleu horizon", 0, 120, 215},
    {"Violet", 128, 72, 220},
    {"Rouge", 214, 48, 64},
    {"Vert", 30, 170, 110},
    {"Orange", 235, 128, 30},
    {"Rose", 225, 80, 160},
};

int accent_count(void) {
  return (int)(sizeof(ACCENTS) / sizeof(ACCENTS[0]));
}

unsigned int accent_color(int index, unsigned char alpha) {
  if (index < 0 || index >= accent_count())
    index = 0;
  return RGBA8(ACCENTS[index].r, ACCENTS[index].g, ACCENTS[index].b, alpha);
}

void accent_rgb(int index, int *r, int *g, int *b) {
  if (index < 0 || index >= accent_count())
    index = 0;
  *r = ACCENTS[index].r;
  *g = ACCENTS[index].g;
  *b = ACCENTS[index].b;
}

const char *accent_name(int index) {
  if (index < 0 || index >= accent_count())
    index = 0;
  return ACCENTS[index].name;
}

const char *sort_name(SortMode s) {
  switch (s) {
    case SORT_RECENT:
      return "Récents";
    case SORT_KIND:
      return "Type";
    case SORT_AZ:
    default:
      return "A-Z";
  }
}

void settings_load(Settings *s) {
  s->accent = 0;
  s->music = true;
  s->volume = 6;
  s->sort = SORT_RECENT;
  s->wallpaper = true;
  s->sfx = true;
  s->waves = true;

  FILE *f = fopen(SETTINGS_FILE, "r");
  if (!f)
    return;
  char key[32];
  int value;
  while (fscanf(f, "%31[^=]=%d\n", key, &value) == 2) {
    if (strcmp(key, "accent") == 0 && value >= 0 && value < accent_count())
      s->accent = value;
    else if (strcmp(key, "music") == 0)
      s->music = value != 0;
    else if (strcmp(key, "volume") == 0 && value >= 0 && value <= 10)
      s->volume = value;
    else if (strcmp(key, "sort") == 0 && value >= 0 && value < SORT_COUNT)
      s->sort = (SortMode)value;
    else if (strcmp(key, "wallpaper") == 0)
      s->wallpaper = value != 0;
    else if (strcmp(key, "sfx") == 0)
      s->sfx = value != 0;
    else if (strcmp(key, "waves") == 0)
      s->waves = value != 0;
  }
  fclose(f);
}

void settings_save(const Settings *s) {
  FILE *f = fopen(SETTINGS_FILE, "w");
  if (!f)
    return;
  fprintf(f, "accent=%d\nmusic=%d\nvolume=%d\nsort=%d\nwallpaper=%d\nsfx=%d\nwaves=%d\n", s->accent,
          s->music ? 1 : 0, s->volume, (int)s->sort, s->wallpaper ? 1 : 0, s->sfx ? 1 : 0, s->waves ? 1 : 0);
  fclose(f);
}
