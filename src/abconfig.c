/* abconfig - settings app for MiyooAfterBurner (SDL 1.2, 640x480). Edits afterburner.conf; the overlay
 * (daemon and in-game library) picks the changes up within a second. The preview is drawn by the very
 * same renderer (abrender.h) as the real overlay. License: GPLv3 */
#define _GNU_SOURCE
#include <SDL.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "gui/gfx.h"
#include "abrender.h"

#define C_BG 0x14161Cu
#define C_PANEL 0x1E222Bu
#define C_SEL 0x2C3445u
#define C_TEXT 0xE8EAEFu
#define C_DIM 0x8A93A6u
#define C_ACC 0x4ADE80u

static AbCfg cfg;
static AbStats st;
static char appdir[512] = ".", conf_path[600];
static int quit_flag, dirty = 1, row, col, confirm_reset;
static int fullview, editing_color, edit_st, edit_ch, capture_step, capture_first;
static uint32_t capture_t0, now_ms;
static char toast_msg[64];
static uint32_t toast_until;

enum { R_ENABLED, R_HOTKEY, R_LAYOUT, R_FONT, R_SIZE, R_POS, R_STAT0, R_RESET = R_STAT0 + AB_NSTAT, R_N };

static const struct { int sdl, code; const char *name; } BTN[] = {
	{ SDLK_UP, 103, "UP" }, { SDLK_DOWN, 108, "DOWN" }, { SDLK_LEFT, 105, "LEFT" }, { SDLK_RIGHT, 106, "RIGHT" },
	{ SDLK_SPACE, 57, "A" }, { SDLK_LCTRL, 29, "B" }, { SDLK_LSHIFT, 42, "X" }, { SDLK_LALT, 56, "Y" },
	{ SDLK_e, 18, "L1" }, { SDLK_t, 20, "R1" }, { SDLK_TAB, 15, "L2" }, { SDLK_BACKSPACE, 14, "R2" },
	{ SDLK_RETURN, 28, "START" }, { SDLK_RCTRL, 97, "SELECT" }, { SDLK_ESCAPE, 1, "MENU" },
};
#define NBTN ((int)(sizeof BTN / sizeof BTN[0]))
static const char *code_name(int code)
{
	int i;
	for (i = 0; i < NBTN; i++) if (BTN[i].code == code) return BTN[i].name;
	return "?";
}

static const uint32_t PRESET[16] = { 0x4ADE80, 0xFBBF24, 0x38BDF8, 0xC084FC, 0xA3E635, 0xFFFFFF, 0xF87171, 0xFB923C,
	0xFACC15, 0x2DD4BF, 0x60A5FA, 0xF472B6, 0xE879F9, 0x94A3B8, 0x22D3EE, 0x34D399 };
static const char *const POSN[9] = { "Top left", "Top center", "Top right", "Middle left", "Center", "Middle right",
	"Bottom left", "Bottom center", "Bottom right" };

static void toast(const char *m) { snprintf(toast_msg, sizeof toast_msg, "%s", m); toast_until = now_ms + 2500; dirty = 1; }

/* ---------------------------------------------------------------- config file */
static void load_cfg(void)
{
	char line[96];
	FILE *f;
	ab_cfg_defaults(&cfg);
	if ((f = fopen(conf_path, "r"))) {
		while (fgets(line, sizeof line, f)) ab_cfg_parse_line(&cfg, line);
		fclose(f);
	}
}

static void save_cfg(void)
{
	char tmp[640];
	FILE *f;
	snprintf(tmp, sizeof tmp, "%s.tmp", conf_path);
	if (!(f = fopen(tmp, "w"))) { toast("Cannot write settings!"); return; }
	ab_cfg_write(&cfg, f);
	if (fclose(f) == 0) rename(tmp, conf_path); else toast("Cannot write settings!");
	dirty = 1;
}

static void daemon_ctl(const char *what)
{
	char cmd[700];
	if (getenv("AB_NODAEMON")) return;
	snprintf(cmd, sizeof cmd, "sh '%s/daemon.sh' %s", appdir, what);
	if (system(cmd)) { /* best effort */ }
}

