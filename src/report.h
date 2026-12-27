#ifndef NINJA_REPORT_H
#define NINJA_REPORT_H
#include <stddef.h>
#include <stdint.h>

#define REPORT_CAPACITY 16384
/* Stable layout visible to GDB. No raw memory or secrets are added by default. */
struct report {
    uint32_t length;
    uint32_t dropped;
    char text[REPORT_CAPACITY];
};
extern struct report ninja_report;
void report_reset(void);
void report_begin_crash(void);
void report_char(char c);
void report_str(const char *s);
void report_hex(uint64_t n);
void report_dec(uint64_t n);
#endif
