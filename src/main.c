// Horizon Launcher - a PS Vita home launcher with a console-style horizontal game row.
// Original artwork and code; no console-maker assets are used.
#include "common.h"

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
#define LEFT 32.0f
#define ROW_Y 92.0f
#define TILE 100.0f
#define TILE_SEL 148.0f
#define GAP 16.0f
#define TOPBAR_H 56
#define ICON_KEEP_RANGE 40
#define BG_DELAY_US (180 * 1000)

/* ------------------------------------------------------------------ state */
static vita2d_pgf *g_font;
static App g_apps[MAX_APPS];
static int g_count;
static int g_view[MAX_APPS];
static float g_tile_size[MAX_APPS]; /* animated size per view slot */
static int g_view_count;
static Category g_cat = CAT_ALL;
static int g_sel;
static float g_offset;
static Settings g_set;

static vita2d_texture *g_bg, *g_bg_old, *g_wallpaper;
static int g_bg_app = -2;
static float g_bg_alpha = 255.0f;
static uint64_t g_sel_changed_us;

static bool g_settings_open;
static int g_settings_item;

static char g_toast[160];
static uint64_t g_toast_until;

static unsigned int g_btn_confirm = SCE_CTRL_CROSS;
static unsigned int g_btn_cancel = SCE_CTRL_CIRCLE;
static const char *g_confirm_label = "X";

/* Hit boxes filled while drawing, used by the touch handler. */
typedef struct {
  float x, y, w, h;
  int id;
} Hit;
static Hit g_tab_hits[CAT_COUNT];
static Hit g_tile_hits[32];
static int g_tile_hit_count;
static Hit g_play_hit, g_fav_hit, g_settings_hit;
static Hit g_item_hits[8];
static Hit g_panel_hit;

/* Textures freed only after the GPU finished the frame that may still read them. */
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
  g_toast_until = now_us() + 2500 * 1000;
}

static bool hit(const Hit *h, float x, float y) {
  return x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h;
}

static void draw_rrect(float x, float y, float w, float h, float r, unsigned int color) {
  if (r * 2 > h)
    r = h / 2;
  if (r * 2 > w)
    r = w / 2;
  vita2d_draw_rectangle(x + r, y, w - 2 * r, h, color);
  vita2d_draw_rectangle(x, y + r, r, h - 2 * r, color);
  vita2d_draw_rectangle(x + w - r, y + r, r, h - 2 * r, color);
  vita2d_draw_fill_circle(x + r, y + r, r, color);
  vita2d_draw_fill_circle(x + w - r, y + r, r, color);
  vita2d_draw_fill_circle(x + r, y + h - r, r, color);
  vita2d_draw_fill_circle(x + w - r, y + h - r, r, color);
}

static void draw_frame(float x, float y, float w, float h, float t, unsigned int color) {
  vita2d_draw_rectangle(x, y, w, t, color);
  vita2d_draw_rectangle(x, y + h - t, w, t, color);
  vita2d_draw_rectangle(x, y + t, t, h - 2 * t, color);
  vita2d_draw_rectangle(x + w - t, y + t, t, h - 2 * t, color);
}

static int text_w(float scale, const char *s) {
  return vita2d_pgf_text_width(g_font, scale, s);
}

/* Draws text, shortened with "..." when wider than max_w. */
static void draw_text_fit(float x, float y, unsigned int color, float scale, const char *s, float max_w) {
  if (text_w(scale, s) <= max_w) {
    vita2d_pgf_draw_text(g_font, (int)x, (int)y, color, scale, s);
    return;
  }
  char buf[160];
  size_t n = strlen(s);
  if (n >= sizeof(buf) - 4)
    n = sizeof(buf) - 4;
  while (n > 0) {
    /* step back over a whole UTF-8 character */
    n--;
    while (n > 0 && (((unsigned char)s[n]) & 0xC0) == 0x80)
      n--;
    memcpy(buf, s, n);
    strcpy(buf + n, "...");
    if (text_w(scale, buf) <= max_w)
      break;
  }
  vita2d_pgf_draw_text(g_font, (int)x, (int)y, color, scale, buf);
}

