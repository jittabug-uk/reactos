#include <stddef.h>
#include <stdint.h>
#include "report.h"
#include "console.h"
#include "memory.h"
#include "user-image.h"
#include "user-transition.h"
#include "devices.h"
#include "pci.h"
#include "ata.h"
#include "ahci.h"
#include "partition.h"
#include "volume.h"
#include "fat32.h"
#include "ntfs_recipe.h"
#include "ntfs.h"
#include "logstore.h"
#include "install.h"
#include "desktop.h"
#include "usb.h"
#include "storage.h"
#include "network.h"
#include "rtl8139.h"
#include "bcm57785-control.h"
#include "ar9287-eeprom.h"
#include "ar9287-scan.h"
#include "ar9287-tx.h"
#include "ninja-tls.h"
#include "entropy.h"
#define MULTIBOOT2_MAGIC 0x36d76289U
#define MAP_LIMIT 0x100000000ULL
#define MAX_MBI 0x100000U
#define BUILD_ID "NINJA-OS INDEPENDENT KERNEL V0.23-DEV"

struct __attribute__((packed)) idt_gate {
    uint16_t offset_low,selector;
    uint8_t ist,attributes;
    uint16_t offset_mid;
    uint32_t offset_high,zero;
};
struct __attribute__((packed)) idtr { uint16_t limit; uint64_t addr; };
struct trap_frame {
    uint64_t r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rdx,rcx,rbx,rax;
    uint64_t vector,error,rip,cs,rflags;
};
_Static_assert(sizeof(struct idt_gate)==16,"IDT gate");
_Static_assert(offsetof(struct trap_frame,vector)==120,"assembly trap ABI");
_Static_assert(sizeof(struct trap_frame)==160,"assembly trap ABI");
extern uintptr_t exception_stubs[32];
static struct idt_gate idt[256];
static int console_ready;
static int splash_active;
static int desktop_active;
static struct desktop workspace;
static int qemu_debugcon;
static volatile int in_panic;
static volatile unsigned entropy_input;
static char entropy_hex[NINJA_ENTROPY_SEED_HEX];
static void entropy_input_clear(void){
    volatile char *p=entropy_hex;for(unsigned i=0;i<sizeof(entropy_hex);i++)p[i]=0;
}
static void outb(uint16_t port,uint8_t val) {
    __asm__ volatile("outb %0,%1" :: "a"(val),"Nd"(port));
}
/* QEMU debugcon is virtual. Physical hardware requires no serial cable. */
static void emit(char c) {
    report_char(c);
    if(qemu_debugcon)outb(0xe9,(uint8_t)c);
    if(console_ready&&!splash_active&&!desktop_active) console_char(c);
}
static void logstr(const char *s){while(*s)emit(*s++);}
static void loghex(uint64_t n){
    static const char digits[]="0123456789ABCDEF";
    logstr("0x");for(int i=60;i>=0;i-=4)emit(digits[(n>>i)&15]);
}
static void logdec(uint64_t n) {
    char b[20];unsigned l=0;do{b[l++]='0'+n%10;n/=10;}while(n);
    while(l)emit(b[--l]);
}
static void field(const char *name,uint64_t value){logstr(name);loghex(value);emit('\n');}
static __attribute__((noreturn)) void halt_forever(void){
    __asm__ volatile("cli");for(;;)__asm__ volatile("hlt");
}
static void load_idt(void){
    for(unsigned i=0;i<48;i++) {
        uintptr_t a=i<32?exception_stubs[i]:irq_stubs[i-32];
        idt[i]=(struct idt_gate){.offset_low=(uint16_t)a,.selector=8,
            .attributes=0x8e,.offset_mid=(uint16_t)(a>>16),.offset_high=(uint32_t)(a>>32)};
    }
    struct idtr ptr={sizeof(idt)-1,(uintptr_t)idt};
    __asm__ volatile("lidt %0"::"m"(ptr):"memory");
}
static void finish_splash(void){
    if(!splash_active)return;
    splash_active=0;console_clear();
    for(uint32_t i=0;i<ninja_report.length;i++)console_char(ninja_report.text[i]);
}
static void panic_header(void){
    __asm__ volatile("cli":::"memory");
    if(in_panic)halt_forever();
    in_panic=1;
    desktop_wifi_password_clear(&workspace);
    entropy_input_clear();ninja_entropy_forget();
    keyboard_discard();
    int dma_isolated=bcm_pci_net_emergency_isolate();
    if(desktop_active){desktop_active=0;console_clear();}
    finish_splash();
    /* Reserve room for the exception details even after a large boot log. */
    report_begin_crash();
    logstr("\n===== NINJA-OS CRASH REPORT =====\n");
    logstr(BUILD_ID "\n");
    if(!dma_isolated)logstr("ETHERNET EMERGENCY DMA ISOLATION FAILED\n");
    logstr("TRUNCATED BOOT BYTES: ");logdec(ninja_report.dropped);emit('\n');
}
static __attribute__((noreturn)) void panic_footer(void) {
    logstr("REPORT BUFFER RETAINED IN RAM\n");
    logstr("FILE EXPORT NOT YET AVAILABLE\n");
    logstr("===== END NINJA-OS CRASH REPORT =====\n");
    halt_forever();
}
static __attribute__((noreturn)) void panic(const char *why){
    panic_header();logstr("REASON: ");logstr(why);emit('\n');panic_footer();
}
__attribute__((noreturn)) void kernel_exception(const struct trap_frame *f){
    uint64_t cr2,cr3;
    __asm__ volatile("mov %%cr2,%0":"=r"(cr2));
    __asm__ volatile("mov %%cr3,%0":"=r"(cr3));
    int secret_input=entropy_input||workspace.wifi.password.state!=WIFI_PASSWORD_CLOSED;
    panic_header();
    logstr("CPU EXCEPTION: ");logdec(f->vector);emit('\n');
    field("ERROR ",f->error);field("RIP ",f->rip);field("CS ",f->cs);
    field("RFLAGS ",f->rflags);field("CR2 ",cr2);field("CR3 ",cr3);
    if(secret_input)logstr("GENERAL REGISTERS OMITTED DURING PRIVATE INPUT\n");
    else{
        field("RAX ",f->rax);field("RBX ",f->rbx);field("RCX ",f->rcx);
        field("RDX ",f->rdx);field("RBP ",f->rbp);field("RSI ",f->rsi);
        field("RDI ",f->rdi);field("R8 ",f->r8);field("R9 ",f->r9);
        field("R10 ",f->r10);field("R11 ",f->r11);field("R12 ",f->r12);
        field("R13 ",f->r13);field("R14 ",f->r14);field("R15 ",f->r15);
    }
    panic_footer();
}
/* lwIP runs only in the shell context, never in an interrupt. */
uint32_t sys_now(void){return (uint32_t)(timer_ticks()*10);}
uint32_t ninja_net_rand(void){
    /* This is a protocol transaction ID PRNG for the isolated test adapter,
       not a cryptographic random number generator. */
    static uint32_t state=0x4e494e4a;
    state^=(uint32_t)timer_ticks();state^=state<<13;state^=state>>17;state^=state<<5;
    return state;
}
void ninja_net_assert(const char *message){panic(message);}
static int bcm_session_active;
/* A manual start or disconnect consumes automatic startup for this boot. */
static unsigned bcm_start_claimed;
static unsigned bcm_speed;
static struct network_lease bcm_lease;
static enum network_link_state bcm_state;
static void shell_nettest(void){
    if(bcm_session_active){logstr("DISCONNECT ETHERNET FIRST (NETDOWN)\n");return;}
    const unsigned result=network_selftest();
    logstr("LWIP 2.2.0 (REACTOS 0.4.16 SOURCE) - ISOLATED ETHERNET TEST\n");
    logstr(result&NET_TEST_ARP?"[OK] ARP\n":"[FAIL] ARP\n");
    logstr(result&NET_TEST_ICMP?"[OK] ICMP\n":"[FAIL] ICMP\n");
    logstr(result&NET_TEST_BAD_CHECKSUM?"[OK] CORRUPT CHECKSUM REJECTED\n":"[FAIL] CORRUPT CHECKSUM REJECTED\n");
    logstr(result&NET_TEST_UDP?"[OK] UDP RECEIVE\n":"[FAIL] UDP RECEIVE\n");
    logstr(result&NET_TEST_DHCP?"[OK] DHCP DISCOVER FRAME\n":"[FAIL] DHCP DISCOVER FRAME\n");
    logstr("NO PHYSICAL NETWORK CONNECTION OR DISK WRITES\n");
}
/* Diagnostic only: local virtual DHCP, then always detach and disable DMA.
   No physical hardware is touched by this command. */
