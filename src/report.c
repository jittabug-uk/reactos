#include "report.h"
/* Retain a prefix of bounded early-boot output. A full report never overruns. */
struct report ninja_report;
void report_reset(void) {
    ninja_report.length = 0;
    ninja_report.dropped = 0;
    ninja_report.text[0] = 0;
}
void report_char(char c) {
    if (ninja_report.length < REPORT_CAPACITY - 1) {
        ninja_report.text[ninja_report.length++] = c;
        ninja_report.text[ninja_report.length] = 0;
    } else if (ninja_report.dropped != UINT32_MAX) {
        ninja_report.dropped++;
    }
}
void report_str(const char *s) {
    while (*s) report_char(*s++);
}
void report_hex(uint64_t n) {
    static const char digits[] = "0123456789ABCDEF";
    report_str("0x");
    for (int i=60;i>=0;i-=4) report_char(digits[(n>>i)&15]);
}
void report_dec(uint64_t n) {
    char buf[20]; unsigned len=0;
    do {buf[len++] = '0' + n%10; n/=10;} while (n);
    while(len) report_char(buf[--len]);
}
void report_begin_crash(void) {
    const uint32_t maximum = REPORT_CAPACITY - 2048;
    if(ninja_report.length>maximum) {
        uint32_t cut=ninja_report.length-maximum;
        ninja_report.dropped = (UINT32_MAX-ninja_report.dropped<cut)
            ? UINT32_MAX : ninja_report.dropped+cut;
        ninja_report.length=maximum;
        ninja_report.text[maximum]=0;
    }
}
