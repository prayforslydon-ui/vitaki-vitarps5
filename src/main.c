// Horizon Launcher - a PS Vita home launcher in the style of a modern console home screen.
// Original artwork, music and code; no console-maker assets are used.
#include "common.h"
#include "gfx.h"

#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/system_param.h>
#include <psp2/touch.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ layout */
#define LEFT 36.0f
#define ROW_Y 96.0f
#define TILE 96.0f
#define TILE_SEL 150.0f
#define GAP 18.0f
#define STEP (TILE + GAP)
#define ICON_WINDOW 9      /* icons requested around the selection */
#define ICON_KEEP_RANGE 36 /* icons further away are released */
#define BG_DELAY_US (140 * 1000)
#define LAUNCH_SECONDS 0.85f
#define INTRO_MIN_SECONDS 2.2f
#define SETTINGS_ITEMS 8

typedef enum { ST_INTRO, ST_HOME, ST_LAUNCH } Screen;

/* ------------------------------------------------------------------ state */
static App g_apps[MAX_APPS];
static int g_count;
static uint32_t g_gen = 1;
static int g_view[MAX_APPS];
static int g_view_count;
static Category g_cat = CAT_ALL;
static int g_sel;
static float g_focus;       /* animated selection position (fractional index) */
static float g_row_anim;    /* 1 right after a category change, eases to 0 */
static float g_row_dir = 1; /* slide direction of the category change */
static float g_info_anim;   /* 0..1 fade/slide of the info text after a selection change */
static float g_pop;         /* bounce of the selected tile */
static float g_fav_pop;     /* favourite marker pop */
static float g_play_press;  /* play button press feedback */
static Settings g_set;
static Screen g_screen = ST_INTRO;
static float g_time;        /* seconds since start, drives the waves */
static float g_intro_t;
static float g_home_alpha;  /* fade of the home UI after the intro */
static float g_launch_t;
static int g_launch_view;   /* view index being launched */

static vita2d_texture *g_bg, *g_bg_old, *g_wallpaper;
static int g_bg_app = -2;     /* app whose background is shown (or -1: none) */
static int g_bg_requested = -2;
static float g_bg_fade = 1.0f; /* 0 -> 1 crossfade from g_bg_old to g_bg */
static uint64_t g_sel_changed_us;

static bool g_settings_open;
static float g_settings_anim;
static int g_settings_item;
static float g_item_y;

static char g_toast[160];
static float g_toast_t = 10.0f; /* seconds since the toast appeared */

static float g_tab_x, g_tab_w; /* animated underline */

static unsigned int g_btn_confirm = SCE_CTRL_CROSS;
static unsigned int g_btn_cancel = SCE_CTRL_CIRCLE;
static const char *g_confirm_label = "X";
static const char *g_cancel_label = "O";

static volatile bool g_scan_done;
static SceUID g_scan_thread = -1;

typedef struct {
  float x, y, w, h;
  int id;
} Hit;
static Hit g_tab_hits[CAT_COUNT];
static Hit g_tile_hits[24];
static int g_tile_hit_count;
static Hit g_play_hit, g_fav_hit, g_settings_hit, g_panel_hit;
static Hit g_item_hits[SETTINGS_ITEMS];

static vita2d_texture *g_free_queue[256];
static int g_free_count;

static const char *CAT_NAMES[CAT_COUNT] = {"Tout", "PS Vita", "PSP", "Homebrews", "Favoris"};

/* ------------------------------------------------------------------ helpers */
static uint64_t now_us(void) {
  return sceKernelGetProcessTimeWide();
}

static void defer_free(vita2d_texture *t) {
  if (!t)
    return;
  if (g_free_count < (int)(sizeof(g_free_queue) / sizeof(g_free_queue[0]))) {
    g_free_queue[g_free_count++] = t;
  } else {
    vita2d_wait_rendering_done();
    vita2d_free_texture(t);
  }
}

static void flush_free_queue(void) {
  for (int i = 0; i < g_free_count; i++)
    vita2d_free_texture(g_free_queue[i]);
  g_free_count = 0;
}

static void toast(const char *msg) {
  snprintf(g_toast, sizeof(g_toast), "%s", msg);
  g_toast_t = 0.0f;
}

static bool hit(const Hit *h, float x, float y) {
  return x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h;
}

static float clampf(float v, float lo, float hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

static App *selected_app(void) {
  return g_view_count ? &g_apps[g_view[g_sel]] : NULL;
}

/* ------------------------------------------------------------------ data */
static void rebuild_view(bool keep_selection) {
  char keep[16] = {0};
  App *cur = selected_app();
  if (cur && keep_selection)
    strcpy(keep, cur->titleid);
  g_view_count = apps_build_view(g_apps, g_count, g_cat, g_set.sort, g_view, MAX_APPS);
  g_sel = 0;
  if (keep[0])
    for (int i = 0; i < g_view_count; i++)
      if (strcmp(g_apps[g_view[i]].titleid, keep) == 0)
        g_sel = i;
  g_focus = (float)g_sel;
  g_sel_changed_us = now_us();
  g_info_anim = 0.0f;
}

static void set_selection(int sel, bool sound) {
  if (g_view_count == 0)
    return;
  sel = sel < 0 ? 0 : sel >= g_view_count ? g_view_count - 1 : sel;
  if (sel == g_sel)
    return;
  g_sel = sel;
  g_sel_changed_us = now_us();
  g_info_anim = 0.0f;
  g_pop = 1.0f;
  if (sound)
    sfx_play(SFX_NAV);
}

static void set_category(int cat) {
  cat = (cat + CAT_COUNT) % CAT_COUNT;
  if (cat == (int)g_cat)
    return;
  g_row_dir = cat > (int)g_cat ? 1.0f : -1.0f;
  g_cat = (Category)cat;
  rebuild_view(false);
  g_row_anim = 1.0f;
  sfx_play(SFX_TAB);
}

static void free_all_icons(void) {
  for (int i = 0; i < g_count; i++) {
    defer_free(g_apps[i].icon);
    g_apps[i].icon = NULL;
    g_apps[i].icon_state = IMG_NONE;
  }
}

static int scan_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  g_count = apps_scan(g_apps, MAX_APPS);
  apps_load_user_data(g_apps, g_count);
  g_scan_done = true;
  return 0;
}