static void ipv4_print(const uint8_t *p){
    for(unsigned i=0;i<4;i++){if(i)emit('.');logdec(p[i]);}
}
static void shell_netdhcp(void){
    if(bcm_session_active){logstr("DISCONNECT ETHERNET FIRST (NETDOWN)\n");return;}
    if(!qemu_debugcon){logstr("NETDHCP REFUSED: QEMU TCG ONLY\n");return;}
    struct network_link link;
    if(!rtl8139_pci_open(&link)){
        logstr("NETDHCP REFUSED: ");logstr(rtl8139_pci_status());emit('\n');return;
    }
    int leased=0;
    if(network_link_start(&link,20000)){
        uint64_t begin=timer_ticks();
        for(unsigned i=0;i<3000&&timer_ticks()-begin<2100;i++){
            struct network_lease l;
            enum network_link_state state=network_link_poll(&l);
            if(state==NETWORK_LINK_LEASED){
                logstr("[OK] RTL8139 DHCP LEASE: ");ipv4_print(l.address);emit('\n');
                logstr("SUBNET: ");ipv4_print(l.mask);emit('\n');
                logstr("GATEWAY: ");ipv4_print(l.gateway);emit('\n');
                leased=1;break;
            }
            if(state!=NETWORK_LINK_WAITING)break;
            __asm__ volatile("hlt");
        }
    }
    if(!leased)logstr("[FAIL] RTL8139 DHCP NO LEASE\n");
    network_link_stop();
    int closed=rtl8139_pci_close();
    logstr(closed?"[OK] RTL8139 DETACHED; DMA DISABLED\n":"[FAIL] RTL8139 DMA SHUTDOWN\n");
    logstr("VIRTUAL NETWORK DIAGNOSTIC ONLY; NO DISK WRITES\n");
}
static void shell_bcminfo(void){
    struct bcm_probe p;
    if(!bcm_pci_probe(&p)){
        logstr("BCMINFO REFUSED: NO SAFE BCM57785 MMIO MAPPING\n");
        if(p.status==BCM_NOT_FOUND)return;
        switch(p.status){
        case BCM_CONFIG_CHANGED: logstr("REASON: PCI CONFIGURATION CHANGED OR UNREADABLE\n");break;
        case BCM_DECODE_OFF: logstr("REASON: PCI MEMORY DECODING DISABLED\n");break;
        case BCM_BAR_INVALID: logstr("REASON: BAR0 GEOMETRY UNSUPPORTED\n");break;
        case BCM_NOT_D0: logstr("REASON: PCI POWER STATE OR CAPABILITIES UNSAFE\n");break;
        case BCM_MAP_REFUSED: logstr("REASON: MMIO PAGE MAP REFUSED\n");break;
        case BCM_REG_REFUSED: logstr("REASON: MAC REGISTER READ FAILED\n");break;
        default: break;
        }
        field("PCI COMMAND/STATUS: ",p.pci_command);
        field("PCI CLASS/REVISION: ",p.pci_class);
        field("BAR0: ",p.bar0);field("BAR1: ",p.bar1);
        field("BAR2: ",p.bar2);field("BAR3: ",p.bar3);
        field("PCI SUBSYSTEM: ",p.subsystem);field("ASIC RAW ID: ",p.asic_raw);
        logstr(p.asic_known?"ASIC REVISION VERIFIED\n":"ASIC REVISION UNSUPPORTED OR UNVERIFIED\n");
        return;
    }
    logstr("[OK] BCM57785 PASSIVE REGISTER READ\n");
    field("PCI REVISION: ",p.revision);field("MMIO BAR: ",p.bar);
    field("PCI SUBSYSTEM: ",p.subsystem);field("ASIC RAW ID: ",p.asic_raw);
    logstr(p.asic_known?"ASIC REVISION VERIFIED\n":"ASIC REVISION UNSUPPORTED OR UNVERIFIED\n");
    logstr("MAC PROGRAMMED: ");logstr(p.mac_valid?"YES\n":"NO\n");
    field("MII MODE: ",p.mi_mode);field("MII STATUS: ",p.mi_status);
    field("TX STATUS: ",p.tx_status);
    logstr("MAC LINK INDICATION: ");logstr(p.tx_status&8?"UP\n":"DOWN\n");
    logstr("NO DMA, MDIO TRANSACTIONS OR DISK WRITES\n");
}
static void shell_bcmdma(void){
    struct bcm_dma_result r;
    if(bcm_pci_dma_prepare(&r)){
        logstr("[OK] BCM57785 HOST DMA ARENA PREPARED (BUILD 61)\n");
        field("PHYSICAL BASE: ",r.base);field("PAGES: ",r.pages);
        logstr("512 TX / 512 RX / 512 RETURN DESCRIPTORS; 511 RX BUFFERS\n");
        if(r.link_up){logstr("PHY LINK: ");logdec(r.mbps);logstr(" Mbps\n");}
        else logstr("PHY NEGOTIATION PENDING; HOST ARENA PREPARED WITHOUT CARRIER\n");
    }else{
        static const char *const reasons[]={"LINK INITIALIZATION REQUIRED OR REFUSED",
            "ISOLATION REFUSED","QUEUE ENGINE NOT IDLE","NO CONTIGUOUS LOW MEMORY",
            "ARENA ALREADY PINNED; REBOOT REQUIRED","PREPARED"};
        logstr("BCMDMA REFUSED: ");logstr(reasons[r.stage]);emit('\n');
        if(r.reg){field("REGISTER: ",r.reg);field("OBSERVED: ",r.observed);}
    }
    logstr("NO DMA ADDRESSES PUBLISHED; NO PACKETS SENT.\n");
}
static void bcm_stats(const struct bcm_net_result *r){
    field("TX QUEUE PRODUCER: ",r->tx);field("TX HARDWARE CONSUMER: ",r->tx_done);
    field("RX COMPLETION CONSUMER: ",r->rx);
    field("RX BUFFER PRODUCER: ",r->rx_posted);field("RX HARDWARE CONSUMER: ",r->rx_hw);
    field("RX RETURN PRODUCER: ",r->ret_hw);
    field("RX DELIVERED: ",r->rx_good);field("RX DROPPED: ",r->rx_drop);
    static const char *const names[BCM_MAC_COUNTER_COUNT]={
        "MAC TX UNICAST: ","MAC TX BROADCAST: ","MAC RX UNICAST: ",
        "MAC RX BROADCAST: ","MAC RX FCS ERRORS: ","RX NO BUFFER: ","RX DISCARDS: "};
    for(unsigned i=0;i<BCM_MAC_COUNTER_COUNT;i++){
        if(r->mac.valid&(1u<<i))field(names[i],r->mac.value[i]);
        else {logstr(names[i]);logstr("UNAVAILABLE\n");}
    }
    if(r->ring_fault){logstr("RING OR LIVE GUARD FAULT\n");field("REGISTER: ",r->reg);field("OBSERVED: ",r->observed);}
    field("TX PACKETS: ",r->tx_packets);field("TX COMPLETED: ",r->tx_completed);
}
static void bcm_session_close(int explicit_disconnect){
    if(explicit_disconnect)bcm_start_claimed=1;
    if(!bcm_session_active){logstr("NO ACTIVE ETHERNET SESSION\n");return;}
    struct bcm_net_result r={0};
    network_link_stop();int closed=bcm_pci_net_close(&r,explicit_disconnect);
    bcm_session_active=0;bcm_state=NETWORK_LINK_IDLE;bcm_lease=(struct network_lease){0};bcm_speed=0;
    bcm_stats(&r);
    logstr(closed?"[OK] BCM57785 DETACHED; DMA DISABLED\n":
           r.isolated?"DMA ENGINES NOT FULLY STOPPED; BUS MASTERING OFF; ARENA PINNED\n":
           "DMA ISOLATION COULD NOT BE VERIFIED; REBOOT REQUIRED\n");
    if(closed)logstr(r.reconnect_allowed?"RECONNECT AVAILABLE: BCMNET\n":"RECONNECT REQUIRES REBOOT\n");
}
static void network_pump(void){
    if(!bcm_session_active)return;
    if(!bcm_pci_net_service()){
        logstr("ETHERNET LIVE SAFETY CHECK FAILED; DISCONNECTING\n");bcm_session_close(0);return;
    }
    enum network_link_state before=bcm_state;
    bcm_state=network_link_poll(&bcm_lease);
    if(desktop_active&&before!=NETWORK_LINK_LEASED&&bcm_state==NETWORK_LINK_LEASED){
        logstr("[OK] DESKTOP ETHERNET DHCP LEASE: ");ipv4_print(bcm_lease.address);emit('\n');
    }
    if(bcm_state!=NETWORK_LINK_WAITING&&bcm_state!=NETWORK_LINK_LEASED){
        logstr("ETHERNET SESSION FAILED; DISCONNECTING\n");bcm_session_close(0);
    }
}
static void shell_ipconfig(void){
    if(!bcm_session_active){logstr("ETHERNET OFFLINE; USE BCMNET\n");return;}
    logstr(bcm_state==NETWORK_LINK_LEASED?"ETHERNET DHCP LEASED\n":"ETHERNET ACQUIRING DHCP\n");
    logstr("PHY: ");logdec(bcm_speed);logstr(" Mbps\n");
    logstr("IPV4: ");ipv4_print(bcm_lease.address);emit('\n');
    logstr("SUBNET: ");ipv4_print(bcm_lease.mask);emit('\n');
    logstr("GATEWAY: ");ipv4_print(bcm_lease.gateway);emit('\n');
    logstr("DNS: ");ipv4_print(bcm_lease.dns);emit('\n');
}
static void shell_netstat(void){
    shell_ipconfig();
    if(bcm_session_active){
        struct bcm_net_result r={0};
        if(bcm_pci_net_snapshot(&r))bcm_stats(&r);
        else {logstr("ETHERNET SNAPSHOT REFUSED; DISCONNECTING\n");bcm_session_close(0);}
    }
}
static void shell_probe(enum network_probe_kind kind,const char *host,unsigned port){
    if(!bcm_session_active||bcm_state!=NETWORK_LINK_LEASED){logstr("ETHERNET OFFLINE; USE BCMNET\n");return;}
    if(!network_probe_start(kind,host,(uint16_t)port,8000)){logstr("NETWORK REQUEST REFUSED (INVALID TARGET OR BUSY)\n");return;}
    struct network_probe_result r;
    enum network_probe_state state;
    while((state=network_probe_get(&r))==NETWORK_PROBE_WAIT&&bcm_session_active){
        network_pump();if(bcm_session_active)__asm__ volatile("hlt");
    }
    if(state==NETWORK_PROBE_OK){
        logstr(kind==NETWORK_PROBE_PING?"PING REPLY: ":kind==NETWORK_PROBE_DNS?"DNS RESOLVED: ":"TCP CONNECTED: ");
        ipv4_print(r.address);logstr(" TIME ");logdec(r.elapsed_ms);logstr(" MS\n");
    }else logstr("NETWORK REQUEST FAILED OR TIMED OUT\n");
    network_probe_cancel();
}
static void shell_http(const char *host,const char *path,int secure){
    if(secure){
        enum ninja_tls_readiness ready=ninja_tls_readiness();
        if(ready==NINJA_TLS_CLOCK_REQUIRED){logstr("HTTPS REFUSED: CONFIRM UTC WITH TLSUTC\n");return;}
        if(ready==NINJA_TLS_ENTROPY_REQUIRED){logstr("HTTPS REFUSED: NO CSPRNG; USE PRIVATE RNGSEED\n");return;}
        if(ready!=NINJA_TLS_READY){logstr("HTTPS REFUSED: TLS BUSY\n");return;}
    }
    const struct https_provider *provider=secure?ninja_tls_provider():NULL;
    if(secure&&!provider){logstr("HTTPS REFUSED: TLS UNAVAILABLE\n");return;}
    if(!bcm_session_active||bcm_state!=NETWORK_LINK_LEASED){logstr("ETHERNET OFFLINE; USE BCMNET\n");return;}
    if(!(secure?network_https_start(host,path,provider):network_http_start(host,path))){logstr("HTTP(S) REQUEST REFUSED\n");return;}
    enum network_http_state s;
    while((s=network_http_poll())==NETWORK_HTTP_WAIT&&bcm_session_active){
        network_pump();if(bcm_session_active)__asm__ volatile("hlt");
    }
    if(s==NETWORK_HTTP_OK){
        size_t n;network_http_body(&n);logstr(secure?"[OK] VERIFIED HTTPS RAM DOWNLOAD: ":"[OK] HTTP RAM DOWNLOAD: ");logdec(n);logstr(" BYTES; HTTPREAD TO VIEW\n");
    }else if(s==NETWORK_HTTP_REDIRECT){
        size_t hn,n;const uint8_t *headers=network_http_headers(&hn);
        const uint8_t *loc=network_http_location(headers,hn,&n);
        logstr("HTTP REDIRECT (NOT FOLLOWED): ");if(loc)for(size_t i=0;i<n;i++)emit((char)loc[i]);emit('\n');
    }else logstr("HTTP DOWNLOAD FAILED OR UNSUPPORTED RESPONSE\n");
}
static void shell_httpread(void){
    size_t n;const uint8_t *data=network_http_body(&n);
    if(!data){logstr("NO HTTP DOWNLOAD\n");return;}
    logstr("HTTP BODY BYTES: ");logdec(n);emit('\n');
    for(size_t i=0;i<n&&i<512;i++){
        unsigned c=data[i];emit(c>=32&&c<=126?(char)c:c==10?'\n':'.');
    }
    emit('\n');if(n>512)logstr("PREVIEW LIMITED TO 512 BYTES\n");
}
static void shell_udp(const char *host,unsigned port,const char *message){
    if(!bcm_session_active||bcm_state!=NETWORK_LINK_LEASED){logstr("ETHERNET OFFLINE; USE BCMNET\n");return;}
    if(!network_probe_start(NETWORK_PROBE_DNS,host,0,8000)){logstr("UDP TARGET REFUSED\n");return;}
    struct network_probe_result r;enum network_probe_state st;
    while((st=network_probe_get(&r))==NETWORK_PROBE_WAIT&&bcm_session_active){network_pump();if(bcm_session_active)__asm__ volatile("hlt");}
    network_probe_cancel();
    if(st!=NETWORK_PROBE_OK||!network_app_open(NETWORK_APP_UDP,r.address,(uint16_t)port,5000)){
        network_app_close();logstr("UDP OPEN FAILED\n");return;
    }
    unsigned len=0;while(message[len]&&len<=1472)len++;
    if(len>1472||network_app_send(message,len)!=(int)len){network_app_close();logstr("UDP SEND FAILED\n");return;}
    logstr("UDP DATAGRAM SENT; WAITING FOR PEER\n");
    uint8_t bytes[1472];int n=0;
    while(bcm_session_active&&network_app_status()==NETWORK_APP_OPEN){
        network_pump();n=network_app_read(bytes,sizeof(bytes));if(n)break;
        __asm__ volatile("hlt");
    }
    if(n>0){logstr("UDP REPLY BYTES: ");logdec((unsigned)n);emit('\n');}
    else logstr("NO UDP REPLY\n");
    network_app_close();
}
static int bcm_session_start(void){
    bcm_start_claimed=1;
    if(bcm_session_active){logstr("ETHERNET ALREADY ACTIVE; NETDOWN TO DISCONNECT\n");return 0;}
    struct network_link link;struct bcm_net_result r;
    logstr("BCMNET BUILD 68: GUARDED RESET AND POLLING ETHERNET\n");
    if(!bcm_pci_net_open(&link,&r)){
        static const char *const reasons[]={"LINK INITIALIZATION REFUSED","PCI OR OWNERSHIP ISOLATION",
            "CONTROLLER RESET OR FIRMWARE HANDOVER","LINK NOT RESOLVED AFTER RESET",
            "NO CONTIGUOUS DMA MEMORY","DMA ENGINE START OR RCB VERIFICATION","OPEN","REBOOT REQUIRED"};
        logstr("BCMNET REFUSED: ");logstr(reasons[r.stage]);emit('\n');
        if(r.reset_phase){logstr("RESET PHASE: ");logstr(r.reset_phase);emit('\n');}
        if(r.dma_phase){logstr("DMA PHASE: ");logstr(r.dma_phase);emit('\n');}
        if(r.reg){field("REGISTER: ",r.reg);field("OBSERVED: ",r.observed);}
        if(r.isolated)logstr("PCI BUS MASTERING OFF\n");
        logstr("NO ETHERNET SESSION STARTED\n");return 0;
    }
    logstr("[OK] BCM57785 DMA ONLINE; PHY ");logdec(r.mbps);logstr(" Mbps\n");
    bcm_session_active=1;bcm_speed=r.mbps;bcm_state=NETWORK_LINK_WAITING;
    if(network_link_start(&link,20000))return 1;
    logstr("BCM57785 DHCP START FAILED\n");bcm_session_close(0);return 0;
}
static void shell_bcmnet(void){
    if(bcm_session_start()){
        uint64_t begin=timer_ticks();
        while(bcm_session_active&&timer_ticks()-begin<2100){
            network_pump();
            if(bcm_state==NETWORK_LINK_LEASED){
                logstr("[OK] BCM57785 DHCP LEASE: ");ipv4_print(bcm_lease.address);emit('\n');
                shell_ipconfig();logstr("ETHERNET SESSION ACTIVE; NETDOWN TO DISCONNECT\n");return;
            }
            if(!bcm_session_active)break;
            __asm__ volatile("hlt");
        }
        logstr("BCM57785 DHCP NO LEASE\n");if(bcm_session_active)bcm_session_close(0);
    }
}
static void shell_bcmlink(void){
    struct bcm_link_result r;
    int ok=bcm_pci_link_start(&r);
    if(!ok){
        static const char * const stages[]={"TARGET/BAR/POWER REFUSED","OWNERSHIP OR DMA ISOLATION REFUSED",
            "MDIO CLOCK/ACCESS FAILED","UNKNOWN OR UNRESPONSIVE PHY","PHY RESET FAILED",
            "ADVERTISEMENT FAILED","LINK STATUS READ FAILED","LINK UP","LINK DOWN","REBOOT REQUIRED",
            "PCI ID OR CONFIGURATION CHANGED","PCI MEMORY DECODE OR BAR GEOMETRY REFUSED",
            "PCI POWER STATE OR CAPABILITIES REFUSED","ASIC REVISION REFUSED","MMIO MAPPING REFUSED"};
        logstr("BCMLINK FAILED: ");logstr(stages[r.stage]);emit('\n');
        if(r.ownership.reason){
            static const char * const reasons[]={"NONE","PIT OR SESSION TIMEOUT",
                "PCI CONFIGURATION CHANGED","PCIE CAPABILITY OR INTERRUPT STATE",
                "PCIE TRANSACTIONS PENDING","APE ACCESS ENABLED OR UNREADABLE",
                "SRAM WINDOW SELECTOR","BOOTCODE SRAM SIGNATURE",
                "BOOTCODE MANAGEMENT OR PHY TYPE","MAC DATA OR MANAGEMENT MODE",
                "RX MODE","TX MODE","HOST COALESCING","READ DMA","WRITE DMA",
                "PCI COMMAND ISOLATION","MAC STOP READBACK","SRAM MEMORY ARBITER","MSI OR MSI-X ENABLED","SRAM HOST ACCESS CONTROL"};
            logstr("OWNERSHIP REASON: ");logstr(reasons[r.ownership.reason]);emit('\n');
            field("REGISTER: ",r.ownership.reg);field("OBSERVED: ",r.ownership.value);
        }
    }else{
        logstr(r.stage==BCM_LINK_UP?"[OK] PHY LINK UP ":"PHY LINK NOT RESOLVED ");
        logdec(r.link.mbps);logstr(" Mbps ");logstr(r.link.full_duplex?"FULL DUPLEX\n":"\n");
    }
    if(r.stage!=BCM_LINK_REFUSED)logstr("BCMLINK HOST ACCESS REV 55\n");
    if(r.access.sampled){field("HOST CTRL BEFORE: ",r.access.host_before);field("HOST CTRL AFTER: ",r.access.host_after);}
    if(r.access.reg_sampled){
        field("REG SELECT BEFORE: ",r.access.reg_before);field("REG SELECT AFTER: ",r.access.reg_after);
        field("REG MMIO BEFORE: ",r.access.reg_mmio_before);field("REG MMIO AFTER: ",r.access.reg_mmio_after);
    }
    if(r.access.dma_sampled){
        field("READ DMA RAW: ",r.access.dma_raw);field("READ DMA ALTERNATE: ",r.access.dma_alternate);
    }
    if(r.access.dma_canonical_sampled)field("READ DMA CANONICAL: ",r.access.dma_canonical);
    if(r.access.command_sampled){
        field("PCI COMMAND BEFORE: ",r.access.command_before);field("PCI COMMAND AFTER: ",r.access.command_after);
    }
    if(r.access.paths&1u)field("CONFIG SRAM SIG: ",r.access.config_sig);
    if(r.access.paths&2u)field("DIRECT SRAM SIG: ",r.access.direct_sig);
    field("PHY ID: ",r.raw_phy);field("INITIAL BMCR: ",r.initial_bmcr);
    logstr("LINK TEST ONLY; NO DMA OR DHCP. REBOOT BEFORE RETRY.\n");
}
static void shell_wifiinfo(void){
    struct ar9287_probe p;
    if(!ar9287_pci_probe(&p)){
        logstr("WIFIINFO REFUSED: NO SAFE AR9287 MMIO MAPPING\n");return;
    }
    logstr("[OK] AR9287 PASSIVE REGISTER READ\n");
    field("PCI SUBSYSTEM: ",p.subsystem);field("MMIO BAR: ",p.bar);
    field("SILICON REVISION REGISTER: ",p.srev);
    if(p.known)field("AR9287 REVISION: ",p.revision);
    else logstr("AR9287 REVISION UNSUPPORTED OR UNVERIFIED\n");
    logstr("NO EEPROM TRANSACTIONS, RADIO, DMA OR DISK WRITES\n");
}
static struct ar9287_rom wifi_cached_rom;
static unsigned wifi_rom_claimed,wifi_reset_claimed;
static int wifi_reset_ready;
static struct ar9287_reset_trace wifi_reset_trace;
static unsigned wifi_ini_claimed;
static int wifi_ini_ready;
static struct ar9287_ini_trace wifi_ini_trace;
static struct ar9287_campaign wifi_campaign;
static int wifi_software_disabled;
static struct ar9287_scan_result wifi_results;
static unsigned wifi_mask_count(unsigned mask){
    unsigned n=0;while(mask){n+=mask&1u;mask>>=1;}return n;
}
static void shell_wifirom(void){
    if(wifi_software_disabled){logstr("WIFIROM REFUSED: WI-FI DISABLED BY OS\n");return;}
    if(wifi_cached_rom.valid){logstr("[OK] AR9287 EEPROM ALREADY CACHED THIS BOOT\n");return;}
    wifi_rom_claimed=1;
    struct ar9287_rom rom={0};
    enum ar9287_gate g=ar9287_pci_rom(&rom);
    if(rom.rtc_sampled)field("AR9287 INITIAL RTC STATUS: ",rom.rtc_initial);
    if(rom.wake_stage)field("AR9287 WAKE STAGE: ",rom.wake_stage);
    if(rom.awakened)logstr("[OK] AR9287 RTC AWAKE AFTER RESET\n");
    if(rom.master_disabled)logstr("[OK] AR9287 PCI BUS MASTER DISABLED; LEFT DISABLED\n");
    if(g!=AR_GATE_OK||!rom.valid){
        logstr("WIFIROM REFUSED: ");
        switch(g){
        case AR_GATE_PCI: logstr("NO SAFE AR9287 PCI DEVICE");break;
        case AR_GATE_MASTER: logstr("PCI BUS MASTER ENABLED");break;
        case AR_GATE_ASLEEP: logstr("CHIP NOT AWAKE");break;
        case AR_GATE_ACTIVE: logstr("RX/TX/PHY/IRQ ACTIVE OR UNREADABLE");break;
        case AR_GATE_MAP: logstr("MMIO PAGE MAP REFUSED");break;
        case AR_GATE_ROM_BUSY: logstr("EEPROM BUSY, PROTECTED OR UNAVAILABLE");break;
        case AR_GATE_TIMEOUT: logstr("SAFE WAIT EXPIRED");break;
        case AR_GATE_PCIE: logstr("PCI EXPRESS CAPABILITY UNREADABLE OR UNSUPPORTED");break;
        case AR_GATE_DRAIN: logstr("PCI EXPRESS TRANSACTIONS STILL PENDING");break;
        case AR_GATE_DMA_DISABLE: logstr("PCI BUS MASTER DISABLE NOT VERIFIED");break;
        case AR_GATE_WAKE_UNKNOWN: logstr("UNKNOWN RTC STATE");break;
        case AR_GATE_WAKE_IRQ: logstr("WAKE INTERRUPT ISOLATION REFUSED");break;
        case AR_GATE_WAKE_FAILED: logstr("RTC WAKE OR RESET FAILED; REBOOT REQUIRED");break;
        case AR_GATE_REBOOT: logstr("ONE EEPROM ATTEMPT PER BOOT");break;
        default: logstr("EEPROM READ OR VALIDATION FAILED");break;
        }
        emit('\n');return;
    }
    wifi_cached_rom=rom;
    logstr("[OK] AR9287 EEPROM READ AND CHECKSUM VERIFIED\n");
    field("ROM VERSION: ",rom.version);field("ROM LENGTH: ",rom.length);
    field("REGULATORY DOMAIN: ",rom.regulatory[0]);
    field("REGULATORY DOMAIN 2: ",rom.regulatory[1]);
    field("RX CHAIN MASK: ",rom.rx_mask);field("TX CHAIN MASK: ",rom.tx_mask);
    struct ar9287_board board;
    if(ar9287_board_decode(&rom,&board)){
        logstr("[OK] AR9287 BOARD CALIBRATION PLAN READY (NOT APPLIED)\n");
        field("BOARD SETTINGS: ",board.count);field("INI SETTINGS: ",ar9287_ini_count());
    }else logstr("BOARD CALIBRATION PLAN REFUSED; NO RF INITIALIZATION\n");
    field("RF SILENT CONFIG: ",rom.radio.config);
    if(rom.radio.state==AR_RADIO_UNWIRED)logstr("NO EEPROM RF SWITCH; PLATFORM SWITCH UNVERIFIED\n");
    else if(rom.radio.state==AR_RADIO_ON||rom.radio.state==AR_RADIO_OFF){
        field("RF SWITCH GPIO: ",rom.radio.pin);
        logstr(rom.radio.state==AR_RADIO_ON?"GPIO RADIO SWITCH ON\n":"GPIO RADIO SWITCH OFF\n");
        logstr("PLATFORM RADIO STATE NOT VERIFIED\n");
    }else logstr("RF SWITCH STATE UNKNOWN; SCAN NOT ENABLED\n");
    logstr("MAC VALIDATED; NO RX/TX START, DMA ENABLE OR DISK WRITES\n");
}
static void shell_wifiscan(void){
    struct ar9287_survey plan;
    if(!ar9287_survey_plan(&wifi_cached_rom,&plan)){
        logstr("WIFISCAN REFUSED: NO CACHED VALID CALIBRATION PLAN\n");return;
    }
    logstr("CANDIDATE PASSIVE SURVEY CHANNELS (NOT AUTHORIZED):\n");
    for(unsigned i=0;i<plan.count;i++){
        logstr("CHANNEL ");logdec(plan.channel[i]);logstr(" / ");logdec(plan.mhz[i]);logstr(" MHZ");
        struct ar9287_channel c;
        if(ar9287_channel_plan(&wifi_cached_rom,plan.channel[i],&c)){
            logstr(" SYNTH ");loghex(c.synth);
        }
        emit('\n');
    }
    field("REGULATORY DOMAIN: ",plan.regulatory[0]);
    field("AUTHORIZED PASSIVE CHANNEL MASK: ",ar9287_passive_mask(&wifi_cached_rom));
    if(wifi_campaign.state==AR_CAMPAIGN_DONE){
        field("PASSIVE BEACONS ACCEPTED: ",wifi_results.accepted);
        field("DROPPED: ",wifi_results.dropped);field("NETWORKS: ",wifi_results.count);
        field("LIMITED RX CHANNELS: ",wifi_results.saturated);
        for(unsigned i=0;i<wifi_results.count;i++){
            const struct ar9287_ap *ap=&wifi_results.aps[i];
            logstr("AP ");logdec(i+1);logstr(" CH ");logdec(ap->channel);logstr(" ");
            for(unsigned j=0;j<ap->ssid_len;j++){
                unsigned c=ap->ssid[j];emit(c>=32&&c<=126?(char)c:'?');
            }
            emit('\n');
        }
    }else logstr("NO COMPLETED LIVE SURVEY; USE DESKTOP WI-FI SCAN\n");
}