/* tell the overlay daemon to keep quiet (we draw our own preview) / not to fire the shortcut while recording one */
static void touch_file(const char *p)
{
	int fd = open(p, O_WRONLY | O_CREAT, 0644);
	if (fd >= 0) { if (pwrite(fd, "1", 1, 0) < 0) { } close(fd); }
}

/* ---------------------------------------------------------------- fake statistics for the preview */
static uint32_t last_stat_ms;
static void step_stats(void)
{
	static int t;
	int fps = 60 - ((t % 9) == 4 ? 14 : 0) - ((t % 23) == 7 ? 25 : 0);
	t++;
	st.val[ST_FPS] = fps;
	st.val[ST_LOW] = fps - 8 - (t * 3) % 7;
	st.val[ST_CPU] = 45 + (int)(25 * sin(t * 0.7));
	st.val[ST_RAM] = 52 + (t / 5) % 6;
	st.val[ST_BAT] = 78;
	ab_hist_push(&st);
}

/* ---------------------------------------------------------------- drawing */
static uint8_t obuf[AB_MAXW * AB_MAXH * 4];

static void mock_scene(int x, int y, int w, int h, int s)   /* a pretend game screen, s = 1 or 2 (zoom out) */
{
	int j, i;
	for (j = 0; j < h; j++) {
		uint32_t c = mix(0x1B3A5C, 0x0B1424, j * 256 / h);
		for (i = 0; i < w; i++) cv[(y + j) * SW + x + i] = c;
	}
	rect(x, y + h * 3 / 4, w, h / 4, 0x2D5A27);
	rect(x + w / 5, y + h / 2, w / 8, h / 4, 0x8B5A2B);
	rect(x + w / 2, y + h * 3 / 5, w / 6, h * 3 / 20, 0xC8C8D0);
	rect(x + w * 3 / 4, y + h / 3, w / 10, h * 5 / 12, 0x6B4A8B);
	(void)s;
}

/* draws the overlay into the canvas: zoom 1 = real size, 2 = half size (box-filtered) */
static void draw_overlay(int ox, int oy, int sw, int sh, int zoom)
{
	int w, h, px, py, i, j;
	if (!ab_render(&cfg, &st, obuf, 4, &w, &h)) return;
	ab_place(cfg.pos, w, h, 640, 480, &px, &py);
	px = px * sw / 640; py = py * sh / 480;
	if (zoom == 1) {
		for (j = 0; j < h; j++) for (i = 0; i < w; i++)
			cv[(oy + py + j) * SW + ox + px + i] = ((uint32_t *)obuf)[j * w + i] & 0xFFFFFF;
	} else {
		for (j = 0; j < h / 2; j++) for (i = 0; i < w / 2; i++) {
			uint32_t *p = (uint32_t *)obuf;
			uint32_t a = p[2 * j * w + 2 * i], b = p[2 * j * w + 2 * i + 1], c = p[(2 * j + 1) * w + 2 * i], d = p[(2 * j + 1) * w + 2 * i + 1];
			uint32_t r = (((a >> 16) & 255) + ((b >> 16) & 255) + ((c >> 16) & 255) + ((d >> 16) & 255)) / 4;
			uint32_t g = (((a >> 8) & 255) + ((b >> 8) & 255) + ((c >> 8) & 255) + ((d >> 8) & 255)) / 4;
			uint32_t bl = ((a & 255) + (b & 255) + (c & 255) + (d & 255)) / 4;
			cv[(oy + py + j) * SW + ox + px + i] = (r << 16) | (g << 8) | bl;
		}
	}
}

static int row_y(int r) { return 48 + r * 26 + (r >= R_STAT0 ? 24 : 0); }

static void checkbox(int x, int y, int on, int sel)
{
	rect(x, y, 18, 18, sel ? C_ACC : C_DIM);
	rect(x + 2, y + 2, 14, 14, C_BG);
	if (on) rect(x + 4, y + 4, 10, 10, C_ACC);
}

