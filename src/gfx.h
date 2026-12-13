// Horizon Launcher - drawing helpers
#pragma once

#include <vita2d.h>

extern vita2d_pgf *g_font;

/* Global UI opacity (0..1) multiplied into the helpers' colours: used by fades. */
extern float g_ui_alpha;

unsigned int col(int r, int g, int b, int a);  /* RGBA8 with a scaled by g_ui_alpha */
float ease_out_cubic(float t);
float ease_in_out_cubic(float t);
float approach(float v, float target, float speed, float dt); /* frame-rate independent smoothing */

void gfx_rrect(float x, float y, float w, float h, float r, unsigned int color);
void gfx_rrect_grad(float x, float y, float w, float h, float r, unsigned int top, unsigned int bottom);
void gfx_vgrad(float x, float y, float w, float h, unsigned int top, unsigned int bottom);
void gfx_hgrad(float x, float y, float w, float h, unsigned int left, unsigned int right);
void gfx_waves(float t, int r, int g, int b, float alpha);
void gfx_texture_rect(vita2d_texture *t, float x, float y, float w, float h, unsigned int tint);
void gfx_texture_cover(vita2d_texture *t, float zoom, float dx, float dy, unsigned int tint);

int gfx_text_w(float scale, const char *s);
void gfx_text(float x, float y, unsigned int color, float scale, const char *s);
void gfx_text_fit(float x, float y, unsigned int color, float scale, const char *s, float max_w);
void gfx_text_center(float cx, float y, unsigned int color, float scale, const char *s);