static void rescan_now(void) {
  free_all_icons();
  g_gen++;
  g_count = apps_scan(g_apps, MAX_APPS);
  apps_load_user_data(g_apps, g_count);
  rebuild_view(true);
  g_bg_requested = -2;
}

/* ------------------------------------------------------------------ async images */
static void request_icons(void) {
  if (g_view_count == 0)
    return;
  for (int i = 0; i < g_view_count; i++) {
    if (abs(i - g_sel) > ICON_KEEP_RANGE) {
      App *a = &g_apps[g_view[i]];
      if (a->icon) {
        defer_free(a->icon);
        a->icon = NULL;
      }
      if (a->icon_state == IMG_READY || a->icon_state == IMG_FAILED)
        a->icon_state = IMG_NONE;
    }
  }
  for (int d = 0; d <= ICON_WINDOW; d++) {
    int cand[2] = {g_sel + d, g_sel - d};
    for (int k = 0; k < (d ? 2 : 1); k++) {
      int i = cand[k];
      if (i < 0 || i >= g_view_count)
        continue;
      int idx = g_view[i];
      App *a = &g_apps[idx];
      if (a->icon_state != IMG_NONE)
        continue;
      char path[160];
      snprintf(path, sizeof(path), "ux0:app/%s/sce_sys/icon0.png", a->titleid);
      if (loader_request_icon(idx, g_gen, path))
        a->icon_state = IMG_PENDING;
    }
  }
}

static void request_background(uint64_t t) {
  int idx = g_view_count ? g_view[g_sel] : -1;
  if (idx == g_bg_requested || t - g_sel_changed_us < BG_DELAY_US)
    return;
  g_bg_requested = idx;
  if (idx < 0) {
    /* empty category: fade back to the plain backdrop */
    defer_free(g_bg_old);
    g_bg_old = g_bg;
    g_bg = NULL;
    g_bg_fade = 0.0f;
    g_bg_app = -1;
    return;
  }
  const App *a = &g_apps[idx];
  char p0[160], p1[160], p2[160], p3[160];
  snprintf(p0, sizeof(p0), "ux0:app/%s/sce_sys/pic0.png", a->titleid);
  snprintf(p1, sizeof(p1), "ux0:app/%s/sce_sys/livearea/contents/bg0.png", a->titleid);
  snprintf(p2, sizeof(p2), "ux0:app/%s/sce_sys/livearea/contents/bg.png", a->titleid);
  /* no artwork at all: the game's own icon, blown up and blurred by filtering, covers the screen */
  snprintf(p3, sizeof(p3), "ux0:app/%s/sce_sys/icon0.png", a->titleid);
  const char *paths[4] = {p0, p1, p2, p3};
  loader_request_bg(idx, g_gen, paths, 4);
}

static void consume_loads(void) {
  LoadResult r;
  int budget = 3; /* textures created per frame */
  while (budget-- > 0 && loader_poll(&r)) {
    if (r.gen != g_gen) {
      free(r.rgba);
      continue;
    }
    if (r.kind == LOAD_ICON) {
      App *a = (r.app >= 0 && r.app < g_count) ? &g_apps[r.app] : NULL;
      if (a && a->icon_state == IMG_PENDING) {
        a->icon = r.rgba ? texture_from_rgba(r.rgba, r.w, r.h) : NULL;
        a->icon_state = a->icon ? IMG_READY : IMG_FAILED;
      }
    } else if (r.kind == LOAD_BG && r.app == g_bg_requested) {
      vita2d_texture *next = r.rgba ? texture_from_rgba(r.rgba, r.w, r.h) : NULL;
      defer_free(g_bg_old);
      g_bg_old = g_bg;
      g_bg = next;
      g_bg_fade = 0.0f;
      g_bg_app = r.app;
    }
    free(r.rgba);
  }
}

/* ------------------------------------------------------------------ actions */
static void save_all(void) {
  apps_save_user_data(g_apps, g_count);
  settings_save(&g_set);
}

static void start_launch(void) {
  App *a = selected_app();
  if (!a || g_screen != ST_HOME)
    return;
  g_screen = ST_LAUNCH;
  g_launch_t = 0.0f;
  g_launch_view = g_sel;
  g_play_press = 1.0f;
  sfx_play(SFX_LAUNCH);
  music_duck(true);
}

static void finish_launch(void) {
  App *a = &g_apps[g_view[g_launch_view]];
  SceRtcTick tick;
  sceRtcGetCurrentTick(&tick);
  a->last_played = tick.tick / 1000000ULL;
  save_all();
  char uri[64];
  snprintf(uri, sizeof(uri), "psgm:play?titleid=%s", a->titleid);
  int r = sceAppMgrLaunchAppByUri(0xFFFFF, uri);
  if (r >= 0) {
    music_stop();
    sfx_shutdown();
    loader_stop();
    sceKernelExitProcess(0);
    return;
  }
  char msg[96];
  snprintf(msg, sizeof(msg), "Impossible de lancer %s (0x%08X)", a->titleid, (unsigned int)r);
  toast(msg);
  sfx_play(SFX_BACK);
  music_duck(false);
  g_screen = ST_HOME;
}