static const char *const HELP[R_N][3] = {
	[R_ENABLED] = { "Turns the whole overlay on", "or off (menus, apps and games).", "" },
	[R_HOTKEY] = { "A: record a new shortcut.", "X: turn the shortcut off.", "Hold the 1st button, press the 2nd." },
	[R_LAYOUT] = { "Stacked: one stat per line.", "Side by side: one wide strip.", "" },
	[R_FONT] = { "Pixel: the retro 5x7 font.", "Modern: a clean sans-serif.", "" },
	[R_SIZE] = { "Overlay size 1-4 (it shrinks", "by itself if it would not fit).", "" },
	[R_POS] = { "Where the overlay sits on the", "screen. LEFT / RIGHT cycles", "through the nine spots." },
	[R_STAT0 + ST_FPS] = { "Frames per second.", "A: toggle / pick colour", "LEFT / RIGHT: move between columns" },
	[R_STAT0 + ST_LOW] = { "Average fps of the slowest 1%", "of frames (stutter indicator).", "LEFT / RIGHT: move between columns" },
	[R_STAT0 + ST_CPU] = { "CPU load of the whole system.", "", "LEFT / RIGHT: move between columns" },
	[R_STAT0 + ST_RAM] = { "Memory in use.", "", "LEFT / RIGHT: move between columns" },
	[R_STAT0 + ST_BAT] = { "Battery level (from Onion).", "CHG is shown while charging.", "LEFT / RIGHT: move between columns" },
	[R_RESET] = { "Restores every setting except", "ON/OFF. Press A twice.", "" },
};

static void draw_list(void)
{
	int r, y;
	char buf[64];
	for (r = 0; r < R_N; r++) {
		int sel = r == row;
		y = row_y(r);
		if (r == R_STAT0) {
			text(112 - 12, y - 22, "Show", C_DIM, 1); text(184 - 12, y - 22, "Graph", C_DIM, 1); text(246, y - 22, "Colour", C_DIM, 1);
		}
		rect(8, y, 296, 24, sel ? C_SEL : C_PANEL);
		if (sel) rect(8, y, 3, 24, C_ACC);
		switch (r) {
		case R_ENABLED: text(18, y + 4, "Overlay", C_TEXT, 1); snprintf(buf, sizeof buf, "%s", cfg.enabled ? "ON" : "OFF"); break;
		case R_HOTKEY:
			text(18, y + 4, "Shortcut", C_TEXT, 1);
			if (cfg.hotkey) snprintf(buf, sizeof buf, "%s + %s", code_name(cfg.hk_mod), code_name(cfg.hk_key)); else snprintf(buf, sizeof buf, "off");
			break;
		case R_LAYOUT: text(18, y + 4, "Layout", C_TEXT, 1); snprintf(buf, sizeof buf, "%s", cfg.layout ? "Side by side" : "Stacked"); break;
		case R_FONT: text(18, y + 4, "Font", C_TEXT, 1); snprintf(buf, sizeof buf, "%s", cfg.font ? "Modern" : "Pixel"); break;
		case R_SIZE: text(18, y + 4, "Size", C_TEXT, 1); snprintf(buf, sizeof buf, "%dx", cfg.scale); break;
		case R_POS: text(18, y + 4, "Position", C_TEXT, 1); snprintf(buf, sizeof buf, "%s", POSN[cfg.pos]); break;
		case R_RESET: text(18, y + 4, confirm_reset ? "Press A again to reset" : "Reset to defaults", confirm_reset ? 0xF87171 : C_DIM, 1); buf[0] = 0; break;
		default: {
			int s = r - R_STAT0;
			text(18, y + 4, ab_stat_name[s], C_TEXT, 1);
			checkbox(112, y + 3, cfg.show[s], sel && col == 0);
			checkbox(184, y + 3, cfg.graph[s], sel && col == 1);
			rect(244, y + 3, 52, 18, sel && col == 2 ? C_ACC : C_DIM);
			rect(246, y + 5, 48, 14, cfg.color[s]);
			buf[0] = 0;
		}
		}
		if (buf[0]) {
			uint32_t c = r == R_ENABLED ? (cfg.enabled ? C_ACC : 0xF87171) : C_TEXT;
			if (sel && r != R_ENABLED && r != R_HOTKEY) { snprintf(buf + strlen(buf), sizeof buf - strlen(buf), " >"); text_r(298, y + 4, buf, c, 1); text(298 - text_w(buf, 1) - 16, y + 4, "<", c, 1); }
			else text_r(298, y + 4, buf, c, 1);
		}
	}
}

