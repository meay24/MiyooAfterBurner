/* MiyooAfterBurner - tiny framebuffer overlay (FPS, 1% low, CPU, RAM) for the
 * Miyoo Mini / Mini Plus. LD_PRELOAD library, no threads, no allocations per
 * frame. It hooks the fbdev page flip (ioctl FBIOPAN_DISPLAY), which Onion's
 * SDL build issues once per frame, and draws a pre-rendered box into the page
 * that is about to be shown. Fallback: SDL_Flip when no page flips are seen.
 *
 * Build:  gcc -O2 -fPIC -shared -o afterburner.so afterburner.c -ldl
 * Use:    LD_PRELOAD=/path/afterburner.so <program>
 * License: GPLv3 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <alloca.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <linux/fb.h>
#include <linux/input.h>
#include "abrender.h"

#define APP_DIR "/mnt/SDCARD/App/MiyooAfterBurner"
#define CONF_DEFAULT APP_DIR "/afterburner.conf"
#define LOG_DEFAULT APP_DIR "/ab.log"
#define HIDDEN_DEFAULT APP_DIR "/hidden"   /* present = overlay hidden (survives reboots) */
#define RING 1024              /* frame times kept for the 1% low (about 15 s at 60 fps) */

/* ---- configuration (afterburner.conf: see abrender.h) ---- */
static AbCfg cfg;
static AbStats stats;
static time_t conf_mtime;
static int hidden, input_fd = -1, menu_held, daemon_up;

/* ---- state ---- */
static int  inited, fb_ok, bpp_bytes, disabled, conf_loaded, fb_fd = -1;
static int  best_src, depth, log_tick;          /* frame source priority: 3 pan, 2 fbput, 1 sdl */
static unsigned vis_yoff, last_put_y = ~0u;
static unsigned long n_src[5];
static int skip_gaps;          /* daemon: ignore long pauses when recording frame times */
static char self_path[256];
static int (*real_ioctl)(int, unsigned long, void *);
static uint8_t *fb_map;
static size_t   fb_len, line_len;
static unsigned xres, yres;

static uint32_t ring[RING];    /* frame times in microseconds */
static unsigned ring_n, ring_i;
static uint64_t last_frame_us, last_sample_us;
static unsigned frames_in_sec;
static int fps, low1, cpu_pct, ram_pct, bat_pct = -1;
static uint64_t prev_busy, prev_total;

static uint8_t box[AB_MAXW * AB_MAXH * 4];
static int box_w, box_h, box_x, box_y;
static int box_ready;

/* clock_gettime is looked up at run time: linking it directly would require
 * GLIBC_2.17, newer than what some firmware ships. */
static int (*p_clock_gettime)(int, struct timespec *);

static uint64_t now_us(void)
{
	struct timespec ts;
	struct timeval tv;

	if (!p_clock_gettime)
		p_clock_gettime = dlsym(RTLD_DEFAULT, "clock_gettime");
	if (p_clock_gettime && !p_clock_gettime(CLOCK_MONOTONIC, &ts))
		return (uint64_t)ts.tv_sec * 1000000u + ts.tv_nsec / 1000u;
	gettimeofday(&tv, NULL);
	return (uint64_t)tv.tv_sec * 1000000u + tv.tv_usec;
}

static void load_conf(void);

/* ---- diagnostic log (APP_DIR/ab.log, or $AB_LOG) ---- */
static void ab_log(const char *fmt, ...)
{
	char line[256];
	va_list ap;
	int n, fd;
	struct timespec ts = {0, 0};
	const char *path = getenv("AB_LOG");

	load_conf();
	if (!cfg.debug)
		return;
	n = snprintf(line, sizeof line, "[%d] ", (int)getpid());
	va_start(ap, fmt);
	n += vsnprintf(line + n, sizeof line - n - 2, fmt, ap);
	va_end(ap);
	(void)ts;
	line[n++] = '\n';
	if ((fd = open(path ? path : LOG_DEFAULT, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644)) >= 0) {
		if (write(fd, line, n) < 0) { /* ignore */ }
		close(fd);
	}
}

static void process_name(char *out, size_t len)
{
	int fd = open("/proc/self/comm", O_RDONLY);
	ssize_t n = fd >= 0 ? read(fd, out, len - 1) : -1;

	if (fd >= 0)
		close(fd);
	if (n < 0) n = 0;
	out[n] = 0;
	if (n && out[n - 1] == '\n')
		out[n - 1] = 0;
}