static void toggle_favorite(App *a) {
  a->favorite = !a->favorite;
  g_fav_pop = 1.0f;
  sfx_play(SFX_FAV);
  toast(a->favorite ? "Ajouté aux favoris" : "Retiré des favoris");
  apps_save_user_data(g_apps, g_count);
  if (g_cat == CAT_FAVORITES)
    rebuild_view(true);
}

static void cycle_sort(void) {
  g_set.sort = (SortMode)((g_set.sort + 1) % SORT_COUNT);
  rebuild_view(true);
  g_row_anim = 0.6f;
  sfx_play(SFX_TAB);
  char msg[64];
  snprintf(msg, sizeof(msg), "Tri : %s", sort_name(g_set.sort));
  toast(msg);
}

static void open_settings(void) {
  g_settings_open = true;
  g_settings_item = 0;
  sfx_play(SFX_OPEN);
}

static void close_settings(void) {
  g_settings_open = false;
  settings_save(&g_set);
  sfx_play(SFX_BACK);
}

static void settings_change(int item, int dir) {
  switch (item) {
    case 0:
      g_set.accent = (g_set.accent + dir + accent_count()) % accent_count();
      break;
    case 1:
      g_set.music = !g_set.music;
      music_set_enabled(g_set.music);
      break;
    case 2:
      g_set.volume = (int)clampf((float)(g_set.volume + dir), 0, 10);
      music_set_volume(g_set.volume);
      break;
    case 3:
      g_set.sfx = !g_set.sfx;
      sfx_set_enabled(g_set.sfx);
      break;
    case 4:
      g_set.waves = !g_set.waves;
      break;
    case 5:
      g_set.sort = (SortMode)((g_set.sort + dir + SORT_COUNT) % SORT_COUNT);
      rebuild_view(true);
      break;
    case 6:
      g_set.wallpaper = !g_set.wallpaper;
      break;
    case 7:
      if (dir > 0) {
        rescan_now();
        char msg[64];
        snprintf(msg, sizeof(msg), "%d applications trouvées", g_count);
        toast(msg);
      }
      break;
  }
  sfx_play(item == 7 ? SFX_CONFIRM : SFX_NAV);
}

/* ------------------------------------------------------------------ drawing: background */
static void draw_backdrop(void) {
  int r, g, b;
  accent_rgb(g_set.accent, &r, &g, &b);
  if (g_set.wallpaper && g_wallpaper) {
    gfx_texture_cover(g_wallpaper, 1.0f, 0, 0, RGBA8(255, 255, 255, 255));
    return;
  }
  gfx_vgrad(0, 0, SCREEN_W, SCREEN_H, RGBA8(6, 8, 18, 255),
            RGBA8(10 + r * 30 / 100, 12 + g * 30 / 100, 26 + b * 35 / 100, 255));
  /* soft light bloom top-right */
  gfx_hgrad(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 0), RGBA8(r, g, b, 40));
}

static void draw_art(vita2d_texture *t, unsigned char alpha) {
  if (!t || alpha == 0)
    return;
  /* slow drift and zoom: the picture is never perfectly still, like a console home screen */
  float zoom = 1.06f + 0.03f * sinf(g_time * 0.11f);
  float dx = 14.0f * sinf(g_time * 0.07f);
  float dy = 6.0f * sinf(g_time * 0.05f + 1.0f);
  bool small = vita2d_texture_get_width(t) <= 256; /* icon used as artwork: darker, it is blurry */
  unsigned char a = small ? (unsigned char)(alpha * 0.55f) : alpha;
  gfx_texture_cover(t, zoom, dx, dy, RGBA8(255, 255, 255, a));
}

static void draw_background(float dt) {
  draw_backdrop();
  g_bg_fade = clampf(g_bg_fade + dt / 0.45f, 0, 1);
  float e = ease_in_out_cubic(g_bg_fade);
  if (g_bg) {
    draw_art(g_bg_old, 255);
    draw_art(g_bg, (unsigned char)(255 * e));
  } else {
    draw_art(g_bg_old, (unsigned char)(255 * (1 - e)));
  }
  if (g_bg_fade >= 1.0f && g_bg_old) {
    defer_free(g_bg_old);
    g_bg_old = NULL;
  }
  /* readability: top and bottom shades + left vignette */
  gfx_vgrad(0, 0, SCREEN_W, 90, RGBA8(0, 0, 0, 170), RGBA8(0, 0, 0, 0));
  gfx_vgrad(0, 200, SCREEN_W, SCREEN_H - 200, RGBA8(0, 0, 0, 30), RGBA8(0, 0, 0, 225));
  gfx_hgrad(0, 0, 520, SCREEN_H, RGBA8(0, 0, 0, 110), RGBA8(0, 0, 0, 0));
  if (g_set.waves) {
    int r, g, b;
    accent_rgb(g_set.accent, &r, &g, &b);
    float wa = g_screen == ST_INTRO ? clampf(g_intro_t / 1.2f, 0, 1) : 1.0f;
    gfx_waves(g_time, r, g, b, wa);
  }
}

