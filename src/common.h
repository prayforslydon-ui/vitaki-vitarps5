// Horizon Launcher - shared definitions
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <vita2d.h>

#define LAUNCHER_TITLEID "HZLA00001"
#define LAUNCHER_DIR "ux0:data/HZLAUNCH"
#define LAUNCHER_MUSIC_DIR LAUNCHER_DIR "/music"
#define LAUNCHER_WALLPAPER LAUNCHER_DIR "/wallpaper.png"
#define BUNDLED_MUSIC "app0:assets/bgm.wav"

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

typedef enum { IMG_NONE = 0, IMG_PENDING, IMG_READY, IMG_FAILED } ImgState;

typedef struct {
  char titleid[16];
  char title[128];
  Category kind; /* CAT_VITA, CAT_PSP or CAT_HOMEBREW */
  bool favorite;
  uint64_t last_played; /* seconds, 0 = never from this launcher */
  vita2d_texture *icon;
  ImgState icon_state;
} App;

typedef struct {
  int accent;     /* index into the accent palette */
  bool music;     /* background music */
  int volume;     /* 0..10 */
  bool sfx;       /* interface sounds */
  bool waves;     /* animated waves */
  SortMode sort;  /* default sort */
  bool wallpaper; /* use LAUNCHER_WALLPAPER behind games without artwork */
} Settings;

/* apps.c */
void ensure_dirs(void);
int apps_scan(App *apps, int max);
void apps_load_user_data(App *apps, int count);
void apps_save_user_data(const App *apps, int count);
int apps_build_view(const App *apps, int count, Category cat, SortMode sort, int *view, int max);
const char *apps_kind_label(Category kind);

/* settings.c */
void settings_load(Settings *s);
void settings_save(const Settings *s);
unsigned int accent_color(int index, unsigned char alpha);
void accent_rgb(int index, int *r, int *g, int *b);
const char *accent_name(int index);
int accent_count(void);
const char *sort_name(SortMode s);

/* music.c */
void music_start(void);
void music_stop(void);
void music_set_enabled(bool on);
void music_set_volume(int level); /* 0..10 */
void music_duck(bool duck);       /* fade out (true) / back in (false) */
int music_track_count(void);      /* user tracks; 0 = the bundled loop plays */

/* sfx.c */
typedef enum {
  SFX_NAV = 0,
  SFX_TAB,
  SFX_CONFIRM,
  SFX_BACK,
  SFX_FAV,
  SFX_OPEN,
  SFX_LAUNCH,
  SFX_STARTUP,
  SFX_COUNT
} SfxId;
void sfx_init(void);
void sfx_shutdown(void);
void sfx_play(SfxId id);
void sfx_set_enabled(bool on);

/* loader.c: PNG decoding on a worker thread */
typedef struct {
  int app;       /* app index, or -1 for the wallpaper */
  int kind;      /* LOAD_ICON or LOAD_BG */
  uint32_t gen;  /* scan generation the request belongs to */
  int w, h;
  uint8_t *rgba; /* NULL when every path failed; free() after use */
} LoadResult;
#define LOAD_ICON 0
#define LOAD_BG 1
void loader_start(void);
void loader_stop(void);
bool loader_request_icon(int app, uint32_t gen, const char *path);
void loader_request_bg(int app, uint32_t gen, const char *const *paths, int count);
bool loader_poll(LoadResult *out);
vita2d_texture *texture_from_rgba(const uint8_t *rgba, int w, int h);