static void shell_netdevices(void){
    unsigned n=0;
    for(unsigned i=0;i<pci_count();i++){
        const struct pci_device *d=pci_get(i);
        if(d->class_code!=2)continue;
        logstr(d->subclass==0?"ETHERNET PCI ":"NETWORK PCI ");
        loghex(d->vendor);logstr(":");loghex(d->device_id);emit('\n');n++;
    }
    logstr("NETWORK CONTROLLERS: ");logdec(n);emit('\n');
    logstr("HARDWARE NETWORK DRIVERS NOT ENABLED\n");
}
/* Multiboot2 data is little-endian; avoid unaligned C pointer reads. */
static uint32_t read32(const uint8_t *p){
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static uint64_t read64(const uint8_t *p){return read32(p)|(uint64_t)read32(p+4)<<32;}
static int contains_word(const uint8_t *p,uint32_t n,const char *needle) {
    unsigned length=0;while(needle[length])length++;
    uint32_t lim=0;while(lim<n&&p[lim])lim++;
    for(uint32_t i=0;i+length<=lim;i++){
        if(i&&p[i-1]!=' ')continue;
        unsigned j=0;while(j<length&&p[i+j]==(uint8_t)needle[j])j++;
        if(j==length&&(i+j==lim||p[i+j]==' '))return 1;
    }
    return 0;
}
static void cpuid(uint32_t leaf,uint32_t *a,uint32_t *b,uint32_t *c,uint32_t *d){
    __asm__ volatile("cpuid":"=a"(*a),"=b"(*b),"=c"(*c),"=d"(*d):"a"(leaf),"c"(0));
}
static int detect_qemu_tcg(void) {
    uint32_t a,b,c,d;
    cpuid(1,&a,&b,&c,&d);
    if(!(c&(1u<<31)))return 0;
    cpuid(0x40000000,&a,&b,&c,&d);
    /* The TCG hypervisor vendor string: TCGTCGTCGTCG. */
    return b==0x54474354 && c==0x43544743 && d==0x47435447;
}
static void log_cpu(void){
    uint32_t a,b,c,d;cpuid(0,&a,&b,&c,&d);
    uint32_t highest_leaf=a;
    logstr("CPU VENDOR: ");
    uint32_t words[]={b,d,c};
    for(unsigned i=0;i<3;i++)for(unsigned j=0;j<4;j++)emit((char)(words[i]>>(8*j)));
    emit('\n');
    if(highest_leaf>=1){cpuid(1,&a,&b,&c,&d);field("CPUID SIGNATURE ",a);}
}
/* Main-loop keyboard input is echoed but not retained in the crash report. */
static void echo(char c){
    if(qemu_debugcon)outb(0xe9,(uint8_t)c);
    if(console_ready)console_char(c);
}
static int equal(const char *a,const char *b){
    while(*a&&*a==*b){a++;b++;}
    return *a==*b;
}
static void shell_memory(void){
    logstr("FREE MAPPED 4K PAGES: ");logdec(pmm_free_count());emit('\n');
    logstr("FREE MAPPED RAM MiB: ");logdec(pmm_free_count()/256);emit('\n');
    logstr("PHYSICAL ALLOCATOR LIMIT: 64 GiB\n");
}
static void short_hex(uint32_t v,unsigned digits){
    static const char hex[]="0123456789ABCDEF";
    for(unsigned n=digits;n;n--)emit(hex[(v>>((n-1)*4))&15]);
}
static void pci_location(const struct pci_device *p){
    short_hex(p->bus,2);emit(':');short_hex(p->slot,2);emit('.');short_hex(p->function,1);
}
static void shell_pci(void){
    for(unsigned i=0;i<pci_count();i++){
        const struct pci_device *p=pci_get(i);
        pci_location(p);emit(' ');short_hex(p->vendor,4);emit(':');short_hex(p->device_id,4);
        logstr(" CLASS ");short_hex(p->class_code,2);short_hex(p->subclass,2);short_hex(p->interface,2);emit('\n');
    }
    logstr("PCI DEVICES: ");logdec(pci_total());emit('\n');
    if(pci_total()>pci_count())logstr("PCI LIST TRUNCATED\n");
}
static uint32_t mmio32(volatile uint8_t *p,unsigned off){return *(volatile uint32_t *)(p+off);}
static uint64_t framebuffer_base,framebuffer_size;
static void probe_ahci(const struct pci_device *p){
    logstr("AHCI CONTROLLER ");pci_location(p);emit('\n');
    uint32_t base=p->bar5&~0xfu;
    if(p->header||!(p->command&2)||!base||(p->bar5&7)||p->bar5==UINT32_MAX){
        logstr("  BAR UNAVAILABLE; NO REGISTER ACCESS\n");return;
    }
    if(framebuffer_size&&framebuffer_base<((uint64_t)base+0x1100)&&
       (uint64_t)base<framebuffer_base+framebuffer_size){
        logstr("  FRAMEBUFFER OVERLAP; NO REGISTER ACCESS\n");return;
    }
    volatile uint8_t *r=vm_mmio_map(base,0x1100);
    if(!r){logstr("  MMIO NOT SAFELY MAPPABLE\n");return;}
    uint32_t ghc=mmio32(r,4),cap=mmio32(r,0),pi=mmio32(r,0xc);
    uint32_t present=0,signatures[32]={0};
    int enabled=ghc!=UINT32_MAX&&cap!=UINT32_MAX&&(ghc&(1u<<31));
    if(enabled)for(unsigned port=0;port<=(cap&31);port++)if(pi&(1u<<port)){
        unsigned off=0x100+0x80*port;
        uint32_t status=mmio32(r,off+0x28);
        if((status&15)==3){present|=1u<<port;signatures[port]=mmio32(r,off+0x24);}
    }
    vm_mmio_unmap();
    if(!enabled){logstr("  AHCI MODE NOT ENABLED; NO PORT PROBE\n");return;}
    for(unsigned port=0;port<32;port++)if(present&(1u<<port)){
        logstr("  SATA LINK UP PORT ");logdec(port);logstr(" SIGNATURE ");short_hex(signatures[port],8);emit('\n');
    }
    if(!present)logstr("  NO ACTIVE SATA LINKS OBSERVED\n");
    logstr("  AHCI SATA READS; GUARDED FORMAT\n");
}
static void log_ahci_error(void){
    const struct ahci_diag *d=ahci_diagnostic();
    if(!d->reason)return;
    logstr("AHCI: ");logstr(d->reason);emit('\n');
    if(d->port!=UINT32_MAX){
        logstr("PORT ");logdec(d->port);logstr(" TFD ");short_hex(d->tfd,8);
        logstr(" IS ");short_hex(d->is,8);emit('\n');
        logstr("CI ");short_hex(d->ci,8);logstr(" CMD ");short_hex(d->cmd,8);emit('\n');
    }
}
static void shell_disks(void){
    unsigned controllers=0;
    for(unsigned i=0;i<pci_count();i++){
        const struct pci_device *p=pci_get(i);
        if(p->class_code!=1)continue;
        controllers++;
        if(p->subclass==6&&p->interface==1)probe_ahci(p);
        else {
            logstr(p->subclass==1?"IDE CONTROLLER ":"OTHER STORAGE CONTROLLER ");
            pci_location(p);emit('\n');
        }
    }
    logstr("STORAGE CONTROLLERS: ");logdec(controllers);emit('\n');
    unsigned count=ata_probe();
    for(unsigned i=0;i<count;i++){
        const struct ata_disk *d=ata_get(i);
        logstr("ATA DISK ");logdec(i);emit(' ');logstr(d->model);
        logstr(" SECTORS: ");logdec(d->sectors);emit('\n');
    }
    logstr("READABLE ATA DISKS: ");logdec(count);emit('\n');
    unsigned sata=ahci_probe();
    for(unsigned i=0;i<sata;i++){
        const struct ahci_disk *d=ahci_get(i);
        logstr("AHCI DISK ");logdec(i);logstr(" PORT ");logdec(d->port);emit(' ');
        logstr(d->model);emit('\n');
        logstr("  SECTORS: ");logdec(d->sectors);emit('\n');
    }
    logstr("READABLE AHCI DISKS: ");logdec(sata);emit('\n');
    log_ahci_error();
    logstr("NO DISK WRITES\n");
}
static void sector_summary(const uint8_t sector[512],const char *name){
    uint32_t hash=2166136261u;
    for(unsigned n=0;n<512;n++)hash=(hash^sector[n])*16777619u;
    logstr("[OK] ");logstr(name);logstr(" DISK 0 LBA 0 READ: 512 BYTES\n");
    logstr("FNV1A32 ");short_hex(hash,8);emit('\n');
    logstr(sector[510]==0x55&&sector[511]==0xaa?"MBR SIGNATURE: 55AA\n":"MBR SIGNATURE NOT PRESENT\n");
    logstr("NO DISK WRITES\n");
}
static void shell_read0(int only_ide){
    uint8_t sector[512];
    if(!only_ide&&ahci_probe()){
        if(!ahci_read(ahci_get(0),0,sector)){log_ahci_error();return;}
        sector_summary(sector,"AHCI");return;
    }
    if(!only_ide)log_ahci_error();
    if(!ata_probe()){logstr("NO SUPPORTED READABLE DISK\n");return;}
    if(!ata_read0(ata_get(0),sector)){logstr("ATA SECTOR READ FAILED\n");return;}
    sector_summary(sector,"ATA");
}
static int read_sata(void *ctx,uint64_t lba,uint8_t data[512]){return ahci_read(ctx,lba,data);}
static int read_ide(void *ctx,uint64_t lba,uint8_t data[512]){return ata_read(ctx,lba,data);}
static struct partition_table partitions;
static void shell_parts(void){
    enum part_kind kind;
    int sata=ahci_probe()!=0;
    if(sata){
        const struct ahci_disk *d=ahci_get(0);
        logstr("PARTITIONS: AHCI DISK 0\n");
        kind=partition_read(read_sata,(void *)d,d->sectors,&partitions);
    }else if(ata_probe()){
        const struct ata_disk *d=ata_get(0);
        logstr("PARTITIONS: ATA DISK 0\n");
        kind=partition_read(read_ide,(void *)d,d->sectors,&partitions);
    }else {log_ahci_error();logstr("NO SUPPORTED READABLE DISK\n");return;}
    if(kind==PART_GPT||kind==PART_MBR){
        logstr(kind==PART_GPT?"[OK] GPT PRIMARY TABLE CRC VERIFIED\n":"[OK] MBR PRIMARY TABLE VALIDATED\n");
        for(unsigned i=0;i<partitions.count;i++){
            const struct partition *p=&partitions.entries[i];
            logstr("PART ");logdec(p->index);logstr(" START ");logdec(p->first);
            logstr(" SECTORS ");logdec(p->last-p->first+1);
            if(kind==PART_MBR){logstr(" TYPE ");short_hex(p->mbr_type,2);}
            emit('\n');
        }
        logstr("PARTITION COUNT: ");logdec(partitions.count);emit('\n');
    }else{
        logstr(kind==PART_NONE?"NO MBR SIGNATURE\n":kind==PART_IO?"PARTITION READ FAILED\n":
               kind==PART_UNSUPPORTED?"GPT ENTRY FORMAT OR COUNT NOT SUPPORTED\n":"INVALID PARTITION TABLE\n");
        if(kind==PART_IO&&sata)log_ahci_error();
    }
    logstr("NO DISK WRITES\n");
}
static char *next_word(char **at){
    char *p=*at;while(*p==' ')p++;
    if(!*p){*at=p;return NULL;}
    char *w=p;while(*p&&*p!=' ')p++;
    if(*p)*p++=0;
    *at=p;return w;
}
static int number(const char *s,unsigned *n){
    if(!s||!*s)return 0;
    unsigned v=0;
    while(*s){if(*s<'0'||*s>'9'||v>1000)return 0;v=v*10+(unsigned)(*s++-'0');}
    *n=v;return 1;
}
/* Explicit, one-shot first-frame operation, not a connection attempt.
 * No automatic country inference, no password, no arbitrary frame. */
static void shell_wifitx(char *args,unsigned exchange){
    char *country=next_word(&args);unsigned index;
    if(!country||!equal(country,"gb")||!number(next_word(&args),&index)||!index||next_word(&args)){
        logstr(exchange?"USAGE: WIFIAUTH GB AP-NUMBER (UK, OWN NETWORK ONLY)\n":"USAGE: WIFITX GB AP-NUMBER (UK, OWN NETWORK ONLY)\n");return;
    }
    if(wifi_software_disabled||wifi_campaign.state!=AR_CAMPAIGN_DONE||index>wifi_results.count){
        logstr("WIFITX REFUSED: NO COMPLETED ENABLED PHYSICAL SURVEY\n");return;
    }
    const struct ar9287_ap *ap=&wifi_results.aps[index-1];
    struct ar9287_first_tx_power power;
    if(!ap->ssid_len||!ap->wpa2_psk_ccmp){
        logstr("WIFITX REFUSED: SELECTED AP NOT SUPPORTED WPA2 PSK/CCMP PROFILE\n");
        field("AP SECURITY FLAGS: ",ap->security);return;
    }
    enum ar9287_first_tx_gate gate=ar9287_first_tx_check(&wifi_cached_rom,ap->channel,1,&power);
    if(gate!=AR_FIRST_OK){
        static const char *const reason[]={"OK","GB CHANNEL/BOARD DOMAIN","BOARD TX CHAIN",
            "FACTORY OLPC CHAIN 0","FACTORY OLPC CHAIN 1","OLPC TEMPERATURE/GAIN",
            "WORLD CTL OFDM","WORLD CTL CCK","WORLD CTL HT20","RATE TARGET OR POWER LIMIT"};
        logstr("WIFITX REFUSED: ");logstr(reason[gate]);emit('\n');
        field("POWER GATE: ",gate);return;
    }
    struct wpa2_join_peer peer={.ssid_len=ap->ssid_len,.channel=ap->channel};
    for(unsigned i=0;i<6;i++){peer.ap[i]=ap->bssid[i];peer.station[i]=wifi_cached_rom.mac[i];}
    for(unsigned i=0;i<ap->ssid_len;i++)peer.ssid[i]=ap->ssid[i];
    struct ar9287_fresh_beacon fresh;struct ar9287_phy_trace phy;
    struct ar9287_rx_trace rx;struct ar9287_join_stage_trace join;
    if(!ar9287_pci_fresh_beacon(&wifi_cached_rom,&peer,1,&fresh,&phy,&rx,&join)){
        logstr("WIFITX REFUSED: SELECTED PEER FRESH BEACON OR MAC STAGING\n");
        field("PHY PHASE: ",phy.phase);field("RX PHASE: ",rx.phase);
        field("JOIN PHASE: ",join.phase);field("REG: ",join.detail.reg);
        field("OBSERVED: ",join.detail.observed);return;
    }
    struct ar9287_ini_trace pt;struct ar9287_tx_trace tx;
    enum ar9287_tx_result result=exchange?ar9287_pci_auth_exchange(&wifi_cached_rom,&fresh,1,0,&pt,&phy,&tx):
        ar9287_pci_tx_auth(&wifi_cached_rom,&fresh,1,0,&pt,&phy,&tx);
    field("POWER STAGE: ",pt.phase);field("POWER REG: ",pt.reg);field("POWER OBSERVED: ",pt.observed);
    field("PHY PHASE: ",phy.phase);field("PHY REG: ",phy.reg);field("PHY OBSERVED: ",phy.observed);
    field("TX PHASE: ",tx.phase);field("TX REG: ",tx.reg);field("TX OBSERVED: ",tx.observed);
    field("TX STATUS1: ",tx.status1);field("TX STATUS9: ",tx.status9);
    field("TX ISOLATED: ",tx.isolated);field("RF QUIET: ",tx.rf_quiet);
    field("TX DETECTOR SAMPLED: ",tx.detector_sampled);
    if(tx.detector_sampled){
        field("TX PDADC BEFORE: ",tx.detector_before);field("TX PDADC AFTER: ",tx.detector_after);
        field("TX TEMP CANDIDATE: ",tx.temp_ready);
        if(tx.temp_ready)field("TX TEMP FIELD: ",tx.temp_field);
    }
    if(exchange){
        field("AUTH RX ISOLATED AND VERIFIED: ",tx.rx_verified);
        field("AP AUTH RESPONSE: ",tx.auth_response);
        if(tx.auth_response)field("AP AUTH STATUS: ",tx.auth_status);
    }
    if(result==AR_TX_ACKED)logstr("PHYSICAL AUTH FRAME ACKED; NOT ASSOCIATED\n");
    else if(result==AR_TX_NO_ACK)logstr("PHYSICAL AUTH FRAME COMPLETED WITHOUT ACK\n");
    else logstr("WIFITX REFUSED; NO CONNECTION VERIFIED\n");
    logstr("ONE FRAME ONLY; NO PASSWORD, WPA2 OR DHCP ATTEMPT\n");
}
static int hex_token(const char *s,uint32_t *out){
    if(!s)return 0;
    uint32_t v=0;
    for(unsigned i=0;i<8;i++){char c=*s++;if(c>='0'&&c<='9')v=(v<<4)|(c-'0');
        else if(c>='a'&&c<='f')v=(v<<4)|(c-'a'+10);else return 0;}
    if(*s)return 0;
    *out=v;return 1;
}
static int bytes_equal(const uint8_t *a,const uint8_t *b,unsigned len){
    for(unsigned i=0;i<len;i++)if(a[i]!=b[i])return 0;
    return 1;
}
static void show_volume(const uint8_t b[512],uint64_t len){
    struct volume_info v;
    enum volume_kind k=volume_inspect(b,len,&v);
    if(k==VOL_NTFS){
        logstr("NTFS BOOT SECTOR RECOGNIZED; CLUSTER BYTES ");logdec(v.cluster_bytes);emit('\n');
        logstr("MFT CLUSTER ");logdec(v.mft_lcn);emit('\n');
    }else if(k==VOL_FAT32){
        logstr("FAT32 BOOT SECTOR RECOGNIZED; CLUSTER BYTES ");logdec(v.cluster_bytes);emit('\n');
    }else logstr("UNKNOWN OR UNSUPPORTED FILESYSTEM\n");
}
static void shell_volumes(unsigned disk){
    if(disk>=ahci_probe()){logstr("NO SUCH AHCI DISK\n");return;}
    const struct ahci_disk *d=ahci_get(disk);
    enum part_kind k=partition_read(read_sata,(void *)d,d->sectors,&partitions);
    if(k!=PART_MBR&&k!=PART_GPT){logstr("NO VALID PRIMARY PARTITION TABLE\n");return;}
    for(unsigned i=0;i<partitions.count;i++){
        const struct partition *p=&partitions.entries[i];
        uint8_t sector[512];logstr("DISK ");logdec(disk);logstr(" PART ");logdec(p->index);
        logstr(" START ");logdec(p->first);logstr(" SECTORS ");logdec(p->last-p->first+1);emit('\n');
        if(ahci_read(d,p->first,sector))show_volume(sector,p->last-p->first+1);
        else log_ahci_error();
    }
    logstr("NO DISK WRITES\n");
}
/* The NTFS reader receives only a partition-bounded read callback. */
struct ntfs_context {const struct ahci_disk *disk;uint64_t first,sectors;};
static struct ntfs_fs ntfs;
static struct ntfs_context ntfs_ctx;
static int ntfs_sector(void *opaque,uint64_t lba,uint8_t data[512]){
    struct ntfs_context *c=opaque;
    return lba<c->sectors&&ahci_read(c->disk,c->first+lba,data);
}
static int ntfs_select(unsigned disk,unsigned part){
    if(disk>=ahci_probe()){logstr("NO SUCH AHCI DISK\n");return 0;}
    const struct ahci_disk *d=ahci_get(disk);
    enum part_kind k=partition_read(read_sata,(void *)d,d->sectors,&partitions);
    if(k!=PART_MBR&&k!=PART_GPT){logstr("NO VALID PRIMARY PARTITION TABLE\n");return 0;}
    for(unsigned i=0;i<partitions.count;i++){
        const struct partition *p=&partitions.entries[i];
        if(p->index!=part)continue;
        ntfs_ctx=(struct ntfs_context){d,p->first,p->last-p->first+1};
        if(ntfs_open(&ntfs,ntfs_sector,&ntfs_ctx,ntfs_ctx.sectors))return 1;
        logstr("NTFS READ REFUSED: ");logstr(ntfs.error);emit('\n');return 0;
    }
    logstr("NO SUCH PRIMARY PARTITION\n");return 0;
}
/* Explicit read-only VM test. Read complete bounded bytes from the chosen
 * NTFS volume before entering ring 3. No disk writer is reachable there. */
static void shell_winread(char *args){
    unsigned disk,part,n;uint64_t id,size;
    uint8_t data[NTFS_PREVIEW_LIMIT];
    if(!qemu_debugcon){logstr("WINREAD AVAILABLE ONLY IN QEMU TEST MODE\n");return;}
    if(!number(next_word(&args),&disk)||!number(next_word(&args),&part)){
        logstr("USAGE: WINREAD DISK PART PATH\n");return;
    }
    char *path=next_word(&args);
    if(!path||next_word(&args)){logstr("USAGE: WINREAD DISK PART PATH\n");return;}
    if(!ntfs_select(disk,part)||!ntfs_resolve(&ntfs,path,0,&id)||
       !ntfs_preview(&ntfs,id,data,&n,&size)||size!=n||size>NINJA_IO_LIMIT){
        logstr("WINREAD REFUSED - COMPLETE FILE UP TO 256 BYTES REQUIRED\n");return;
    }
    uint32_t hash=2166136261u;
    for(unsigned i=0;i<n;i++)hash=(hash^data[i])*16777619u;
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli":"=r"(flags)::"memory");
    int good=user_image_disk_test(data,n,hash);
    if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
    if(!good){logstr("WINREAD PE EXECUTION FAILED\n");return;}
    logstr("[OK] WIN32 NTFS READONLY SNAPSHOT RING 3 CHECKSUM ");short_hex(hash,8);emit('\n');
    logstr("WINREAD BYTES: ");logdec(n);emit('\n');
}
/* Test-only disk-backed PE launch. It runs the disk bytes only after
 * exact trusted-fixture matching, and captures output in RAM. */
static uint8_t winrun_image[NTFS_COMPLETE_LIMIT];
static void shell_winrun(char *args){
    unsigned disk,part,n,len=0;uint64_t id;
    uint8_t output[NINJA_IO_LIMIT];
    if(!qemu_debugcon){logstr("WINRUN AVAILABLE ONLY IN QEMU TEST MODE\n");return;}
    if(!number(next_word(&args),&disk)||!number(next_word(&args),&part)){
        logstr("USAGE: WINRUN DISK PART PATH\n");return;
    }
    char *path=next_word(&args);
    if(!path||next_word(&args)){logstr("USAGE: WINRUN DISK PART PATH\n");return;}
    if(!ntfs_select(disk,part)||!ntfs_resolve(&ntfs,path,0,&id)||
       !ntfs_read_complete(&ntfs,id,winrun_image,sizeof(winrun_image),&n)||!n){
        logstr("WINRUN REFUSED - NO COMPLETE EXECUTABLE\n");return;
    }
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli":"=r"(flags)::"memory");
    int good=user_image_disk_exe_test(winrun_image,n,output,&len);
    if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
    for(unsigned i=0;i<n;i++)winrun_image[i]=0;
    if(!good){logstr("WINRUN REFUSED - TRUSTED PE EXECUTION NOT VERIFIED\n");return;}
    uint32_t hash=2166136261u;
    for(unsigned i=0;i<len;i++)hash=(hash^output[i])*16777619u;
    logstr("[OK] WINDOWS PE32+ EXECUTED FROM NTFS DISK BYTES ");logdec(n);emit('\n');
    logstr("WINRUN OUTPUT CHECKSUM ");short_hex(hash,8);emit('\n');
}
/* Removable media carries the verified standalone boot image. Installed
 * media deliberately has no installer module and cannot deploy itself. */
static struct boot_recipe boot_recipe;
static struct {
    int active;
    unsigned disk;
    uint32_t token;
    uint64_t deadline;
    struct ahci_disk identity;
    uint8_t mbr[512],boot[512],data[512];
} pending_install;
static int same_disk(const struct ahci_disk *,const struct ahci_disk *);
static void install_preview(char *args){
    unsigned disk,part;
    pending_install.active=0;
    logstr("INSTALL PREVIEW ONLY - NO WRITES\n");
    if(!number(next_word(&args),&disk)||!number(next_word(&args),&part)||part!=1||next_word(&args)){
        logstr("USAGE: INSTALL DISK 1\n");return;
    }
    if(disk>=ahci_probe()){logstr("NO SUCH AHCI DISK\n");return;}
    const struct ahci_disk *d=ahci_get(disk);
    logstr("DISK ");logdec(disk);emit(' ');logstr(d->model);emit('\n');
    if(!ahci_read(d,0,pending_install.mbr)||
       !install_layout_validate(pending_install.mbr,d->sectors)||
       partition_read(read_sata,(void *)d,d->sectors,&partitions)!=PART_MBR||partitions.count!=2||
       !ahci_read(d,INSTALL_FIRST,pending_install.boot)||!ahci_read(d,INSTALL_END,pending_install.data)){
        logstr("INSTALL PLAN REFUSED: REQUIRES EXACT TWO-PARTITION MBR LAYOUT\n");return;
    }
    uint64_t last=partitions.entries[1].last;
    logstr("BOOT PARTITION 1: LBA 2048, SECTORS 204800 (100 MiB)\n");
    show_volume(pending_install.boot,INSTALL_COUNT);
    if(!ntfs_select(disk,2)){
        logstr("INSTALL PLAN REFUSED: DATA PARTITION NOT VALIDATED\n");return;
    }
    logstr("[OK] NTFS DATA PARTITION 2 MFT AND ROOT VALIDATED\n");
    logstr("PRESERVE LBA ");logdec(INSTALL_END);logstr(" THROUGH ");logdec(last);emit('\n');
    logstr("PROPOSED: FAT32 BOOT PARTITION 1, BIOS/UEFI LOADER\n");
    logstr("INSTALL ERASES PARTITION 1 AND REPLACES MBR BOOT CODE/GAP.\n");
    logstr("BACK UP BOTH PARTITIONS FIRST. PARTITION 2 WILL NOT BE FORMATTED.\n");
    logstr("[OK] INSTALL LAYOUT PREVIEW; NO DISK WRITES\n");
    if(!boot_recipe.data){logstr("INSTALL MEDIA REQUIRED; NO DEPLOYMENT AVAILABLE.\n");return;}
    if(!d->lba48||!d->flush_ext){logstr("INSTALL REQUIRES LBA48 SATA DISK WITH CACHE FLUSH; NO WRITES\n");return;}
    uint32_t token=(uint32_t)timer_ticks()^0x4e494e4au^disk;
    for(unsigned i=0;i<512;i++)token=(token^pending_install.mbr[i]^pending_install.boot[i]^pending_install.data[i])*16777619u;
    pending_install.disk=disk;pending_install.token=token;pending_install.identity=*d;
    pending_install.deadline=timer_ticks()+12000;pending_install.active=1;
    logstr("EXPERIMENTAL INSTALL: USE ONLY A BACKED-UP TEST DISK.\n");
    logstr("TYPE WITHIN 120 SECONDS: DEPLOY ");logdec(disk);logstr(" 1 ");short_hex(token,8);emit('\n');
    logstr("OR TYPE CANCEL.\n");
}
static void ntfs_entry(void *ctx,uint64_t id,int directory,const char *name){
    (void)ctx;
    logstr("MFT ");logdec(id);logstr(directory?" DIR ":" FILE ");logstr(name);emit('\n');
}
static int record_number(const char *s,uint64_t *n){
    if(!s||!*s)return 0;
    uint64_t v=0,limit=UINT64_C(0xffffffffffff);
    for(;*s;s++){
        if(*s<'0'||*s>'9'||v>(limit-(unsigned)(*s-'0'))/10)return 0;
        v=v*10+(unsigned)(*s-'0');
    }
    *n=v;return 1;
}
static void shell_ntfs(const char *cmd,char *args){
    unsigned disk,part;
    uint64_t id=5;
    int info=equal(cmd,"ntfs"),cat=equal(cmd,"cat");
    if(!number(next_word(&args),&disk)||!number(next_word(&args),&part)||!part){
        logstr("USAGE: NTFS DISK PART; DIR DISK PART [MFT OR PATH]; CAT DISK PART MFT OR PATH\n");return;
    }
    char *arg=next_word(&args);
    if((info&&arg)||(cat&&!arg)||next_word(&args)){
        logstr("USAGE: NTFS DISK PART; DIR DISK PART [MFT OR PATH]; CAT DISK PART MFT OR PATH\n");return;
    }
    if(!ntfs_select(disk,part))return;
    if(arg&&!record_number(arg,&id)&&!ntfs_resolve(&ntfs,arg,!cat,&id)){
        logstr("NTFS PATH REFUSED: ");logstr(ntfs.error);emit('\n');return;
    }
    logstr("[OK] NTFS MFT AND ROOT RECORD VALIDATED\n");
    if(info){
        logstr("MFT RECORD BYTES: ");logdec(ntfs.record_bytes);emit('\n');
        logstr("MFT STREAM BYTES: ");logdec(ntfs.mft.size);emit('\n');
        logstr("MFT DATA RUNS: ");logdec(ntfs.mft.count);emit('\n');
    }else if(cat){
        uint8_t data[NTFS_PREVIEW_LIMIT];unsigned got;uint64_t size;
        if(ntfs_preview(&ntfs,id,data,&got,&size)){
            logstr("FILE BYTES: ");logdec(size);logstr("; PREVIEW BYTES: ");logdec(got);emit('\n');
            uint32_t hash=2166136261u;
            for(unsigned i=0;i<got;i++){hash=(hash^data[i])*16777619u;}
            logstr("PREVIEW FNV1A32 ");short_hex(hash,8);emit('\n');
            logstr("===== FILE PREVIEW =====\n");
            for(unsigned i=0;i<got;i++){
                uint8_t c=data[i];
                if(c=='\r')continue;
                emit(c=='\n'?'\n':c>=32&&c<127?(char)c:'.');
            }
            logstr("\n===== END FILE PREVIEW =====\n");
            if(size>got)logstr("PREVIEW TRUNCATED\n");
        }else{logstr("NTFS READ REFUSED: ");logstr(ntfs.error);emit('\n');}
    }else{
        unsigned count;
        if(ntfs_list(&ntfs,id,ntfs_entry,NULL,&count)){
            logstr("[OK] DIRECTORY INDEX VALIDATED; ENTRIES: ");logdec(count);emit('\n');
        }else{logstr("NTFS DIRECTORY INCOMPLETE: ");logstr(ntfs.error);emit('\n');}
    }
    logstr("READ ONLY - NO DISK WRITES\n");
}
/* The callbacks are restricted to the one validated preallocated report
 * stream. No generic sector-write command and no writes from panic context. */
struct report_file_context {const struct ahci_disk *disk;uint64_t first;};
static uint8_t saved_text[LOG_TEXT_MAX];
static int report_file_read(void *ctx,unsigned off,unsigned count,uint8_t *data){
    struct report_file_context *c=ctx;
    return count&&off<LOG_FILE_BYTES/512&&count<=LOG_FILE_BYTES/512-off&&
        ahci_read_many(c->disk,c->first+off,count,data);
}
static int report_file_write(void *ctx,unsigned off,unsigned count,const uint8_t *data){
    struct report_file_context *c=ctx;
    return count&&off<LOG_FILE_BYTES/512&&count<=LOG_FILE_BYTES/512-off&&
        ahci_write_many(c->disk,c->first+off,count,data);
}
static int report_file_flush(void *ctx){return ahci_flush(((struct report_file_context *)ctx)->disk);}
static void shell_report_file(const char *cmd,char *args){
    unsigned disk,part;
    if(!number(next_word(&args),&disk)||!number(next_word(&args),&part)||!part||next_word(&args)){
        logstr("USAGE: LOGINFO|SAVELOG|SHOWLOG DISK PART\n");return;
    }
    int save=equal(cmd,"savelog"),show=equal(cmd,"showlog");
    if(!ntfs_select(disk,part))return;
    uint64_t first,id;
    if(!ntfs_report_location(&ntfs,&first,&id)||first>=ntfs_ctx.sectors||
       LOG_FILE_BYTES/512>ntfs_ctx.sectors-first){
        logstr("REPORT FILE REFUSED: ");logstr(ntfs.error?ntfs.error:"BOUNDS");emit('\n');return;
    }
    const struct ahci_disk *d=ntfs_ctx.disk;
    if(save&&(!d->lba48||!d->flush_ext)){logstr("REPORT WRITE REQUIRES ATA LBA48 AND FLUSH CACHE EXT\n");return;}
    struct report_file_context c={d,ntfs_ctx.first+first};
    const struct log_ops ops={report_file_read,save?report_file_write:NULL,save?report_file_flush:NULL};
    struct log_info info;
    if(save){
        if(!logstore_save(&ops,&c,(const uint8_t *)ninja_report.text,ninja_report.length,ninja_report.dropped,&info)){
            logstr("REPORT SAVE REFUSED OR INCOMPLETE; PREVIOUS VALID SLOT RETAINED IF I/O PERMITS\n");return;
        }
        logstr("[OK] NTFS REPORT FILE SAVED AND VERIFIED\n");
    }else{
        if(!logstore_read(&ops,&c,&info,saved_text)){logstr("NO VALID REPORT SLOT OR READ FAILED\n");return;}
        logstr("[OK] NTFS REPORT FILE VALIDATED\n");
    }
    logstr("REPORT MFT RECORD: ");logdec(id);emit('\n');
    logstr("REPORT GENERATION: ");logdec(info.sequence);emit('\n');
    logstr("REPORT BYTES: ");logdec(info.length);emit('\n');
    logstr("REPORT DROPPED BYTES: ");logdec(info.dropped);emit('\n');
    logstr("REPORT CRC32: ");short_hex(info.checksum,8);emit('\n');
    if(show&&info.length){
        unsigned from=info.length>1024?info.length-1024:0;
        logstr("===== SAVED REPORT TAIL =====\n");
        for(unsigned j=from;j<info.length;j++){
            uint8_t c0=saved_text[j];if(c0=='\r')continue;
            echo(c0=='\n'?'\n':c0>=32&&c0<127?(char)c0:'.');
        }
        logstr("\n===== END SAVED REPORT TAIL =====\n");
    }
    logstr(save?"ONLY REPORT FILE DATA WRITTEN\n":"READ ONLY - NO DISK WRITES\n");
}
static struct ntfs_recipe recipes[4];
static unsigned recipe_count;
static const struct ntfs_recipe *find_recipe(uint64_t first,uint64_t len){
    for(unsigned i=0;i<recipe_count;i++)if(recipes[i].first==first&&recipes[i].sectors==len)return &recipes[i];
    return NULL;
}
static struct {
    int active,ntfs;
    unsigned disk,part;
    uint64_t first,sectors;
    struct ntfs_recipe recipe;
    uint32_t token;
    uint64_t deadline;
    struct ahci_disk identity;
    struct fat32_plan plan;
    uint8_t mbr[512],vbr[512];
} pending;
static int same_disk(const struct ahci_disk *a,const struct ahci_disk *b){
    return a->pci_index==b->pci_index&&a->port==b->port&&a->sectors==b->sectors&&
        a->lba48==b->lba48&&a->flush_ext==b->flush_ext&&equal(a->model,b->model)&&bytes_equal(a->serial,b->serial,20);
}
static void format_preview(char *args){
    pending.active=0;
    char *fs=next_word(&args);
    int ntfs=fs&&equal(fs,"ntfs");
    unsigned disk,part;
    if(!fs||(!ntfs&&!equal(fs,"fat32"))||!number(next_word(&args),&disk)||!number(next_word(&args),&part)||
       next_word(&args)||!part||part>4){logstr("USAGE: FORMAT FAT32|NTFS DISK PART (MBR ONLY)\n");return;}
    if(disk>=ahci_probe()){logstr("NO SUCH AHCI DISK\n");return;}
    const struct ahci_disk *d=ahci_get(disk);
    if(!d->lba48||!d->flush_ext){logstr("DISK DOES NOT SUPPORT REQUIRED ATA WRITE/FLUSH COMMANDS\n");return;}
    if(partition_read(read_sata,(void *)d,d->sectors,&partitions)!=PART_MBR||
       !ahci_read(d,0,pending.mbr)){logstr("FORMAT REQUIRES A VALID MBR TABLE; NO WRITES\n");return;}
    const struct partition *p=NULL;
    for(unsigned i=0;i<partitions.count;i++)if(partitions.entries[i].index==part)p=&partitions.entries[i];
    if(!p||pending.mbr[446+(part-1)*16]!=0||p->first<2048||
       (p->mbr_type!=7&&p->mbr_type!=0x0b&&p->mbr_type!=0x0c)){
        logstr("REFUSED: ONLY NON-ACTIVE PRIMARY DATA PARTITIONS TYPE 07/0B/0C\n");return;
    }
    if(!ahci_read(d,p->first,pending.vbr)){log_ahci_error();return;}
    uint64_t len=p->last-p->first+1;
    uint32_t token=2166136261u;
    for(unsigned i=0;i<512;i++)token=(token^pending.mbr[i])*16777619u;
    for(unsigned i=0;i<20;i++)token=(token^d->serial[i])*16777619u;
    token^=(uint32_t)timer_ticks()^(disk<<20)^part;
    if(ntfs){
        const struct ntfs_recipe *r=find_recipe(p->first,len);
        if(!r){logstr("NO VERIFIED NTFS RECIPE FOR THIS EXACT PARTITION GEOMETRY\n");return;}
        if(!ntfs_recipe_validate(r->data,r->size,&pending.recipe)){
            logstr("NTFS RECIPE INVALID; NO WRITES\n");return;
        }
    }else if(!fat32_plan(p->first,len,token,&pending.plan)){
        logstr("PARTITION SIZE NOT SUPPORTED FOR FAT32\n");return;
    }
    pending.ntfs=ntfs;pending.first=p->first;pending.sectors=len;
    pending.identity=*d;pending.disk=disk;pending.part=part;
    pending.token=token;pending.deadline=timer_ticks()+12000;pending.active=1;
    logstr("FORMAT PREVIEW ONLY - NO WRITES\nDISK ");logdec(disk);emit(' ');logstr(d->model);emit('\n');
    logstr("PARTITION ");logdec(part);logstr(" START ");logdec(p->first);logstr(" SECTORS ");logdec(len);emit('\n');
    show_volume(pending.vbr,len);
    logstr(ntfs?"VERIFIED NTFS TEMPLATE QUICK FORMAT: EXISTING FILES LOST.\n":"FAT32 QUICK FORMAT WILL DESTROY EXISTING FILE ACCESS.\n");
    logstr(ntfs?"MBR TYPE WILL BE 07. NOT A SECURE ERASE.\n":"MBR TYPE WILL BE 0C. NOT A SECURE ERASE.\n");
    logstr("BACK UP FIRST. CONFIRM ONLY IF THIS IS THE RIGHT PARTITION.\n");
    logstr("TYPE WITHIN 120 SECONDS: ERASE ");logdec(disk);emit(' ');logdec(part);emit(' ');short_hex(token,8);emit('\n');
    logstr("OR TYPE CANCEL.\n");
}
struct format_context {const struct ahci_disk *disk;uint64_t first,sectors;};
static int format_read(void *ctx,uint32_t off,unsigned n,uint8_t *data){
    struct format_context *c=ctx;
    if(!n||off>=c->sectors||n>c->sectors-off)return 0;
    if(ahci_read_many(c->disk,c->first+off,n,data))return 1;
    logstr("DISK READ FAILED LBA ");logdec(c->first+off);logstr(" COUNT ");logdec(n);emit('\n');log_ahci_error();return 0;
}
static int format_write(void *ctx,uint32_t off,unsigned n,const uint8_t *data){
    struct format_context *c=ctx;
    if(!n||off>=c->sectors||n>c->sectors-off)return 0;
    if(ahci_write_many(c->disk,c->first+off,n,data))return 1;
    logstr("DISK WRITE FAILED LBA ");logdec(c->first+off);logstr(" COUNT ");logdec(n);emit('\n');log_ahci_error();return 0;
}
static int format_flush(void *ctx){
    if(ahci_flush(((struct format_context *)ctx)->disk))return 1;
    logstr("DISK FLUSH FAILED\n");log_ahci_error();return 0;
}
static void format_progress(void *ctx,const char *msg){(void)ctx;logstr(msg);emit('\n');}
static void install_confirm(char *args){
    unsigned disk,part;uint32_t token;
    int active=pending_install.active;pending_install.active=0;
    if(!active||timer_ticks()>pending_install.deadline||!number(next_word(&args),&disk)||
       !number(next_word(&args),&part)||!hex_token(next_word(&args),&token)||next_word(&args)||
       part!=1||disk!=pending_install.disk||token!=pending_install.token||!boot_recipe.data){
        logstr("DEPLOY DENIED - NO WRITES; RUN INSTALL AGAIN\n");return;
    }
    uint8_t sector[512];
    if(disk>=ahci_probe()||!same_disk(ahci_get(disk),&pending_install.identity)||
       !ahci_read(ahci_get(disk),0,sector)||!bytes_equal(sector,pending_install.mbr,512)||
       !ahci_read(ahci_get(disk),INSTALL_FIRST,sector)||!bytes_equal(sector,pending_install.boot,512)||
       !ahci_read(ahci_get(disk),INSTALL_END,sector)||!bytes_equal(sector,pending_install.data,512)||
       !ntfs_select(disk,2)){
        logstr("DEPLOY DENIED - DISK OR PARTITION CHANGED; NO WRITES\n");return;
    }
    const struct ahci_disk *d=ahci_get(disk);
    /* The write callback cannot address the NTFS partition or anything beyond it. */
    struct format_context ctx={d,0,INSTALL_END};
    const struct fat32_ops ops={format_read,format_write,format_flush,format_progress};
    logstr("INSTALLING CONFIRMED BOOT PARTITION. DO NOT POWER OFF.\n");
    int result=boot_install_apply(&boot_recipe,pending_install.mbr,d->sectors,&ops,&ctx);
    if(result!=1){
        logstr(result==0?"DEPLOY REFUSED - NO WRITES\n":"INSTALL INCOMPLETE; BOOT PARTITION MAY NOT BOOT. DATA PARTITION OUTSIDE WRITE RANGE.\n");
        return;
    }
    if(!ahci_read(d,INSTALL_END,sector)||!bytes_equal(sector,pending_install.data,512)||!ntfs_select(disk,2)){
        logstr("BOOT AREA WRITTEN; DATA PARTITION RECHECK FAILED. STOP AND REVIEW.\n");return;
    }
    logstr("[OK] NINJA-OS SSD INSTALL VERIFIED\n");
    logstr("BOOT AREA READ BACK; NTFS PARTITION 2 REVALIDATED.\n");
    logstr("HALT, REMOVE INSTALL MEDIA, THEN RESTART FROM SSD.\n");
}
static void format_confirm(char *args){
    unsigned disk,part;uint32_t token;
    int active=pending.active;pending.active=0; /* single-use, even on failed confirmation */
    if(!active||timer_ticks()>pending.deadline||!number(next_word(&args),&disk)||
       !number(next_word(&args),&part)||!hex_token(next_word(&args),&token)||next_word(&args)||
       disk!=pending.disk||part!=pending.part||token!=pending.token){
        logstr("ERASE DENIED - NO WRITES; RUN FORMAT AGAIN\n");return;
    }
    uint8_t mbr[512],vbr[512];
    if(disk>=ahci_probe()||!same_disk(ahci_get(disk),&pending.identity)||
       !ahci_read(ahci_get(disk),0,mbr)||!bytes_equal(mbr,pending.mbr,512)||
       !ahci_read(ahci_get(disk),pending.first,vbr)||!bytes_equal(vbr,pending.vbr,512)){
        logstr("ERASE DENIED - DISK OR PARTITION CHANGED; NO WRITES\n");return;
    }
    const struct ahci_disk *d=ahci_get(disk);
    struct format_context ctx={d,pending.first,pending.sectors};
    const struct fat32_ops ops={format_read,format_write,format_flush,format_progress};
    logstr("FORMATTING CONFIRMED PARTITION. DO NOT POWER OFF.\n");
    int success=pending.ntfs?ntfs_recipe_apply(&pending.recipe,&ops,&ctx):fat32_format(&pending.plan,&ops,&ctx);
    if(!success){
        logstr("FORMAT FAILED OR INCOMPLETE. PARTITION MAY BE DAMAGED.\n");log_ahci_error();return;
    }
    /* Change only the selected entry's type byte, after verified filesystem metadata. */
    if(!ahci_read(d,0,mbr)||!bytes_equal(mbr,pending.mbr,512)){
        logstr("FILESYSTEM WRITTEN; MBR CHANGED, TYPE UPDATE REFUSED\n");return;
    }
    unsigned type_offset=446+(part-1)*16+4;
    uint8_t new_type=pending.ntfs?0x07:0x0c;
    if(mbr[type_offset]!=new_type){
        mbr[type_offset]=new_type;
        if(!ahci_write_many(d,0,1,mbr)||!ahci_flush(d)||!ahci_read(d,0,vbr)||!bytes_equal(mbr,vbr,512)){
            logstr("FILESYSTEM WRITTEN; MBR UPDATE FAILED OR NOT VERIFIED\n");log_ahci_error();return;
        }
    }
    if(pending.ntfs){
        /* Byte readback of the recipe isn't enough: actually reopen the
         * formatted NTFS data partition and validate both empty stores. */
        uint64_t report_lba,app_lba,id;
        struct log_info info;
        const struct log_ops ro={report_file_read,NULL,NULL};
        if(!ntfs_select(disk,part)||!same_disk(ntfs_ctx.disk,&pending.identity)||
           ntfs_ctx.first!=pending.first||ntfs_ctx.sectors!=pending.sectors||
           !ntfs_report_location(&ntfs,&report_lba,&id)||
           !ntfs_app_location(&ntfs,&app_lba,&id)||
           report_lba>=ntfs_ctx.sectors||app_lba>=ntfs_ctx.sectors||
           LOG_FILE_BYTES/512>ntfs_ctx.sectors-report_lba||
           LOG_FILE_BYTES/512>ntfs_ctx.sectors-app_lba){
            logstr("NTFS METADATA WRITTEN; RESERVED STORE VALIDATION FAILED.\n");return;
        }
        struct report_file_context rc={ntfs_ctx.disk,ntfs_ctx.first+report_lba};
        struct report_file_context ac={ntfs_ctx.disk,ntfs_ctx.first+app_lba};
        if(!logstore_read(&ro,&rc,&info,saved_text)||info.sequence||info.length||
           !appstore_read(&ro,&ac,&info,saved_text)||info.sequence||info.length){
            logstr("NTFS METADATA WRITTEN; EMPTY STORE VALIDATION FAILED.\n");return;
        }
        logstr("[OK] NTFS REPORT AND APPLICATION STORES READY\n");
    }
    logstr(pending.ntfs?"[OK] NTFS QUICK FORMAT VERIFIED\n":"[OK] FAT32 QUICK FORMAT VERIFIED\n");
    logstr(pending.ntfs?"PARTITION TYPE 07; NO OS BOOTLOADER INSTALLED\n":"PARTITION TYPE 0C; NO BOOTLOADER INSTALLED\n");
}
/* User confirms one preview; no overwrite or automatic write. */
static struct {
    int active,directory;
    unsigned disk,part,length;
    uint32_t token;
    uint64_t deadline,first,sectors,id;
    struct ahci_disk identity;
    char name[26];
    uint8_t text[NTFS_LARGE_MAX],mbr[512],vbr[512];
} pending_create;
static int create_write(void *opaque,uint64_t lba,unsigned count,const uint8_t *data){
    struct ntfs_context *c=opaque;
    return count&&lba<c->sectors&&count<=c->sectors-lba&&
        ahci_write_many(c->disk,c->first+lba,count,data);
}
static int create_flush(void *opaque){return ahci_flush(((struct ntfs_context *)opaque)->disk);}
static int create_dispatch(const char *name,const uint8_t *data,unsigned len,int directory,
                           ntfs_writer write,ntfs_flusher flush,uint64_t *id){
    if(directory)return ntfs_create_directory(&ntfs,name,write,flush,id);
    if(len>NTFS_CREATE_MAX)return ntfs_create_large(&ntfs,name,data,len,write,flush,id);
    return ntfs_create_small(&ntfs,name,data,len,write,flush,id);
}
static void create_preview(char *args,int directory,int generated){
    unsigned disk,part,n=0,len=0;
    pending_create.active=0;
    if(!number(next_word(&args),&disk)||!number(next_word(&args),&part)||!part||part>4){
        logstr("USAGE: MKFILE DISK PART [FOLDER/]NAME.TXT [TEXT]; MKDIR DISK PART NAME; MKDATA DISK PART [FOLDER/]NAME.BIN SIZE\n");return;
    }
    char *name=next_word(&args);
    if(!name){logstr("USAGE: MKFILE DISK PART [FOLDER/]NAME.TXT [TEXT]; MKDIR DISK PART NAME; MKDATA DISK PART [FOLDER/]NAME.BIN SIZE\n");return;}
    while(name[n]&&n<25)n++;
    while(*args==' ')args++;
    if(name[n]){logstr("PATH TOO LONG - NO WRITES\n");return;}
    if(generated==2){
        if(!qemu_debugcon||*args){logstr("WINCREATE REFUSED - QEMU TEST MODE AND ONE PATH REQUIRED\n");return;}
        uint64_t flags;
        __asm__ volatile("pushfq; popq %0; cli":"=r"(flags)::"memory");
        int good=user_image_disk_write_test(pending_create.text,&len);
        if(flags&(1u<<9))__asm__ volatile("sti":::"memory");
        if(!good||!len||len>NINJA_IO_LIMIT){logstr("WINCREATE PE EXECUTION FAILED - NO WRITES\n");return;}
        uint32_t hash=2166136261u;
        for(unsigned i=0;i<len;i++)hash=(hash^pending_create.text[i])*16777619u;
        logstr("[OK] WIN32 WRITEFILE CAPTURED RAM CHECKSUM ");short_hex(hash,8);emit('\n');
    }else if(generated){
        if(!number(next_word(&args),&len)||next_word(&args)||len<=NTFS_CREATE_MAX||len>NTFS_LARGE_MAX){
            logstr("MKDATA SIZE MUST BE 513 TO 4096 BYTES - NO WRITES\n");return;
        }
        for(unsigned i=0;i<len;i++)pending_create.text[i]=(uint8_t)('A'+i%26);
    }else{
        while(args[len]&&len<NTFS_CREATE_MAX)len++;
        if(args[len]||(directory&&len)){logstr("TEXT TOO LONG - NO WRITES\n");return;}
        for(unsigned i=0;i<len;i++)pending_create.text[i]=(uint8_t)args[i];
    }
    if(!ntfs_select(disk,part))return;
    const struct ahci_disk *d=ntfs_ctx.disk;
    if(!d->lba48||!d->flush_ext||
       partition_read(read_sata,(void *)d,d->sectors,&partitions)!=PART_MBR||
       !ahci_read(d,0,pending_create.mbr)||pending_create.mbr[446+(part-1)*16]!=0||
       pending_create.mbr[450+(part-1)*16]!=7||ntfs_ctx.first<2048||
       !ahci_read(d,ntfs_ctx.first,pending_create.vbr)){
        logstr("CREATE REQUIRES NON-ACTIVE PRIMARY MBR NTFS DATA PARTITION AND LBA48 FLUSH\n");return;
    }
    uint64_t id;
    if(!create_dispatch(name,pending_create.text,len,directory,NULL,NULL,&id)){
        logstr("CREATE REFUSED - NO WRITES: ");logstr(ntfs.error);emit('\n');return;
    }
    uint32_t token=2166136261u;
    for(unsigned i=0;i<512;i++)token=(token^pending_create.vbr[i])*16777619u;
    for(unsigned i=0;i<20;i++)token=(token^d->serial[i])*16777619u;
    for(unsigned i=0;i<n;i++)token=(token^(uint8_t)name[i])*16777619u;
    for(unsigned i=0;i<len;i++)token=(token^pending_create.text[i])*16777619u;
    token^=(uint32_t)timer_ticks()^(disk<<20)^part^(directory?0x4d4b4449u:0);
    pending_create.directory=directory;pending_create.disk=disk;pending_create.part=part;pending_create.length=len;
    pending_create.first=ntfs_ctx.first;pending_create.sectors=ntfs_ctx.sectors;
    pending_create.id=id;pending_create.identity=*d;pending_create.token=token;
    pending_create.deadline=timer_ticks()+12000;
    for(unsigned i=0;i<=n;i++)pending_create.name[i]=name[i];
    pending_create.active=1;
    logstr("CREATE PREVIEW ONLY - NO WRITES\nDISK ");logdec(disk);emit(' ');logstr(d->model);
    logstr(" PART ");logdec(part);emit('\n');
    logstr(directory?"NEW DIRECTORY ":"NEW FILE ");logstr(name);logstr(" BYTES ");logdec(len);logstr(" MFT ");logdec(id);emit('\n');
    logstr("EXPERIMENTAL NTFS METADATA WRITE; USE ONLY A BACKED-UP TEST VOLUME.\nNO EXISTING FILE WILL BE OVERWRITTEN.\n");
    logstr("TYPE WITHIN 120 SECONDS: CREATE ");short_hex(token,8);emit('\n');
    logstr("OR TYPE CANCEL.\n");
}
static void create_confirm(char *args){
    uint32_t token;
    int active=pending_create.active;pending_create.active=0;
    if(!active||timer_ticks()>pending_create.deadline||!hex_token(next_word(&args),&token)||
       next_word(&args)||token!=pending_create.token){
        logstr("CREATE DENIED - NO WRITES; RUN MKFILE, MKDIR OR MKDATA AGAIN\n");return;
    }
    uint8_t mbr[512],vbr[512];uint64_t id=0;
    if(!ntfs_select(pending_create.disk,pending_create.part)||
       !same_disk(ntfs_ctx.disk,&pending_create.identity)||ntfs_ctx.first!=pending_create.first||
       ntfs_ctx.sectors!=pending_create.sectors||!ahci_read(ntfs_ctx.disk,0,mbr)||
       !bytes_equal(mbr,pending_create.mbr,512)||!ahci_read(ntfs_ctx.disk,ntfs_ctx.first,vbr)||
       !bytes_equal(vbr,pending_create.vbr,512)){
        logstr("CREATE DENIED - DISK OR PARTITION CHANGED; NO WRITES\n");return;
    }
    if(!create_dispatch(pending_create.name,pending_create.text,pending_create.length,pending_create.directory,NULL,NULL,&id)||
       id!=pending_create.id){logstr("CREATE DENIED - METADATA CHANGED; NO WRITES\n");return;}
    logstr(pending_create.directory?"CREATING CONFIRMED DIRECTORY. DO NOT POWER OFF.\n":"CREATING CONFIRMED FILE. DO NOT POWER OFF.\n");
    int result=create_dispatch(pending_create.name,pending_create.text,pending_create.length,pending_create.directory,create_write,create_flush,&id);
    if(result!=1){
        logstr(result<0?"CREATE INCOMPLETE - STOP USING VOLUME; NTFS CHECK REQUIRED: ":"CREATE REFUSED - NO WRITES: ");
        logstr(ntfs.error);emit('\n');return;
    }
    logstr(pending_create.directory?"[OK] NTFS DIRECTORY CREATED AND VERIFIED\nMFT RECORD: ":"[OK] NTFS FILE CREATED AND VERIFIED\nMFT RECORD: ");logdec(id);emit('\n');
}
/* Read-only import of complete, bounded data-only app packages. */
static struct app_catalog catalog;
/* Explicit save/load for a separate prepared, preallocated NTFS file.
 * Capture identity and previous contents in the preview; no generic writes. */
static struct {
    int active;
    unsigned disk,part,len;
    uint32_t token;
    uint64_t deadline,first,sectors,location,id;
    struct ahci_disk identity;
    struct log_info previous;
    uint8_t mbr[512],vbr[512],payload[APP_CATALOG_MAX],old[APP_CATALOG_MAX];
} pending_app;
static int app_target(unsigned disk,unsigned part,struct report_file_context *c,
                      uint64_t *id,struct log_info *info,struct app_catalog *loaded){
    uint64_t loc;
    if(!ntfs_select(disk,part))return 0;
    if(!ntfs_app_location(&ntfs,&loc,id)||loc>=ntfs_ctx.sectors||
       LOG_FILE_BYTES/512>ntfs_ctx.sectors-loc){
        logstr("APP STORE REFUSED: ");logstr(ntfs.error?ntfs.error:"BOUNDS");emit('\n');return 0;
    }
    *c=(struct report_file_context){ntfs_ctx.disk,ntfs_ctx.first+loc};
    const struct log_ops ops={report_file_read,NULL,NULL};
    if(!appstore_read(&ops,c,info,saved_text)){
        logstr("APP STORE HAS NO VALID SLOT; NO WRITES\n");return 0;
    }
    if(!info->sequence){*loaded=(struct app_catalog){0};return 1;}
    if(!app_catalog_decode(loaded,saved_text,info->length)){
        logstr("APP CATALOG INVALID; NO WRITES\n");return 0;
    }
    return 1;
}
static int app_store_action(int save,unsigned disk,unsigned part,const struct ahci_disk *expected){
    pending_app.active=0;
    struct report_file_context c;
    struct app_catalog loaded;
    uint64_t id;struct log_info info;
    if(!app_target(disk,part,&c,&id,&info,&loaded))return 0;
    if(expected&&!same_disk(c.disk,expected)){
        logstr("APP STORE DISK CHANGED; NO WRITES\n");return 0;
    }
    if(!save){
        catalog=loaded;
        logstr("[OK] APP CATALOG LOADED; GENERATION: ");logdec(info.sequence);emit('\n');
        logstr("SESSION CATALOG REPLACED; READ ONLY - NO DISK WRITES\n");return 1;
    }
    if(partitions.kind!=PART_MBR||part>4||ntfs_ctx.first<2048||
       !c.disk->lba48||!c.disk->flush_ext||
       !ahci_read(c.disk,0,pending_app.mbr)||pending_app.mbr[446+(part-1)*16]!=0||
       pending_app.mbr[450+(part-1)*16]!=7||
       !ahci_read(c.disk,ntfs_ctx.first,pending_app.vbr)){
        logstr("APP SAVE REQUIRES INACTIVE MBR NTFS DATA PARTITION AND LBA48 FLUSH; NO WRITES\n");return 0;
    }
    unsigned len=app_catalog_encode(&catalog,pending_app.payload);
    if(!len||info.sequence==UINT64_MAX){logstr("APP SAVE REFUSED; NO WRITES\n");return 0;}
    uint32_t token=(uint32_t)timer_ticks()^0x4e415050u^(uint32_t)c.first;
    for(unsigned i=0;i<len;i++)token=(token^pending_app.payload[i])*16777619u;
    for(unsigned i=0;i<info.length;i++)pending_app.old[i]=saved_text[i];
    pending_app.disk=disk;pending_app.part=part;pending_app.identity=*c.disk;
    pending_app.len=len;pending_app.first=ntfs_ctx.first;pending_app.sectors=ntfs_ctx.sectors;
    pending_app.location=c.first;pending_app.id=id;pending_app.previous=info;
    pending_app.token=token;pending_app.deadline=timer_ticks()+12000;pending_app.active=1;
    logstr("APP SAVE PREVIEW ONLY - NO WRITES\nDISK ");logdec(disk);emit(' ');logstr(c.disk->model);
    logstr(" PART ");logdec(part);logstr(" NINJAAPP.BIN\nREPLACE SAVED CATALOG; PREVIOUS SLOT RETAINED.\n");
    logstr("TYPE WITHIN 120 SECONDS: APPCONFIRM ");short_hex(token,8);emit('\n');
    logstr("OR TYPE CANCEL.\n");
    return 1;
}
static void app_storage(int save,char *args){
    pending_app.active=0;
    unsigned disk,part;
    if(!number(next_word(&args),&disk)||!number(next_word(&args),&part)||!part||next_word(&args)){
        logstr("USAGE: APPLOAD|APPSAVE DISK PART\n");return;
    }
    (void)app_store_action(save,disk,part,NULL);
}
static int app_commit(uint32_t token){
    int active=pending_app.active;pending_app.active=0;
    if(!active||timer_ticks()>pending_app.deadline||
       token!=pending_app.token){
        logstr("APP SAVE DENIED - NO WRITES; RUN APPSAVE AGAIN\n");return 0;
    }
    struct report_file_context c;struct app_catalog loaded;struct log_info info;
    uint64_t id;uint8_t sector[512],payload[APP_CATALOG_MAX];
    unsigned len=app_catalog_encode(&catalog,payload);
    if(len!=pending_app.len||!bytes_equal(payload,pending_app.payload,len)||
       !app_target(pending_app.disk,pending_app.part,&c,&id,&info,&loaded)||
       !same_disk(c.disk,&pending_app.identity)||ntfs_ctx.first!=pending_app.first||
       ntfs_ctx.sectors!=pending_app.sectors||c.first!=pending_app.location||id!=pending_app.id||
       !ahci_read(c.disk,0,sector)||!bytes_equal(sector,pending_app.mbr,512)||
       !ahci_read(c.disk,ntfs_ctx.first,sector)||!bytes_equal(sector,pending_app.vbr,512)||
       info.sequence!=pending_app.previous.sequence||info.slot!=pending_app.previous.slot||
       info.length!=pending_app.previous.length||info.checksum!=pending_app.previous.checksum||
       !bytes_equal(saved_text,pending_app.old,info.length)){
        logstr("APP SAVE DENIED - TARGET OR CATALOG CHANGED; NO WRITES\n");return 0;
    }
    const struct log_ops ops={report_file_read,report_file_write,report_file_flush};
    if(!appstore_save(&ops,&c,pending_app.payload,len,&info)){
        logstr("APP SAVE INCOMPLETE; PREVIOUS VALID SLOT RETAINED IF I/O PERMITS\n");return -1;
    }
    logstr("[OK] APP CATALOG SAVED AND VERIFIED; GENERATION: ");logdec(info.sequence);emit('\n');
    logstr("ONLY APP STORE FILE DATA WRITTEN\n");
    return 1;
}
static void app_confirm(char *args){
    uint32_t token;
    if(!hex_token(next_word(&args),&token)||next_word(&args)){
        pending_app.active=0;
        logstr("APP SAVE DENIED - NO WRITES; RUN APPSAVE AGAIN\n");return;
    }
    (void)app_commit(token);
}
static void app_add(char *args){
    unsigned disk,part,got;uint64_t id,size;
    uint8_t data[NTFS_PREVIEW_LIMIT];
    if(!number(next_word(&args),&disk)||!number(next_word(&args),&part)||!part){
        logstr("USAGE: APPADD DISK PART PATH.NAP\n");return;
    }
    char *path=next_word(&args);
    if(!path||next_word(&args)){logstr("USAGE: APPADD DISK PART PATH.NAP\n");return;}
    if(!ntfs_select(disk,part))return;
    if(!ntfs_resolve(&ntfs,path,0,&id)||!ntfs_preview(&ntfs,id,data,&got,&size)||size!=got||size>APP_PACKAGE_MAX){
        logstr("APP IMPORT REFUSED - UNREADABLE OR OVERSIZED PACKAGE; NO WRITES\n");return;
    }
    int slot=app_install(&catalog,data,got);
    if(slot<0){logstr("APP IMPORT REFUSED - INVALID, DUPLICATE OR FULL; NO WRITES\n");return;}
    logstr("[OK] APP PACKAGE REGISTERED IN RAM: ");logstr(catalog.entries[slot].title);emit('\n');
}
static void app_list(void){
    logstr("SESSION APPS (RAM ONLY)\nUSE APPSAVE OR APPLOAD FOR A PREPARED STORE\n");
    for(unsigned i=0;i<APP_LIMIT;i++)if(catalog.entries[i].kind){
        logdec(i+1);emit(' ');logstr(catalog.entries[i].title);emit('\n');
    }
}
/* Native graphical session; no storage callbacks. */


static struct storage_view storage_view;
static int storage_initialized;
static void storage_event(enum desktop_event ev){
    int result=0;
    if(ev==DESKTOP_STORAGE_OPEN){
        if(storage_initialized)return;
        storage_initialized=1;result=storage_drives(&storage_view,0);
    }else if(ev==DESKTOP_STORAGE_SCAN){storage_initialized=1;result=storage_drives(&storage_view,0);}
    else if(ev==DESKTOP_STORAGE_USB){storage_initialized=1;result=storage_drives(&storage_view,1);}
    else if(ev==DESKTOP_STORAGE_ENTRY)result=storage_open(&storage_view,storage_view.selected);
    else if(ev==DESKTOP_STORAGE_BACK)result=storage_back(&storage_view);
    else return;
    logstr("DESKTOP STORAGE: ");logstr(storage_view.message);emit('\n');
    if(result){logstr("DESKTOP STORAGE VIEW ");logdec(storage_view.mode);logstr(" ITEMS ");logdec(storage_view.count);emit('\n');}
    if(ev==DESKTOP_STORAGE_USB){logstr("USB: ");logstr(usb_status());emit('\n');}
    if(result&&storage_view.mode==ST_PREVIEW){
        uint32_t h=2166136261u;
        for(unsigned i=0;i<storage_view.preview_len;i++)h=(h^storage_view.preview[i])*16777619u;
        logstr("[OK] STORAGE FILE PREVIEW BYTES ");logdec(storage_view.preview_len);
        logstr(" FNV1A32 ");short_hex(h,8);emit('\n');
    }
}

/* The desktop uses the same guarded storage path as the shell. */
static struct ahci_disk desktop_app_disk;
static int desktop_app_disk_valid;
static void app_store_message(const char *s){
    unsigned i=0;
    while(i+1<sizeof(workspace.app_store_message)&&s[i]){
        workspace.app_store_message[i]=s[i];i++;
    }
    workspace.app_store_message[i]=0;
    logstr("DESKTOP APP STORE: ");logstr(workspace.app_store_message);emit('\n');
}
static void desktop_store_select(int next){
    workspace.app_store_count=ahci_probe();
    if(!workspace.app_store_count||workspace.app_store_disk>=workspace.app_store_count)
        workspace.app_store_disk=0;
    else if(next)workspace.app_store_disk=(workspace.app_store_disk+1)%workspace.app_store_count;
    const struct ahci_disk *d=ahci_get(workspace.app_store_disk);
    desktop_app_disk_valid=d!=NULL;
    if(d){
        desktop_app_disk=*d;
        for(unsigned i=0;i<sizeof(d->model);i++)workspace.app_store_model[i]=d->model[i];
        app_store_message("SELECT DATA PARTITION; LOAD OR PREVIEW SAVE.");
    }else{
        const char none[]="NO SUPPORTED SATA DISK";
        for(unsigned i=0;i<sizeof(none);i++)workspace.app_store_model[i]=none[i];
        app_store_message("NO DISK AVAILABLE; NO WRITES.");
    }
}
static void desktop_app_store_event(enum desktop_event ev){
    switch(ev){
    case DESKTOP_APP_STORE_OPEN:
        pending_app.active=0;workspace.app_store_confirm=0;
        workspace.app_store_disk=0;workspace.app_store_part=1;desktop_store_select(0);break;
    case DESKTOP_APP_STORE_DISK:
        pending_app.active=0;desktop_store_select(1);break;
    case DESKTOP_APP_STORE_PART:
        pending_app.active=0;workspace.app_store_part=workspace.app_store_part%4+1;
        app_store_message("SELECT DATA PARTITION; LOAD OR PREVIEW SAVE.");break;
    case DESKTOP_APP_STORE_LOAD:
    case DESKTOP_APP_STORE_SAVE:
        if(!desktop_app_disk_valid){
            pending_app.active=0;app_store_message("NO DISK AVAILABLE; NO WRITES.");break;
        }
        if(!app_store_action(ev==DESKTOP_APP_STORE_SAVE,workspace.app_store_disk,
                             workspace.app_store_part,&desktop_app_disk)){
            app_store_message("STORE REFUSED; CHECK PREPARED NTFS VOLUME. NO WRITES.");break;
        }
        if(ev==DESKTOP_APP_STORE_SAVE){
            workspace.app_store_confirm=1;workspace.drag=-1;
            app_store_message("SAVE PREVIEW READY; CONFIRM OR CANCEL.");
        }else{
            workspace.app_selected=-1;workspace.app_view=0;
            app_store_message("CATALOG LOADED; NO DISK WRITES.");
        }
        break;
    case DESKTOP_APP_STORE_CONFIRM:
        if(workspace.app_store_confirm){
            workspace.app_store_confirm=0;
            int result=app_commit(pending_app.token);
            app_store_message(result>0?"CATALOG SAVED AND VERIFIED.":
                              result<0?"SAVE INCOMPLETE; CHECK VOLUME BEFORE REUSE.":
                              "SAVE DENIED; NO WRITES. PREVIEW AGAIN.");
        }
        break;
    case DESKTOP_APP_STORE_CANCEL:
        workspace.app_store_confirm=0;pending_app.active=0;
        app_store_message("CANCELLED; NO WRITES.");break;
    default:break;
    }
}
/* Browser owns the sole HTTP request only while its state is LOADING.
 * All calls run in the existing serialized desktop/network loop. */
static void desktop_browser_stop(void){
    if(workspace.browser.state==BROWSER_LOADING){
        network_http_cancel();workspace.browser.state=BROWSER_STOPPED;
    }
}
static void desktop_browser_start(struct browser *b){
    struct browser_target target;
    enum browser_url_status url=browser_url_parse(b->url,&target);
    b->secure=0;
    if(url==BROWSER_URL_BAD){b->state=BROWSER_INVALID;return;}
    if(!bcm_session_active||bcm_state!=NETWORK_LINK_LEASED){b->state=BROWSER_OFFLINE;return;}
    const struct https_provider *provider=NULL;
    if(url==BROWSER_URL_HTTPS){
        enum ninja_tls_readiness ready=ninja_tls_readiness();
        if(ready==NINJA_TLS_CLOCK_REQUIRED){b->state=BROWSER_TLS_REQUIRED;return;}
        if(ready==NINJA_TLS_ENTROPY_REQUIRED){b->state=BROWSER_ENTROPY_REQUIRED;return;}
        if(ready!=NINJA_TLS_READY||!(provider=ninja_tls_provider())){b->state=BROWSER_FAILED;return;}
        b->secure=1;
        b->state=network_https_start(target.host,target.path,provider)?BROWSER_LOADING:BROWSER_FAILED;
    }else b->state=network_http_start(target.host,target.path)?BROWSER_LOADING:BROWSER_FAILED;
}
static void desktop_browser_event(enum desktop_event ev){
    struct browser *b=&workspace.browser;
    if(!workspace.windows[DESKTOP_BROWSER].open){desktop_browser_stop();return;}
    if(ev==DESKTOP_BROWSER_STOP){desktop_browser_stop();return;}
    if(ev!=DESKTOP_BROWSER_GO||b->state==BROWSER_LOADING)return;
    b->redirects=b->page.length=b->page.truncated=b->scroll=0;b->page.text[0]=0;b->secure=0;
    if(!browser_address(b->url,b->url)){b->state=BROWSER_INVALID;return;}
    b->url_len=0;while(b->url[b->url_len])b->url_len++;
    desktop_browser_start(b);
}
static int desktop_browser_poll(void){
    struct browser *b=&workspace.browser;
    if(b->state!=BROWSER_LOADING)return 0;
    if(!bcm_session_active||bcm_state!=NETWORK_LINK_LEASED){
        network_http_cancel();b->state=BROWSER_OFFLINE;return 1;
    }
    enum network_http_state state=network_http_poll();
    if(state==NETWORK_HTTP_WAIT)return 0;
    if(state==NETWORK_HTTP_REDIRECT){
        size_t hn,n;const uint8_t *headers=network_http_headers(&hn);
        const uint8_t *loc=network_http_location(headers,hn,&n);
        if(b->redirects>=BROWSER_REDIRECT_MAX||!browser_redirect_url(b->url,loc,n,b->url)){
            b->state=BROWSER_REDIRECT_REFUSED;return 1;
        }
        b->redirects++;b->url_len=0;while(b->url[b->url_len])b->url_len++;
        desktop_browser_start(b);return 1;
    }
    if(state!=NETWORK_HTTP_OK){b->state=BROWSER_FAILED;return 1;}
    size_t hn,n;const uint8_t *headers=network_http_headers(&hn),*data=network_http_body(&n);
    enum browser_media type=browser_content_type(headers,hn);
    b->state=browser_extract(type,data,n,&b->page)?BROWSER_READY:BROWSER_UNSUPPORTED;
    return 1;
}
/* Match an exact, unique endpoint in a complete cached PCI inventory.
 * This is an eligibility check only: existing drivers revalidate live
 * identity, BAR, ownership, power and all their usual safety gates. */
static int auto_endpoint(unsigned vendor,unsigned device,unsigned subclass){
    if(pci_total()!=pci_count())return 0;
    unsigned matches=0;
    for(unsigned i=0;i<pci_count();i++){
        const struct pci_device *p=pci_get(i);
        if(p->vendor==vendor&&p->device_id==device&&p->class_code==2&&
           p->subclass==subclass&&!p->header)matches++;
    }
    return matches==1;
}
/* Same-boot snapshot. Opening the panel is read-only; explicit Scan
 * prepares once and starts a bounded passive survey. */
static void desktop_wifi_refresh(void){
    int found=0;
    for(unsigned i=0;i<workspace.pci_count;i++){
        const struct pci_device *d=&workspace.pci[i];
        if(d->vendor==0x168c&&d->device_id==0x002e&&d->class_code==2){found=1;break;}
    }
    enum desktop_wifi_state state=DESKTOP_WIFI_ABSENT;
    unsigned count=0;
    if(found){
        state=wifi_rom_claimed?DESKTOP_WIFI_FAILED:DESKTOP_WIFI_NO_ROM;
        struct ar9287_survey plan;
        if(ar9287_survey_plan(&wifi_cached_rom,&plan)){
            for(unsigned i=0;i<plan.count;i++){
                struct ar9287_channel c;
                if(ar9287_channel_plan(&wifi_cached_rom,plan.channel[i],&c))count++;
            }
            if(count)state=plan.radio==AR_RADIO_OFF?DESKTOP_WIFI_RADIO_OFF:
                plan.radio==AR_RADIO_ON?DESKTOP_WIFI_BACKEND_PENDING:DESKTOP_WIFI_RADIO_UNKNOWN;
        }
    }
    if(found&&wifi_reset_claimed)
        state=wifi_reset_ready?DESKTOP_WIFI_RESET_READY:DESKTOP_WIFI_RESET_REFUSED;
    if(found&&wifi_ini_claimed)
        state=wifi_ini_ready?DESKTOP_WIFI_INI_READY:DESKTOP_WIFI_INI_REFUSED;
    if(wifi_campaign.state!=AR_CAMPAIGN_IDLE){
        count=wifi_mask_count(wifi_campaign.series.requested);
        state=wifi_campaign.state==AR_CAMPAIGN_RUNNING?DESKTOP_WIFI_SCANNING:
            wifi_campaign.state==AR_CAMPAIGN_DONE?DESKTOP_WIFI_RESULTS:DESKTOP_WIFI_FAILED;
    }
    desktop_set_wifi_disabled(&workspace,wifi_software_disabled);
    desktop_set_wifi_radio(&workspace,found&&wifi_cached_rom.valid?wifi_cached_rom.radio.state:AR_RADIO_UNKNOWN);
    if(!desktop_set_wifi(&workspace,state,count,state==DESKTOP_WIFI_RESULTS?&wifi_results:0)){
        desktop_set_wifi(&workspace,DESKTOP_WIFI_FAILED,0,0);
        logstr("DESKTOP WIFI SNAPSHOT REFUSED; NO LIST PUBLISHED\n");
        return;
    }
    workspace.wifi.completed=wifi_mask_count(wifi_campaign.series.completed);
    workspace.wifi.channel=wifi_campaign.channel;
    workspace.wifi.phy=wifi_campaign.phy;
    workspace.wifi.rx=wifi_campaign.rx;
    if(wifi_reset_claimed)workspace.wifi.reset=wifi_reset_trace;
    if(wifi_ini_claimed)workspace.wifi.ini=wifi_ini_trace;
}
static int desktop_wifi_radio_poll(void){
    if(!wifi_cached_rom.valid||wifi_campaign.state==AR_CAMPAIGN_RUNNING)return 0;
    struct ar9287_radio_status radio;
    ar9287_pci_radio_refresh(&wifi_cached_rom,&radio);
    wifi_cached_rom.radio=radio;
    int changed=desktop_set_wifi_radio(&workspace,radio.state);
    if(changed&&(workspace.wifi.state==DESKTOP_WIFI_RADIO_OFF||
        workspace.wifi.state==DESKTOP_WIFI_RADIO_UNKNOWN||
        workspace.wifi.state==DESKTOP_WIFI_BACKEND_PENDING))desktop_wifi_refresh();
    return changed;
}
static int desktop_wifi_receive(void *ctx,const struct ar9287_rom *rom,unsigned channel,
    unsigned mask,struct ar9287_phy_result *cal,struct ar9287_phy_trace *pt,
    struct ar9287_scan_result *out,struct ar9287_rx_trace *rt){
    (void)ctx;
    return ar9287_pci_receive(rom,channel,mask,cal,pt,out,rt);
}
static void desktop_wifi_cancel(void){
    if(wifi_campaign.state!=AR_CAMPAIGN_RUNNING)return;
    ar9287_campaign_cancel(&wifi_campaign);
    ar9287_pci_survey_end();
    wifi_results=(struct ar9287_scan_result){0};
    logstr("PASSIVE SURVEY CANCELLED BETWEEN CHANNELS; REBOOT TO RETRY\n");
    desktop_wifi_refresh();
}
/* One channel per main-loop iteration. No background IRQ work or MMIO
 * mapping survives a step; the normal Ethernet/browser pump runs between
 * channels, and keyboard/close events can cancel before the next one. */
static int desktop_wifi_step(void){
    if(wifi_campaign.state!=AR_CAMPAIGN_RUNNING)return 0;
    if(wifi_software_disabled){desktop_wifi_cancel();return 1;}
    enum ar9287_campaign_state state=ar9287_campaign_step(&wifi_cached_rom,&wifi_campaign,
        desktop_wifi_receive,0);
    field("PASSIVE SURVEY CHANNEL: ",wifi_campaign.channel);
    if(state==AR_CAMPAIGN_DONE){
        if(!ar9287_series_publish(&wifi_campaign.series,&wifi_results)){
            ar9287_series_abort(&wifi_campaign.series);wifi_campaign.state=AR_CAMPAIGN_FAILED;
        }else{
            logstr("[OK] PASSIVE SURVEY COMPLETE; RX STOPPED / BME OFF / PHY INACTIVE\n");
            field("NETWORKS: ",wifi_results.count);field("BEACONS ACCEPTED: ",wifi_results.accepted);
            field("DROPPED: ",wifi_results.dropped);field("LIST OVERFLOW: ",wifi_results.full);
            field("LIMITED RX CHANNELS: ",wifi_results.saturated);
        for(unsigned i=0;i<wifi_results.count;i++){
            const struct ar9287_ap *ap=&wifi_results.aps[i];
            logstr("AP ");logdec(i+1);logstr(" CH ");logdec(ap->channel);logstr(" ");
            for(unsigned j=0;j<ap->ssid_len;j++){
                unsigned c=ap->ssid[j];emit(c>=32&&c<=126?(char)c:'?');
            }
            emit('\n');
        }
        }
    }
    if(wifi_campaign.state==AR_CAMPAIGN_FAILED){
        wifi_results=(struct ar9287_scan_result){0};
        logstr("PASSIVE SURVEY REFUSED; NO PARTIAL RESULTS; REBOOT TO RETRY\n");
        field("PHY PHASE: ",wifi_campaign.phy.phase);field("PHY REG: ",wifi_campaign.phy.reg);
        field("PHY OBS: ",wifi_campaign.phy.observed);field("RX PHASE: ",wifi_campaign.rx.phase);
        field("RX REG: ",wifi_campaign.rx.reg);field("RX OBS: ",wifi_campaign.rx.observed);
        if(wifi_campaign.rx.rx_dp_valid)field("LAST RXDP: ",wifi_campaign.rx.rx_dp);
        field("RX EARLY STOP: ",wifi_campaign.rx.early_stop);
        field("PCI ISOLATED: ",wifi_campaign.phy.isolated&&wifi_campaign.rx.isolated);
    }
    if(wifi_campaign.state!=AR_CAMPAIGN_RUNNING)ar9287_pci_survey_end();
    desktop_wifi_refresh();return 1;
}
static void desktop_log(enum desktop_event ev){
    desktop_browser_event(ev);
    if(ev==DESKTOP_WIFI_POWER){
        if(workspace.wifi.state==DESKTOP_WIFI_ABSENT)return;
        wifi_software_disabled=!wifi_software_disabled;
        if(wifi_software_disabled)desktop_wifi_cancel();
        desktop_wifi_refresh();
        logstr(wifi_software_disabled?"WI-FI DISABLED BY OS; NO NEW WIRELESS ACTIVITY\n":
            "WI-FI ENABLED BY OS; HARDWARE AND ONE-SURVEY GATES STILL APPLY\n");
        return;
    }
    if(ev==DESKTOP_WIFI_SCAN&&wifi_software_disabled){
        logstr("DESKTOP WIFI SCAN REFUSED: WI-FI DISABLED BY OS\n");return;
    }
    if(ev==DESKTOP_WIFI_SCAN&&network_autostart_claim(&wifi_rom_claimed,wifi_cached_rom.valid,
       auto_endpoint(0x168c,0x002e,0x80))){
        logstr("DESKTOP WIFI CALIBRATION PREPARATION\n");
        shell_wifirom();
        network_pump();
    }
    if(ev==DESKTOP_WIFI_SCAN)desktop_wifi_radio_poll();
    if(ev==DESKTOP_WIFI_SCAN&&wifi_cached_rom.valid&&wifi_cached_rom.radio.state==AR_RADIO_ON&&
       network_autostart_claim(&wifi_reset_claimed,0,auto_endpoint(0x168c,0x002e,0x80))){
        logstr("DESKTOP WIFI INACTIVE MAC RESET PREPARATION\n");
        wifi_reset_ready=ar9287_pci_reset_prepare(&wifi_cached_rom,&wifi_reset_trace);
        if(wifi_reset_ready)logstr("[OK] AR9287 MAC RESET AND PLL VERIFIED; PHY INACTIVE; NO RF OR DMA\n");
        else{
            logstr("AR9287 RESET PREPARATION REFUSED\n");
            field("PREP PHASE: ",wifi_reset_trace.phase);
            field("REGISTER: ",wifi_reset_trace.reg);field("OBSERVED: ",wifi_reset_trace.observed);
            logstr(wifi_reset_trace.isolated?"PCI BUS MASTERING OFF VERIFIED\n":"NO NEW DMA AUTHORIZED\n");
        }
        network_pump();
    }
    if(ev==DESKTOP_WIFI_SCAN&&wifi_reset_ready&&
       network_autostart_claim(&wifi_ini_claimed,0,auto_endpoint(0x168c,0x002e,0x80))){
        logstr("DESKTOP WIFI INACTIVE INI AND BOARD PREPARATION\n");
        wifi_ini_ready=ar9287_pci_ini_prepare(&wifi_cached_rom,&wifi_ini_trace);
        if(wifi_ini_ready)logstr("[OK] AR9287 INI AND BOARD STAGED; PHY INACTIVE; NO RF OR DMA\n");
        else{
            logstr("AR9287 INI PREPARATION REFUSED\n");
            field("INI PHASE: ",wifi_ini_trace.phase);field("INDEX: ",wifi_ini_trace.index);
            field("REGISTER: ",wifi_ini_trace.reg);field("OBSERVED: ",wifi_ini_trace.observed);
            logstr(wifi_ini_trace.isolated?"PCI BUS MASTERING OFF VERIFIED\n":"NO NEW DMA AUTHORIZED\n");
        }
        network_pump();
    }
    if(ev==DESKTOP_WIFI_SCAN&&wifi_ini_ready&&wifi_campaign.state==AR_CAMPAIGN_IDLE){
        if(ar9287_campaign_start(&wifi_cached_rom,&wifi_campaign)){
            logstr("DESKTOP WIFI PASSIVE SURVEY STARTED (ONE PER BOOT)\n");
            field("PASSIVE CHANNEL MASK: ",wifi_campaign.series.requested);
        }else{
            ar9287_pci_survey_end();
            logstr("PASSIVE SURVEY REFUSED: UNSUPPORTED WORLD DOMAIN OR CALIBRATION\n");
        }
    }
    if(ev==DESKTOP_WIFI_CLOSE||!workspace.wifi.open)desktop_wifi_cancel();
    if(ev==DESKTOP_WIFI_OPEN||ev==DESKTOP_WIFI_SCAN)desktop_wifi_refresh();
    storage_event(ev);
    desktop_app_store_event(ev);
    switch(ev){
        case DESKTOP_SHOW_DESKTOP:logstr("DESKTOP ALL WINDOWS HIDDEN\n");break;
        case DESKTOP_RESTORE_DESKTOP:logstr("DESKTOP WINDOWS RESTORED\n");break;
        case DESKTOP_DEVICES:logstr("DESKTOP DEVICE MANAGER PCI SNAPSHOT: ");logdec(workspace.pci_count);emit('\n');break;
        case DESKTOP_OVERVIEW:logstr("DESKTOP SYSTEM OVERVIEW\n");break;
        case DESKTOP_SYSTEM:logstr("DESKTOP SYSTEM OPEN\n");break;
        case DESKTOP_NOTES:logstr("DESKTOP NOTES OPEN\n");break;
        case DESKTOP_APPEARANCE:logstr("DESKTOP APPEARANCE OPEN\n");break;
        case DESKTOP_MOVED:logstr("DESKTOP WINDOW MOVED\n");break;
        case DESKTOP_MINIMIZED:logstr("DESKTOP WINDOW MINIMIZED\n");break;
        case DESKTOP_MAXIMIZED:logstr("DESKTOP WINDOW MAXIMIZED\n");break;
        case DESKTOP_RESTORED:logstr("DESKTOP WINDOW RESTORED\n");break;
        case DESKTOP_CLOSED:logstr("DESKTOP WINDOW CLOSED\n");break;
        case DESKTOP_WALLPAPER:logstr("DESKTOP WALLPAPER CHANGED\n");break;
        case DESKTOP_WIFI_OPEN:logstr("DESKTOP WIFI PANEL OPEN\n");break;
        case DESKTOP_WIFI_CLOSE:logstr("DESKTOP WIFI PANEL CLOSED\n");break;
        case DESKTOP_WIFI_SCAN:
            if(wifi_campaign.state==AR_CAMPAIGN_IDLE)
                logstr("DESKTOP WIFI SCAN REFUSED: LIVE BACKEND NOT READY; NO RF OR DMA\n");
            else if(wifi_campaign.state==AR_CAMPAIGN_DONE)
                logstr("DESKTOP WIFI SURVEY CACHED; REBOOT TO RESCAN\n");
            break;
        case DESKTOP_BROWSER_OPEN:logstr("DESKTOP WEB BROWSER OPEN\n");break;
        case DESKTOP_BROWSER_GO:
            logstr("DESKTOP WEB BROWSER NAVIGATION\n");
            if(workspace.browser.state==BROWSER_TLS_REQUIRED)logstr("DESKTOP BROWSER HTTPS REFUSED\n");
            else if(workspace.browser.state==BROWSER_OFFLINE)logstr("DESKTOP BROWSER OFFLINE\n");
            else if(workspace.browser.state==BROWSER_INVALID)logstr("DESKTOP BROWSER INVALID URL\n");
            break;
        case DESKTOP_STORAGE_OPEN:logstr("DESKTOP STORAGE OPEN\n");break;
        case DESKTOP_START:logstr("DESKTOP START MENU TOGGLED\n");break;
        case DESKTOP_APPS_OPEN:logstr("DESKTOP APP MANAGER OPEN\n");break;
        case DESKTOP_APP_IMPORTED:
            logstr("[OK] DESKTOP PACKAGE IMPORTED IN RAM: ");logstr(catalog.entries[workspace.app_selected].title);emit('\n');break;
        case DESKTOP_IMPORT_REFUSED:logstr("DESKTOP PACKAGE IMPORT REFUSED - NO DISK WRITES\n");break;
        case DESKTOP_APP_INSTALLED:logstr("[OK] DESKTOP DEMO APP INSTALLED IN RAM\n");break;
        case DESKTOP_APP_OPEN:logstr("DESKTOP APP LAUNCHED\n");break;
        case DESKTOP_APP_REMOVED:logstr("DESKTOP SESSION APP REMOVED\n");break;
        case DESKTOP_APP_REFUSED:logstr("DESKTOP APP ACTION REFUSED\n");break;
        case DESKTOP_APP_INCREMENT:logstr("DESKTOP APP COUNTER INCREMENTED\n");break;
        case DESKTOP_SPEED:logstr("DESKTOP POINTER SPEED CHANGED\n");break;
        case DESKTOP_SCALE_CHANGED:
            logstr("DESKTOP UI SCALE ");logdec(workspace.ui_scale);logstr("% CANVAS ");
            logdec((unsigned)workspace.w);emit('X');logdec((unsigned)workspace.h);emit('\n');break;
        case DESKTOP_SCALE_REFUSED:logstr("DESKTOP UI SCALE UNAVAILABLE AT THIS FRAMEBUFFER SIZE\n");break;
        default:break;
    }
}
static void desktop_session(void){
    unsigned w,h;uint32_t a,b,c,d;cpuid(0,&a,&b,&c,&d);
    uint32_t words[]={b,d,c};char vendor[13];
    for(unsigned i=0;i<12;i++)vendor[i]=(char)(words[i/4]>>(8*(i%4)));
    vendor[12]=0;
    if(!console_graphics_size(&w,&h)||
       !desktop_init(&workspace,w,h,pmm_free_count()/256,pci_total(),vendor)){
        logstr("DESKTOP NEEDS A SUPPORTED RGB FRAMEBUFFER (640X400 OR LARGER)\n");return;
    }
    workspace.pci_count=pci_count()<DESKTOP_PCI_LIMIT?pci_count():DESKTOP_PCI_LIMIT;
    for(unsigned i=0;i<workspace.pci_count;i++)workspace.pci[i]=*pci_get(i);
    desktop_wifi_refresh();
    pending_app.active=0;desktop_app_disk_valid=0;
    workspace.apps=&catalog;workspace.storage=&storage_view;
    storage_init(&storage_view);storage_initialized=0;
    struct rtc_time now={0};
    int valid=rtc_read(&now);
    desktop_set_clock(&workspace,valid,&now);
    desktop_set_network(&workspace,bcm_session_active?bcm_state:0,bcm_lease.address);
    uint64_t last_clock=timer_ticks(),last_radio=last_clock;
    desktop_active=1;
    logstr(valid?"[OK] DESKTOP RTC CLOCK READY\n":"DESKTOP RTC CLOCK UNAVAILABLE\n");
    logstr(mouse_start()?"[OK] DESKTOP PS/2 MOUSE READY\n":"DESKTOP KEYBOARD MODE (NO PS/2 MOUSE)\n");
    console_present(desktop_render(&workspace),(unsigned)workspace.w,(unsigned)workspace.h);
    logstr("NINJA-OS GRAPHICAL DESKTOP READY\n");
    if(network_autostart_claim(&bcm_start_claimed,bcm_session_active,auto_endpoint(0x14e4,0x16b5,0))){
        logstr("DESKTOP AUTOMATIC BCM57785 START (ONCE PER BOOT)\n");
        bcm_session_start();
    }
    int quit=0,moved=0;
    while(!quit){
        network_pump();
        int redraw=desktop_set_network(&workspace,bcm_session_active?bcm_state:0,bcm_lease.address),pointer=0,key;
        if(desktop_browser_poll())redraw=1;
        if(desktop_wifi_step())redraw=1;
        while((key=keyboard_read())>=0){
            int private_input=workspace.wifi.password.state!=WIFI_PASSWORD_CLOSED;
            enum desktop_event ev=desktop_key(&workspace,key);
            if(private_input&&workspace.wifi.password.state==WIFI_PASSWORD_CLOSED)keyboard_discard();
            if(ev==DESKTOP_QUIT){quit=1;break;}
            if(ev!=DESKTOP_NONE){desktop_log(ev);redraw=1;}
        }
        struct mouse_event mouse;
        while(!quit&&mouse_read(&mouse)){
            int private_input=workspace.wifi.password.state!=WIFI_PASSWORD_CLOSED;
            enum desktop_event ev=desktop_mouse(&workspace,mouse.dx,mouse.dy,mouse.buttons);
            if(private_input&&workspace.wifi.password.state==WIFI_PASSWORD_CLOSED)keyboard_discard();
            if(ev==DESKTOP_QUIT){quit=1;break;}
            if(ev==DESKTOP_MOVED){if(!moved)desktop_log(ev);moved=1;}
            else {desktop_log(ev);if(!(mouse.buttons&1))moved=0;}
            if(ev==DESKTOP_CURSOR)pointer=1;
            else if(ev!=DESKTOP_NONE)redraw=1;
        }
        if(!quit&&timer_ticks()-last_radio>=200){
            last_radio=timer_ticks();
            if(desktop_wifi_radio_poll())redraw=1;
        }
        if(!quit&&timer_ticks()-last_clock>=100){
            last_clock=timer_ticks();
            valid=rtc_read(&now);
            if(desktop_set_clock(&workspace,valid,&now))redraw=1;
        }
        if(!quit&&redraw)console_present(desktop_render(&workspace),(unsigned)workspace.w,(unsigned)workspace.h);
        else if(!quit&&pointer){
            struct desktop_rect dirty[2];
            const uint32_t *image=desktop_cursor_update(&workspace,dirty);
            if(image){
                for(unsigned i=0;i<2;i++)
                    console_present_rect(image,(unsigned)workspace.w,(unsigned)workspace.h,
                                         dirty[i].x,dirty[i].y,dirty[i].w,dirty[i].h);
            }else console_present(desktop_render(&workspace),(unsigned)workspace.w,(unsigned)workspace.h);
        }
        if(!quit)__asm__ volatile("hlt");
    }
    desktop_wifi_password_clear(&workspace);
    desktop_wifi_cancel();
    desktop_browser_stop();
    mouse_stop();
    pending_app.active=0;workspace.app_store_confirm=0;
    desktop_active=0;console_clear();
    logstr("NINJA-OS DESKTOP CLOSED; DIAGNOSTIC SHELL\n");
}
static void shell_rnginfo(void){
    unsigned sources=ninja_entropy_sources();
    logstr(sources&NINJA_RNG_RDSEED?"RDSEED: ADVERTISED (NOT TESTED)\n":"RDSEED: NOT PRESENT\n");
    logstr(sources&NINJA_RNG_RDRAND?"RDRAND: ADVERTISED (NOT TESTED)\n":"RDRAND: NOT PRESENT\n");
    logstr(sources&NINJA_RNG_EXTERNAL?"EXTERNAL ONE-TIME SEED: READY\n":"EXTERNAL ONE-TIME SEED: NOT READY\n");
    logstr("NO CLOCK OR NETWORK PRNG FALLBACK\n");
}
/* Separate input mode: never feed seed characters through the command
 * line, console echo, debugcon or report. No heap/disk storage. */
static void shell_rngseed(void){
    logstr("ENTER FRESH SECRET 96 HEX CHARACTERS FROM A TRUSTED CSPRNG.\n"
           "USE OPENSSL RAND -HEX 48 ON A TRUSTED COMPUTER. NEVER REUSE.\n"
           "INPUT HIDDEN; ENTER SUBMITS, ESC CANCELS.\n");
    entropy_input=1;entropy_input_clear();keyboard_discard();
    unsigned n=0;int invalid=0;
    for(;;){
        network_pump();
        int c=keyboard_read();
        if(c<0){__asm__ volatile("hlt");continue;}
        if(c==27)break;
        if(c=='\n'){
            if(!invalid&&n==sizeof(entropy_hex)&&ninja_entropy_seed_hex(entropy_hex,n))
                logstr("EXTERNAL CSPRNG SEED ACCEPTED FOR THIS BOOT\n");
            else logstr("SEED REFUSED - NO CHANGE\n");
            break;
        }
        if(c=='\b'){if(n)entropy_hex[--n]=0;continue;}
        if((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F')){
            if(n<sizeof(entropy_hex))entropy_hex[n++]=(char)c;else invalid=1;
        }else invalid=1;
    }
    entropy_input_clear();keyboard_discard();entropy_input=0;
}
static void command_execute(char *line){
    char *args=line,*cmd=next_word(&args);
    if(!cmd)return;
    for(unsigned i=0;cmd[i];i++)if(cmd[i]>='A'&&cmd[i]<='Z')cmd[i]+=32;
    /* Preserve MKFILE payload case; other commands remain case-insensitive. */
    if(!equal(cmd,"mkfile")&&!equal(cmd,"httpget")&&!equal(cmd,"httpsget")&&!equal(cmd,"udpsend"))for(unsigned i=0;args[i];i++)if(args[i]>='A'&&args[i]<='Z')args[i]+=32;
    if(equal(cmd,"appconfirm")){pending_install.active=0;pending.active=0;pending_create.active=0;app_confirm(args);return;}
    pending_app.active=0;
    if(equal(cmd,"deploy")){pending.active=0;pending_create.active=0;install_confirm(args);return;}
    pending_install.active=0;
    if(equal(cmd,"erase")){pending_create.active=0;format_confirm(args);return;}
    pending.active=0; /* any other command cancels the prior preview */
    if(equal(cmd,"create")){create_confirm(args);return;}
    pending_create.active=0;
    if(equal(cmd,"wincreate")){create_preview(args,0,2);return;}
    if(equal(cmd,"mkfile")||equal(cmd,"mkdir")||equal(cmd,"mkdata")){create_preview(args,equal(cmd,"mkdir"),equal(cmd,"mkdata"));return;}
    if(equal(cmd,"format")){format_preview(args);return;}
    if(equal(cmd,"install")){install_preview(args);return;}
    if(equal(cmd,"cancel")){logstr("FORMAT CANCELLED - NO WRITES\n");return;}
    if(equal(cmd,"loginfo")||equal(cmd,"savelog")||equal(cmd,"showlog")){shell_report_file(cmd,args);return;}
    if(equal(cmd,"winrun")){shell_winrun(args);return;}
    if(equal(cmd,"winread")){shell_winread(args);return;}
    if(equal(cmd,"ntfs")||equal(cmd,"dir")||equal(cmd,"cat")){shell_ntfs(cmd,args);return;}
    if(equal(cmd,"appsave")||equal(cmd,"appload")){app_storage(equal(cmd,"appsave"),args);return;}
    if(equal(cmd,"appadd")){app_add(args);return;}
    if(equal(cmd,"volumes")){
        char *arg=next_word(&args);unsigned disk=0;
        if((arg&&!number(arg,&disk))||next_word(&args)){logstr("USAGE: VOLUMES [DISK]\n");return;}
        shell_volumes(disk);return;
    }
    if(equal(cmd,"httpget")||equal(cmd,"httpsget")){
        char *host=next_word(&args),*path=next_word(&args);
        if(!host||!path||next_word(&args)){logstr("USAGE: HTTPGET HOST /PATH\n");return;}
        shell_http(host,path,equal(cmd,"httpsget"));return;
    }
    if(equal(cmd,"wifitx")||equal(cmd,"wifiauth")){shell_wifitx(args,equal(cmd,"wifiauth"));return;}
    if(equal(cmd,"tlsutc")){
        unsigned v[6];
        for(unsigned i=0;i<6;i++){
            char *word=next_word(&args);
            if(!word||!number(word,&v[i])){
                logstr("USAGE: TLSUTC YYYY MM DD HH MM SS (TRUSTED UTC)\n");return;
            }
        }
        if(next_word(&args)||!ninja_tls_set_utc(v[0],v[1],v[2],v[3],v[4],v[5])){
            logstr("UTC REFUSED; DATE INVALID OR TLS ACTIVE\n");return;
        }
        logstr("UTC CONFIRMED FOR TLS (UP TO 24 HOURS)\n");return;
    }
    if(equal(cmd,"udpsend")){
        unsigned port;char *host=next_word(&args),*p=next_word(&args),*msg=next_word(&args);
        if(!host||!p||!number(p,&port)||!port||port>65535||!msg||next_word(&args)){
            logstr("USAGE: UDPSEND HOST PORT MESSAGE\n");return;
        }
        shell_udp(host,port,msg);return;
    }
    if(equal(cmd,"ping")||equal(cmd,"dns")||equal(cmd,"tcpconnect")){
        int tcp=equal(cmd,"tcpconnect");char *host=next_word(&args),*port=tcp?next_word(&args):NULL;unsigned value=0;
        if(!host||(tcp&&(!port||!number(port,&value)||!value||value>65535))||next_word(&args)){
            logstr(tcp?"USAGE: TCPCONNECT HOST PORT\n":"USAGE: PING OR DNS HOST\n");return;
        }
        shell_probe(tcp?NETWORK_PROBE_TCP:equal(cmd,"dns")?NETWORK_PROBE_DNS:NETWORK_PROBE_PING,host,value);return;
    }
    if(bcm_session_active&&(equal(cmd,"bcminfo")||equal(cmd,"bcmlink")||equal(cmd,"bcmdma"))){
        logstr("DISCONNECT ETHERNET FIRST (NETDOWN)\n");return;
    }
    /* Argument-taking commands must dispatch before the no-argument
     * guard. Parse one bounded layout word before changing state. */
    if(equal(cmd,"keymap")){
        char *arg=next_word(&args);
        if(next_word(&args)||(arg&&!equal(arg,"uk")&&!equal(arg,"us"))){
            logstr("USAGE: KEYMAP UK OR KEYMAP US\n");return;
        }
        if(arg)keyboard_set_layout(equal(arg,"uk")?KEYBOARD_UK:KEYBOARD_US);
        logstr(keyboard_get_layout()==KEYBOARD_UK?"KEYBOARD: UK (SHIFT + APOSTROPHE FOR @)\n":
            "KEYBOARD: US (SHIFT + 2 FOR @)\n");
        return;
    }
    if(next_word(&args)){logstr("UNEXPECTED COMMAND ARGUMENT\n");return;}
    if(equal(cmd,"help"))logstr("COMMANDS: HELP MEM TICKS CPU PCI DISKS READ0 IDE0 PARTS VOLUMES NTFS DIR CAT LOGINFO SAVELOG SHOWLOG MKFILE MKDIR MKDATA CREATE FORMAT INSTALL DEPLOY DESKTOP APPADD APPS APPSAVE APPLOAD APPCONFIRM USBSCAN USBREAD0 NETDEVICES NETTEST NETDHCP BCMINFO BCMLINK BCMDMA BCMNET IPCONFIG PING NETSTAT DNS TCPCONNECT HTTPGET HTTPREAD HTTPSGET TLSUTC UDPSEND NETDOWN WIFIINFO WIFIROM WIFISCAN WIFITX WIFIAUTH KEYMAP RNGINFO RNGSEED CANCEL ABOUT CLEAR HALT\n");
    else if(equal(cmd,"rnginfo"))shell_rnginfo();
    else if(equal(cmd,"rngseed"))shell_rngseed();
    else if(equal(cmd,"mem"))shell_memory();
    else if(equal(cmd,"ticks")){logstr("PIT TICKS: ");logdec(timer_ticks());emit('\n');}
    else if(equal(cmd,"cpu"))log_cpu();
    else if(equal(cmd,"pci"))shell_pci();
    else if(equal(cmd,"netdevices"))shell_netdevices();
    else if(equal(cmd,"bcminfo"))shell_bcminfo();
    else if(equal(cmd,"bcmlink"))shell_bcmlink();
    else if(equal(cmd,"bcmdma"))shell_bcmdma();
    else if(equal(cmd,"bcmnet"))shell_bcmnet();
    else if(equal(cmd,"ipconfig"))shell_ipconfig();
    else if(equal(cmd,"netstat"))shell_netstat();
    else if(equal(cmd,"httpread"))shell_httpread();
    else if(equal(cmd,"netdown"))bcm_session_close(1);
    else if(equal(cmd,"wifiinfo"))shell_wifiinfo();
    else if(equal(cmd,"wifirom"))shell_wifirom();
    else if(equal(cmd,"wifiscan"))shell_wifiscan();
    else if(equal(cmd,"nettest"))shell_nettest();
    else if(equal(cmd,"netdhcp"))shell_netdhcp();
    else if(equal(cmd,"disks"))shell_disks();
    else if(equal(cmd,"read0"))shell_read0(0);
    else if(equal(cmd,"ide0"))shell_read0(1);
    else if(equal(cmd,"parts"))shell_parts();
    else if(equal(cmd,"about"))logstr(BUILD_ID "\nDISK WRITES ONLY ON CONFIRMED FORMAT/CREATE/DEPLOY/APPCONFIRM OR EXPLICIT SAVELOG\n");
    else if(equal(cmd,"desktop"))desktop_session();
    else if(equal(cmd,"apps"))app_list();
    else if(equal(cmd,"usbscan")){
        logstr("USB CONTROLLERS: ");logdec(usb_controller_count());emit('\n');
        if(usb_scan()){logstr("[OK] USB STORAGE SECTORS: ");logdec(usb_sectors());emit('\n');}
        logstr("USB: ");logstr(usb_status());emit('\n');
    }
    else if(equal(cmd,"usbread0")){
        uint8_t data[512];
        if(usb_read(0,data))sector_summary(data,"USB");
        else{logstr("USB READ REFUSED: ");logstr(usb_status());emit('\n');}
    }
    else if(equal(cmd,"clear"))console_clear();
    else if(equal(cmd,"halt")){if(bcm_session_active)bcm_session_close(0);ninja_entropy_forget();logstr("HALTING SAFELY.\n");halt_forever();}
    else logstr("UNKNOWN COMMAND. TYPE HELP.\n");
}
static __attribute__((noreturn)) void shell_loop(void){
    char line[NTFS_CREATE_MAX+64];unsigned n=0;int overflow=0;
    logstr("NINJA-OS SHELL READY\nTYPE HELP FOR COMMANDS.\nNINJA> ");
    for(;;){
        network_pump();
        int c=keyboard_read();
        if(c<0){__asm__ volatile("hlt");continue;}
        if(c=='\n'){echo('\n');line[n]=0;if(overflow){pending_app.active=0;pending_install.active=0;pending.active=0;pending_create.active=0;logstr("COMMAND TOO LONG - NO WRITES\n");}else command_execute(line);n=0;overflow=0;logstr("NINJA> ");}
        else if(c=='\b'){if(n){n--;echo('\b');}}
        else if(c>=32&&c<127){if(n<sizeof(line)-1){line[n++]=(char)c;echo((char)c);}else overflow=1;}
    }
}
extern uint8_t __kernel_start[],__kernel_end[];
static void initialize_memory(const uint8_t *mbi,uint32_t total,const uint8_t *mmap,const uint8_t *fb){
    if(!mmap||read32(mmap+4)<16)panic("FIRMWARE MEMORY MAP REQUIRED");
    uint32_t size=read32(mmap+4),entry=read32(mmap+8);
    if(entry<24||(size-16)%entry)panic("MALFORMED MEMORY MAP");
    pmm_reset();
    for(uint32_t off=16;off<size;off+=entry){
        const uint8_t *m=mmap+off;
        uint64_t base=read64(m),len=read64(m+8);
        if(read32(m+16)==1&&base<PMM_LOW_LIMIT)
            pmm_add_usable(base,len>PMM_LOW_LIMIT-base?PMM_LOW_LIMIT-base:len);
    }
    /* Non-usable entries take precedence over overlapping usable entries. */
    for(uint32_t off=16;off<size;off+=entry){
        const uint8_t *m=mmap+off;
        if(read32(m+16)!=1)pmm_reserve(read64(m),read64(m+8));
    }
    pmm_reserve(0,0x100000);
    pmm_reserve((uintptr_t)__kernel_start,(uintptr_t)__kernel_end-(uintptr_t)__kernel_start);
    pmm_reserve((uintptr_t)mbi,total);
    if(fb&&read32(fb+4)>=32)pmm_reserve(read64(fb+8),(uint64_t)read32(fb+16)*read32(fb+24));
    /* Preserve all loader-provided modules even when they are not used yet. */
    for(uint32_t off=8;off+8<=total;){
        const uint8_t *tag=mbi+off;uint32_t type=read32(tag),length=read32(tag+4);
        if(!type)break;
        if(type==3){
            if(length<16||read32(tag+12)<read32(tag+8))panic("INVALID MODULE RANGE");
            pmm_reserve(read32(tag+8),read32(tag+12)-read32(tag+8));
        }
        off+=(length+7)&~7u;
    }
    /* Only admit high pages after establishing their identity mappings.
     * Page-table allocations cannot use unmapped or reserved frames. */
    for(uint32_t off=16;off<size;off+=entry){
        const uint8_t *m=mmap+off;
        uint64_t base=read64(m),len=read64(m+8);
        if(read32(m+16)!=1||base>=PMM_LIMIT)continue;
        uint64_t end=len>PMM_LIMIT-base?PMM_LIMIT:base+len;
        if(base<PMM_LOW_LIMIT)base=PMM_LOW_LIMIT;
        if(end<=base)continue;
        if(!vm_extend_identity(base,end-base))panic("HIGH MEMORY MAPPING FAILED");
        pmm_add_usable(base,end-base);
    }
    for(uint32_t off=16;off<size;off+=entry){
        const uint8_t *m=mmap+off;
        if(read32(m+16)!=1)pmm_reserve(read64(m),read64(m+8));
    }
    if(fb&&read32(fb+4)>=32)pmm_reserve(read64(fb+8),(uint64_t)read32(fb+16)*read32(fb+24));
    uint32_t before=pmm_free_count();
    if(before<16)panic("INSUFFICIENT MAPPED RAM");
    uint64_t a=pmm_alloc_range(0,PMM_LOW_LIMIT),b=pmm_alloc_range(0,PMM_LOW_LIMIT);
    if(!a||!b||a==b||!pmm_is_eligible(a)||!pmm_is_eligible(b))panic("PHYSICAL ALLOCATION FAILED");
    volatile uint64_t *x=(volatile uint64_t *)(uintptr_t)a,*y=(volatile uint64_t *)(uintptr_t)b;
    *x=UINT64_C(0x1234567890abcdef);*y=UINT64_C(0xfedcba0987654321);
    if(*x!=UINT64_C(0x1234567890abcdef)||*y!=UINT64_C(0xfedcba0987654321))panic("PHYSICAL PAGE READBACK FAILED");
    if(!pmm_free(a)||!pmm_free(b)||pmm_free(a)||pmm_free_count()!=before)panic("PHYSICAL FREE SELF TEST FAILED");
    logstr("[OK] PHYSICAL PAGE ALLOCATOR SELF TEST\n");
    if(!vm_test()||pmm_free_count()!=before)panic("VIRTUAL PAGE ALIAS SELF TEST FAILED");
    logstr("[OK] VIRTUAL PAGE MAPPING SELF TEST\n");
    if(qemu_debugcon){
        if(!user_image_boot_test()){
            struct user_transition_diag d=user_transition_diagnostic();
            field("USER PROBE STAGE ",d.stage);field("USER PROBE MODE ",d.mode);
            field("USER PROBE VECTOR ",d.vector);field("USER PROBE ERROR ",d.error);
            field("USER PROBE RIP ",d.rip);field("USER PROBE CS ",d.cs);field("USER PROBE CR2 ",d.cr2);
            panic("USER ELF OR WINDOWS PE RING 3 SELF TEST FAILED");
        }
        logstr("[OK] USER ELF RING 3 NATIVE CXX FILE THREAD AND HEAP SELF TEST\n");
        logstr("[OK] WINDOWS PE32+ RING 3 MS X64 RETURN 110\n");
        logstr("[OK] WINDOWS PE32+ DLL NAMED IMPORT RING 3 RETURN 110\n");
        logstr("[OK] WIN32 KERNEL32 GetCurrentProcessId RING 3 PID 1 AND 2\n");
        logstr("[OK] WIN32 MULTI IMPORT PID TID ExitProcess STATUS 514\n");
        logstr("[OK] WIN32 X64 GS TEB PEB PID TID STACK\n");
        logstr("[OK] WIN32 PEB MODULE LIST AND UTF16 PROCESS PARAMETERS\n");
        logstr("[OK] WIN32 TWO DLL IMPORTS NTDLL DYNAMIC EXPORT AND THREE MODULE PEB\n");
        logstr("[OK] WIN32 NTDLL DIR64 DLL RELOCATION AND ORDINAL IMPORT EXPORT\n");
        logstr("[OK] WIN32 NTDLL PROCESS ATTACH AND DETACH\n");
        logstr("[OK] WIN32 KERNEL32 TO NTDLL DEPENDENCY IAT CALL\n");
        logstr("[OK] WIN32 PE EXPORT FORWARDER STATIC AND DYNAMIC RX CALLS\n");
        logstr("[OK] WIN32 PE TLS TEMPLATE ZERO FILL INDEX AND PROCESS CALLBACKS\n");
        logstr("[OK] WIN32 DYNAMIC TLS ALLOC GET SET FREE TEB SLOTS\n");
        logstr("[OK] WIN32 PROCESS HEAP ALLOC REALLOC SIZE FREE\n");
        logstr("[OK] WIN32 CREATE THREAD WAIT EXIT CODE AND PRIVATE TEB TLS\n");
        logstr("[OK] WIN32 AUTO MANUAL RESET EVENT AND COOPERATIVE SIGNAL WAIT\n");
        logstr("[OK] WIN32 RESIDENT MODULE REFERENCE AND FILENAME APIS\n");
        logstr("[OK] WIN32 VirtualAlloc VirtualFree GetLastError RW NX ZERO REUSE\n");
        logstr("[OK] WIN32 CreateFileW WriteFile ReadFile CloseHandle PRIVATE RAM\n");
        logstr("[OK] WINDOWS PE32+ DIR64 RELOCATION RING 3 RETURN 110\n");
        logstr("[OK] WINDOWS SYS DriverEntry RING 3 NTSTATUS 0 AND UNLOAD POINTER\n");
        logstr("[OK] WINDOWS SYS IoCreateDevice IoDeleteDevice PRIVATE OBJECT CLEANUP\n");
        logstr("[OK] WINDOWS SYS IRP_MJ_CREATE DISPATCH COMPLETION AND UNLOAD\n");
        logstr("[OK] WINDOWS SYS IRP_MJ_DEVICE_CONTROL BUFFERED IOCTL COMPLETION\n");
        logstr("[OK] WINDOWS SYS TAGGED NONPAGED POOL ALLOC FREE\n");
        logstr("[OK] WINDOWS SYS NAMED DEVICE SYMBOLIC LINK LIFECYCLE\n");
        logstr("[OK] WINDOWS SYS IRP_MJ_CLOSE DISPATCH COMPLETION AND UNLOAD\n");
        if(!vm_mmio_slots_test())panic("MMIO SLOT ISOLATION SELF TEST FAILED");
        logstr("[OK] MMIO SLOT ISOLATION SELF TEST\n");
    }
    uint64_t high=pmm_alloc_range(PMM_LOW_LIMIT,PMM_LIMIT);
    if(high){
        volatile uint64_t *h=(volatile uint64_t *)(uintptr_t)high;
        *h=UINT64_C(0x4e494e4a41303321);
        if(*h!=UINT64_C(0x4e494e4a41303321)||!pmm_free(high)||pmm_free_count()!=before)
            panic("HIGH MEMORY SELF TEST FAILED");
        logstr("[OK] HIGH MEMORY ABOVE 4 GiB SELF TEST\n");
        field("TESTED HIGH PAGE ",high);
    }else logstr("NO USABLE RAM ABOVE 4 GiB\n");
    shell_memory();
}
static void load_ntfs_recipes(const uint8_t *mbi,uint32_t total){
    for(uint32_t off=8;off+8<=total;){
        const uint8_t *tag=mbi+off;uint32_t type=read32(tag),len=read32(tag+4);
        if(!type)break;
        if(type==3&&len>=17&&contains_word(tag+16,len-16,"ninja-ntfs")){
            uint64_t start=read32(tag+8),end=read32(tag+12);
            if(start>=0x100000&&end>start&&
               !(start<(uintptr_t)__kernel_end&&end>(uintptr_t)__kernel_start)&&
               !(start<(uintptr_t)mbi+total&&end>(uintptr_t)mbi)&&
               !(framebuffer_size&&start<framebuffer_base+framebuffer_size&&end>framebuffer_base)&&recipe_count<4){
                struct ntfs_recipe r;
                if(ntfs_recipe_validate((const uint8_t *)(uintptr_t)start,(uint32_t)(end-start),&r)&&
                   !find_recipe(r.first,r.sectors))recipes[recipe_count++]=r;
                else logstr("WARNING: NTFS RECIPE REJECTED\n");
            }else logstr("WARNING: NTFS RECIPE MODULE RANGE REJECTED\n");
        }
        off+=(len+7)&~7u;
    }
    logstr("VERIFIED NTFS FORMAT RECIPES: ");logdec(recipe_count);emit('\n');
}
static void load_boot_recipe(const uint8_t *mbi,uint32_t total,int installed){
    unsigned seen=0;
    if(installed)return;
    for(uint32_t off=8;off+8<=total;){
        const uint8_t *tag=mbi+off;uint32_t type=read32(tag),len=read32(tag+4);
        if(!type)break;
        if(type==3&&len>=17&&contains_word(tag+16,len-16,"ninja-boot")){
            uint64_t start=read32(tag+8),end=read32(tag+12);
            if(++seen==1&&start>=0x100000&&end>start&&
               !(start<(uintptr_t)__kernel_end&&end>(uintptr_t)__kernel_start)&&
               !(start<(uintptr_t)mbi+total&&end>(uintptr_t)mbi)&&
               !(framebuffer_size&&start<framebuffer_base+framebuffer_size&&end>framebuffer_base)&&
               boot_recipe_validate((const uint8_t *)(uintptr_t)start,(uint32_t)(end-start),&boot_recipe)){
                logstr("[OK] BOOT INSTALL RECIPE VALIDATED\n");
            }else{boot_recipe=(struct boot_recipe){0};logstr("WARNING: BOOT INSTALL RECIPE REJECTED\n");}
        }
        off+=(len+7)&~7u;
    }
}
__attribute__((noreturn)) void kernel_main(uint32_t magic,uint32_t info){
    report_reset();
    qemu_debugcon=detect_qemu_tcg();
    logstr(BUILD_ID "\n[OK] X86-64 LONG MODE\n");
    load_idt();
    logstr("[OK] EXCEPTION HANDLERS INSTALLED\n");
    if(magic!=MULTIBOOT2_MAGIC || info<0x1000 || (info&7) ||
       (uint64_t)info+8>MAP_LIMIT)panic("INVALID BOOT HANDOFF");
    const uint8_t *mbi=(const uint8_t *)(uintptr_t)info;
    uint32_t total=read32(mbi);
    if(total<16||total>MAX_MBI||(total&7)||(uint64_t)info+total>MAP_LIMIT)
        panic("INVALID BOOT INFORMATION SIZE");
    const uint8_t *fb=NULL,*mmap=NULL,*cmd=NULL;
    int efi=0,terminated=0;
    for(uint32_t off=8;off+8<=total;) {
        const uint8_t *tag=mbi+off;uint32_t type=read32(tag),size=read32(tag+4);
        if(size<8||size>total-off)panic("INVALID BOOT INFORMATION TAG");
        if(type==0){if(size!=8||off+8!=total)panic("INVALID TERMINATOR");terminated=1;break;}
        if(type==8)fb=tag;
        if(type==6)mmap=tag;
        if(type==1)cmd=tag;
        if(type==11||type==12||type==17||type==18||type==19||type==20)efi=1;
        uint32_t step=(size+7)&~7u;
        if(step>total-off)panic("INVALID TAG ALIGNMENT");
        off+=step;
    }
    if(!terminated)panic("MISSING BOOT TERMINATOR");
    if(fb&&read32(fb+4)>=32) {
        uint32_t size=read32(fb+4);
        framebuffer_base=read64(fb+8);
        framebuffer_size=(uint64_t)read32(fb+16)*read32(fb+24);
        if(framebuffer_size>UINT64_MAX-framebuffer_base)framebuffer_size=0;
        console_init(read64(fb+8),read32(fb+16),read32(fb+20),read32(fb+24),
            fb[28],fb[29],size>=38?fb+32:NULL,efi);
    }else console_init(0,0,0,0,0,0,NULL,efi);
    console_ready=1;
    if(cmd&&contains_word(cmd+8,read32(cmd+4)-8,"splash"))splash_active=console_splash_begin();
    if(splash_active){console_splash_progress(1,5,"READING BOOT INFORMATION");logstr("NINJA-OS SPLASH READY\n");}
    else {
        for(uint32_t i=0;i<ninja_report.length;i++)console_char(ninja_report.text[i]);
        if(cmd&&contains_word(cmd+8,read32(cmd+4)-8,"splash")){
            logstr("NINJA-OS SPLASH UNAVAILABLE; USING DIAGNOSTICS\n");
            if(fb&&read32(fb+4)>=32){
                field("FRAMEBUFFER ADDRESS ",framebuffer_base);
                logstr("FRAMEBUFFER TYPE ");logdec(fb[29]);logstr(" BPP ");logdec(fb[28]);emit('\n');
                logstr("FRAMEBUFFER WIDTH ");logdec(read32(fb+20));logstr(" HEIGHT ");logdec(read32(fb+24));emit('\n');
                if(read32(fb+4)>=38&&fb[29]==1){
                    logstr("FRAMEBUFFER RGB CHANNELS ");for(unsigned i=0;i<6;i++){logdec(fb[32+i]);emit(' ');}emit('\n');
                }
            }else logstr("NO MULTIBOOT FRAMEBUFFER TAG\n");
        }
    }
    logstr("[OK] BOOT TAGS VALIDATED\n");
    logstr(efi?"FIRMWARE: UEFI\n":"FIRMWARE: LEGACY OR UNSPECIFIED\n");
    logstr(cmd&&contains_word(cmd+8,read32(cmd+4)-8,"disk-installed")?
           "BOOT SOURCE: INSTALLED DISK\n":"BOOT SOURCE: REMOVABLE MEDIA\n");
    log_cpu();
    if(mmap&&read32(mmap+4)>=16){
        uint32_t size=read32(mmap+4),entry=read32(mmap+8);
        if(entry<24||(size-16)%entry)panic("MALFORMED MEMORY MAP");
        uint64_t usable=0;unsigned count=0;
        for(uint32_t off=16;off<size;off+=entry){
            const uint8_t *p=mmap+off;uint64_t address=read64(p),len=read64(p+8);
            uint32_t type=read32(p+16);count++;
            if(type==1){if(len>UINT64_MAX-usable)panic("MEMORY TOTAL OVERFLOW");usable+=len;}
            /* Bound output while still counting every entry. */
            if(count<=32){logstr("MEM ");loghex(address);emit(' ');loghex(len);emit(' ');
                logdec(type);emit('\n');}
        }
        if(count>32)logstr("ADDITIONAL MEMORY ENTRIES OMITTED\n");
        logstr("MEMORY MAP ENTRIES: ");logdec(count);emit('\n');
        logstr("FIRMWARE REPORTED USABLE MiB: ");logdec(usable/(1024*1024));emit('\n');
    }else logstr("MEMORY MAP UNAVAILABLE\n");
    logstr("[OK] EARLY REPORT BUFFER READY\n");
    if(cmd&&contains_word(cmd+8,read32(cmd+4)-8,"panic-test")){
        logstr("INTENTIONAL EXCEPTION TEST\n");
        __asm__ volatile("ud2");
        panic("UNEXPECTED RETURN FROM UD2");
    }
    initialize_memory(mbi,total,mmap,fb);
    if(splash_active)console_splash_progress(2,5,"MEMORY INITIALIZED");
    load_ntfs_recipes(mbi,total);
    load_boot_recipe(mbi,total,cmd&&contains_word(cmd+8,read32(cmd+4)-8,"disk-installed"));
    if(splash_active)console_splash_progress(3,5,"STORAGE RECIPES VERIFIED");
    int kbd=legacy_devices_init();
    logstr(kbd?"[OK] PS/2 KEYBOARD INITIALIZED\n":"WARNING: PS/2 KEYBOARD UNAVAILABLE\n");
    logstr("STARTING PIT TIMER AND LEGACY INTERRUPTS\n");
    __asm__ volatile("sti":::"memory");
    /* A bounded check avoids sleeping forever if firmware has no PIC route. */
    for(unsigned n=0;n<50000000&&timer_ticks()<3;n++)__asm__ volatile("pause");
    if(timer_ticks()<3)panic("PIT INTERRUPT DID NOT ARRIVE");
    logstr("[OK] TIMER INTERRUPTS RECEIVED\n");
    if(splash_active)console_splash_progress(4,5,"INPUT AND TIMER READY");
    ahci_set_framebuffer(framebuffer_base,framebuffer_size);usb_set_framebuffer(framebuffer_base,framebuffer_size);
    pci_scan();
    logstr("[OK] PCI HARDWARE ENUMERATED: ");logdec(pci_total());emit('\n');
    if(splash_active){
        console_splash_progress(5,5,"STARTING NINJA-OS");
        logstr("NINJA-OS SPLASH COMPLETE\n");
        uint64_t start=timer_ticks();
        /* Bounded hold for the logo; never depend on a continuing PIT interrupt. */
        for(unsigned i=0;i<100000000&&timer_ticks()-start<100;i++)__asm__ volatile("pause");
        finish_splash();
    }
    logstr("NINJA-OS BOOT MILESTONE 17 REACHED\n");
    if(cmd&&contains_word(cmd+8,read32(cmd+4)-8,"desktop"))desktop_session();
    shell_loop();
}