/* ------------------------------------------------------------------ drawing: home */
static void draw_top_bar(float dt) {
  float x = LEFT;
  for (int c = 0; c < CAT_COUNT; c++) {
    int w = gfx_text_w(1.0f, CAT_NAMES[c]);
    bool on = c == (int)g_cat;
    gfx_text(x, 38, on ? col(255, 255, 255, 255) : col(215, 218, 230, 140), 1.0f, CAT_NAMES[c]);
    if (on) {
      if (g_tab_w <= 0) {
        g_tab_x = x;
        g_tab_w = (float)w;
      }
      g_tab_x = approach(g_tab_x, x, 16, dt);
      g_tab_w = approach(g_tab_w, (float)w, 16, dt);
    }
    g_tab_hits[c] = (Hit){x - 10, 0, (float)w + 20, 58, c};
    x += w + 30;
  }
  int r, g, b;
  accent_rgb(g_set.accent, &r, &g, &b);
  gfx_rrect(g_tab_x, 47, g_tab_w, 4, 2, col(255, 255, 255, 255));

  SceDateTime dt_now;
  sceRtcGetCurrentClockLocalTime(&dt_now);
  char clock_txt[16];
  snprintf(clock_txt, sizeof(clock_txt), "%02d:%02d", dt_now.hour, dt_now.minute);
  float cx = SCREEN_W - 30 - gfx_text_w(1.0f, clock_txt);
  gfx_text(cx, 38, col(255, 255, 255, 255), 1.0f, clock_txt);

  int pct = scePowerGetBatteryLifePercent();
  if (pct >= 0 && pct <= 100) {
    float bx = cx - 58, by = 24;
    gfx_rrect(bx, by, 32, 15, 3, col(255, 255, 255, 200));
    gfx_rrect(bx + 2, by + 2, 28, 11, 2, col(20, 20, 26, 255));
    gfx_rrect(bx + 32, by + 4, 3, 7, 1, col(255, 255, 255, 200));
    unsigned int fill = pct <= 15 ? col(235, 70, 70, 255)
                        : scePowerIsBatteryCharging() ? col(90, 215, 130, 255)
                                                      : col(255, 255, 255, 235);
    gfx_rrect(bx + 3, by + 3, 26.0f * (float)pct / 100.0f, 9, 1.5f, fill);
    cx = bx;
  }
  const char *st = "Réglages";
  int sw = gfx_text_w(0.8f, st);
  float sx = cx - 26 - sw;
  gfx_rrect(sx - 12, 17, (float)sw + 24, 30, 15, col(255, 255, 255, 38));
  gfx_text(sx, 37, col(240, 240, 245, 230), 0.8f, st);
  g_settings_hit = (Hit){sx - 12, 8, (float)sw + 24, 46, 0};
}

static void draw_tile(const App *a, float x, float y, float s, float focus, unsigned char alpha) {
  float af = alpha / 255.0f;
  /* drop shadow */
  gfx_rrect(x + 3, y + 6, s, s, 10, col(0, 0, 0, (int)(90 * af)));
  if (focus > 0.01f) {
    int r, g, b;
    accent_rgb(g_set.accent, &r, &g, &b);
    float glow = 0.55f + 0.45f * sinf(g_time * 3.0f);
    float pad = 9.0f * focus;
    gfx_rrect(x - pad, y - pad, s + 2 * pad, s + 2 * pad, 14, col(r, g, b, (int)(90 * focus * glow * af)));
    gfx_rrect(x - 4 * focus, y - 4 * focus, s + 8 * focus, s + 8 * focus, 10, col(255, 255, 255, (int)(255 * focus * af)));
  }
  if (a->icon) {
    gfx_texture_rect(a->icon, x, y, s, s, RGBA8(255, 255, 255, (int)(alpha * g_ui_alpha)));
  } else {
    gfx_rrect_grad(x, y, s, s, 8, col(52, 58, 80, (int)(235 * af)), col(26, 30, 44, (int)(235 * af)));
    char letter[2] = {a->title[0] ? a->title[0] : '?', 0};
    float sc = s / 58.0f;
    gfx_text_center(x + s / 2, y + s * 0.67f, col(255, 255, 255, (int)(200 * af)), sc, letter);
  }
  /* sheen sweeping across the focused tile */
  if (focus > 0.5f && a->icon) {
    float p = fmodf(g_time * 0.35f, 1.6f);
    if (p < 1.0f) {
      float sxp = x + p * (s + 60) - 60;
      float w = 46;
      float l = fmaxf(sxp, x), rr = fminf(sxp + w, x + s);
      if (rr > l)
        gfx_hgrad(l, y, rr - l, s, col(255, 255, 255, 0), col(255, 255, 255, (int)(55 * af)));
    }
  }
  if (a->favorite) {
    bool sel = a == selected_app();
    float pop = sel ? 1.0f + 0.6f * g_fav_pop : 1.0f;
    vita2d_draw_fill_circle(x + s - 12, y + 12, 8.5f * pop, col(255, 255, 255, (int)(255 * af)));
    vita2d_draw_fill_circle(x + s - 12, y + 12, 6.5f * pop, col(255, 196, 40, (int)(255 * af)));
  }
}

static void draw_row(void) {
  g_tile_hit_count = 0;
  if (g_view_count == 0)
    return;
  float slide = g_row_anim * 90.0f * g_row_dir;
  unsigned char alpha = (unsigned char)(255 * (1 - g_row_anim));
  float extra = TILE_SEL - TILE;
  int first = (int)floorf(g_focus) - 4;
  if (first < 0)
    first = 0;
  for (int i = first; i < g_view_count; i++) {
    float d = (float)i - g_focus;
    float grow = 1.0f - fabsf(d);
    if (grow < 0)
      grow = 0;
    float s = TILE + extra * grow;
    float x = LEFT + d * STEP + extra * clampf(d, 0, 1) + slide;
    if (i == g_sel)
      s *= 1.0f + 0.045f * sinf(g_pop * (float)M_PI); /* tiny bounce when it gets focus */
    if (x > SCREEN_W + 20)
      break;
    if (x + s < -20)
      continue;
    draw_tile(&g_apps[g_view[i]], x, ROW_Y, s, grow, alpha);
    if (g_tile_hit_count < (int)(sizeof(g_tile_hits) / sizeof(g_tile_hits[0])))
      g_tile_hits[g_tile_hit_count++] = (Hit){x, ROW_Y, s, s, i};
  }
  /* label next to the focused tile, like a console home row */
  App *a = selected_app();
  if (a && g_row_anim < 0.5f) {
    float x = LEFT + extra * clampf((float)g_sel - g_focus, 0, 1) + ((float)g_sel - g_focus) * STEP;
    float lx = x + TILE_SEL + 22;
    if (lx < SCREEN_W - 120) {
      int la = (int)(220 * g_info_anim * (1 - g_row_anim * 2));
      gfx_text_fit(lx, ROW_Y + TILE_SEL - 10, col(255, 255, 255, la), 0.85f, a->title, SCREEN_W - lx - 30);
    }
  }
}

