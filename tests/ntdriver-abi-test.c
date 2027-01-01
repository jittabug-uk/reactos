/* Execute only our own original assembled routine, as an ordinary Linux
 * x64 process using the Microsoft ABI. No PE activation or kernel privilege. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "user-abi.h"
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
/* Host stand-in for the kernel test service: actual kernel state and
 * negative paths are separately tested in user-image-test. */
static uint8_t device[0x150],extension[64];
static struct driver_object *owner;
static unsigned completed;
static uint8_t irp[0x308];
static _Alignas(16) uint8_t pool_bytes[64];
static int pool_live;
static void *MS host_pool_alloc(uint64_t flags,uint64_t size,uint32_t tag){
    assert(flags==NINJA_NT_POOL_NONPAGED&&size==64&&tag==NINJA_NT_POOL_TEST_TAG&&!pool_live);
    memset(pool_bytes,0,sizeof(pool_bytes));pool_live=1;return pool_bytes;
}
static void MS host_pool_free(void *p,uint32_t tag){
    assert(p==pool_bytes&&tag==NINJA_NT_POOL_TEST_TAG&&pool_live&&pool_bytes[0]==0x6a&&pool_bytes[63]==0xa6);
    memset(pool_bytes,0,sizeof(pool_bytes));pool_live=0;
}
void *(MS *__imp_ExAllocatePool2)(uint64_t,uint64_t,uint32_t)=host_pool_alloc;
void (MS *__imp_ExFreePoolWithTag)(void *,uint32_t)=host_pool_free;
static int link_live;
static void check_name(const struct unicode_string *name,const char *expected){
    assert(name&&name->buffer&&name->length==2*strlen(expected)&&name->maximum==name->length+2);
    for(unsigned i=0;i<name->length/2;i++)assert(name->buffer[i]==(unsigned char)expected[i]);
}
static uint32_t MS host_link_create(const struct unicode_string *link,const struct unicode_string *target){
    assert(owner&&!link_live);
    check_name(link,"\\DosDevices\\NinjaProbe");check_name(target,"\\Device\\NinjaProbe");
    link_live=1;return 0;
}
static uint32_t MS host_link_delete(const struct unicode_string *link){
    assert(owner&&link_live);check_name(link,"\\DosDevices\\NinjaProbe");link_live=0;return 0;
}
uint32_t (MS *__imp_IoCreateSymbolicLink)(const struct unicode_string *,const struct unicode_string *)=host_link_create;
uint32_t (MS *__imp_IoDeleteSymbolicLink)(const struct unicode_string *)=host_link_delete;
static uint32_t MS host_create(struct driver_object *d,uint32_t bytes,const void *name,uint32_t type,uint32_t chars,uint8_t exclusive,void **out){
    assert(d&&bytes==32&&type==0x22&&!chars&&!exclusive&&out);
    if(owner)return UINT32_C(0xc000009a);
    check_name(name,"\\Device\\NinjaProbe");
    memset(device,0,sizeof(device));memset(extension,0,sizeof(extension));
    device[0]=3;device[0x48]=0x22;
    memcpy(device+8,&d,8);void *ext=extension;memcpy(device+0x40,&ext,8);
    owner=d;d->device=device;*out=device;return 0;
}
static void MS host_delete(void *p){
    assert(owner&&p==device&&extension[0]==0x5b&&!link_live);
    owner->device=0;owner=0;memset(device,0,sizeof(device));memset(extension,0,sizeof(extension));
}
uint32_t (MS *__imp_IoCreateDevice)(struct driver_object *,uint32_t,const void *,uint32_t,uint32_t,uint8_t,void **)=host_create;
void (MS *__imp_IoDeleteDevice)(void *)=host_delete;
static void MS host_complete(void *p,uint8_t boost){
    static const unsigned majors[]={0,14,2};
    assert(p==irp&&!boost&&completed<3&&irp[0x200]==majors[completed]);
    uint64_t status,information;memcpy(&status,irp+0x30,8);memcpy(&information,irp+0x38,8);
    assert(!status&&information==(completed==1?4u:0u));
    if(completed==1){uint32_t result;memcpy(&result,irp+0x300,4);assert(result==NINJA_NT_TEST_OUTPUT);}
    completed++;
}
void (MS *__imp_IofCompleteRequest)(void *,uint8_t)=host_complete;
int main(void){
    static const uint8_t mz[]={'M','Z'};
    static const uint16_t path[]={92,82,101,103,105,115,116,114,121,92,77,97,99,104,105,110,101,92,83,121,115,116,101,109,92,78,105,110,106,97,80,114,111,98,101,0};
    struct driver_object d={.type=4,.size=sizeof(d),.start=mz,.init=(void *)DriverEntry};
    struct unicode_string u={.length=70,.maximum=72,.buffer=path},test={0};
    RtlInitUnicodeString(&test,path);
    assert(test.length==70&&test.maximum==72&&test.buffer==path);
    RtlInitUnicodeString(&test,0);
    assert(!test.length&&!test.maximum&&!test.buffer);
    assert(DriverEntry(&d,&u)==0&&d.unload&&d.major[0]&&d.major[2]&&d.major[14]&&d.device==device&&link_live);
    irp[0]=6;irp[2]=0xd0;irp[0x30]=3;irp[0x31]=1;
    void *stack=irp+0x200,*dev=device;
    memcpy(irp+0xb8,&stack,8);memcpy(irp+0x228,&dev,8);
    uint32_t (MS *dispatch)(void *,void *)=(uint32_t (MS *)(void *,void *))d.major[0];
    assert(dispatch(device,irp)==0&&completed==1&&extension[0]==0x5c);
    /* Genuine driver dispatch machine code against a bounded host IRP.
     * Invalid lengths/codes must not alter the buffer or complete. */
    irp[0x30]=3;irp[0x31]=1;irp[0x200]=14;
    uint32_t four=4,wrong=5,flags=0x10,code=NINJA_NT_TEST_IOCTL,input=NINJA_NT_TEST_INPUT;
    void *system_buffer=irp+0x300;
    memcpy(irp+0x10,&flags,4);memcpy(irp+0x18,&system_buffer,8);
    memcpy(irp+0x208,&wrong,4);memcpy(irp+0x20c,&four,4);
    memcpy(irp+0x210,&code,4);memcpy(irp+0x300,&input,4);
    dispatch=(uint32_t (MS *)(void *,void *))d.major[14];
    assert(dispatch(device,irp)==UINT32_C(0xc000000d)&&completed==1&&extension[0]==0x5c);
    memcpy(irp+0x208,&four,4);irp[0x210]^=1;
    assert(dispatch(device,irp)==UINT32_C(0xc000000d)&&completed==1&&extension[0]==0x5c);
    irp[0x210]^=1;
    assert(dispatch(device,irp)==0&&completed==2&&extension[0]==0x5d);
    memset(irp,0,sizeof(irp));irp[0]=6;irp[2]=0xd0;
    memcpy(irp+0xb8,&stack,8);memcpy(irp+0x228,&dev,8);
    irp[0x30]=3;irp[0x31]=1;irp[0x200]=2;
    dispatch=(uint32_t (MS *)(void *,void *))d.major[2];
    assert(dispatch(device,irp)==0&&completed==3&&extension[0]==0x5b);
    void (MS *unload)(struct driver_object *)=(void (MS *)(struct driver_object *))d.unload;
    unload(&d);assert(!d.device&&!owner&&!link_live&&!pool_live&&!pool_bytes[0]&&!pool_bytes[63]);
    assert(DriverEntry(&d,&u)==UINT32_C(0xc000000d)); /* already initialized */
    d.unload=0;d.type=3;
    assert(DriverEntry(&d,&u)==UINT32_C(0xc000000d)&&!d.unload);
    d.type=4;u.length=68;
    assert(DriverEntry(&d,&u)==UINT32_C(0xc000000d)&&!d.unload);
    assert(DriverEntry(0,&u)==UINT32_C(0xc000000d));
    puts("PASS: actual original DriverEntry, buffered IOCTL, and NT import machine code under Microsoft x64 ABI");
    return 0;
}