static void draw_color_editor(void)
{
	int x = 100, y = 120, i;
	char buf[32];
	uint32_t c = cfg.color[edit_st];
	rect(x, y, 440, 240, 0x0B0D12); rect_out(x, y, 440, 240, 2, C_ACC);
	snprintf(buf, sizeof buf, "Colour: %s", ab_stat_name[edit_st]);
	text(x + 16, y + 12, buf, C_TEXT, 1);
	rect(x + 16, y + 40, 80, 40, c); rect_out(x + 16, y + 40, 80, 40, 1, C_DIM);
	snprintf(buf, sizeof buf, "#%06X", c);
	text(x + 112, y + 52, buf, C_TEXT, 1);
	for (i = 0; i < 3; i++) {
		int v = (c >> (16 - 8 * i)) & 255, by = y + 100 + i * 30;
		text(x + 16, by, i == 0 ? "R" : i == 1 ? "G" : "B", i == edit_ch ? C_ACC : C_DIM, 1);
		rect(x + 40, by + 3, 258, 10, 0x2A2F3A);
		rect(x + 41, by + 4, v, 8, i == 0 ? 0xE05555 : i == 1 ? 0x55E055 : 0x5588E0);
		if (i == edit_ch) rect_out(x + 38, by + 1, 262, 14, 1, C_ACC);
		snprintf(buf, sizeof buf, "%3d", v);
		text(x + 312, by, buf, C_TEXT, 1);
	}
	for (i = 0; i < 16; i++) rect(x + 16 + i * 23, y + 196, 20, 14, PRESET[i]);
	text(x + 16, y + 216, "U/D channel  L/R change  L1/R1 preset  A ok", C_DIM, 1);
}

static void draw_capture(void)
{
	char buf[64];
	rect(100, 150, 440, 150, 0x0B0D12); rect_out(100, 150, 440, 150, 2, C_ACC);
	text_c(320, 166, "Record new shortcut", C_TEXT, 1);
	if (capture_step == 1) text_c(320, 206, "Press the button you will HOLD", C_TEXT, 1);
	else {
		snprintf(buf, sizeof buf, "Holding %s - now press the 2nd button", code_name(capture_first));
		text_c(320, 206, buf, C_TEXT, 1);
	}
	snprintf(buf, sizeof buf, "(cancels by itself in %d s)", (int)((9999 - (now_ms - capture_t0)) / 1000) + 1);
	text_c(320, 250, buf, C_DIM, 1);
}

static void draw(void)
{
	int i;
	rect(0, 0, SW, SH, C_BG);
	if (fullview) {
		mock_scene(0, 0, 640, 480, 1);
		draw_overlay(0, 0, 640, 480, 1);
		{ int hy = cfg.pos >= 6 ? 0 : 456;       /* keep the hint off the overlay */
		rect(0, hy, 640, 24, 0x000000);
		text_c(320, hy + 4, "Real size preview - press any button", C_TEXT, 1); }
		gfx_present();
		return;
	}
	rect(0, 0, SW, 34, C_PANEL);
	text(12, 9, "MiyooAfterBurner", C_ACC, 1);
	text_r(628, 9, "settings save automatically", C_DIM, 1);
	draw_list();
	text(316, 46, "Preview (half size)", C_DIM, 1);
	rect_out(310, 62, 324, 244, 2, C_DIM);
	mock_scene(312, 64, 320, 240, 2);
	draw_overlay(312, 64, 320, 240, 2);
	rect(310, 316, 324, 112, C_PANEL);
	for (i = 0; i < 3; i++) text(318, 324 + i * 20, HELP[row][i], i == 2 ? C_DIM : C_TEXT, 1);
	rect(0, 452, SW, 28, C_PANEL);
	text(12, 458, "A change   X shortcut off   Y real size   B exit", C_DIM, 1);
	if (toast_until > now_ms) { rect(160, 392, 320, 28, 0x0B0D12); rect_out(160, 392, 320, 28, 1, C_ACC); text_c(320, 398, toast_msg, C_TEXT, 1); }
	if (editing_color) draw_color_editor();
	if (capture_step) draw_capture();
	gfx_present();
}

