// Horizon Launcher - drawing helpers built on vita2d (vertex-coloured shapes for smooth gradients)
#include "gfx.h"
#include "common.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

vita2d_pgf *g_font;
float g_ui_alpha = 1.0f;

unsigned int col(int r, int g, int b, int a) {
  int aa = (int)((float)a * g_ui_alpha);
  if (aa < 0)
    aa = 0;
  if (aa > 255)
    aa = 255;
  return RGBA8(r, g, b, aa);
}

float ease_out_cubic(float t) {
  if (t <= 0)
    return 0;
  if (t >= 1)
    return 1;
  float u = 1 - t;
  return 1 - u * u * u;
}

float ease_in_out_cubic(float t) {
  if (t <= 0)
    return 0;
  if (t >= 1)
    return 1;
  return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2;
}

float approach(float v, float target, float speed, float dt) {
  float k = 1.0f - expf(-speed * dt);
  return v + (target - v) * k;
}

static vita2d_color_vertex *verts(int n) {
  return (vita2d_color_vertex *)vita2d_pool_memalign((unsigned int)(n * sizeof(vita2d_color_vertex)),
                                                     sizeof(vita2d_color_vertex));
}

static void set_v(vita2d_color_vertex *v, float x, float y, unsigned int c) {
  v->x = x;
  v->y = y;
  v->z = 0.5f;
  v->color = c;
}

static unsigned int lerp_color(unsigned int a, unsigned int b, float t) {
  int ar = a & 0xFF, ag = (a >> 8) & 0xFF, ab = (a >> 16) & 0xFF, aa = (a >> 24) & 0xFF;
  int br = b & 0xFF, bg = (b >> 8) & 0xFF, bb = (b >> 16) & 0xFF, ba = (b >> 24) & 0xFF;
  return RGBA8((int)(ar + (br - ar) * t), (int)(ag + (bg - ag) * t), (int)(ab + (bb - ab) * t),
               (int)(aa + (ba - aa) * t));
}

#define CORNER_SEGS 6

void gfx_rrect_grad(float x, float y, float w, float h, float r, unsigned int top, unsigned int bottom) {
  if (w <= 0 || h <= 0)
    return;
  if (r * 2 > h)
    r = h / 2;
  if (r * 2 > w)
    r = w / 2;
  int n = 2 + 4 * (CORNER_SEGS + 1);
  vita2d_color_vertex *v = verts(n);
  if (!v)
    return;
  int k = 0;
  set_v(&v[k++], x + w / 2, y + h / 2, lerp_color(top, bottom, 0.5f));
  const float cx[4] = {x + w - r, x + r, x + r, x + w - r};
  const float cy[4] = {y + r, y + r, y + h - r, y + h - r};
  for (int c = 0; c < 4; c++) {
    for (int i = 0; i <= CORNER_SEGS; i++) {
      float a = (float)(c * 90 + i * 90 / CORNER_SEGS) * (float)M_PI / 180.0f;
      float px = cx[c] + cosf(a) * r;
      float py = cy[c] - sinf(a) * r;
      set_v(&v[k++], px, py, lerp_color(top, bottom, (py - y) / h));
    }
  }
  v[k] = v[1]; /* close the fan */
  k++;
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_FAN, v, (size_t)k);
}

void gfx_rrect(float x, float y, float w, float h, float r, unsigned int color) {
  gfx_rrect_grad(x, y, w, h, r, color, color);
}

void gfx_vgrad(float x, float y, float w, float h, unsigned int top, unsigned int bottom) {
  vita2d_color_vertex *v = verts(4);
  if (!v)
    return;
  set_v(&v[0], x, y, top);
  set_v(&v[1], x + w, y, top);
  set_v(&v[2], x, y + h, bottom);
  set_v(&v[3], x + w, y + h, bottom);
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, 4);
}

void gfx_hgrad(float x, float y, float w, float h, unsigned int left, unsigned int right) {
  vita2d_color_vertex *v = verts(4);
  if (!v)
    return;
  set_v(&v[0], x, y, left);
  set_v(&v[1], x + w, y, right);
  set_v(&v[2], x, y + h, left);
  set_v(&v[3], x + w, y + h, right);
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, v, 4);
}

