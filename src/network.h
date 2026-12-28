#ifndef NINJA_NETWORK_H
#define NINJA_NETWORK_H
#include <stdint.h>
/* An isolated virtual Ethernet adapter used to exercise the actual lwIP core.
 * Never transmits on a physical adapter. Result bitmask documents actual tests. */
enum { NET_TEST_ARP=1, NET_TEST_ICMP=2, NET_TEST_BAD_CHECKSUM=4,
       NET_TEST_UDP=8, NET_TEST_DHCP=16 };
unsigned network_selftest(void);
#endif
