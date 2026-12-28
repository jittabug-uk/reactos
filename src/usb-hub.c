/* Original, restricted USB 2.0 hub enumeration (chapter 11).
 * No low/full-speed split transfers, nested hubs or hotplug. */
#include "usb-hub.h"
#define MAX_PORTS 16u
#define CONNECT 1u
#define ENABLE 2u
#define SUSPEND 4u
#define OVERCURRENT 8u
#define RESET 16u
#define POWER 256u
#define LOW_SPEED 512u
#define HIGH_SPEED 1024u
static int feature(const struct usb_hub_ops *o,unsigned request,unsigned value,unsigned port){
    return o->control(o->ctx,0x23,request,value,port,0,0,0);
}
static int status(const struct usb_hub_ops *o,unsigned p,unsigned *s,unsigned *c){
    uint8_t b[4];unsigned got=0;
    if(!o->control(o->ctx,0xa3,0,0,p,4,b,&got)||got!=4)return 0;
    *s=b[0]|(unsigned)b[1]<<8;*c=b[2]|(unsigned)b[3]<<8;
    return 1;
}
static int clear_changes(const struct usb_hub_ops *o,unsigned p,unsigned c){
    for(unsigned bit=0;bit<5;bit++)if((c&(1u<<bit))&&!feature(o,1,16+bit,p))return 0;
    return 1;
}
static int powered_connected(unsigned s){
    return (s&(CONNECT|POWER|OVERCURRENT))==(CONNECT|POWER);
}
static int live(unsigned s,unsigned c){
    return powered_connected(s)&&(s&(ENABLE|HIGH_SPEED|LOW_SPEED|SUSPEND|RESET))==(ENABLE|HIGH_SPEED)&&!(c&31u);
}
int usb_hub_port_live(const struct usb_hub_ops *o,unsigned p){
    unsigned s,c;
    return o&&o->control&&p&&p<=MAX_PORTS&&status(o,p,&s,&c)&&live(s,c);
}
unsigned usb_hub_find(const struct usb_hub_ops *o){
    uint8_t d[64];unsigned got=0;
    if(!o||!o->control||!o->delay||!o->probe||
       !o->control(o->ctx,0xa0,6,0x2900,0,sizeof(d),d,&got)||got<7||got>sizeof(d)||d[1]!=0x29)return 0;
    unsigned n=d[2];
    if(!n||n>MAX_PORTS||d[0]!=7+2*((n+8)/8)||d[0]>got)return 0;
    /* Send PORT_POWER even for non-switchable hub ports; the request is
     * defined for configured hubs. Wait bPwrOn2PwrGood plus debounce. */
    for(unsigned p=1;p<=n;p++)if(!feature(o,3,8,p))return 0;
    if(!o->delay(o->ctx,(d[5]+4)/5+10))return 0;
    for(unsigned p=1;p<=n;p++){
        unsigned s,c;
        if(!status(o,p,&s,&c)||(s&RESET))return 0;
        if((s&ENABLE)&&(!feature(o,1,1,p)||!status(o,p,&s,&c)||(s&(ENABLE|RESET))))return 0;
    }
    for(unsigned p=1;p<=n;p++){
        unsigned s,c;
        if(!status(o,p,&s,&c))return 0;
        if(!powered_connected(s))continue;
        if(!clear_changes(o,p,c)||!o->delay(o->ctx,10)||!status(o,p,&s,&c))return 0;
        if(!powered_connected(s)||(c&1u))continue;
        /* Reset completes before SET_ADDRESS; never probe at address zero
         * on more than one enabled port. */
        if(!feature(o,3,4,p))return 0;
        int reset_done=0;
        for(unsigned t=0;t<20;t++){
            if(!o->delay(o->ctx,1)||!status(o,p,&s,&c))return 0;
            if(!powered_connected(s)||(c&1u))break;
            if(!(s&RESET)&&(c&16u)){reset_done=1;break;}
        }
        if(reset_done&&clear_changes(o,p,c)&&o->delay(o->ctx,2)&&usb_hub_port_live(o,p)){
            int result=o->probe(o->ctx,p+1);
            if(result<0)return 0;
            if(result>0&&usb_hub_port_live(o,p))return p;
        }
        /* Quiesce an unsuccessful/default-address device before probing
         * the next port. Never continue if disabling cannot be verified. */
        if(!feature(o,1,1,p)||!status(o,p,&s,&c)||(s&(ENABLE|RESET)))return 0;
    }
    return 0;
}