static void draw_info(void) {
  App *a = selected_app();
  if (!a) {
    const char *msg = g_count == 0 ? "Aucune application trouvée" : "Rien dans cette catégorie pour l'instant";
    gfx_text(LEFT, 316, col(255, 255, 255, 235), 1.35f, msg);
    if (g_count == 0)
      gfx_text(LEFT, 350, col(200, 200, 212, 210), 0.85f,
               "Active \"Enable Unsafe Homebrew\" dans HENkaku, puis Réglages > Rechercher.");
    g_play_hit = g_fav_hit = (Hit){0, 0, 0, 0, 0};
    return;
  }
  float e = ease_out_cubic(g_info_anim);
  float oy = (1 - e) * 14.0f;
  float ia = e * (1 - g_row_anim);
  gfx_text_fit(LEFT, 312 + oy, col(255, 255, 255, (int)(255 * ia)), 1.7f, a->title, SCREEN_W - 2 * LEFT);

  char sub[160];
  if (a->last_played) {
    SceDateTime d;
    SceRtcTick tk = {a->last_played * 1000000ULL};
    SceRtcTick local;
    sceRtcConvertUtcToLocalTime(&tk, &local);
    sceRtcSetTick(&d, &local);
    snprintf(sub, sizeof(sub), "%s   ·   Dernière partie le %02d/%02d", apps_kind_label(a->kind), d.day, d.month);
  } else {
    snprintf(sub, sizeof(sub), "%s   ·   %s", apps_kind_label(a->kind), a->titleid);
  }
  gfx_text(LEFT, 344 + oy, col(205, 210, 225, (int)(220 * ia)), 0.88f, sub);

  /* Play button with a soft breathing glow and press feedback */
  int r, g, b;
  accent_rgb(g_set.accent, &r, &g, &b);
  float press = 1.0f - 0.06f * g_play_press;
  float bw = 210 * press, bh = 54 * press;
  float bx = LEFT + (210 - bw) / 2, by = 372 + oy + (54 - bh) / 2;
  float breathe = 0.5f + 0.5f * sinf(g_time * 2.2f);
  gfx_rrect(bx - 6, by - 6, bw + 12, bh + 12, 33, col(r, g, b, (int)(70 * breathe * ia)));
  gfx_rrect_grad(bx, by, bw, bh, 27, col(255, 255, 255, (int)(250 * ia)), col(225, 228, 236, (int)(250 * ia)));
  gfx_text_center(bx + bw / 2, by + bh * 0.66f, col(12, 14, 22, (int)(255 * ia)), 1.2f * press, "Jouer");
  g_play_hit = (Hit){LEFT, 372, 210, 54, 0};

  float fx = LEFT + 226, fw = 228;
  gfx_rrect(fx, 372 + oy, fw, 54, 27, col(255, 255, 255, (int)(42 * ia)));
  const char *fav = a->favorite ? "Retirer des favoris" : "Ajouter aux favoris";
  gfx_text_center(fx + fw / 2, 372 + oy + 34, col(255, 255, 255, (int)(235 * ia)), 0.9f, fav);
  g_fav_hit = (Hit){fx, 372, fw, 54, 0};

  char count[32];
  snprintf(count, sizeof(count), "%d / %d", g_sel + 1, g_view_count);
  gfx_text(SCREEN_W - LEFT - gfx_text_w(0.85f, count), 406, col(220, 222, 232, (int)(190 * ia)), 0.85f, count);
}

static float draw_keycap(float x, float y, const char *key, const char *label) {
  float kw = (float)gfx_text_w(0.7f, key) + 14;
  gfx_rrect(x, y - 15, kw, 20, 10, col(255, 255, 255, 210));
  gfx_text(x + 7, y, col(12, 14, 22, 255), 0.7f, key);
  gfx_text(x + kw + 7, y, col(230, 232, 240, 200), 0.75f, label);
  return x + kw + 7 + gfx_text_w(0.75f, label) + 22;
}

static void draw_hints(void) {
  float x = LEFT, y = 524;
  char sort_label[32];
  snprintf(sort_label, sizeof(sort_label), "Tri : %s", sort_name(g_set.sort));
  x = draw_keycap(x, y, g_confirm_label, "Jouer");
  x = draw_keycap(x, y, "Triangle", "Favori");
  x = draw_keycap(x, y, "Carré", sort_label);
  x = draw_keycap(x, y, "L / R", "Catégorie");
  draw_keycap(x, y, "Select", "Réglages");
}

static void draw_toast(float dt) {
  g_toast_t += dt;
  float life = 2.4f;
  if (g_toast_t >= life)
    return;
  float in = ease_out_cubic(g_toast_t / 0.25f);
  float out = g_toast_t > life - 0.35f ? (life - g_toast_t) / 0.35f : 1.0f;
  float a = in * out;
  int w = gfx_text_w(0.9f, g_toast);
  float x = (SCREEN_W - w) / 2.0f - 22;
  float y = 470 + (1 - in) * 30;
  gfx_rrect(x, y, (float)w + 44, 38, 19, col(24, 26, 38, (int)(235 * a)));
  gfx_text(x + 22, y + 26, col(255, 255, 255, (int)(255 * a)), 0.9f, g_toast);
}

