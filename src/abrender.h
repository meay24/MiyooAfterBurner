/* abrender.h - shared by the overlay (afterburner.c) and the settings app (abconfig.c):
 * configuration (parse/write), statistics history and the overlay renderer, so that the
 * preview in the settings app is drawn by exactly the same code as the real overlay.
 * License: GPLv3 (the font data in abfont_modern.h is Inter, SIL Open Font License 1.1). */
#ifndef ABRENDER_H
#define ABRENDER_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AB_NSTAT 5
#define AB_HIST 40               /* seconds of history kept for the graphs */
#define AB_MAXW 640
#define AB_MAXH 240
enum { ST_FPS, ST_LOW, ST_CPU, ST_RAM, ST_BAT };
static const char *const ab_stat_key[AB_NSTAT] = { "fps", "low", "cpu", "ram", "bat" };
static const char *const ab_stat_name[AB_NSTAT] = { "FPS", "1% Low", "CPU", "RAM", "Battery" };
static const char *const ab_pos_name[9] = { "tl", "tc", "tr", "ml", "mc", "mr", "bl", "bc", "br" };

typedef struct {
	int enabled, debug, rotate;          /* rotate: 180 (the Miyoo panel is stored upside down) or 0 */
	int hotkey, hk_mod, hk_key;          /* hold hk_mod, press hk_key (Linux input key codes) */
	int scale, pos, layout, font;        /* pos 0..8 = row * 3 + column; layout 0 stacked, 1 side by side; font 0 pixel, 1 modern */
	int show[AB_NSTAT], graph[AB_NSTAT];
	uint32_t color[AB_NSTAT];            /* 0xRRGGBB */
} AbCfg;

typedef struct {
	int val[AB_NSTAT];                   /* fps, 1% low, cpu %, ram %, battery % (500 = charging, -1 unknown) */
	int hist[AB_NSTAT][AB_HIST];
	int nh;
} AbStats;

static void ab_cfg_defaults(AbCfg *c)
{
	static const uint32_t col[AB_NSTAT] = { 0x4ADE80, 0xFBBF24, 0x38BDF8, 0xC084FC, 0xA3E635 };
	int i;

	memset(c, 0, sizeof *c);
	c->enabled = 1; c->debug = 1; c->rotate = 180;
	c->hotkey = 1; c->hk_mod = 1 /* KEY_ESC = MENU */; c->hk_key = 108 /* KEY_DOWN */;
	c->scale = 2; c->pos = 0; c->layout = 0; c->font = 0;
	for (i = 0; i < AB_NSTAT; i++) {
		c->show[i] = i != ST_BAT;
		c->graph[i] = 0;
		c->color[i] = col[i];
	}
}

/* parses one "key=value" line; returns 1 if the key was known */
static int ab_cfg_parse_line(AbCfg *c, const char *line)
{
	char key[24], val[24];
	int v, i;

	if (line[0] == '#' || sscanf(line, " %23[a-z_]=%23s", key, val) != 2)
		return 0;
	v = atoi(val);
	if (!strcmp(key, "enabled")) c->enabled = v != 0;
	else if (!strcmp(key, "debug")) c->debug = v != 0;
	else if (!strcmp(key, "rotate")) c->rotate = v == 0 ? 0 : 180;
	else if (!strcmp(key, "hotkey")) c->hotkey = v != 0;
	else if (!strcmp(key, "hotkey_mod")) { if (v > 0 && v < 256) c->hk_mod = v; }
	else if (!strcmp(key, "hotkey_key")) { if (v > 0 && v < 256) c->hk_key = v; }
	else if (!strcmp(key, "scale")) c->scale = v < 1 ? 1 : v > 4 ? 4 : v;
	else if (!strcmp(key, "layout")) c->layout = !strcmp(val, "side") || v == 1;
	else if (!strcmp(key, "font")) c->font = !strcmp(val, "modern") || v == 1;
	else if (!strcmp(key, "position")) {
		for (i = 0; i < 9; i++)
			if (!strcmp(val, ab_pos_name[i]))
				c->pos = i;
	} else {
		/* show_xxx / graph_xxx / color_xxx, plus the old low= cpu= ram= keys */
		for (i = 0; i < AB_NSTAT; i++) {
			char k[24];
			snprintf(k, sizeof k, "show_%s", ab_stat_key[i]);
			if (!strcmp(key, k)) { c->show[i] = v != 0; return 1; }
			snprintf(k, sizeof k, "graph_%s", ab_stat_key[i]);
			if (!strcmp(key, k)) { c->graph[i] = v != 0; return 1; }
			snprintf(k, sizeof k, "color_%s", ab_stat_key[i]);
			if (!strcmp(key, k)) { c->color[i] = (uint32_t)strtoul(val, NULL, 16) & 0xFFFFFF; return 1; }
			if (i != ST_FPS && i != ST_BAT && !strcmp(key, ab_stat_key[i])) { c->show[i] = v != 0; return 1; }
		}
		return 0;
	}
	return 1;
}

