// Horizon Launcher - shared definitions
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <vita2d.h>

#define LAUNCHER_TITLEID "HZLA00001"
#define LAUNCHER_DIR "ux0:data/HZLAUNCH"
#define LAUNCHER_MUSIC_DIR LAUNCHER_DIR "/music"
#define LAUNCHER_WALLPAPER LAUNCHER_DIR "/wallpaper.png"

#define SCREEN_W 960
#define SCREEN_H 544
#define MAX_APPS 512

typedef enum {
  CAT_ALL = 0,
  CAT_VITA,
  CAT_PSP,
  CAT_HOMEBREW,
  CAT_FAVORITES,
  CAT_COUNT
} Category;

typedef enum { SORT_AZ = 0, SORT_RECENT, SORT_KIND, SORT_COUNT } SortMode;

typedef struct {
  char titleid[16];
  char title[128];
  Category kind; /* CAT_VITA, CAT_PSP or CAT_HOMEBREW */
  bool favorite;
  uint64_t last_played; /* seconds (RTC tick / 1e6), 0 = never from this launcher */
  vita2d_texture *icon;
  bool icon_tried;
} App;

typedef struct {
  int accent;      /* index into the accent palette */
  bool music;      /* background music on/off */
  int volume;      /* 0..10 */
  SortMode sort;   /* default sort */
  bool wallpaper;  /* use LAUNCHER_WALLPAPER when a game has no background */
} Settings;

/* apps.c */
int apps_scan(App *apps, int max);
void apps_load_user_data(App *apps, int count);
void apps_save_user_data(const App *apps, int count);
int apps_build_view(const App *apps, int count, Category cat, SortMode sort, int *view, int max);
const char *apps_kind_label(Category kind);

/* settings.c */
void settings_load(Settings *s);
void settings_save(const Settings *s);
unsigned int accent_color(int index, unsigned char alpha);
const char *accent_name(int index);
int accent_count(void);
const char *sort_name(SortMode s);

/* music.c */
void music_start(void);
void music_stop(void);
void music_set_enabled(bool on);
void music_set_volume(int level); /* 0..10 */
int music_track_count(void);

/* util */
void ensure_dirs(void);
