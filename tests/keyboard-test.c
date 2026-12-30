#include "devices.h"
#include "desktop.h"
#include <assert.h>
#include <stdio.h>
static void shifted(enum keyboard_layout layout,unsigned key,int expected){
    struct keyboard_decoder d={0};
    assert(keyboard_decode(&d,layout,0x2a)==-1);
    assert(keyboard_decode(&d,layout,key)==expected);
    assert(keyboard_decode(&d,layout,key|0x80)==-1);
    assert(keyboard_decode(&d,layout,0xaa)==-1);
    assert(!d.shifts);
}
int main(void){
    /* Every numeric-row shifted symbol and the punctuation keys shared
     * by both layouts, including the exact quote/at-sign difference. */
    const char us[]="!@#$%^&*()";
    const int uk[]={ '!', '"', -1, '$', '%', '^', '&', '*', '(', ')' };
    for(unsigned i=0;i<10;i++){
        shifted(KEYBOARD_UK,0x02+i,uk[i]);
        shifted(KEYBOARD_US,0x02+i,us[i]);
    }
    const unsigned common_codes[]={0x0c,0x0d,0x1a,0x1b,0x27,0x33,0x34,0x35};
    const char common_symbols[]="_+{}:<>?";
    for(unsigned i=0;i<sizeof(common_codes)/sizeof(common_codes[0]);i++){
        shifted(KEYBOARD_UK,common_codes[i],common_symbols[i]);
        shifted(KEYBOARD_US,common_codes[i],common_symbols[i]);
    }
    shifted(KEYBOARD_UK,0x28,'@');
    shifted(KEYBOARD_UK,0x03,'"');
    shifted(KEYBOARD_UK,0x2b,'~');
    shifted(KEYBOARD_UK,0x56,'|');
    shifted(KEYBOARD_UK,0x04,-1); /* pound sign is not ASCII */
    shifted(KEYBOARD_UK,0x29,-1); /* not sign is not ASCII */
    shifted(KEYBOARD_US,0x03,'@');
    shifted(KEYBOARD_US,0x28,'"');
    shifted(KEYBOARD_US,0x04,'#');
    shifted(KEYBOARD_US,0x2b,'|');
    struct keyboard_decoder d={0};
    assert(keyboard_decode(&d,KEYBOARD_UK,0x28)=='\'');
    assert(keyboard_decode(&d,KEYBOARD_UK,0x2b)=='#');
    assert(keyboard_decode(&d,KEYBOARD_UK,0x56)=='\\');
    assert(keyboard_decode(&d,KEYBOARD_US,0x2b)=='\\');
    assert(keyboard_decode(&d,KEYBOARD_UK,0x36)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0x28)=='@');
    assert(keyboard_decode(&d,KEYBOARD_UK,0xb6)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0x28)=='\'');
    assert(keyboard_decode(&d,KEYBOARD_UK,0x3a)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0x1e)=='A');
    assert(keyboard_decode(&d,KEYBOARD_UK,0x2a)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0x1e)=='a');
    assert(keyboard_decode(&d,KEYBOARD_UK,0x28)=='@');
    assert(keyboard_decode(&d,KEYBOARD_UK,0xaa)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0x3d)==DESKTOP_KEY_F3);
    assert(keyboard_decode(&d,KEYBOARD_UK,0xbd)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0xe0)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0x48)==DESKTOP_KEY_UP);
    assert(keyboard_decode(&d,KEYBOARD_UK,0xe0)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0xc8)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0xe1)==-1);
    for(unsigned i=0;i<5;i++)assert(keyboard_decode(&d,KEYBOARD_UK,0x28)==-1);
    assert(keyboard_decode(&d,KEYBOARD_UK,0x28)=='\'');
    assert(keyboard_decode(&d,(enum keyboard_layout)2,0x28)==-1);
    assert(keyboard_get_layout()==KEYBOARD_UK);
    puts("PASS: UK and US Set-1 @ / quote / ISO punctuation, shift release, caps, F3, arrows and ignored non-ASCII");
}