static void draw_texture_cover(vita2d_texture *t, unsigned char alpha) {
  float w = (float)vita2d_texture_get_width(t), h = (float)vita2d_texture_get_height(t);
  if (w < 1 || h < 1)
    return;
  float s = fmaxf(SCREEN_W / w, SCREEN_H / h);
  vita2d_draw_texture_tint_scale(t, (SCREEN_W - w * s) / 2, (SCREEN_H - h * s) / 2, s, s,
                                 RGBA8(255, 255, 255, alpha));
}

/* ------------------------------------------------------------------ data */
static App *selected_app(void) {
  if (g_view_count == 0)
    return NULL;
  return &g_apps[g_view[g_sel]];
}

static void rebuild_view(void) {
  const char *keep_id = NULL;
  char keep[16] = {0};
  App *cur = selected_app();
  if (cur) {
    strcpy(keep, cur->titleid);
    keep_id = keep;
  }
  g_view_count = apps_build_view(g_apps, g_count, g_cat, g_set.sort, g_view, MAX_APPS);
  g_sel = 0;
  if (keep_id)
    for (int i = 0; i < g_view_count; i++)
      if (strcmp(g_apps[g_view[i]].titleid, keep_id) == 0)
        g_sel = i;
  for (int i = 0; i < g_view_count; i++)
    g_tile_size[i] = i == g_sel ? TILE_SEL : TILE;
  g_offset = g_sel * (TILE + GAP);
  g_sel_changed_us = now_us();
}

static void set_selection(int sel) {
  if (g_view_count == 0)
    return;
  if (sel < 0)
    sel = 0;
  if (sel >= g_view_count)
    sel = g_view_count - 1;
  if (sel != g_sel) {
    g_sel = sel;
    g_sel_changed_us = now_us();
  }
}

static void set_category(int cat) {
  cat = (cat + CAT_COUNT) % CAT_COUNT;
  g_cat = (Category)cat;
  g_sel = 0;
  rebuild_view();
  g_sel = 0;
  g_offset = 0;
  for (int i = 0; i < g_view_count; i++)
    g_tile_size[i] = i == 0 ? TILE_SEL : TILE;
}

static void free_all_icons(void) {
  for (int i = 0; i < g_count; i++) {
    defer_free(g_apps[i].icon);
    g_apps[i].icon = NULL;
    g_apps[i].icon_tried = false;
  }
}

static void scan_apps(void) {
  free_all_icons();
  g_count = apps_scan(g_apps, MAX_APPS);
  apps_load_user_data(g_apps, g_count);
  rebuild_view();
}

static void load_icons_step(void) {
  if (g_view_count == 0)
    return;
  /* Free icons far from the selection to keep memory flat. */
  for (int i = 0; i < g_view_count; i++) {
    if (abs(i - g_sel) > ICON_KEEP_RANGE) {
      App *a = &g_apps[g_view[i]];
      if (a->icon) {
        defer_free(a->icon);
        a->icon = NULL;
        a->icon_tried = false;
      }
    }
  }
  /* Load the nearest missing icon: one per frame keeps the menu smooth. */
  for (int d = 0; d <= 10; d++) {
    int cand[2] = {g_sel + d, g_sel - d};
    for (int k = 0; k < 2; k++) {
      int i = cand[k];
      if (i < 0 || i >= g_view_count)
        continue;
      App *a = &g_apps[g_view[i]];
      if (a->icon_tried)
        continue;
      char path[256];
      snprintf(path, sizeof(path), "ux0:app/%s/sce_sys/icon0.png", a->titleid);
      a->icon = vita2d_load_PNG_file(path);
      a->icon_tried = true;
      return;
    }
  }
}

static vita2d_texture *load_background(const App *a) {
  static const char *candidates[] = {"sce_sys/pic0.png", "sce_sys/livearea/contents/bg0.png",
                                     "sce_sys/livearea/contents/bg.png"};
  char path[256];
  for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
    snprintf(path, sizeof(path), "ux0:app/%s/%s", a->titleid, candidates[i]);
    vita2d_texture *t = vita2d_load_PNG_file(path);
    if (t)
      return t;
  }
  return NULL;
}

