#include "report.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
int main(void) {
    report_reset();
    assert(ninja_report.length==0 && ninja_report.text[0]==0);
    report_str("Ninja-OS\n");report_hex(UINT64_MAX);report_char('\n');report_dec(UINT64_MAX);
    assert(!strcmp(ninja_report.text,"Ninja-OS\n0xFFFFFFFFFFFFFFFF\n18446744073709551615"));
    report_reset();report_hex(0);report_char(' ');report_dec(0);
    assert(!strcmp(ninja_report.text,"0x0000000000000000 0"));
    report_reset();
    for(unsigned i=0;i<REPORT_CAPACITY+10;i++)report_char('A');
    assert(ninja_report.length==REPORT_CAPACITY-1 && ninja_report.dropped==11);
    assert(ninja_report.text[ninja_report.length]==0);
    report_begin_crash();
    assert(ninja_report.length==REPORT_CAPACITY-2048);
    assert(ninja_report.text[ninja_report.length]==0 && ninja_report.dropped==2058);
    report_str("PANIC");assert(!strcmp(ninja_report.text+REPORT_CAPACITY-2048,"PANIC"));
    assert(ninja_report.length==REPORT_CAPACITY-2048+5);
    report_reset();assert(ninja_report.length==0 && ninja_report.dropped==0);
    puts("PASS: crash report formatting, reset, overflow and panic reservation");
    return 0;
}
