#include "rtc.h"
static int decode(unsigned v,int binary){
    if(binary)return (int)v;
    if((v&15)>9||(v>>4)>9)return -1;
    return (int)((v>>4)*10+(v&15));
}
int rtc_decode(uint8_t b,uint8_t hour,uint8_t minute,uint8_t second,struct rtc_time *t){
    if(!t||b==255)return 0;
    int pm=!(b&2)&&(hour&128);
    int h=decode((b&2)?hour:hour&127,b&4),m=decode(minute,b&4),s=decode(second,b&4);
    if(m<0||m>59||s<0||s>59)return 0;
    if(b&2){if(h<0||h>23)return 0;}else{if(h<1||h>12)return 0;h=h%12+(pm?12:0);}
    *t=(struct rtc_time){(uint8_t)h,(uint8_t)m,(uint8_t)s};return 1;
}
static uint8_t reg(uint8_t index){
    uint8_t v;
    /* No data-register writes. Keep NMI enabled; this is the only CMOS client. */
    __asm__ volatile("outb %0,$0x70"::"a"(index));
    __asm__ volatile("inb $0x71,%0":"=a"(v));return v;
}
static int sample(uint8_t *v){
    if((reg(0x0a)&128)||!(reg(0x0d)&128))return 0;
    v[0]=reg(0x0b);v[1]=reg(4);v[2]=reg(2);v[3]=reg(0);
    return !(reg(0x0a)&128);
}
int rtc_read(struct rtc_time *t){
    if(!(reg(0x0d)&128))return 0;
    for(unsigned i=0;i<128;i++){
        uint8_t a[4],b[4];
        if(sample(a)&&sample(b)&&a[0]==b[0]&&a[1]==b[1]&&a[2]==b[2]&&a[3]==b[3])
            return rtc_decode(a[0],a[1],a[2],a[3],t);
    }
    return 0;
}