static void update_background(uint64_t t, float dt) {
  int app_index = g_view_count ? g_view[g_sel] : -1;
  if (app_index != g_bg_app && t - g_sel_changed_us >= BG_DELAY_US) {
    vita2d_texture *next = app_index >= 0 ? load_background(&g_apps[app_index]) : NULL;
    defer_free(g_bg_old);
    g_bg_old = g_bg;
    g_bg = next;
    g_bg_alpha = 0.0f;
    g_bg_app = app_index;
  }
  if (g_bg_alpha < 255.0f) {
    g_bg_alpha += dt * 255.0f / 0.30f;
    if (g_bg_alpha >= 255.0f) {
      g_bg_alpha = 255.0f;
      defer_free(g_bg_old);
      g_bg_old = NULL;
    }
  }
}

/* ------------------------------------------------------------------ actions */
static void save_all(void) {
  apps_save_user_data(g_apps, g_count);
  settings_save(&g_set);
}

static void draw_launching(const App *a);

static void launch_app(App *a) {
  SceRtcTick tick;
  sceRtcGetCurrentTick(&tick);
  a->last_played = tick.tick / 1000000ULL;
  save_all();
  music_stop();
  draw_launching(a);
  char uri[64];
  snprintf(uri, sizeof(uri), "psgm:play?titleid=%s", a->titleid);
  int r = sceAppMgrLaunchAppByUri(0xFFFFF, uri);
  if (r >= 0) {
    sceKernelExitProcess(0);
    return;
  }
  char msg[96];
  snprintf(msg, sizeof(msg), "Impossible de lancer %s (0x%08X)", a->titleid, (unsigned int)r);
  toast(msg);
  music_start();
}

static void toggle_favorite(App *a) {
  a->favorite = !a->favorite;
  toast(a->favorite ? "Ajouté aux favoris" : "Retiré des favoris");
  apps_save_user_data(g_apps, g_count);
  if (g_cat == CAT_FAVORITES)
    rebuild_view();
}

static void cycle_sort(void) {
  g_set.sort = (SortMode)((g_set.sort + 1) % SORT_COUNT);
  rebuild_view();
  char msg[64];
  snprintf(msg, sizeof(msg), "Tri : %s", sort_name(g_set.sort));
  toast(msg);
}

#define SETTINGS_ITEMS 6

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
      g_set.volume += dir;
      if (g_set.volume < 0)
        g_set.volume = 0;
      if (g_set.volume > 10)
        g_set.volume = 10;
      music_set_volume(g_set.volume);
      break;
    case 3:
      g_set.sort = (SortMode)((g_set.sort + dir + SORT_COUNT) % SORT_COUNT);
      rebuild_view();
      break;
    case 4:
      g_set.wallpaper = !g_set.wallpaper;
      break;
    case 5:
      if (dir > 0) {
        scan_apps();
        char msg[64];
        snprintf(msg, sizeof(msg), "%d applications trouvées", g_count);
        toast(msg);
      }
      break;
  }
}

static void close_settings(void) {
  g_settings_open = false;
  settings_save(&g_set);
}

/* ------------------------------------------------------------------ drawing */
static void draw_backdrop(void) {
  if (g_set.wallpaper && g_wallpaper) {
    draw_texture_cover(g_wallpaper, 255);
    return;
  }
  /* Deep gradient tinted by the accent colour. */
  unsigned int acc = accent_color(g_set.accent, 255);
  int ar = acc & 0xFF, ag = (acc >> 8) & 0xFF, ab = (acc >> 16) & 0xFF;
  for (int i = 0; i < 34; i++) {
    float f = (float)i / 33.0f;
    int r = (int)(8 + (ar * 0.35f) * f), g = (int)(10 + (ag * 0.35f) * f), b = (int)(22 + (ab * 0.35f) * f);
    vita2d_draw_rectangle(0, (float)i * 16, SCREEN_W, 16, RGBA8(r, g, b, 255));
  }
}