static void draw_settings(float dt) {
  float e = ease_out_cubic(g_settings_anim);
  if (e <= 0.001f)
    return;
  vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, (int)(130 * e)));
  float pw = 430, px = SCREEN_W - pw * e, py = 0, ph = SCREEN_H;
  gfx_hgrad(px - 30, 0, 30, SCREEN_H, RGBA8(0, 0, 0, 0), RGBA8(0, 0, 0, (int)(120 * e)));
  gfx_vgrad(px, py, pw, ph, RGBA8(22, 24, 36, 250), RGBA8(12, 13, 20, 250));
  g_panel_hit = (Hit){px, py, pw, ph, 0};
  gfx_text(px + 30, 58, RGBA8(255, 255, 255, 255), 1.35f, "Réglages");

  const char *labels[SETTINGS_ITEMS] = {"Couleur", "Musique", "Volume de la musique", "Sons de l'interface",
                                        "Vagues animées", "Tri par défaut", "Fond d'écran perso",
                                        "Rechercher les applications"};
  float first_y = 86, item_h = 46;
  float target = first_y + g_settings_item * item_h;
  g_item_y = approach(g_item_y < 1 ? target : g_item_y, target, 18, dt);
  int r, g, b;
  accent_rgb(g_set.accent, &r, &g, &b);
  gfx_rrect(px + 14, g_item_y, pw - 28, 40, 12, RGBA8(r, g, b, 150));

  for (int i = 0; i < SETTINGS_ITEMS; i++) {
    float iy = first_y + i * item_h;
    g_item_hits[i] = (Hit){px + 14, iy, pw - 28, 40, i};
    gfx_text(px + 30, iy + 27, RGBA8(255, 255, 255, 240), 0.88f, labels[i]);
    char val[64] = "";
    float vx = px + pw - 32;
    switch (i) {
      case 0:
        snprintf(val, sizeof(val), "%s", accent_name(g_set.accent));
        vita2d_draw_fill_circle(vx - gfx_text_w(0.85f, val) - 16, iy + 20, 7, RGBA8(r, g, b, 255));
        break;
      case 1:
        snprintf(val, sizeof(val), "%s", g_set.music ? "Activée" : "Désactivée");
        break;
      case 2: {
        float bw = 120, bx = vx - bw;
        gfx_rrect(bx, iy + 17, bw, 6, 3, RGBA8(255, 255, 255, 60));
        gfx_rrect(bx, iy + 17, bw * g_set.volume / 10.0f, 6, 3, RGBA8(255, 255, 255, 230));
        vita2d_draw_fill_circle(bx + bw * g_set.volume / 10.0f, iy + 20, 7, RGBA8(255, 255, 255, 255));
        break;
      }
      case 3:
        snprintf(val, sizeof(val), "%s", g_set.sfx ? "Oui" : "Non");
        break;
      case 4:
        snprintf(val, sizeof(val), "%s", g_set.waves ? "Oui" : "Non");
        break;
      case 5:
        snprintf(val, sizeof(val), "%s", sort_name(g_set.sort));
        break;
      case 6:
        snprintf(val, sizeof(val), "%s", g_set.wallpaper ? "Oui" : "Non");
        break;
      case 7:
        snprintf(val, sizeof(val), "%s", g_confirm_label);
        break;
    }
    if (val[0])
      gfx_text(vx - gfx_text_w(0.85f, val), iy + 27, RGBA8(220, 222, 235, 230), 0.85f, val);
  }
  float ny = first_y + SETTINGS_ITEMS * item_h + 18;
  char tracks[96];
  if (music_track_count() > 0)
    snprintf(tracks, sizeof(tracks), "Musique : %d piste(s) perso", music_track_count());
  else
    snprintf(tracks, sizeof(tracks), "Musique : thème Horizon intégré");
  gfx_text(px + 30, ny, RGBA8(185, 188, 205, 220), 0.68f, tracks);
  gfx_text(px + 30, ny + 20, RGBA8(160, 163, 180, 210), 0.62f, "Tes musiques : .wav 16 bits dans ux0:data/HZLAUNCH/music/");
  gfx_text(px + 30, ny + 38, RGBA8(160, 163, 180, 210), 0.62f, "Fond d'écran : ux0:data/HZLAUNCH/wallpaper.png");
  char back[64];
  snprintf(back, sizeof(back), "%s : Fermer", g_cancel_label);
  gfx_text(px + 30, SCREEN_H - 22, RGBA8(200, 202, 215, 200), 0.7f, back);
}

static void draw_launch(void) {
  App *a = &g_apps[g_view[g_launch_view]];
  float t = clampf(g_launch_t / LAUNCH_SECONDS, 0, 1);
  float e = ease_in_out_cubic(clampf(t / 0.75f, 0, 1));
  /* the focused tile grows into the full screen */
  float sx = LEFT, sy = ROW_Y, ss = TILE_SEL;
  float x = sx + (0 - sx) * e, y = sy + (0 - sy) * e;
  float w = ss + (SCREEN_W - ss) * e, h = ss + (SCREEN_H - ss) * e;
  vita2d_texture *art = (g_bg && g_bg_app == g_view[g_launch_view]) ? g_bg : a->icon;
  vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, (int)(200 * e)));
  if (art)
    gfx_texture_rect(art, x, y, w, h, RGBA8(255, 255, 255, 255));
  else
    gfx_rrect(x, y, w, h, 10 * (1 - e), RGBA8(40, 44, 60, 255));
  float fade = clampf((t - 0.65f) / 0.35f, 0, 1);
  vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, (int)(255 * fade)));
  if (t > 0.35f) {
    float ta = clampf((t - 0.35f) / 0.2f, 0, 1) * (1 - fade);
    gfx_text_fit(LEFT, SCREEN_H - 60, RGBA8(255, 255, 255, (int)(255 * ta)), 1.5f, a->title, SCREEN_W - 2 * LEFT);
  }
}

