#ifndef NINJA_CONSOLE_H
#define NINJA_CONSOLE_H
#include <stdint.h>
void console_init(uint64_t addr, uint32_t pitch, uint32_t w, uint32_t h,
                  uint8_t bpp, uint8_t type, const uint8_t *rgb, int boot_efi);
void console_char(char c);
void console_clear(void);
int console_splash_begin(void);
void console_splash_progress(unsigned completed, unsigned total, const char *status);
int console_graphics_size(unsigned *w,unsigned *h);
uint8_t console_glyph_row(char c,unsigned row);
int console_present_rect(const uint32_t *image,unsigned w,unsigned h,
                         unsigned x,unsigned y,unsigned rw,unsigned rh);
int console_present(const uint32_t *image,unsigned w,unsigned h);
#endif