static void draw_background(void) {
  draw_backdrop();
  if (g_bg) {
    if (g_bg_old)
      draw_texture_cover(g_bg_old, 255);
    draw_texture_cover(g_bg, (unsigned char)g_bg_alpha);
  } else if (g_bg_old) {
    draw_texture_cover(g_bg_old, (unsigned char)(255.0f - g_bg_alpha));
  }
  vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 60));
  for (int i = 0; i < 8; i++) /* top shade for the bar */
    vita2d_draw_rectangle(0, (float)i * 10, SCREEN_W, 10, RGBA8(0, 0, 0, 140 - i * 17));
  for (int i = 0; i < 24; i++) /* bottom shade for the text */
    vita2d_draw_rectangle(0, 250 + (float)i * 12.5f, SCREEN_W, 13, RGBA8(0, 0, 0, i * 9));
}

static void draw_top_bar(void) {
  float x = LEFT;
  for (int c = 0; c < CAT_COUNT; c++) {
    int w = text_w(1.0f, CAT_NAMES[c]);
    bool on = c == (int)g_cat;
    vita2d_pgf_draw_text(g_font, (int)x, 36, on ? RGBA8(255, 255, 255, 255) : RGBA8(210, 214, 225, 150),
                         1.0f, CAT_NAMES[c]);
    if (on)
      draw_rrect(x, 44, (float)w, 4, 2, accent_color(g_set.accent, 255));
    g_tab_hits[c] = (Hit){x - 8, 0, (float)w + 16, TOPBAR_H, c};
    x += w + 30;
  }

  SceDateTime dt;
  sceRtcGetCurrentClockLocalTime(&dt);
  char clock_txt[16];
  snprintf(clock_txt, sizeof(clock_txt), "%02d:%02d", dt.hour, dt.minute);
  int cw = text_w(1.0f, clock_txt);
  float cx = SCREEN_W - 28 - cw;
  vita2d_pgf_draw_text(g_font, (int)cx, 36, RGBA8(255, 255, 255, 255), 1.0f, clock_txt);

  int pct = scePowerGetBatteryLifePercent();
  if (pct >= 0 && pct <= 100) {
    float bx = cx - 62, by = 22;
    draw_frame(bx, by, 34, 16, 2, RGBA8(255, 255, 255, 220));
    vita2d_draw_rectangle(bx + 34, by + 5, 3, 6, RGBA8(255, 255, 255, 220));
    unsigned int fill = pct <= 15 ? RGBA8(230, 60, 60, 255)
                        : scePowerIsBatteryCharging() ? RGBA8(80, 210, 120, 255)
                                                      : RGBA8(255, 255, 255, 230);
    vita2d_draw_rectangle(bx + 3, by + 3, 28.0f * (float)pct / 100.0f, 10, fill);
    char pct_txt[8];
    snprintf(pct_txt, sizeof(pct_txt), "%d%%", pct);
    vita2d_pgf_draw_text(g_font, (int)(bx - 8 - text_w(0.8f, pct_txt)), 35, RGBA8(230, 230, 235, 220),
                         0.8f, pct_txt);
    cx = bx - 8 - text_w(0.8f, pct_txt);
  }
  /* Settings button (touch). */
  const char *st = "Réglages";
  int sw = text_w(0.8f, st);
  float sx = cx - 24 - sw;
  draw_rrect(sx - 10, 16, (float)sw + 20, 28, 14, RGBA8(255, 255, 255, 40));
  vita2d_pgf_draw_text(g_font, (int)sx, 35, RGBA8(240, 240, 245, 230), 0.8f, st);
  g_settings_hit = (Hit){sx - 10, 10, (float)sw + 20, 40, 0};
}

