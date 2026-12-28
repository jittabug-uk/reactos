#include "usb-hub.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define POWER 0x100u
#define CONNECT 1u
#define ENABLE 2u
#define HIGH 0x400u
#define LOW 0x200u
#define RESET 16u
struct fixture {unsigned s[4],c[4],speed[4],probe_count,probed[4],ticks,ports,selected,bad_desc,stall_reset,disable_fail,detach_after_probe,short_status,fatal;};
static int ctrl(void *ctx,unsigned rt,unsigned req,unsigned value,unsigned p,unsigned len,uint8_t *out,unsigned *got){
    struct fixture *f=ctx;
    if(rt==0xa0){
        assert(req==6&&value==0x2900&&p==0&&len>=9&&out&&got);
        memset(out,0,len);out[0]=f->bad_desc?6:9;out[1]=0x29;out[2]=(uint8_t)f->ports;out[5]=15;*got=9;return 1;
    }
    assert(p&&p<4);
    if(rt==0xa3){
        assert(req==0&&value==0&&len==4&&out&&got);
        out[0]=(uint8_t)f->s[p];out[1]=(uint8_t)(f->s[p]>>8);
        out[2]=(uint8_t)f->c[p];out[3]=(uint8_t)(f->c[p]>>8);*got=f->short_status?3:4;return 1;
    }
    assert(rt==0x23&&len==0&&!out&&!got);
    if(req==3&&value==8){f->s[p]|=POWER;return 1;}
    if(req==3&&value==4){
        for(unsigned j=1;j<=f->ports;j++)if(j!=p)assert(!(f->s[j]&ENABLE));
        assert((f->s[p]&(POWER|CONNECT))==(POWER|CONNECT));
        if(f->stall_reset){f->s[p]|=RESET;return 1;}
        f->s[p]|=ENABLE|f->speed[p];f->c[p]|=16;return 1;
    }
    if(req==1&&value==1){if(f->disable_fail)return 0;f->s[p]&=~ENABLE;return 1;}
    if(req==1&&value>=16&&value<=20){f->c[p]&=~(1u<<(value-16));return 1;}
    assert(0);return 0;
}
static int delay(void *ctx,unsigned ticks){struct fixture *f=ctx;assert(ticks&&ticks<=61);f->ticks+=ticks;return 1;}
static int probe(void *ctx,unsigned address){
    struct fixture *f=ctx;unsigned p=address-1;
    assert(p&&p<=f->ports&&(f->s[p]&(HIGH|ENABLE|CONNECT))==(HIGH|ENABLE|CONNECT));
    assert(!f->c[p]);assert(f->probe_count<4);f->probed[f->probe_count++]=address;
    if(f->fatal)return -1;
    if(f->detach_after_probe){f->s[p]&=~CONNECT;f->c[p]|=1;}
    return p==f->selected;
}
static struct fixture fixture(void){struct fixture f={0};f.ports=3;f.s[1]=CONNECT;f.s[2]=CONNECT;f.s[3]=CONNECT;f.speed[1]=LOW;f.speed[2]=HIGH;f.speed[3]=HIGH;f.c[1]=1;f.selected=3;return f;}
int main(void){
    struct fixture f=fixture();struct usb_hub_ops o={ctrl,delay,probe,&f};
    assert(usb_hub_find(&o)==3);assert(f.probe_count==2&&f.probed[0]==3&&f.probed[1]==4);
    assert(!(f.s[1]&ENABLE)&&!(f.s[2]&ENABLE));assert(usb_hub_port_live(&o,3));
    f.c[3]=1;assert(!usb_hub_port_live(&o,3));f.c[3]=0;f.s[3]&=~CONNECT;assert(!usb_hub_port_live(&o,3));
    f=fixture();f.s[3]|=ENABLE;assert(usb_hub_find(&o)==3);
    f=fixture();f.s[3]|=8;assert(!usb_hub_find(&o)&&f.probe_count==1);
    f=fixture();f.bad_desc=1;assert(!usb_hub_find(&o)&&!f.probe_count);
    f=fixture();f.ports=17;assert(!usb_hub_find(&o)&&!f.probe_count);
    f=fixture();f.short_status=1;assert(!usb_hub_find(&o)&&!f.probe_count);
    f=fixture();f.stall_reset=1;assert(!usb_hub_find(&o)&&!f.probe_count&&f.ticks<=80);
    f=fixture();f.disable_fail=1;assert(!usb_hub_find(&o)&&!f.probe_count);
    f=fixture();f.detach_after_probe=1;assert(!usb_hub_find(&o));
    f=fixture();f.fatal=1;assert(!usb_hub_find(&o)&&f.probe_count==1);
    puts("USB hub fixture: port power, reset, speed gating, unique addresses, downstream storage selection, disconnect, malformed descriptors, bounded timeout and failure passed");
}