static void draw_intro(void) {
  float t = g_intro_t;
  float in = ease_out_cubic(clampf((t - 0.25f) / 0.9f, 0, 1));
  float out = g_scan_done && t > INTRO_MIN_SECONDS ? clampf((t - INTRO_MIN_SECONDS) / 0.5f, 0, 1) : 0;
  float a = in * (1 - out);
  float scale = 2.1f + 0.25f * (1 - in) + 0.15f * out;
  int r, g, b;
  accent_rgb(g_set.accent, &r, &g, &b);
  /* light streak sweeping under the logo */
  float sweep = clampf((t - 0.4f) / 1.1f, 0, 1);
  float lw = 520 * ease_out_cubic(sweep);
  gfx_hgrad(SCREEN_W / 2 - lw / 2, 300, lw / 2, 2, RGBA8(r, g, b, 0), RGBA8(255, 255, 255, (int)(220 * a)));
  gfx_hgrad(SCREEN_W / 2, 300, lw / 2, 2, RGBA8(255, 255, 255, (int)(220 * a)), RGBA8(r, g, b, 0));
  gfx_text_center(SCREEN_W / 2, 282, RGBA8(255, 255, 255, (int)(255 * a)), scale, "Horizon");
  float sa = clampf((t - 0.9f) / 0.5f, 0, 1) * (1 - out);
  gfx_text_center(SCREEN_W / 2, 336, RGBA8(200, 215, 240, (int)(220 * sa)), 0.9f,
                  g_scan_done ? "Prêt" : "Recherche de tes jeux...");
}

/* ------------------------------------------------------------------ input */
typedef struct {
  uint64_t next;
  bool held;
  int count;
} Repeat;

static bool repeat_fire(Repeat *r, bool down, uint64_t t) {
  if (!down) {
    r->held = false;
    r->count = 0;
    return false;
  }
  if (!r->held) {
    r->held = true;
    r->next = t + 320 * 1000;
    return true;
  }
  if (t >= r->next) {
    r->count++;
    r->next = t + (r->count > 8 ? 55 : 95) * 1000; /* accelerates while held */
    return true;
  }
  return false;
}

typedef struct {
  bool down;
  float x0, y0, x, y;
  float focus0;
  bool dragging;
} TouchState;

static void handle_tap(float x, float y) {
  if (g_settings_open) {
    if (!hit(&g_panel_hit, x, y)) {
      close_settings();
      return;
    }
    for (int i = 0; i < SETTINGS_ITEMS; i++)
      if (hit(&g_item_hits[i], x, y)) {
        g_settings_item = i;
        settings_change(i, +1);
        return;
      }
    return;
  }
  if (hit(&g_settings_hit, x, y)) {
    open_settings();
    return;
  }
  for (int c = 0; c < CAT_COUNT; c++)
    if (hit(&g_tab_hits[c], x, y)) {
      set_category(c);
      return;
    }
  for (int i = 0; i < g_tile_hit_count; i++)
    if (hit(&g_tile_hits[i], x, y)) {
      if (g_tile_hits[i].id == g_sel)
        start_launch();
      else
        set_selection(g_tile_hits[i].id, true);
      return;
    }
  App *a = selected_app();
  if (a && hit(&g_play_hit, x, y))
    start_launch();
  else if (a && hit(&g_fav_hit, x, y))
    toggle_favorite(a);
}

static void handle_touch(TouchState *ts) {
  SceTouchData td;
  memset(&td, 0, sizeof(td));
  sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1);
  if (td.reportNum > 0) {
    float x = td.report[0].x * (float)SCREEN_W / 1920.0f;
    float y = td.report[0].y * (float)SCREEN_H / 1088.0f;
    if (!ts->down) {
      *ts = (TouchState){true, x, y, x, y, (float)g_sel, false};
    } else {
      ts->x = x;
      ts->y = y;
      float dx = ts->x - ts->x0;
      /* dragging the row follows the finger */
      if (!g_settings_open && (ts->dragging || (fabsf(dx) > 14 && ts->y0 > 60 && ts->y0 < 300))) {
        ts->dragging = true;
        int target = (int)lroundf(ts->focus0 - dx / STEP);
        set_selection(target, true);
      }
    }
    return;
  }
  if (!ts->down)
    return;
  ts->down = false;
  if (!ts->dragging && fabsf(ts->x - ts->x0) < 16 && fabsf(ts->y - ts->y0) < 16)
    handle_tap(ts->x0, ts->y0);
}

/* ------------------------------------------------------------------ main */
static void read_enter_button(void) {
  SceAppUtilInitParam init;
  SceAppUtilBootParam boot;
  memset(&init, 0, sizeof(init));
  memset(&boot, 0, sizeof(boot));
  sceAppUtilInit(&init, &boot);
  int enter = 0;
  if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter) >= 0 &&
      enter == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE) {
    g_btn_confirm = SCE_CTRL_CIRCLE;
    g_btn_cancel = SCE_CTRL_CROSS;
    g_confirm_label = "O";
    g_cancel_label = "X";
  }
}