/* ---- box rendering (once per second, into a private buffer) ---- */
static void render_box(void)
{
	int w = 0, h = 0, x, y;

	stats.val[ST_FPS] = fps; stats.val[ST_LOW] = low1;
	stats.val[ST_CPU] = cpu_pct; stats.val[ST_RAM] = ram_pct; stats.val[ST_BAT] = bat_pct;
	if (!ab_render(&cfg, &stats, box, bpp_bytes, &w, &h)) {
		box_ready = 0;
		return;
	}
	box_w = w; box_h = h;
	/* position as the player sees it */
	ab_place(cfg.pos, w, h, (int)xres, (int)yres, &x, &y);
	box_x = x; box_y = y;
	if (cfg.rotate == 180) {
		/* framebuffer memory is the picture turned by 180 degrees: turn the box and mirror its place */
		size_t px = (size_t)box_w * box_h, a, b;
		for (a = 0, b = px - 1; a < b; a++, b--) {
			uint8_t tmp[4];
			memcpy(tmp, box + a * bpp_bytes, bpp_bytes);
			memcpy(box + a * bpp_bytes, box + b * bpp_bytes, bpp_bytes);
			memcpy(box + b * bpp_bytes, tmp, bpp_bytes);
		}
		box_x = (int)xres - box_x - box_w;
		box_y = (int)yres - box_y - box_h;
	}
	box_ready = 1;
}

/* ---- sampling ---- */
static void sample_system(void)
{
	char buf[512];
	int fd;
	ssize_t n;
	unsigned long long u, ni, s, id, io, ir, so, st;
	unsigned long total = 0, avail = 0;
	char *p;

	if (cfg.show[ST_CPU] && (fd = open("/proc/stat", O_RDONLY)) >= 0) {
		n = read(fd, buf, sizeof buf - 1);
		close(fd);
		if (n > 0) {
			buf[n] = 0;
			if (sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
				   &u, &ni, &s, &id, &io, &ir, &so, &st) == 8) {
				uint64_t idle = id + io, tot = u + ni + s + id + io + ir + so + st;
				uint64_t dt = tot - prev_total;
				if (prev_total && dt)
					cpu_pct = (int)(100 * (dt - (idle - prev_busy)) / dt);
				prev_total = tot;
				prev_busy = idle;      /* holds the idle counter */
			}
		}
	}
	if (cfg.show[ST_BAT]) {          /* Onion's batmon keeps the percentage in /tmp/percBat (500 = charging) */
		const char *bp = getenv("AB_BAT");
		int bf = open(bp ? bp : "/tmp/percBat", O_RDONLY | O_CLOEXEC);
		bat_pct = -1;
		if (bf >= 0) {
			ssize_t bn = read(bf, buf, 15);
			close(bf);
			if (bn > 0) { buf[bn] = 0; bat_pct = atoi(buf); }
		}
	}
	if (cfg.show[ST_RAM] && (fd = open("/proc/meminfo", O_RDONLY)) >= 0) {
		n = read(fd, buf, sizeof buf - 1);
		close(fd);
		if (n > 0) {
			buf[n] = 0;
			if ((p = strstr(buf, "MemTotal:"))) total = strtoul(p + 9, NULL, 10);
			if ((p = strstr(buf, "MemAvailable:"))) avail = strtoul(p + 13, NULL, 10);
			if (!avail) {
				unsigned long f = 0, b = 0, c = 0;
				if ((p = strstr(buf, "MemFree:"))) f = strtoul(p + 8, NULL, 10);
				if ((p = strstr(buf, "Buffers:"))) b = strtoul(p + 8, NULL, 10);
				if ((p = strstr(buf, "Cached:"))) c = strtoul(p + 7, NULL, 10);
				avail = f + b + c;
			}
			if (total)
				ram_pct = (int)(100 * (total - (avail > total ? total : avail)) / total);
		}
	}
	if (cpu_pct < 0) cpu_pct = 0;
	if (cpu_pct > 100) cpu_pct = 100;
}

