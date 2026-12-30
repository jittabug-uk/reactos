#include "devices.h"
#include "desktop.h"
#include <stdint.h>
static volatile uint64_t ticks;
static volatile unsigned head,tail;
static char queue[128];
static struct keyboard_decoder decoder;
static enum keyboard_layout layout=KEYBOARD_UK;
static int keyboard_present;
static int mouse_present;
static unsigned mouse_head,mouse_tail,mouse_byte;
static uint8_t packet[3];
static struct mouse_event mouse_queue[64];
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
 [0x01]=27,[0x0f]=9,[0x02]='1',[0x03]='2',[0x04]='3',[0x05]='4',[0x06]='5',[0x07]='6',[0x08]='7',[0x09]='8',[0x0a]='9',[0x0b]='0',
 [0x0c]='-',[0x0d]='=',[0x0e]='\b',[0x10]='q',[0x11]='w',[0x12]='e',[0x13]='r',[0x14]='t',[0x15]='y',[0x16]='u',
 [0x17]='i',[0x18]='o',[0x19]='p',[0x1a]='[',[0x1b]=']',[0x1c]='\n',[0x1e]='a',[0x1f]='s',[0x20]='d',[0x21]='f',
 [0x22]='g',[0x23]='h',[0x24]='j',[0x25]='k',[0x26]='l',[0x27]=';',[0x28]='\'',[0x29]='`',[0x2b]='\\',
 [0x2c]='z',[0x2d]='x',[0x2e]='c',[0x2f]='v',[0x30]='b',[0x31]='n',[0x32]='m',[0x33]=',',[0x34]='.',[0x35]='/',[0x39]=' '};
/* Set-1 US base punctuation; UK ASCII differences are handled explicitly. */
static const char shifted[128]={
 [0x02]='!',[0x03]='@',[0x04]='#',[0x05]='$',[0x06]='%',[0x07]='^',[0x08]='&',[0x09]='*',[0x0a]='(',[0x0b]=')',
 [0x0c]='_',[0x0d]='+',[0x1a]='{',[0x1b]='}',[0x27]=':',[0x28]='"',[0x29]='~',[0x2b]='|',
 [0x33]='<',[0x34]='>',[0x35]='?'};
static void enqueue(char c){
    unsigned next=(head+1)%sizeof(queue);
    if(next!=tail){queue[head]=c;__asm__ volatile("":::"memory");head=next;}
}
/* Translate complete Set-1 events, including the ISO extra key.
 * Non-ASCII UK pound/not signs are deliberately not substituted into
 * passwords or commands; the current input ABI is printable ASCII. */
int keyboard_decode(struct keyboard_decoder *d,enum keyboard_layout map,uint8_t b){
    if(!d||(map!=KEYBOARD_UK&&map!=KEYBOARD_US))return -1;
    if(d->pause_bytes){d->pause_bytes--;return -1;}
    if(b==0xe1){d->pause_bytes=5;return -1;}
    if(b==0xe0){d->extended=1;return -1;}
    if(d->extended){d->extended=0;
        switch(b){
        case 0x1c:return '\n';
        case 0x48:return DESKTOP_KEY_UP;
        case 0x50:return DESKTOP_KEY_DOWN;
        case 0x4b:return DESKTOP_KEY_LEFT;
        case 0x4d:return DESKTOP_KEY_RIGHT;
        default:return -1;
        }
    }
    if(b>=0x3b&&b<=0x44)return DESKTOP_KEY_F1+b-0x3b;
    if(b==0x57)return DESKTOP_KEY_F11;
    if(b==0x58)return DESKTOP_KEY_F12;
    if(b==0x2a){d->shifts|=1;return -1;}
    if(b==0x36){d->shifts|=2;return -1;}
    if(b==0xaa){d->shifts&=(uint8_t)~1;return -1;}
    if(b==0xb6){d->shifts&=(uint8_t)~2;return -1;}
    if(b==0x3a){d->caps^=1;return -1;}
    if(b&0x80)return -1;
    if(map==KEYBOARD_UK){
        switch(b){
        case 0x03:if(d->shifts)return '"';break;
        case 0x04:if(d->shifts)return -1;break;
        case 0x28:if(d->shifts)return '@';break;
        case 0x29:if(d->shifts)return -1;break;
        case 0x2b:return d->shifts?'~':'#';
        case 0x56:return d->shifts?'|':'\\';
        default:break;
        }
    }
    char c=keys[b];
    if(c>='a'&&c<='z'){if((d->shifts!=0)^d->caps)c-=32;}
    else if(d->shifts&&shifted[b])c=shifted[b];
    return c?(unsigned char)c:-1;
}
static void scancode(uint8_t b){
    int key=keyboard_decode(&decoder,layout,b);
    if(key>=0)enqueue((char)key);
}
void keyboard_set_layout(enum keyboard_layout next){
    if(next!=KEYBOARD_UK&&next!=KEYBOARD_US)return;
    uint64_t flags;
    __asm__ volatile("pushfq;pop %0;cli":"=r"(flags)::"memory");
    layout=next;
    decoder=(struct keyboard_decoder){0};
    if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
}
enum keyboard_layout keyboard_get_layout(void){return layout;}
static void mouse_packet(uint8_t b){
    if(!mouse_byte&&!(b&8))return;
    packet[mouse_byte++]=b;
    if(mouse_byte!=3)return;
    mouse_byte=0;
    if(packet[0]&0xc0)return;
    int dx=(int)packet[1]-(packet[0]&0x10?256:0);
    int dy=(int)packet[2]-(packet[0]&0x20?256:0);
    unsigned next=(mouse_head+1)%64;
    if(next!=mouse_tail){
        mouse_queue[mouse_head]=(struct mouse_event){dx,-dy,packet[0]&7u};
        mouse_head=next;
    }
}
static void poll_keyboard(void){
    for(unsigned i=0;i<32;i++){
        uint8_t s=in(0x64);
        if(s==0xff||!(s&1))break;
        uint8_t b=in(0x60);
        if(s&0xc0)continue;
        if(s&0x20){if(mouse_present)mouse_packet(b);}
        else scancode(b);
    }
}
/* AUX is enabled only for the graphical session. IRQ12 stays masked; the
 * 100 Hz PIT-driven main loop polls the shared controller. Never reset the
 * controller or change the first-port keyboard configuration. */