static void draw_tile(const App *a, float x, float y, float s, bool selected) {
  unsigned int acc = accent_color(g_set.accent, 255);
  if (selected) {
    draw_rrect(x - 7, y - 7, s + 14, s + 14, 12, accent_color(g_set.accent, 110));
    draw_rrect(x - 4, y - 4, s + 8, s + 8, 10, RGBA8(255, 255, 255, 255));
  }
  if (a->icon) {
    float w = (float)vita2d_texture_get_width(a->icon), h = (float)vita2d_texture_get_height(a->icon);
    vita2d_draw_texture_scale(a->icon, x, y, s / w, s / h);
  } else {
    draw_rrect(x, y, s, s, 8, RGBA8(36, 40, 56, 235));
    char letter[2] = {a->title[0] ? a->title[0] : '?', 0};
    float sc = s / 60.0f;
    vita2d_pgf_draw_text(g_font, (int)(x + (s - text_w(sc, letter)) / 2), (int)(y + s * 0.66f),
                         RGBA8(255, 255, 255, 200), sc, letter);
  }
  if (a->favorite) {
    vita2d_draw_fill_circle(x + s - 11, y + 11, 8, RGBA8(255, 255, 255, 255));
    vita2d_draw_fill_circle(x + s - 11, y + 11, 6, RGBA8(255, 196, 40, 255));
  }
  if (!selected)
    vita2d_draw_rectangle(x, y + s - 3, s, 3, RGBA8(0, 0, 0, 60));
  (void)acc;
}

static void draw_row(float dt) {
  g_tile_hit_count = 0;
  if (g_view_count == 0)
    return;
  float target = g_sel * (TILE + GAP);
  float k = fminf(1.0f, dt * 14.0f);
  g_offset += (target - g_offset) * k;
  float x = LEFT - g_offset;
  for (int i = 0; i < g_view_count; i++) {
    float want = i == g_sel ? TILE_SEL : TILE;
    g_tile_size[i] += (want - g_tile_size[i]) * k;
    float s = g_tile_size[i];
    if (x + s > -20 && x < SCREEN_W + 20) {
      draw_tile(&g_apps[g_view[i]], x, ROW_Y, s, i == g_sel);
      if (g_tile_hit_count < (int)(sizeof(g_tile_hits) / sizeof(g_tile_hits[0])))
        g_tile_hits[g_tile_hit_count++] = (Hit){x, ROW_Y, s, s, i};
    }
    x += s + GAP;
    if (x > SCREEN_W + 400)
      break;
  }
}

static void draw_info(void) {
  App *a = selected_app();
  if (!a) {
    const char *msg = g_count == 0 ? "Aucune application trouvée." : "Rien dans cette catégorie pour l'instant.";
    vita2d_pgf_draw_text(g_font, (int)LEFT, 300, RGBA8(255, 255, 255, 230), 1.3f, msg);
    if (g_count == 0)
      vita2d_pgf_draw_text(g_font, (int)LEFT, 336, RGBA8(200, 200, 210, 200), 0.85f,
                           "Active \"Enable Unsafe Homebrew\" dans les réglages HENkaku, puis Réglages > Rechercher.");
    g_play_hit = (Hit){0, 0, 0, 0, 0};
    g_fav_hit = g_play_hit;
    return;
  }
  draw_text_fit(LEFT, 300, RGBA8(255, 255, 255, 255), 1.6f, a->title, SCREEN_W - 2 * LEFT);

  char sub[128];
  if (a->last_played) {
    SceDateTime d;
    SceRtcTick tk = {a->last_played * 1000000ULL};
    SceRtcTick local;
    sceRtcConvertUtcToLocalTime(&tk, &local);
    sceRtcSetTick(&d, &local);
    snprintf(sub, sizeof(sub), "%s   ·   Dernière partie le %02d/%02d   ·   %s", apps_kind_label(a->kind),
             d.day, d.month, a->titleid);
  } else {
    snprintf(sub, sizeof(sub), "%s   ·   %s", apps_kind_label(a->kind), a->titleid);
  }
  vita2d_pgf_draw_text(g_font, (int)LEFT, 334, RGBA8(205, 208, 220, 220), 0.9f, sub);

  /* Play button */
  float bx = LEFT, by = 362, bw = 200, bh = 52;
  draw_rrect(bx, by, bw, bh, 26, RGBA8(255, 255, 255, 245));
  const char *play = "Jouer";
  vita2d_pgf_draw_text(g_font, (int)(bx + (bw - text_w(1.2f, play)) / 2), (int)(by + 35), RGBA8(10, 12, 20, 255),
                       1.2f, play);
  g_play_hit = (Hit){bx, by, bw, bh, 0};

  /* Favorite button */
  float fx = bx + bw + 16, fw = 220;
  draw_rrect(fx, by, fw, bh, 26, RGBA8(255, 255, 255, 50));
  const char *fav = a->favorite ? "Retirer des favoris" : "Ajouter aux favoris";
  vita2d_pgf_draw_text(g_font, (int)(fx + (fw - text_w(0.9f, fav)) / 2), (int)(by + 33),
                       RGBA8(255, 255, 255, 235), 0.9f, fav);
  g_fav_hit = (Hit){fx, by, fw, bh, 0};

  char count[32];
  snprintf(count, sizeof(count), "%d / %d", g_sel + 1, g_view_count);
  vita2d_pgf_draw_text(g_font, (int)(SCREEN_W - LEFT - text_w(0.9f, count)), 395, RGBA8(220, 220, 230, 200),
                       0.9f, count);
}