/* average fps of the slowest 1% of frames (at least one frame) */
static int compute_low1(void)
{
	unsigned n = ring_n, k = (n + 99) / 100, i, j, got = 0;
	uint32_t worst[16];
	uint64_t sum = 0;

	if (n < 10)
		return fps;
	if (k > 16) k = 16;
	for (i = 0; i < n; i++) {
		uint32_t v = ring[i];
		if (got < k) {
			for (j = got++; j > 0 && worst[j - 1] < v; j--) worst[j] = worst[j - 1];
			worst[j] = v;
		} else if (v > worst[k - 1]) {
			for (j = k - 1; j > 0 && worst[j - 1] < v; j--) worst[j] = worst[j - 1];
			worst[j] = v;
		}
	}
	for (i = 0; i < got; i++)
		sum += worst[i];
	return sum ? (int)(1000000.0 * got / sum + 0.5) : fps;
}

/* ---- init ---- */
static void parse_conf(void)
{
	const char *path = getenv("AB_CONF");
	char line[96];
	struct stat st;
	FILE *f;

	ab_cfg_defaults(&cfg);
	path = path ? path : CONF_DEFAULT;
	if (stat(path, &st) == 0)
		conf_mtime = st.st_mtime;
	f = fopen(path, "r");
	if (!f)
		return;
	while (fgets(line, sizeof line, f))
		ab_cfg_parse_line(&cfg, line);
	fclose(f);
}

static void load_conf(void)
{
	if (conf_loaded)
		return;
	conf_loaded = 1;
	parse_conf();
	if (!cfg.enabled || getenv("AB_OFF"))     /* AB_OFF: the settings app itself must not get an overlay */
		disabled = 1;
}

/* the settings app rewrites the file: pick changes up within a second (everything except enabled) */
static void reload_conf_if_changed(void)
{
	const char *path = getenv("AB_CONF");
	struct stat st;

	if (stat(path ? path : CONF_DEFAULT, &st) == 0 && st.st_mtime != conf_mtime) {
		parse_conf();
		box_ready = 0;
		ab_log("config reloaded");
	}
}

static void init(void)
{
	struct fb_var_screeninfo vi;
	struct fb_fix_screeninfo fi;
	int fd;

	inited = 1;
	if (!real_ioctl)
		real_ioctl = dlsym(RTLD_NEXT, "ioctl");
	load_conf();
	if (disabled || !real_ioctl) {
		ab_log("init: disabled by config");
		return;
	}
	if ((fd = open(getenv("AB_FB") ? getenv("AB_FB") : "/dev/fb0", O_RDWR | O_CLOEXEC)) < 0) {
		ab_log("init: cannot open fb0");
		return;
	}
#ifdef AB_TEST
	if (getenv("AB_TEST_GEOM")) {
		unsigned w, h, b;
		sscanf(getenv("AB_TEST_GEOM"), "%u,%u,%u", &w, &h, &b);
		xres = w; yres = h; bpp_bytes = b / 8; line_len = (size_t)w * bpp_bytes;
		fb_len = line_len * h * 2;
		goto map;
	}
#endif
	if (real_ioctl(fd, FBIOGET_VSCREENINFO, &vi) || real_ioctl(fd, FBIOGET_FSCREENINFO, &fi)
	    || (vi.bits_per_pixel != 32 && vi.bits_per_pixel != 16)) {
		ab_log("init: unsupported fb (bpp %u)", vi.bits_per_pixel);
		close(fd);
		return;
	}
	xres = vi.xres; yres = vi.yres; bpp_bytes = vi.bits_per_pixel / 8;
	line_len = fi.line_length; fb_len = fi.smem_len;
#ifdef AB_TEST
map:
#endif
	fb_map = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (fb_map == MAP_FAILED) {
		fb_map = NULL;
		ab_log("init: mmap failed");
		close(fd);
		return;
	}
	fb_fd = fd;
	fb_ok = 1;
	ab_log("init: fb %ux%u %d bytes/px stride %zu len %zu", xres, yres, bpp_bytes, line_len, fb_len);
}

/* ---- coordination between the daemon and the in-process library ----
 * HEARTBEAT: touched once a second by a process whose library is drawing the overlay itself.
 * PIDFILE:   written by the daemon; while it is alive the daemon alone handles MENU + DOWN. */
#define HEARTBEAT_PATH "/tmp/.afterburner_active"
#define PIDFILE_PATH "/tmp/.afterburnd"