/* ---------------------------------------------------------------- input */
enum { K_NONE, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_A, K_B, K_X, K_Y, K_L1, K_R1, K_L2, K_R2, K_START, K_SELECT, K_MENU };
static int map_key(int s)
{
	switch (s) {
	case SDLK_UP: return K_UP; case SDLK_DOWN: return K_DOWN; case SDLK_LEFT: return K_LEFT; case SDLK_RIGHT: return K_RIGHT;
	case SDLK_SPACE: return K_A; case SDLK_LCTRL: return K_B; case SDLK_LSHIFT: return K_X; case SDLK_LALT: return K_Y;
	case SDLK_e: return K_L1; case SDLK_t: return K_R1; case SDLK_TAB: return K_L2; case SDLK_BACKSPACE: return K_R2;
	case SDLK_RETURN: return K_START; case SDLK_RCTRL: return K_SELECT; case SDLK_ESCAPE: return K_MENU;
	}
	return K_NONE;
}
static int wrap(int v, int d, int n) { v += d; return v < 0 ? n - 1 : v >= n ? 0 : v; }

static void key_capture(int sym)
{
	int i, code = 0;
	for (i = 0; i < NBTN; i++) if (BTN[i].sdl == sym) code = BTN[i].code;
	if (!code) return;
	if (capture_step == 1) { capture_first = code; capture_step = 2; capture_t0 = now_ms; return; }
	if (code == capture_first) { toast("Pick a different second button"); return; }
	cfg.hk_mod = capture_first; cfg.hk_key = code; cfg.hotkey = 1;
	capture_step = 0;
	save_cfg();
	{ char m[48]; snprintf(m, sizeof m, "Shortcut: %s + %s", code_name(cfg.hk_mod), code_name(cfg.hk_key)); toast(m); }
}

static void key_color(int k)
{
	uint32_t *c = &cfg.color[edit_st];
	int sh = 16 - 8 * edit_ch, v = (int)((*c >> sh) & 255), i;
	if (k == K_UP) edit_ch = wrap(edit_ch, -1, 3);
	else if (k == K_DOWN) edit_ch = wrap(edit_ch, 1, 3);
	else if (k == K_LEFT || k == K_RIGHT) {
		v += k == K_LEFT ? -8 : 8; if (v < 0) v = 0; if (v > 255) v = 255;
		*c = (*c & ~(255u << sh)) | ((uint32_t)v << sh); save_cfg();
	} else if (k == K_L1 || k == K_R1) {
		int cur = -1;
		for (i = 0; i < 16; i++) if (PRESET[i] == *c) cur = i;
		cur = cur < 0 ? 0 : wrap(cur, k == K_L1 ? -1 : 1, 16);
		*c = PRESET[cur]; save_cfg();
	} else if (k == K_A || k == K_B || k == K_START || k == K_MENU) editing_color = 0;
}

static void adjust(int d)       /* LEFT / RIGHT or A on a normal row */
{
	switch (row) {
	case R_ENABLED: cfg.enabled = !cfg.enabled; save_cfg(); daemon_ctl(cfg.enabled ? "start" : "stop"); break;
	case R_LAYOUT: cfg.layout = !cfg.layout; save_cfg(); break;
	case R_FONT: cfg.font = !cfg.font; save_cfg(); break;
	case R_SIZE: cfg.scale = wrap(cfg.scale - 1, d, 4) + 1; save_cfg(); break;
	case R_POS: cfg.pos = wrap(cfg.pos, d, 9); save_cfg(); break;
	}
}