static void draw_hints(void) {
  char hints[200];
  snprintf(hints, sizeof(hints),
           "%s : Jouer      Triangle : Favori      Carré : Tri (%s)      L / R : Catégorie      Select : Réglages",
           g_confirm_label, sort_name(g_set.sort));
  vita2d_pgf_draw_text(g_font, (int)LEFT, 524, RGBA8(225, 225, 235, 190), 0.75f, hints);
}

static void draw_toast(uint64_t t) {
  if (t >= g_toast_until)
    return;
  int w = text_w(0.9f, g_toast);
  float x = (SCREEN_W - w) / 2.0f - 20;
  draw_rrect(x, 462, (float)w + 40, 36, 18, RGBA8(20, 22, 32, 230));
  vita2d_pgf_draw_text(g_font, (int)(x + 20), 486, RGBA8(255, 255, 255, 255), 0.9f, g_toast);
}

static void draw_settings(void) {
  vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 120));
  float px = 190, py = 70, pw = 580, ph = 410;
  draw_rrect(px, py, pw, ph, 18, RGBA8(18, 20, 30, 245));
  g_panel_hit = (Hit){px, py, pw, ph, 0};
  vita2d_pgf_draw_text(g_font, (int)(px + 28), (int)(py + 46), RGBA8(255, 255, 255, 255), 1.3f, "Réglages");

  const char *labels[SETTINGS_ITEMS] = {"Couleur", "Musique", "Volume", "Tri par défaut", "Fond d'écran perso",
                                        "Rechercher les applications"};
  for (int i = 0; i < SETTINGS_ITEMS; i++) {
    float iy = py + 70 + i * 46;
    bool sel = i == g_settings_item;
    if (sel)
      draw_rrect(px + 16, iy, pw - 32, 40, 10, accent_color(g_set.accent, 120));
    g_item_hits[i] = (Hit){px + 16, iy, pw - 32, 40, i};
    vita2d_pgf_draw_text(g_font, (int)(px + 32), (int)(iy + 27), RGBA8(255, 255, 255, 240), 0.95f, labels[i]);
    char val[64] = "";
    float vx = px + pw - 40;
    switch (i) {
      case 0:
        snprintf(val, sizeof(val), "<  %s  >", accent_name(g_set.accent));
        vita2d_draw_fill_circle(vx - text_w(0.95f, val) - 18, iy + 20, 8, accent_color(g_set.accent, 255));
        break;
      case 1:
        snprintf(val, sizeof(val), "%s (%d piste%s)", g_set.music ? "Activée" : "Désactivée", music_track_count(),
                 music_track_count() > 1 ? "s" : "");
        break;
      case 2: {
        float bw = 160, bx = vx - bw;
        vita2d_draw_rectangle(bx, iy + 17, bw, 6, RGBA8(255, 255, 255, 60));
        vita2d_draw_rectangle(bx, iy + 17, bw * g_set.volume / 10.0f, 6, RGBA8(255, 255, 255, 230));
        vita2d_draw_fill_circle(bx + bw * g_set.volume / 10.0f, iy + 20, 8, RGBA8(255, 255, 255, 255));
        break;
      }
      case 3:
        snprintf(val, sizeof(val), "<  %s  >", sort_name(g_set.sort));
        break;
      case 4:
        snprintf(val, sizeof(val), "%s", g_set.wallpaper ? "Oui" : "Non");
        break;
      case 5:
        snprintf(val, sizeof(val), "%s", g_confirm_label);
        break;
    }
    if (val[0])
      vita2d_pgf_draw_text(g_font, (int)(vx - text_w(0.95f, val)), (int)(iy + 27), RGBA8(220, 222, 232, 230),
                           0.95f, val);
  }
  vita2d_pgf_draw_text(g_font, (int)(px + 28), (int)(py + ph - 44), RGBA8(180, 182, 195, 220), 0.7f,
                       "Musique : fichiers .wav (16 bits) dans ux0:data/HZLAUNCH/music/");
  vita2d_pgf_draw_text(g_font, (int)(px + 28), (int)(py + ph - 22), RGBA8(180, 182, 195, 220), 0.7f,
                       "Fond d'écran : ux0:data/HZLAUNCH/wallpaper.png (960x544)");
}