static void heartbeat(void)
{
	int fd = open(HEARTBEAT_PATH, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);

	if (fd >= 0) {
		if (pwrite(fd, "1", 1, 0) < 0) { /* mtime only */ }
		close(fd);
	}
}

static int heartbeat_fresh(void)
{
	struct stat st;

	return stat(HEARTBEAT_PATH, &st) == 0 && time(NULL) - st.st_mtime <= 2;
}

static int daemon_running(void)
{
	char buf[16];
	int fd = open(PIDFILE_PATH, O_RDONLY | O_CLOEXEC), pid;
	ssize_t n;

	if (fd < 0)
		return 0;
	n = read(fd, buf, sizeof buf - 1);
	close(fd);
	if (n <= 0)
		return 0;
	buf[n] = 0;
	pid = atoi(buf);
	return pid > 1 && kill(pid, 0) == 0;
}

/* ---- MENU + DOWN hotkey: read the input device without grabbing it ---- */
static const char *hidden_path(void)
{
	const char *p = getenv("AB_HIDDEN");
	return p ? p : HIDDEN_DEFAULT;
}

static void toggle_hidden(void)
{
	int fd;

	if (access(hidden_path(), F_OK) == 0)
		unlink(hidden_path());
	else if ((fd = open(hidden_path(), O_WRONLY | O_CREAT, 0644)) >= 0)
		close(fd);
	hidden = access(hidden_path(), F_OK) == 0;
	ab_log("overlay %s", hidden ? "hidden" : "shown");
}

/* while the settings app records a new shortcut it touches this file; the shortcut must not fire then */
#define CAPTURE_PATH "/tmp/.afterburner_capture"
static int capture_fresh(void)
{
	struct stat st;

	return stat(CAPTURE_PATH, &st) == 0 && time(NULL) - st.st_mtime <= 2;
}

