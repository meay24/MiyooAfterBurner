#ifndef GFX_H
#define GFX_H
#include <stdint.h>
#define SW 640
#define SH 480
extern uint32_t cv[SW * SH];
extern int gfx_rotate180;

int  gfx_init(void);
void gfx_present(void);
void gfx_quit(void);
void rect(int x, int y, int w, int h, uint32_t c);
void rect_out(int x, int y, int w, int h, int t, uint32_t c);
void blend(int x, int y, int w, int h, uint32_t c, int alpha);      /* alpha 0..255 */
void disc(int cx, int cy, int r, uint32_t c);
void ring(int cx, int cy, int r, int t, uint32_t c);
void text(int x, int y, const char *s, uint32_t fg, int scale);
void text_c(int cx, int y, const char *s, uint32_t fg, int scale);
void text_r(int rx, int y, const char *s, uint32_t fg, int scale);
int  text_w(const char *s, int scale);
void glyph(int x, int y, char c, uint32_t fg, int scale);
uint32_t mix(uint32_t a, uint32_t b, int t256);                      /* t=0 -> a, 256 -> b */
#endif
