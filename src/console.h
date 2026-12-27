#ifndef NINJA_CONSOLE_H
#define NINJA_CONSOLE_H
#include <stdint.h>
void console_init(uint64_t addr, uint32_t pitch, uint32_t w, uint32_t h,
                  uint8_t bpp, uint8_t type, const uint8_t *rgb, int boot_efi);
void console_char(char c);
void console_clear(void);
#endif
