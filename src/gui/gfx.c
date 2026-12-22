#include <SDL.h>
#include <string.h>
#include <stdlib.h>
#include "gfx.h"
#include "font8x16.h"

uint32_t cv[SW * SH];
int gfx_rotate180 = 1;
static SDL_Surface *screen;

int gfx_init(void)
{
	if (SDL_Init(SDL_INIT_VIDEO) < 0) return -1;
	screen = SDL_SetVideoMode(SW, SH, 32, SDL_SWSURFACE);
	if (!screen) return -1;
	SDL_ShowCursor(0);
	return 0;
}

void gfx_quit(void) { SDL_Quit(); }

/* The Miyoo panel is stored upside down: copy the canvas rotated by 180 degrees (as the stock Green does). */
void gfx_present(void)
{
	int y;
	if (!screen) return;
	if (SDL_MUSTLOCK(screen)) SDL_LockSurface(screen);
	for (y = 0; y < SH; y++) {
		uint32_t *src = cv + y * SW;
		uint32_t *dst = (uint32_t *)((uint8_t *)screen->pixels + (gfx_rotate180 ? SH - 1 - y : y) * screen->pitch);
		if (gfx_rotate180) {
			int x;
			for (x = 0; x < SW; x++) dst[SW - 1 - x] = src[x];
		} else memcpy(dst, src, SW * 4);
	}
	if (SDL_MUSTLOCK(screen)) SDL_UnlockSurface(screen);
	SDL_Flip(screen);
}

uint32_t mix(uint32_t a, uint32_t b, int t)
{
	int r = (int)((a >> 16) & 255) * (256 - t) + (int)((b >> 16) & 255) * t;
	int g = (int)((a >> 8) & 255) * (256 - t) + (int)((b >> 8) & 255) * t;
	int bl = (int)(a & 255) * (256 - t) + (int)(b & 255) * t;
	return ((uint32_t)(r >> 8) << 16) | ((uint32_t)(g >> 8) << 8) | (uint32_t)(bl >> 8);
}

void rect(int x, int y, int w, int h, uint32_t c)
{
	int i, j, x1 = x + w, y1 = y + h;
	if (x < 0) x = 0; if (y < 0) y = 0; if (x1 > SW) x1 = SW; if (y1 > SH) y1 = SH;
	for (j = y; j < y1; j++) for (i = x; i < x1; i++) cv[j * SW + i] = c;
}
void rect_out(int x, int y, int w, int h, int t, uint32_t c)
{
	rect(x, y, w, t, c); rect(x, y + h - t, w, t, c); rect(x, y, t, h, c); rect(x + w - t, y, t, h, c);
}
void blend(int x, int y, int w, int h, uint32_t c, int a)
{
	int i, j, x1 = x + w, y1 = y + h;
	if (x < 0) x = 0; if (y < 0) y = 0; if (x1 > SW) x1 = SW; if (y1 > SH) y1 = SH;
	for (j = y; j < y1; j++) for (i = x; i < x1; i++) cv[j * SW + i] = mix(cv[j * SW + i], c, a);
}
void disc(int cx, int cy, int r, uint32_t c)
{
	int x, y;
	for (y = -r; y <= r; y++) for (x = -r; x <= r; x++)
		if (x * x + y * y <= r * r + r / 2) { int px = cx + x, py = cy + y; if (px >= 0 && px < SW && py >= 0 && py < SH) cv[py * SW + px] = c; }
}
void ring(int cx, int cy, int r, int t, uint32_t c)
{
	int x, y, ri = (r - t) * (r - t);
	for (y = -r; y <= r; y++) for (x = -r; x <= r; x++) {
		int d = x * x + y * y;
		if (d <= r * r + r / 2 && d >= ri) { int px = cx + x, py = cy + y; if (px >= 0 && px < SW && py >= 0 && py < SH) cv[py * SW + px] = c; }
	}
}

void glyph(int x, int y, char ch, uint32_t fg, int s)
{
	const unsigned char *g;
	int r, c, a, b;
	if (ch < 32 || ch > 126) return;
	g = font8x16[ch - 32];
	for (r = 0; r < 16; r++)
		for (c = 0; c < 8; c++)
			if (g[r] & (0x80 >> c))
				for (a = 0; a < s; a++) for (b = 0; b < s; b++) {
					int px = x + c * s + b, py = y + r * s + a;
					if (px >= 0 && px < SW && py >= 0 && py < SH) cv[py * SW + px] = fg;
				}
}
int text_w(const char *s, int scale) { return (int)strlen(s) * 8 * scale; }
void text(int x, int y, const char *s, uint32_t fg, int scale)
{
	for (; *s; s++, x += 8 * scale) glyph(x, y, *s, fg, scale);
}
void text_c(int cx, int y, const char *s, uint32_t fg, int scale) { text(cx - text_w(s, scale) / 2, y, s, fg, scale); }
void text_r(int rx, int y, const char *s, uint32_t fg, int scale) { text(rx - text_w(s, scale), y, s, fg, scale); }