/* One soft ribbon: bright along its centre line, fading to nothing above and below. */
static void ribbon(float t, float base, float amp1, float f1, float s1, float amp2, float f2, float s2,
                   float phase, float thick, int r, int g, int b, float alpha) {
  enum { STEP = 16, N = SCREEN_W / STEP + 3 };
  vita2d_color_vertex *up = verts(N * 2);
  vita2d_color_vertex *dn = verts(N * 2);
  vita2d_color_vertex *line = verts(N * 2);
  if (!up || !dn || !line)
    return;
  int a_mid = (int)(alpha * 255.0f * g_ui_alpha);
  int a_line = (int)(alpha * 1.6f * 255.0f * g_ui_alpha);
  if (a_line > 255)
    a_line = 255;
  for (int i = 0; i < N; i++) {
    float x = (float)(i * STEP - STEP);
    float yc = base + amp1 * sinf(x * f1 + t * s1 + phase) + amp2 * sinf(x * f2 - t * s2 + phase * 1.7f);
    float th = thick * (0.65f + 0.35f * sinf(x * 0.0045f + t * 0.35f + phase));
    unsigned int clear = RGBA8(r, g, b, 0);
    unsigned int mid = RGBA8(r, g, b, a_mid);
    set_v(&up[i * 2], x, yc - th, clear);
    set_v(&up[i * 2 + 1], x, yc, mid);
    set_v(&dn[i * 2], x, yc, mid);
    set_v(&dn[i * 2 + 1], x, yc + th, clear);
    set_v(&line[i * 2], x, yc - 0.8f, RGBA8(255, 255, 255, a_line));
    set_v(&line[i * 2 + 1], x, yc + 0.8f, RGBA8(255, 255, 255, a_line));
  }
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, up, N * 2);
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, dn, N * 2);
  vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, line, N * 2);
}

void gfx_waves(float t, int r, int g, int b, float alpha) {
  if (alpha <= 0.01f)
    return;
  int lr = (r + 255) / 2, lg = (g + 255) / 2, lb = (b + 255) / 2;
  ribbon(t, 430, 26, 0.0062f, 0.45f, 12, 0.013f, 0.70f, 0.0f, 46, r, g, b, 0.26f * alpha);
  ribbon(t, 452, 20, 0.0050f, 0.33f, 10, 0.017f, 0.55f, 2.1f, 34, lr, lg, lb, 0.18f * alpha);
  ribbon(t, 470, 30, 0.0040f, 0.27f, 8, 0.011f, 0.85f, 4.0f, 60, r, g, b, 0.14f * alpha);
  ribbon(t, 410, 14, 0.0075f, 0.52f, 6, 0.021f, 0.40f, 5.3f, 22, 255, 255, 255, 0.08f * alpha);
}

void gfx_texture_rect(vita2d_texture *t, float x, float y, float w, float h, unsigned int tint) {
  float tw = (float)vita2d_texture_get_width(t), th = (float)vita2d_texture_get_height(t);
  if (tw < 1 || th < 1)
    return;
  vita2d_draw_texture_tint_scale(t, x, y, w / tw, h / th, tint);
}

void gfx_texture_cover(vita2d_texture *t, float zoom, float dx, float dy, unsigned int tint) {
  float w = (float)vita2d_texture_get_width(t), h = (float)vita2d_texture_get_height(t);
  if (w < 1 || h < 1)
    return;
  float s = fmaxf(SCREEN_W / w, SCREEN_H / h) * zoom;
  vita2d_draw_texture_tint_scale(t, (SCREEN_W - w * s) / 2 + dx, (SCREEN_H - h * s) / 2 + dy, s, s, tint);
}

int gfx_text_w(float scale, const char *s) {
  return vita2d_pgf_text_width(g_font, scale, s);
}

void gfx_text(float x, float y, unsigned int color, float scale, const char *s) {
  vita2d_pgf_draw_text(g_font, (int)x, (int)y, color, scale, s);
}

void gfx_text_center(float cx, float y, unsigned int color, float scale, const char *s) {
  gfx_text(cx - gfx_text_w(scale, s) / 2.0f, y, color, scale, s);
}

void gfx_text_fit(float x, float y, unsigned int color, float scale, const char *s, float max_w) {
  if (gfx_text_w(scale, s) <= max_w) {
    gfx_text(x, y, color, scale, s);
    return;
  }
  char buf[192];
  size_t n = strlen(s);
  if (n >= sizeof(buf) - 4)
    n = sizeof(buf) - 4;
  while (n > 0) {
    n--;
    while (n > 0 && (((unsigned char)s[n]) & 0xC0) == 0x80)
      n--;
    memcpy(buf, s, n);
    strcpy(buf + n, "...");
    if (gfx_text_w(scale, buf) <= max_w)
      break;
  }
  if (n == 0)
    strcpy(buf, "...");
  gfx_text(x, y, color, scale, buf);
}