static void on_key(int k, int sym)
{
	dirty = 1;
	if (fullview) { fullview = 0; return; }
	if (capture_step) { key_capture(sym); return; }
	if (editing_color) { key_color(k); return; }
	if (k != K_A) confirm_reset = 0;
	switch (k) {
	case K_UP: row = wrap(row, -1, R_N); break;
	case K_DOWN: row = wrap(row, 1, R_N); break;
	case K_LEFT: case K_RIGHT:
		if (row >= R_STAT0 && row < R_RESET) col = wrap(col, k == K_LEFT ? -1 : 1, 3) , col = k == K_LEFT ? (col == 2 ? 0 : col) : (col == 0 ? 2 : col);
		else adjust(k == K_LEFT ? -1 : 1);
		break;
	case K_A:
		if (row == R_HOTKEY) { capture_step = 1; capture_t0 = now_ms; }
		else if (row == R_RESET) {
			if (!confirm_reset) confirm_reset = 1;
			else { int en = cfg.enabled; ab_cfg_defaults(&cfg); cfg.enabled = en; save_cfg(); confirm_reset = 0; toast("Settings reset"); }
		} else if (row >= R_STAT0) {
			int s = row - R_STAT0;
			if (col == 0) cfg.show[s] = !cfg.show[s];
			else if (col == 1) cfg.graph[s] = !cfg.graph[s];
			else { editing_color = 1; edit_st = s; edit_ch = 0; }
			save_cfg();
		} else adjust(1);
		break;
	case K_X: if (row == R_HOTKEY) { cfg.hotkey = 0; save_cfg(); toast("Shortcut turned off"); } break;
	case K_Y: fullview = 1; break;
	case K_B: case K_MENU: quit_flag = 1; break;
	}
}

int main(int argc, char **argv)
{
	char *sl;
	int held[16] = { 0 }, i;
	uint32_t last_draw = 0, last_beat = 0;

	if (argc > 0 && (sl = strrchr(argv[0], '/'))) { size_t n = (size_t)(sl - argv[0]); if (n >= sizeof appdir) n = sizeof appdir - 1; memcpy(appdir, argv[0], n); appdir[n] = 0; }
	if (getenv("AB_DIR")) snprintf(appdir, sizeof appdir, "%s", getenv("AB_DIR"));
	snprintf(conf_path, sizeof conf_path, "%s", getenv("AB_CONF") ? getenv("AB_CONF") : "");
	if (!conf_path[0]) snprintf(conf_path, sizeof conf_path, "%s/afterburner.conf", appdir);
	load_cfg();
	if (gfx_init()) { fprintf(stderr, "SDL init failed\n"); return 1; }
	SDL_EnableKeyRepeat(350, 90);
	for (i = 0; i < AB_HIST; i++) step_stats();
	while (!quit_flag) {
		SDL_Event e;
		now_ms = SDL_GetTicks();
		while (SDL_PollEvent(&e)) {
			if (e.type == SDL_QUIT) quit_flag = 1;
			else if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
				int k = map_key(e.key.keysym.sym);
				if (!k) continue;
				if (e.type == SDL_KEYUP) { held[k] = 0; continue; }
				if (held[k] && !(k >= K_UP && k <= K_RIGHT)) continue;
				held[k] = 1;
				on_key(k, e.key.keysym.sym);
			}
		}
		if (capture_step && now_ms - capture_t0 > 10000) { capture_step = 0; toast("Cancelled"); }
		if (now_ms - last_stat_ms >= 1000) { last_stat_ms = now_ms; step_stats(); dirty = 1; }
		if (now_ms - last_beat >= 500) {        /* keep the overlay daemon quiet; no shortcut while recording one */
			last_beat = now_ms;
			if (!getenv("AB_NODAEMON")) { touch_file("/tmp/.afterburner_active"); if (capture_step) touch_file("/tmp/.afterburner_capture"); }
		}
		if (dirty || now_ms - last_draw >= 250) { draw(); dirty = 0; last_draw = now_ms; }
		SDL_Delay(15);
	}
	if (!getenv("AB_NODAEMON")) { unlink("/tmp/.afterburner_active"); unlink("/tmp/.afterburner_capture"); }
	gfx_quit();
	return 0;
}
