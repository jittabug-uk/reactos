#include "network.h"
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
uint32_t sys_now(void){return 1;}
uint32_t ninja_net_rand(void){return UINT32_C(0x4e494e4a);}
void ninja_net_assert(const char *message){fprintf(stderr,"lwIP ASSERT: %s\n",message);abort();}
int main(void){
    unsigned expected=NET_TEST_ARP|NET_TEST_ICMP|NET_TEST_BAD_CHECKSUM|NET_TEST_UDP|NET_TEST_DHCP;
    for(unsigned i=0;i<5;i++){
        unsigned result=network_selftest();
        printf("Network protocol result: 0x%02x\n",result);
        assert(result==expected);
    }
    puts("PASS: ReactOS-bundled lwIP real ARP, ICMP, bad checksum rejection, UDP and DHCP DISCOVER via isolated Ethernet");
}