static void ab_cfg_write(const AbCfg *c, FILE *f)
{
	int i;

	fprintf(f, "# MiyooAfterBurner settings - edited by the MiyooAfterBurner app (you can also edit this by hand)\n");
	fprintf(f, "enabled=%d\n", c->enabled);
	fprintf(f, "# shortcut: hold hotkey_mod, press hotkey_key (Linux key codes: MENU=1 DOWN=108 UP=103 LEFT=105 RIGHT=106\n");
	fprintf(f, "#   A=57 B=29 X=42 Y=56 L1=18 R1=20 L2=15 R2=14 START=28 SELECT=97). hotkey=0 turns the shortcut off\n");
	fprintf(f, "hotkey=%d\nhotkey_mod=%d\nhotkey_key=%d\n", c->hotkey, c->hk_mod, c->hk_key);
	fprintf(f, "# position: tl tc tr / ml mc mr / bl bc br\nposition=%s\n", ab_pos_name[c->pos]);
	fprintf(f, "# layout: stacked or side;  font: pixel or modern;  scale: 1..4\n");
	fprintf(f, "layout=%s\nfont=%s\nscale=%d\n", c->layout ? "side" : "stacked", c->font ? "modern" : "pixel", c->scale);
	fprintf(f, "# per stat: show, graph (history graph) and colour (RRGGBB)\n");
	for (i = 0; i < AB_NSTAT; i++)
		fprintf(f, "show_%s=%d\ngraph_%s=%d\ncolor_%s=%06X\n", ab_stat_key[i], c->show[i], ab_stat_key[i], c->graph[i],
			ab_stat_key[i], c->color[i]);
	fprintf(f, "# the Miyoo screen is stored upside down in memory: 180 (default) or 0\nrotate=%d\n", c->rotate);
	fprintf(f, "# write ab.log next to this file (set to 0 once everything works)\ndebug=%d\n", c->debug);
}

static void ab_hist_push(AbStats *s)
{
	int i;

	for (i = 0; i < AB_NSTAT; i++) {
		int v = s->val[i] > 100 ? 100 : s->val[i] < 0 ? 0 : s->val[i];
		if (s->nh >= AB_HIST)
			memmove(s->hist[i], s->hist[i] + 1, (AB_HIST - 1) * sizeof(int));
		s->hist[i][s->nh >= AB_HIST ? AB_HIST - 1 : s->nh] = i == ST_FPS || i == ST_LOW ? s->val[i] : v;
	}
	if (s->nh < AB_HIST)
		s->nh++;
}

/* ================= fonts ================= */
#include "abfont_modern.h"

