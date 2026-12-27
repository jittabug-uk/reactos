#ifndef NINJA_RTC_H
#define NINJA_RTC_H
#include <stdint.h>
struct rtc_time {uint8_t hour,minute,second;};
int rtc_decode(uint8_t status_b,uint8_t hour,uint8_t minute,uint8_t second,struct rtc_time *);
int rtc_read(struct rtc_time *);
#endif
