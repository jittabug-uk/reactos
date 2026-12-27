#include "devices.h"
#include <stdint.h>
static volatile uint64_t ticks;
static volatile unsigned head,tail;
static char queue[128];
static uint8_t shifts,caps,extended,pause_bytes;
static int keyboard_present;
static inline void out(uint16_t port,uint8_t v){__asm__ volatile("outb %0,%1"::"a"(v),"Nd"(port));}
static inline uint8_t in(uint16_t port){uint8_t v;__asm__ volatile("inb %1,%0":"=a"(v):"Nd"(port));return v;}
static void io_wait(void){out(0x80,0);}
static void pic(uint16_t port,uint8_t v){out(port,v);io_wait();}
static void pic_init(int keyboard){
    /* All legacy IRQs are masked except PIT and the detected PS/2 keyboard. */
    pic(0x21,0xff);pic(0xa1,0xff);
    pic(0x20,0x11);pic(0xa0,0x11);
    pic(0x21,0x20);pic(0xa1,0x28);
    pic(0x21,4);pic(0xa1,2);
    pic(0x21,1);pic(0xa1,1);
    pic(0x21,keyboard?0xfc:0xfe);pic(0xa1,0xff);
}
#define I8042_POLLS 200000
static int wait_input(void){
    for(unsigned i=0;i<I8042_POLLS;i++){uint8_t s=in(0x64);if(s==0xff)return 0;if(!(s&2))return 1;__asm__ volatile("pause");}
    return 0;
}
static int read_response(uint8_t *v){
    for(unsigned i=0;i<I8042_POLLS;i++){uint8_t s=in(0x64);if(s==0xff)return 0;
        if(s&1){uint8_t b=in(0x60);if(!(s&0xe0)){*v=b;return 1;}}
        __asm__ volatile("pause");
    }return 0;
}
static int command(uint8_t v){if(!wait_input())return 0;out(0x64,v);return 1;}
static int data(uint8_t v){if(!wait_input())return 0;out(0x60,v);return 1;}
static int ps2_init(void){
    if(!command(0xad)||!command(0xa7))return 0;
    for(unsigned i=0;i<64&&(in(0x64)&1);i++)(void)in(0x60);
    uint8_t cfg;
    if(!command(0x20)||!read_response(&cfg))return 0;
    /* Translation enabled, first-port clock enabled, IRQ1 disabled until ACK.
     * Second-port IRQ stays masked. Do not reset the device/controller.
     */
    cfg=(cfg|0x60)&(uint8_t)~0x13;
    if(!command(0x60)||!data(cfg)||!command(0xae))return 0;
    uint8_t ack;
    if(!data(0xf4)||!read_response(&ack))return 0;
    if(ack==0xfe){if(!data(0xf4)||!read_response(&ack))return 0;}
    if(ack!=0xfa)return 0;
    if(!command(0x60)||!data(cfg|1))return 0;
    return 1;
}
static const char keys[128]={
 [0x02]='1',[0x03]='2',[0x04]='3',[0x05]='4',[0x06]='5',[0x07]='6',[0x08]='7',[0x09]='8',[0x0a]='9',[0x0b]='0',
 [0x0c]='-',[0x0d]='=',[0x0e]='\b',[0x10]='q',[0x11]='w',[0x12]='e',[0x13]='r',[0x14]='t',[0x15]='y',[0x16]='u',
 [0x17]='i',[0x18]='o',[0x19]='p',[0x1a]='[',[0x1b]=']',[0x1c]='\n',[0x1e]='a',[0x1f]='s',[0x20]='d',[0x21]='f',
 [0x22]='g',[0x23]='h',[0x24]='j',[0x25]='k',[0x26]='l',[0x27]=';',[0x28]='\'',[0x29]='`',[0x2b]='\\',
 [0x2c]='z',[0x2d]='x',[0x2e]='c',[0x2f]='v',[0x30]='b',[0x31]='n',[0x32]='m',[0x33]=',',[0x34]='.',[0x35]='/',[0x39]=' '};
static void enqueue(char c){
    unsigned next=(head+1)%sizeof(queue);
    if(next!=tail){queue[head]=c;__asm__ volatile("":::"memory");head=next;}
}
static void scancode(uint8_t b){
    if(pause_bytes){pause_bytes--;return;}
    if(b==0xe1){pause_bytes=5;return;}
    if(b==0xe0){extended=1;return;}
    if(extended){extended=0;if(b==0x1c)enqueue('\n');return;}
    if(b==0x2a){shifts|=1;return;}if(b==0x36){shifts|=2;return;}
    if(b==0xaa){shifts&=(uint8_t)~1;return;}if(b==0xb6){shifts&=(uint8_t)~2;return;}
    if(b==0x3a){caps^=1;return;}
    if(b&0x80)return;
    char c=keys[b];
    if(c>='a'&&c<='z'&&((shifts!=0)^caps))c-=32;
    if(c)enqueue(c);
}
static void poll_keyboard(void){
    uint8_t s=in(0x64);
    if(s!=0xff&&(s&1)){uint8_t b=in(0x60);if(!(s&0xe0))scancode(b);}
}
int legacy_devices_init(void){
    ticks=0;head=tail=0;shifts=caps=extended=pause_bytes=0;
    /* Mask IRQs before changing firmware controller settings. */
    out(0x21,0xff);out(0xa1,0xff);
    keyboard_present=ps2_init();
    pic_init(keyboard_present);
    /* PIT 100 Hz; divisor 11932, mode 3. */
    out(0x43,0x36);out(0x40,11932&255);out(0x40,11932>>8);
    return keyboard_present;
}
uint64_t timer_ticks(void){return ticks;}
int keyboard_read(void){
    uint64_t flags;
    __asm__ volatile("pushfq;pop %0;cli":"=r"(flags)::"memory");
    /* Poll fallback for a present keyboard whose IRQ routing is not working. */
    if(keyboard_present&&head==tail)poll_keyboard();
    int c=-1;
    if(head!=tail){c=(uint8_t)queue[tail];tail=(tail+1)%sizeof(queue);}
    if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
    return c;
}
void hardware_irq(uint64_t irq){
    if(irq==0)ticks++;
    else if(irq==1)poll_keyboard();
    if(irq==7){out(0x20,0x0b);if(!(in(0x20)&0x80))return;}
    if(irq==15){out(0xa0,0x0b);if(!(in(0xa0)&0x80)){out(0x20,0x20);return;}}
    if(irq>=8)out(0xa0,0x20);
    out(0x20,0x20);
}