static void draw_launching(const App *a) {
  vita2d_start_drawing();
  vita2d_clear_screen();
  draw_background();
  char msg[200];
  snprintf(msg, sizeof(msg), "Lancement de %s...", a->title);
  draw_text_fit(LEFT, 300, RGBA8(255, 255, 255, 255), 1.4f, msg, SCREEN_W - 2 * LEFT);
  vita2d_end_drawing();
  vita2d_swap_buffers();
  vita2d_wait_rendering_done();
}

/* ------------------------------------------------------------------ input */
typedef struct {
  uint64_t next;
  bool held;
} Repeat;

static bool repeat_fire(Repeat *r, bool down, uint64_t t) {
  if (!down) {
    r->held = false;
    return false;
  }
  if (!r->held) {
    r->held = true;
    r->next = t + 350 * 1000;
    return true;
  }
  if (t >= r->next) {
    r->next = t + 85 * 1000;
    return true;
  }
  return false;
}

typedef struct {
  bool down;
  float x0, y0, x, y;
} TouchState;

static void handle_tap(float x, float y) {
  if (g_settings_open) {
    if (!hit(&g_panel_hit, x, y)) {
      close_settings();
      return;
    }
    for (int i = 0; i < SETTINGS_ITEMS; i++) {
      if (hit(&g_item_hits[i], x, y)) {
        g_settings_item = i;
        settings_change(i, +1);
        return;
      }
    }
    return;
  }
  if (hit(&g_settings_hit, x, y)) {
    g_settings_open = true;
    g_settings_item = 0;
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
        launch_app(selected_app());
      else
        set_selection(g_tile_hits[i].id);
      return;
    }
  App *a = selected_app();
  if (a && hit(&g_play_hit, x, y)) {
    launch_app(a);
    return;
  }
  if (a && hit(&g_fav_hit, x, y))
    toggle_favorite(a);
}

static void handle_touch(TouchState *ts) {
  SceTouchData td;
  memset(&td, 0, sizeof(td));
  sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1);
  bool down = td.reportNum > 0;
  if (down) {
    float x = td.report[0].x * (float)SCREEN_W / 1920.0f;
    float y = td.report[0].y * (float)SCREEN_H / 1088.0f;
    if (!ts->down) {
      ts->down = true;
      ts->x0 = ts->x = x;
      ts->y0 = ts->y = y;
    } else {
      ts->x = x;
      ts->y = y;
    }
    return;
  }
  if (!ts->down)
    return;
  ts->down = false;
  float dx = ts->x - ts->x0, dy = ts->y - ts->y0;
  if (fabsf(dx) < 18 && fabsf(dy) < 18) {
    handle_tap(ts->x0, ts->y0);
  } else if (!g_settings_open && fabsf(dx) > 50 && fabsf(dx) > fabsf(dy)) {
    int steps = (int)lroundf(-dx / (TILE + GAP));
    if (steps == 0)
      steps = dx < 0 ? 1 : -1;
    set_selection(g_sel + steps);
  }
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
  }
}