/* 5x7 pixel font: only the glyphs the overlay needs */
static const struct { char c; uint8_t r[7]; } ab_pf[] = {
	{'0',{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}}, {'1',{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
	{'2',{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}}, {'3',{0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}},
	{'4',{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}}, {'5',{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
	{'6',{0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}}, {'7',{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
	{'8',{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}}, {'9',{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
	{'F',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}}, {'P',{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
	{'S',{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}}, {'C',{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}},
	{'U',{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}}, {'R',{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
	{'A',{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}}, {'M',{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}},
	{'L',{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}}, {'O',{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}},
	{'W',{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}}, {'%',{0x18,0x19,0x02,0x04,0x08,0x13,0x03}},
	{'B',{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}}, {'T',{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
	{'H',{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}}, {'G',{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}},
	{'-',{0x00,0x00,0x00,0x1F,0x00,0x00,0x00}}, {'+',{0x00,0x04,0x04,0x1F,0x04,0x04,0x00}},
};

static const uint8_t *ab_pglyph(char c)
{
	unsigned i;
	for (i = 0; i < sizeof ab_pf / sizeof ab_pf[0]; i++)
		if (ab_pf[i].c == c)
			return ab_pf[i].r;
	return NULL;
}

/* ================= drawing surface ================= */
typedef struct { uint8_t *buf; int bpp, w, h; } AbSurf;      /* bpp = bytes per pixel: 4 (ARGB8888) or 2 (RGB565) */

static void ab_px(AbSurf *s, int x, int y, uint32_t rgb)
{
	if (x < 0 || y < 0 || x >= s->w || y >= s->h)
		return;
	if (s->bpp == 4)
		*(uint32_t *)(s->buf + ((size_t)y * s->w + x) * 4) = 0xFF000000u | rgb;
	else
		*(uint16_t *)(s->buf + ((size_t)y * s->w + x) * 2) =
			(uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x1F));
}

static void ab_rect(AbSurf *s, int x, int y, int w, int h, uint32_t rgb)
{
	int i, j;
	for (j = 0; j < h; j++)
		for (i = 0; i < w; i++)
			ab_px(s, x + i, y + j, rgb);
}

static uint32_t ab_mix(uint32_t bg, uint32_t fg, int a)       /* a: 0..255 */
{
	uint32_t r = (((bg >> 16) & 255) * (255 - a) + ((fg >> 16) & 255) * a) / 255;
	uint32_t g = (((bg >> 8) & 255) * (255 - a) + ((fg >> 8) & 255) * a) / 255;
	uint32_t b = ((bg & 255) * (255 - a) + (fg & 255) * a) / 255;
	return (r << 16) | (g << 8) | b;
}

#define AB_BG 0x101010u
#define AB_GRAPH_BG 0x232323u

static const AbFont *ab_mfont(int sc) { return &ab_modern[sc < 1 ? 0 : sc > 4 ? 3 : sc - 1]; }

static int ab_text_w(const AbCfg *c, int sc, const char *s)
{
	int w = 0;
	if (!c->font)
		return *s ? (int)strlen(s) * 6 * sc - sc : 0;
	for (; *s; s++)
		if (*s >= 32 && *s < 127)
			w += ab_mfont(sc)->g[*s - 32].adv;
	return w;
}

static int ab_text_h(const AbCfg *c, int sc) { return c->font ? ab_mfont(sc)->lh : 7 * sc; }

static void ab_text(AbSurf *s, const AbCfg *c, int sc, int x, int y, const char *str, uint32_t rgb)
{
	if (!c->font) {
		for (; *str; str++, x += 6 * sc) {
			const uint8_t *g = ab_pglyph(*str);
			int r, k;
			if (!g)
				continue;
			for (r = 0; r < 7; r++)
				for (k = 0; k < 5; k++)
					if (g[r] & (0x10 >> k))
						ab_rect(s, x + k * sc, y + r * sc, sc, sc, rgb);
		}
	} else {
		const AbFont *f = ab_mfont(sc);
		for (; *str; str++) {
			const AbGlyph *g;
			int i, j;
			if (*str < 32 || *str > 126)
				continue;
			g = &f->g[*str - 32];
			for (j = 0; j < g->h; j++)
				for (i = 0; i < g->w; i++) {
					int a = f->data[g->off + j * g->w + i];
					if (a > 8)
						ab_px(s, x + g->xo + i, y + g->yo + j, ab_mix(AB_BG, rgb, a));
				}
			x += g->adv;
		}
	}
}

/* ================= layout ================= */
typedef struct {
	int n, w, h, sc;
	struct { int st, x, y, vx, gx, gy, gw, gh, graph; char lab[12], val[8]; } it[AB_NSTAT];
} AbLayout;

static const char *ab_label(const AbCfg *c, int st)
{
	static const char *const px[AB_NSTAT] = { "FPS", "1% LOW", "CPU", "RAM", "BAT" };
	static const char *const md[AB_NSTAT] = { "FPS", "1% Low", "CPU", "RAM", "BAT" };
	return c->font ? md[st] : px[st];
}

static void ab_value(char *out, int st, int v)
{
	if (st == ST_BAT) {
		if (v > 100) snprintf(out, 8, "CHG");
		else if (v < 0) snprintf(out, 8, "--");
		else snprintf(out, 8, "%d%%", v);
	} else if (st == ST_FPS || st == ST_LOW) snprintf(out, 8, "%d", v > 999 ? 999 : v < 0 ? 0 : v);
	else snprintf(out, 8, "%d%%", v > 100 ? 100 : v < 0 ? 0 : v);
}

static int ab_value_field_w(const AbCfg *c, int sc, int st)   /* fixed width so the box never changes size */
{
	return ab_text_w(c, sc, st == ST_FPS || st == ST_LOW ? "000" : st == ST_BAT ? "100%" : "100%");
}

static void ab_layout_at(const AbCfg *c, const AbStats *s, int sc, AbLayout *L)
{
	int i, n = 0, pad = 3 * sc, th = ab_text_h(c, sc), pitch = th + 2 * sc, gap = 4 * sc;
	int gw = AB_HIST * sc, graph_any = 0, labw = 0, valw = 0, x, y;

	memset(L, 0, sizeof *L);
	L->sc = sc;
	for (i = 0; i < AB_NSTAT; i++)
		if (c->show[i]) {
			L->it[n].st = i;
			snprintf(L->it[n].lab, sizeof L->it[n].lab, "%s", ab_label(c, i));
			ab_value(L->it[n].val, i, s->val[i]);
			L->it[n].graph = c->graph[i];
			graph_any |= c->graph[i];
			n++;
		}
	L->n = n;
	if (!n)
		return;
	if (!c->layout) {                       /* stacked: label column, value column, graph column */
		for (i = 0; i < n; i++) {
			int w = ab_text_w(c, sc, L->it[i].lab), v = ab_value_field_w(c, sc, L->it[i].st);
			if (w > labw) labw = w;
			if (v > valw) valw = v;
		}
		for (i = 0; i < n; i++) {
			int vw = ab_text_w(c, sc, L->it[i].val);
			L->it[i].x = pad;
			L->it[i].y = pad + i * pitch;
			L->it[i].vx = pad + labw + gap + valw - vw;
			L->it[i].gx = pad + labw + gap + valw + gap;
			L->it[i].gy = L->it[i].y;
			L->it[i].gw = gw;
			L->it[i].gh = th;
		}
		L->w = pad + labw + gap + valw + (graph_any ? gap + gw : 0) + pad;
		L->h = pad + n * pitch - 2 * sc + pad;
	} else {                                 /* side by side: one cell per stat, graph under its text */
		int cellh = 0;
		x = pad;
		for (i = 0; i < n; i++) {
			int lw = ab_text_w(c, sc, L->it[i].lab), v = ab_value_field_w(c, sc, L->it[i].st);
			int vw = ab_text_w(c, sc, L->it[i].val), cw = lw + gap + v, h = th;
			if (L->it[i].graph) {
				if (gw > cw) cw = gw;
				h = th + 2 * sc + th;
			}
			L->it[i].x = x;
			L->it[i].y = pad;
			L->it[i].vx = x + lw + gap + v - vw;
			L->it[i].gx = x;
			L->it[i].gy = pad + th + 2 * sc;
			L->it[i].gw = cw;
			L->it[i].gh = th;
			if (h > cellh) cellh = h;
			x += cw + 2 * gap;
		}
		L->w = x - 2 * gap + pad;
		L->h = pad + cellh + pad;
	}
	(void)y;
}

/* Renders the overlay into buf (which holds AB_MAXW x AB_MAXH pixels of bpp bytes, stride = *ow).
 * Shrinks the size step by step if the chosen size does not fit the screen. Returns 1 if something was drawn. */
static int ab_render(const AbCfg *c, const AbStats *s, uint8_t *buf, int bpp, int *ow, int *oh)
{
	AbLayout L;
	AbSurf su;
	int sc, i;

	for (sc = c->scale; sc >= 1; sc--) {
		ab_layout_at(c, s, sc, &L);
		if (L.w <= AB_MAXW && L.h <= AB_MAXH)
			break;
	}
	if (sc < 1)
		ab_layout_at(c, s, 1, &L);
	*ow = *oh = 0;
	if (!L.n || L.w > AB_MAXW || L.h > AB_MAXH)
		return 0;
	su.buf = buf; su.bpp = bpp; su.w = L.w; su.h = L.h;
	ab_rect(&su, 0, 0, L.w, L.h, AB_BG);
	for (i = 0; i < L.n; i++) {
		int st = L.it[i].st, th = ab_text_h(c, L.sc);
		uint32_t col = c->color[st];
		int ty = L.it[i].y;
		ab_text(&su, c, L.sc, L.it[i].x, ty, L.it[i].lab, col);
		ab_text(&su, c, L.sc, L.it[i].vx, ty, L.it[i].val, col);
		if (L.it[i].graph) {
			int gx = L.it[i].gx, gy = L.it[i].gy, gw = L.it[i].gw, gh = L.it[i].gh, k, mx = 100;
			int bw = L.sc, n = s->nh;
			uint32_t dim = ab_mix(AB_GRAPH_BG, col, 110);
			if (st == ST_FPS || st == ST_LOW) {
				mx = 60;
				for (k = 0; k < n; k++)
					if (s->hist[st][k] > mx) mx = s->hist[st][k];
			}
			ab_rect(&su, gx, gy, gw, gh, AB_GRAPH_BG);
			for (k = 0; k < n; k++) {
				int v = s->hist[st][k], bh = v * gh / mx, x0 = gx + gw - (n - k) * bw;
				int cap = L.sc >= 3 ? 2 : 1;
				if (v > 0 && bh < 1) bh = 1;
				if (bh > gh) bh = gh;
				if (x0 < gx || bh <= 0)
					continue;
				ab_rect(&su, x0, gy + gh - bh, bw, bh, dim);
				ab_rect(&su, x0, gy + gh - bh, bw, bh < cap ? bh : cap, col);
			}
		}
		(void)th;
	}
	*ow = L.w; *oh = L.h;
	return 1;
}

/* top-left corner of a w x h box on a screen of xres x yres for position p (0..8), margin 4 */
static void ab_place(int p, int w, int h, int xres, int yres, int *x, int *y)
{
	int col = p % 3, row = p / 3;
	*x = col == 0 ? 4 : col == 1 ? (xres - w) / 2 : xres - w - 4;
	*y = row == 0 ? 4 : row == 1 ? (yres - h) / 2 : yres - h - 4;
}
#endif