static int mouse_command(uint8_t v){
    for(unsigned attempt=0;attempt<2;attempt++){
        if(!command(0xd4)||!data(v))return 0;
        for(unsigned i=0;i<I8042_POLLS;i++){
            uint8_t s=in(0x64);
            if(s==0xff)return 0;
            if(s&1){
                uint8_t b=in(0x60);
                if(s&0xc0)continue;
                if(!(s&0x20)){scancode(b);continue;}
                if(b==0xfa)return 1;
                if(b==0xfe)break;
            }
            __asm__ volatile("pause");
        }
    }
    return 0;
}
int mouse_start(void){
    if(!keyboard_present)return 0;
    uint64_t flags;
    __asm__ volatile("pushfq;pop %0;cli":"=r"(flags)::"memory");
    mouse_present=0;mouse_head=mouse_tail=mouse_byte=0;
    poll_keyboard();
    if(command(0xa8)&&mouse_command(0xf6)&&mouse_command(0xf4))mouse_present=1;
    else (void)command(0xa7);
    if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
    return mouse_present;
}
void mouse_stop(void){
    uint64_t flags;
    __asm__ volatile("pushfq;pop %0;cli":"=r"(flags)::"memory");
    if(mouse_present){(void)mouse_command(0xf5);(void)command(0xa7);}
    mouse_present=0;mouse_head=mouse_tail=mouse_byte=0;
    if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
}
int mouse_read(struct mouse_event *event){
    uint64_t flags;
    __asm__ volatile("pushfq;pop %0;cli":"=r"(flags)::"memory");
    if(mouse_present)poll_keyboard();
    int found=mouse_head!=mouse_tail;
    if(found){*event=mouse_queue[mouse_tail];mouse_tail=(mouse_tail+1)%64;}
    if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
    return found;
}
int legacy_devices_init(void){
    ticks=0;head=tail=0;mouse_present=0;mouse_head=mouse_tail=mouse_byte=0;decoder=(struct keyboard_decoder){0};layout=KEYBOARD_UK;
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
    if(head!=tail){
        volatile char *slot=&queue[tail];c=(uint8_t)*slot;*slot=0;
        tail=(tail+1)%sizeof(queue);
    }
    if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
    return c;
}
/* On credential-dialog exit or panic, discard queued input so it
 * cannot be routed to the shell/browser. No controller I/O here. */
void keyboard_discard(void){
    uint64_t flags;
    __asm__ volatile("pushfq;pop %0;cli":"=r"(flags)::"memory");
    volatile char *bytes=queue;
    for(unsigned i=0;i<sizeof(queue);i++)bytes[i]=0;
    tail=head;
    if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
}
void hardware_irq(uint64_t irq){
    if(irq==0)ticks++;
    else if(irq==1)poll_keyboard();
    if(irq==7){out(0x20,0x0b);if(!(in(0x20)&0x80))return;}
    if(irq==15){out(0xa0,0x0b);if(!(in(0xa0)&0x80)){out(0x20,0x20);return;}}
    if(irq>=8)out(0xa0,0x20);
    out(0x20,0x20);
}