static void poll_input(void)
{
	struct input_event ev[16];
	ssize_t n;
	unsigned i;
	const char *dev;
	int capturing;

	if (!cfg.hotkey)
		return;
	if (input_fd < 0) {
		if (input_fd == -2)
			return;
		dev = getenv("AB_INPUT") ? getenv("AB_INPUT") : "/dev/input/event0";
		input_fd = open(dev, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (input_fd < 0) {
			input_fd = -2;
			ab_log("hotkey: cannot open %s", dev);
			return;
		}
	}
	capturing = capture_fresh();
	while ((n = read(input_fd, ev, sizeof ev)) > 0)
		for (i = 0; i < (unsigned)n / sizeof ev[0]; i++) {
			if (ev[i].type != EV_KEY)
				continue;
			if (ev[i].code == cfg.hk_mod && ev[i].value != 2)
				menu_held = ev[i].value;
			else if (ev[i].code == cfg.hk_key && ev[i].value == 1 && menu_held && !capturing)
				toggle_hidden();
		}
}

/* ---- per-frame work ---- */
static void draw(unsigned yoff)
{
	int y;
	size_t row = (size_t)box_w * bpp_bytes;

	for (y = 0; y < box_h; y++) {
		size_t ofs = ((size_t)yoff + box_y + y) * line_len + (size_t)box_x * bpp_bytes;
		if (ofs + row > fb_len)
			return;
		memcpy(fb_map + ofs, box + (size_t)y * box_w * bpp_bytes, row);
	}
}

static void note_frame(uint64_t t)
{
	if (last_frame_us) {
		uint64_t dt = t - last_frame_us;
		if (!(skip_gaps && dt > 500000u)) {
			ring[ring_i] = dt > 1000000u ? 1000000u : (uint32_t)dt;
			ring_i = (ring_i + 1) % RING;
			if (ring_n < RING) ring_n++;
		}
	}
	last_frame_us = t;
	frames_in_sec++;
	if (!last_sample_us)
		last_sample_us = t;
}

/* once a second: fps, system load, 1% low, and a freshly drawn box. Returns 1 if the box changed. */
static int tick(uint64_t t, int allow_sparse)
{
	int sparse;

	if (!last_sample_us || t - last_sample_us < 1000000u)
		return 0;
	fps = (int)(frames_in_sec * 1000000.0 / (t - last_sample_us) + 0.5);
	/* a process that only flips the screen now and then (a pop-up, an OSD) is not a game */
	sparse = frames_in_sec < 3 && !allow_sparse;
	frames_in_sec = 0;
	last_sample_us = t;
	hidden = access(hidden_path(), F_OK) == 0;
	daemon_up = daemon_running();
	reload_conf_if_changed();
	if (sparse || hidden) {
		box_ready = 0;
		return 0;
	}
	sample_system();
	low1 = fps ? compute_low1() : 0;
	stats.val[ST_FPS] = fps; stats.val[ST_LOW] = low1;
	stats.val[ST_CPU] = cpu_pct; stats.val[ST_RAM] = ram_pct; stats.val[ST_BAT] = bat_pct;
	ab_hist_push(&stats);
	render_box();
	if (++log_tick % 10 == 1)
		ab_log("fps %d low %d cpu %d ram %d (pan %lu put %lu sdl %lu poll %lu)",
		       fps, low1, cpu_pct, ram_pct, n_src[3], n_src[2], n_src[1], n_src[4]);
	return 1;
}

#ifdef AB_DAEMON
/* ---- afterburnd: system-wide overlay for programs that are not hooked ----
 * Works like Onion's own OSD (keymon): a separate process that maps /dev/fb0 and paints into it.
 * It cannot see a program's frames, so it watches the screen instead: a frame is a change of the
 * displayed page (yoffset) or of a few dozen sampled pixels. It paints on every page after each
 * change and every 40 ms, and keeps quiet while an in-process library reports it draws by itself. */
static int real_ioctl_fn(int fd, unsigned long req, void *arg)
{
	return ioctl(fd, req, arg);
}

static volatile sig_atomic_t stop_flag;
static void on_signal(int n)
{
	(void)n;
	stop_flag = 1;
}

static uint32_t sample_hash(unsigned yoff)
{
	uint32_t h = 2166136261u;
	int i, j;

	for (j = 0; j < 6; j++)
		for (i = 0; i < 8; i++) {
			unsigned x = (unsigned)(i * xres / 8 + xres / 16), y = (unsigned)(j * yres / 6 + yres / 12);
			size_t ofs = ((size_t)yoff + y) * line_len + (size_t)x * bpp_bytes;
			uint32_t px;

			if (box_ready && (int)x >= box_x - 2 && (int)x < box_x + box_w + 2
			    && (int)y >= box_y - 2 && (int)y < box_y + box_h + 2)
				continue;       /* our own overlay */
			if (ofs + bpp_bytes > fb_len)
				continue;
			px = bpp_bytes == 4 ? *(volatile uint32_t *)(fb_map + ofs) : *(volatile uint16_t *)(fb_map + ofs);
			h = (h ^ px) * 16777619u;
		}
	return h;
}

static void draw_all_pages(unsigned visible)
{
	unsigned p, pages = yres && line_len ? (unsigned)(fb_len / (line_len * yres)) : 1;

	draw(visible);
	for (p = 0; p < pages; p++)
		if (p * yres != visible)
			draw(p * yres);
}

int main(void)
{
	struct fb_var_screeninfo vi;
	uint32_t prev_h = 0, h;
	unsigned prev_y = ~0u, y = 0;
	uint64_t t, last_change = 0, last_draw = 0;
	int changed, was_lib = 0, fd;

	load_conf();
	if (disabled)
		return 0;
	skip_gaps = 1;
	real_ioctl = real_ioctl_fn;
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	if ((fd = open(getenv("AB_PIDFILE") ? getenv("AB_PIDFILE") : PIDFILE_PATH, O_WRONLY | O_CREAT | O_TRUNC, 0644)) >= 0) {
		char b[16];
		int n = snprintf(b, sizeof b, "%d\n", (int)getpid());
		if (write(fd, b, n) < 0) { /* ignore */ }
		close(fd);
	}
	ab_log("daemon started");
	while (!stop_flag && !fb_ok) {
		init();
		if (!fb_ok) {
			inited = 0;
			sleep(2);
		}
	}
	last_sample_us = now_us();

	while (!stop_flag) {
		t = now_us();
		poll_input();
		if (heartbeat_fresh()) {        /* the in-process library draws; stay out of its way */
			was_lib = 1;
			usleep(100000);
			continue;
		}
		if (was_lib) {
			was_lib = 0;
			frames_in_sec = 0;
			last_sample_us = t;
			last_frame_us = 0;
			box_ready = 0;
		}
		y = 0;
		if (!real_ioctl(fb_fd, FBIOGET_VSCREENINFO, &vi)) {
			struct fb_fix_screeninfo fi;
			y = vi.yoffset;
			if (vi.xres != xres || vi.yres != yres || vi.bits_per_pixel / 8 != (unsigned)bpp_bytes) {
				if ((vi.bits_per_pixel == 32 || vi.bits_per_pixel == 16) && !real_ioctl(fb_fd, FBIOGET_FSCREENINFO, &fi)
				    && fi.smem_len <= fb_len) {
					xres = vi.xres; yres = vi.yres; bpp_bytes = vi.bits_per_pixel / 8;
					line_len = fi.line_length;
					box_ready = 0;
					ab_log("daemon: mode now %ux%u", xres, yres);
				}
			}
		}
		h = sample_hash(y);
		changed = y != prev_y || h != prev_h;
		prev_y = y;
		prev_h = h;
		if (changed) {
			note_frame(t);
			n_src[4]++;
			last_change = t;
		}
		if (tick(t, 1))
			last_draw = 0;
		if (box_ready && !hidden && (changed || t - last_draw >= 40000u)) {
			draw_all_pages(y);
			last_draw = t;
		}
		usleep(t - last_change > 2000000u ? 30000 : 3000);
	}
	unlink(getenv("AB_PIDFILE") ? getenv("AB_PIDFILE") : PIDFILE_PATH);
	return 0;
}
#endif /* AB_DAEMON */

#ifndef AB_DAEMON
static void frame(unsigned yoff, int src)
{
	if (src < best_src)
		return;
	if (src > best_src) {
		best_src = src;
		last_frame_us = 0;      /* restart timing on a better source */
	}
	n_src[src]++;
	if (n_src[src] == 1) {
		char comm[32];
		process_name(comm, sizeof comm);
		hidden = access(hidden_path(), F_OK) == 0;
		ab_log("'%s': frame source %d first seen (yoffset %u)", comm, src, yoff);
	}
	if (!daemon_up)
		poll_input();           /* otherwise the daemon owns the hotkey */
	note_frame(now_us());
	if (tick(now_us(), 0))
		heartbeat();            /* tells the daemon that this process draws the overlay itself */
	if (box_ready && !hidden)
		draw(yoff);
}

/* ---- hooks ---- */
int ioctl(int fd, unsigned long req, ...)
{
	va_list ap;
	void *arg;

	va_start(ap, req);
	arg = va_arg(ap, void *);
	va_end(ap);

	if (!real_ioctl && !(real_ioctl = dlsym(RTLD_NEXT, "ioctl")))
		return -1;
	/* every other ioctl (terminals etc.) passes straight through; the
	 * library only wakes up in a process that actually flips the framebuffer */
	if (req == FBIOPAN_DISPLAY || req == FBIOPUT_VSCREENINFO) {
		if (!inited)
			init();
		if (fb_ok && arg) {
			unsigned y = ((struct fb_var_screeninfo *)arg)->yoffset;
			if (req == FBIOPAN_DISPLAY) {
				vis_yoff = y;
				frame(y, 3);
			} else if (y != last_put_y) {
				/* some programs flip by changing yoffset with PUT_VSCREENINFO */
				if (last_put_y != ~0u) {
					vis_yoff = y;
					frame(y, 2);
				}
				last_put_y = y;
			}
		}
	}
	return real_ioctl(fd, req, arg);
}

/* SDL fallbacks: only count frames when no page flip is ever seen */
static void sdl_frame(void)
{
	if (!inited)
		init();
	if (fb_ok)
		frame(vis_yoff, 1);
}

#define SDL_HOOK(ret, name, decl, call)                                        \
	static ret (*real_##name) decl;                                        \
	ret name decl                                                          \
	{                                                                      \
		ret res_;                                                      \
		if (!real_##name && !(real_##name = dlsym(RTLD_NEXT, #name)))  \
			return (ret)-1;                                        \
		depth++;                                                       \
		res_ = real_##name call;                                       \
		if (--depth == 0)                                              \
			sdl_frame();                                           \
		return res_;                                                   \
	}

SDL_HOOK(int, SDL_Flip, (void *s), (s))                                       /* SDL 1.2 */
SDL_HOOK(int, SDL_UpdateWindowSurface, (void *w), (w))                         /* SDL 2 */
SDL_HOOK(int, SDL_RenderPresent, (void *r), (r))                               /* SDL 2 (void) */
SDL_HOOK(int, SDL_GL_SwapWindow, (void *w), (w))                               /* SDL 2 (void) */

/* ---- keep the overlay alive through scripts that reset LD_PRELOAD ----
 * Launch scripts often run "LD_PRELOAD=x ./emu" or export their own LD_PRELOAD.
 * When a process that already carries this library starts another program, the
 * library puts itself back into that program's LD_PRELOAD. */
static char ldbuf[1024];

static int has_self(const char *v)
{
	return v && strstr(v, "afterburner.so") != NULL;
}

static void find_self(void)
{
	Dl_info di;

	if (self_path[0])
		return;
	if (dladdr((void *)find_self, &di) && di.dli_fname && strlen(di.dli_fname) < sizeof self_path)
		strcpy(self_path, di.dli_fname);
}

static const char *getenv_in(char *const *envp)
{
	for (; envp && *envp; envp++)
		if (!strncmp(*envp, "LD_PRELOAD=", 11))
			return *envp + 11;
	return NULL;
}

/* returns envp itself, or a stack-allocated copy (caller passes storage) */
#define FIX_ENV(envp, out)                                                     \
	do {                                                                   \
		char *const *e_; size_t n_ = 0; int found_ = 0;                \
		out = (char *const *)(envp);                                   \
		load_conf();                                                   \
		find_self();                                                   \
		if (!disabled && self_path[0] && (envp)) {                     \
			for (e_ = (envp); *e_; e_++, n_++)                     \
				if (!strncmp(*e_, "LD_PRELOAD=", 11))          \
					found_ = 1;                            \
			if (!found_ || !has_self(getenv_in(envp))) {           \
				char **ne_ = alloca((n_ + 2) * sizeof *ne_);   \
				size_t i_, k_ = 0;                             \
				const char *old_ = getenv_in(envp);            \
				snprintf(ldbuf, sizeof ldbuf, "LD_PRELOAD=%s%s%s", \
					 self_path, old_ && *old_ ? ":" : "",  \
					 old_ ? old_ : "");                    \
				for (i_ = 0; i_ < n_; i_++)                    \
					if (strncmp((envp)[i_], "LD_PRELOAD=", 11)) \
						ne_[k_++] = (envp)[i_];        \
				ne_[k_++] = ldbuf;                             \
				ne_[k_] = NULL;                                \
				out = ne_;                                     \
			}                                                      \
		}                                                              \
	} while (0)

extern char **environ;

int execve(const char *path, char *const argv[], char *const envp[])
{
	static int (*real)(const char *, char *const *, char *const *);
	char *const *ne;

	if (!real && !(real = dlsym(RTLD_NEXT, "execve")))
		return -1;
	FIX_ENV(envp, ne);
	return real(path, argv, ne);
}

int execv(const char *path, char *const argv[])
{
	return execve(path, argv, environ);
}

int execvpe(const char *file, char *const argv[], char *const envp[])
{
	static int (*real)(const char *, char *const *, char *const *);
	char *const *ne;

	if (!real && !(real = dlsym(RTLD_NEXT, "execvpe")))
		return -1;
	FIX_ENV(envp, ne);
	return real(file, argv, ne);
}

int execvp(const char *file, char *const argv[])
{
	return execvpe(file, argv, environ);
}

int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *fa,
		const posix_spawnattr_t *attr, char *const argv[], char *const envp[])
{
	static int (*real)(pid_t *, const char *, const posix_spawn_file_actions_t *,
			   const posix_spawnattr_t *, char *const *, char *const *);
	char *const *ne;

	if (!real && !(real = dlsym(RTLD_NEXT, "posix_spawn")))
		return -1;
	FIX_ENV(envp, ne);
	return real(pid, path, fa, attr, argv, ne);
}

int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *fa,
		 const posix_spawnattr_t *attr, char *const argv[], char *const envp[])
{
	static int (*real)(pid_t *, const char *, const posix_spawn_file_actions_t *,
			   const posix_spawnattr_t *, char *const *, char *const *);
	char *const *ne;

	if (!real && !(real = dlsym(RTLD_NEXT, "posix_spawnp")))
		return -1;
	FIX_ENV(envp, ne);
	return real(pid, file, fa, attr, argv, ne);
}
#endif /* !AB_DAEMON */
