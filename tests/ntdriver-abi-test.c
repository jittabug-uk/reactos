/* Execute only our own original assembled routine, as an ordinary Linux
 * x64 process using the Microsoft ABI. No PE activation or kernel privilege. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define MS __attribute__((ms_abi))
struct unicode_string {
    uint16_t length,maximum;
    uint32_t padding;
    const uint16_t *buffer;
};
struct driver_object {
    uint16_t type,size; uint32_t pad0;
    void *device;
    uint32_t flags,pad1;
    const void *start;
    uint32_t image_size,pad2;
    void *section,*extension;
    struct unicode_string name;
    void *hardware_database,*fast_io;
    void *init,*start_io,*unload;
    void *major[28];
};
_Static_assert(sizeof(struct driver_object)==0x150,"driver size");
_Static_assert(offsetof(struct driver_object,unload)==0x68,"unload offset");
_Static_assert(offsetof(struct driver_object,init)==0x58,"init offset");
_Static_assert(sizeof(struct unicode_string)==16,"unicode size");
extern uint32_t MS DriverEntry(struct driver_object *,const struct unicode_string *);
extern void MS RtlInitUnicodeString(struct unicode_string *,const uint16_t *);
void (MS *__imp_RtlInitUnicodeString)(struct unicode_string *,const uint16_t *)=RtlInitUnicodeString;
int main(void){
    static const uint8_t mz[]={'M','Z'};
    static const uint16_t path[]={92,82,101,103,105,115,116,114,121,92,77,97,99,104,105,110,101,92,83,121,115,116,101,109,92,78,105,110,106,97,80,114,111,98,101,0};
    struct driver_object d={.type=4,.size=sizeof(d),.start=mz,.init=(void *)DriverEntry};
    struct unicode_string u={.length=70,.maximum=72,.buffer=path},test={0};
    RtlInitUnicodeString(&test,path);
    assert(test.length==70&&test.maximum==72&&test.buffer==path);
    RtlInitUnicodeString(&test,0);
    assert(!test.length&&!test.maximum&&!test.buffer);
    assert(DriverEntry(&d,&u)==0&&d.unload&&*(const uint8_t *)d.unload==0xc3);
    assert(DriverEntry(&d,&u)==UINT32_C(0xc000000d)); /* already initialized */
    d.unload=0;d.type=3;
    assert(DriverEntry(&d,&u)==UINT32_C(0xc000000d)&&!d.unload);
    d.type=4;u.length=68;
    assert(DriverEntry(&d,&u)==UINT32_C(0xc000000d)&&!d.unload);
    assert(DriverEntry(0,&u)==UINT32_C(0xc000000d));
    puts("PASS: actual original DriverEntry and NT import machine code under Microsoft x64 ABI");
    return 0;
}