int main(void) {
  /* Full clocks: the menu animates at a steady 60 fps. */
  scePowerSetArmClockFrequency(444);
  scePowerSetBusClockFrequency(222);
  scePowerSetGpuClockFrequency(222);
  scePowerSetGpuXbarClockFrequency(166);

  vita2d_init();
  vita2d_set_clear_color(RGBA8(0, 0, 0, 255));
  vita2d_set_vblank_wait(1);
  g_font = vita2d_load_default_pgf();
  read_enter_button();
  sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
  sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

  ensure_dirs();
  settings_load(&g_set);
  sfx_init();
  sfx_set_enabled(g_set.sfx);
  loader_start();

  g_scan_thread = sceKernelCreateThread("hz_scan", scan_thread, 0x10000100 + 10, 0x10000, 0, 0, NULL);
  if (g_scan_thread >= 0)
    sceKernelStartThread(g_scan_thread, 0, NULL);
  else
    scan_thread(0, NULL);

  g_wallpaper = vita2d_load_PNG_file(LAUNCHER_WALLPAPER);
  if (g_wallpaper)
    vita2d_texture_set_filters(g_wallpaper, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);

  sfx_play(SFX_STARTUP);
  music_set_volume(g_set.volume);
  music_set_enabled(g_set.music);
  music_start();

  SceCtrlData pad, old_pad;
  memset(&old_pad, 0, sizeof(old_pad));
  Repeat rep_left = {0}, rep_right = {0}, rep_up = {0}, rep_down = {0};
  TouchState ts = {0};
  uint64_t last = now_us();
  bool scan_joined = false;

  for (;;) {
    uint64_t t = now_us();
    float dt = (float)(t - last) / 1000000.0f;
    if (dt > 0.05f)
      dt = 0.05f;
    last = t;
    g_time += dt;

    memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(0, &pad, 1);
    unsigned int pressed = pad.buttons & ~old_pad.buttons;
    old_pad = pad;
    bool left = (pad.buttons & SCE_CTRL_LEFT) || pad.lx < 40;
    bool right = (pad.buttons & SCE_CTRL_RIGHT) || pad.lx > 215;
    bool up = (pad.buttons & SCE_CTRL_UP) || pad.ly < 40;
    bool down = (pad.buttons & SCE_CTRL_DOWN) || pad.ly > 215;
    bool fire_left = repeat_fire(&rep_left, left, t);
    bool fire_right = repeat_fire(&rep_right, right, t);
    bool fire_up = repeat_fire(&rep_up, up, t);
    bool fire_down = repeat_fire(&rep_down, down, t);

    if (g_screen == ST_INTRO) {
      g_intro_t += dt;
      if (g_scan_done && !scan_joined) {
        if (g_scan_thread >= 0) {
          sceKernelWaitThreadEnd(g_scan_thread, NULL, NULL);
          sceKernelDeleteThread(g_scan_thread);
        }
        scan_joined = true;
        rebuild_view(false);
      }
      if (scan_joined && pressed && g_intro_t < INTRO_MIN_SECONDS)
        g_intro_t = INTRO_MIN_SECONDS; /* skip the logo */
      if (scan_joined && g_intro_t >= INTRO_MIN_SECONDS + 0.5f)
        g_screen = ST_HOME;
    } else if (g_screen == ST_HOME) {
      if (g_settings_open) {
        if (fire_up)
          g_settings_item = (g_settings_item + SETTINGS_ITEMS - 1) % SETTINGS_ITEMS, sfx_play(SFX_NAV);
        if (fire_down)
          g_settings_item = (g_settings_item + 1) % SETTINGS_ITEMS, sfx_play(SFX_NAV);
        if (fire_left)
          settings_change(g_settings_item, -1);
        if (fire_right || (pressed & g_btn_confirm))
          settings_change(g_settings_item, +1);
        if (pressed & (g_btn_cancel | SCE_CTRL_SELECT | SCE_CTRL_START))
          close_settings();
      } else {
        if (fire_left)
          set_selection(g_sel - 1, true);
        if (fire_right)
          set_selection(g_sel + 1, true);
        if (pressed & SCE_CTRL_LTRIGGER)
          set_category((int)g_cat - 1);
        if (pressed & SCE_CTRL_RTRIGGER)
          set_category((int)g_cat + 1);
        if (pressed & g_btn_confirm)
          start_launch();
        if ((pressed & SCE_CTRL_TRIANGLE) && selected_app())
          toggle_favorite(selected_app());
        if (pressed & SCE_CTRL_SQUARE)
          cycle_sort();
        if (pressed & SCE_CTRL_SELECT)
          open_settings();
      }
      handle_touch(&ts);
    } else if (g_screen == ST_LAUNCH) {
      g_launch_t += dt;
    }

    /* animations */
    g_focus = approach(g_focus, (float)g_sel, 13.0f, dt);
    if (fabsf(g_focus - g_sel) < 0.001f)
      g_focus = (float)g_sel;
    g_row_anim = approach(g_row_anim, 0, 9.0f, dt);
    g_info_anim = clampf(g_info_anim + dt / 0.28f, 0, 1);
    g_pop = clampf(g_pop - dt / 0.22f, 0, 1);
    g_fav_pop = clampf(g_fav_pop - dt / 0.35f, 0, 1);
    g_play_press = clampf(g_play_press - dt / 0.25f, 0, 1);
    g_settings_anim = clampf(g_settings_anim + (g_settings_open ? dt : -dt) / 0.28f, 0, 1);
    if (g_screen != ST_INTRO)
      g_home_alpha = clampf(g_home_alpha + dt / 0.5f, 0, 1);

    if (g_screen != ST_INTRO || scan_joined) {
      consume_loads();
      request_icons();
      request_background(t);
    }

    vita2d_start_drawing();
    vita2d_clear_screen();
    g_ui_alpha = 1.0f;
    draw_background(dt);
    if (g_screen == ST_INTRO) {
      draw_intro();
    } else {
      g_ui_alpha = ease_out_cubic(g_home_alpha) * (g_screen == ST_LAUNCH ? 1 - clampf(g_launch_t / 0.3f, 0, 1) : 1);
      draw_top_bar(dt);
      draw_row();
      draw_info();
      draw_hints();
      g_ui_alpha = 1.0f;
      draw_settings(dt);
      if (g_screen == ST_LAUNCH)
        draw_launch();
      draw_toast(dt);
    }
    vita2d_end_drawing();
    vita2d_swap_buffers();
    vita2d_wait_rendering_done();
    flush_free_queue();

    if (g_screen == ST_LAUNCH && g_launch_t >= LAUNCH_SECONDS)
      finish_launch();
  }
  return 0;
}