int main(void) {
  vita2d_init();
  vita2d_set_clear_color(RGBA8(0, 0, 0, 255));
  g_font = vita2d_load_default_pgf();
  read_enter_button();
  sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
  sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

  ensure_dirs();
  settings_load(&g_set);

  /* First frame while the apps are scanned. */
  vita2d_start_drawing();
  vita2d_clear_screen();
  draw_backdrop();
  vita2d_pgf_draw_text(g_font, (int)LEFT, 290, RGBA8(255, 255, 255, 255), 1.5f, "Horizon Launcher");
  vita2d_pgf_draw_text(g_font, (int)LEFT, 324, RGBA8(210, 210, 220, 220), 0.9f, "Recherche des applications...");
  vita2d_end_drawing();
  vita2d_swap_buffers();

  g_wallpaper = vita2d_load_PNG_file(LAUNCHER_WALLPAPER);
  scan_apps();

  music_set_volume(g_set.volume);
  music_set_enabled(g_set.music);
  music_start();

  SceCtrlData pad, old_pad;
  memset(&old_pad, 0, sizeof(old_pad));
  Repeat rep_left = {0}, rep_right = {0}, rep_up = {0}, rep_down = {0};
  TouchState ts = {0};
  uint64_t last = now_us();

  for (;;) {
    uint64_t t = now_us();
    float dt = (float)(t - last) / 1000000.0f;
    if (dt > 0.1f)
      dt = 0.1f;
    last = t;

    memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(0, &pad, 1);
    unsigned int pressed = pad.buttons & ~old_pad.buttons;
    bool left = (pad.buttons & SCE_CTRL_LEFT) || pad.lx < 40;
    bool right = (pad.buttons & SCE_CTRL_RIGHT) || pad.lx > 215;
    bool up = (pad.buttons & SCE_CTRL_UP) || pad.ly < 40;
    bool down = (pad.buttons & SCE_CTRL_DOWN) || pad.ly > 215;
    bool fire_left = repeat_fire(&rep_left, left, t);
    bool fire_right = repeat_fire(&rep_right, right, t);
    bool fire_up = repeat_fire(&rep_up, up, t);
    bool fire_down = repeat_fire(&rep_down, down, t);

    if (g_settings_open) {
      if (fire_up)
        g_settings_item = (g_settings_item + SETTINGS_ITEMS - 1) % SETTINGS_ITEMS;
      if (fire_down)
        g_settings_item = (g_settings_item + 1) % SETTINGS_ITEMS;
      if (fire_left)
        settings_change(g_settings_item, -1);
      if (fire_right)
        settings_change(g_settings_item, +1);
      if (pressed & g_btn_confirm)
        settings_change(g_settings_item, +1);
      if (pressed & (g_btn_cancel | SCE_CTRL_SELECT | SCE_CTRL_START))
        close_settings();
    } else {
      if (fire_left)
        set_selection(g_sel - 1);
      if (fire_right)
        set_selection(g_sel + 1);
      if (pressed & SCE_CTRL_LTRIGGER)
        set_category((int)g_cat - 1);
      if (pressed & SCE_CTRL_RTRIGGER)
        set_category((int)g_cat + 1);
      if ((pressed & g_btn_confirm) && selected_app())
        launch_app(selected_app());
      if ((pressed & SCE_CTRL_TRIANGLE) && selected_app())
        toggle_favorite(selected_app());
      if (pressed & SCE_CTRL_SQUARE)
        cycle_sort();
      if (pressed & SCE_CTRL_SELECT) {
        g_settings_open = true;
        g_settings_item = 0;
      }
    }
    handle_touch(&ts);
    old_pad = pad;

    load_icons_step();
    update_background(t, dt);

    vita2d_start_drawing();
    vita2d_clear_screen();
    draw_background();
    draw_top_bar();
    draw_row(dt);
    draw_info();
    draw_hints();
    if (g_settings_open)
      draw_settings();
    draw_toast(t);
    vita2d_end_drawing();
    vita2d_swap_buffers();
    vita2d_wait_rendering_done();
    flush_free_queue();
  }

  /* not reached: the launcher leaves through sceKernelExitProcess() when it starts an app */
  music_stop();
  vita2d_fini();
  vita2d_free_pgf(g_font);
  return 0;
}
