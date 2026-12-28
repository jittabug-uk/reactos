/* Read-only browser adapter. Existing guarded format/installation APIs are
 * intentionally not exposed. Disk identity is rechecked on return from GUI. */
#include "storage.h"
#include "ahci.h"
#include "usb.h"
#include "partition.h"
#include "ntfs.h"
#include "fatread.h"
#include "volume.h"
#include <stddef.h>
#define USB_ID UINT64_MAX
static struct ahci_disk sata[16],current;
static unsigned sata_count;
static struct partition_table table;
static struct ntfs_fs ntfs;
static struct fatread fat;
static enum volume_kind fs;
static uint64_t first,sectors,disk_sectors,dir_stack[8];
static unsigned depth;
static int is_usb;
static void copy(char *to,const char *from,unsigned cap){
    unsigned i=0;while(i+1<cap&&from[i]){to[i]=from[i];i++;}to[i]=0;
}
static void message(struct storage_view *v,const char *s){copy(v->message,s,sizeof(v->message));}
static void reset_rows(struct storage_view *v){v->count=v->selected=v->offset=0;}
static void add(struct storage_view *v,const char *name,uint64_t id,uint64_t bytes,int dir){
    if(v->count==STORAGE_ROWS)return;
    struct storage_row *r=&v->rows[v->count++];copy(r->name,name,sizeof(r->name));
    r->id=id;r->bytes=bytes;r->directory=dir;
}
static int raw(void *ctx,uint64_t lba,uint8_t b[512]){
    (void)ctx;
    return lba<disk_sectors&&(is_usb?usb_read(lba,b):ahci_read(&current,lba,b));
}
static int part(void *ctx,uint64_t lba,uint8_t b[512]){
    (void)ctx;return lba<sectors&&raw(NULL,first+lba,b);
}
void storage_init(struct storage_view *v){
    v->mode=ST_DRIVES;reset_rows(v);v->preview_len=0;v->preview_line=0;v->preview_size=0;v->usb_available=0;copy(v->title,"STORAGE",sizeof(v->title));message(v,"R - SCAN SATA / U - SCAN USB 2.0");
}
int storage_drives(struct storage_view *v,int scan_usb){
    reset_rows(v);v->mode=ST_DRIVES;fs=VOL_UNKNOWN;depth=0;
    sata_count=ahci_probe();
    if(sata_count>16)sata_count=16;
    for(unsigned i=0;i<sata_count;i++){
        sata[i]=*ahci_get(i);add(v,sata[i].model,i,sata[i].sectors*512,1);
    }
    if(scan_usb)usb_scan();
    v->usb_available=usb_sectors()!=0;
    if(v->usb_available)add(v,"USB 2.0 STORAGE",USB_ID,usb_sectors()*512,1);
    copy(v->title,"SELECT STORAGE DEVICE",sizeof(v->title));
    message(v,scan_usb?usb_status():v->count?"READ ONLY - R REFRESH / U USB SCAN":"NO SUPPORTED DISKS - U USB SCAN");
    return v->count!=0;
}
static int volumes(struct storage_view *v){
    reset_rows(v);v->mode=ST_VOLUMES;fs=VOL_UNKNOWN;depth=0;
    uint8_t b[512];struct volume_info vi;
    if(is_usb&&!usb_sectors()){message(v,"USB DEVICE NOT READY - GO BACK AND SCAN");return 0;}
    if(raw(NULL,0,b)&&volume_inspect(b,disk_sectors,&vi)!=VOL_UNKNOWN){
        add(v,vi.kind==VOL_NTFS?"UNPARTITIONED NTFS":"UNPARTITIONED FAT32",0,disk_sectors*512,1);
        table.count=0;
    }else{
        enum part_kind k=partition_read(raw,NULL,disk_sectors,&table);
        if(k!=PART_MBR&&k!=PART_GPT){message(v,"NO VALID PRIMARY PARTITION TABLE");return 0;}
        for(unsigned i=0;i<table.count;i++){
            const struct partition *p=&table.entries[i];char name[STORAGE_NAME]="PART ";
            unsigned at=5,num=p->index;char n[11];unsigned j=0;
            do{n[j++]=(char)('0'+num%10);num/=10;}while(num);
            while(j)name[at++]=n[--j];
            name[at++]=' ';
            enum volume_kind type=raw(NULL,p->first,b)?volume_inspect(b,p->last-p->first+1,&vi):VOL_UNKNOWN;
            copy(name+at,type==VOL_NTFS?"NTFS":type==VOL_FAT32?"FAT32":"UNSUPPORTED",sizeof(name)-at);
            add(v,name,i+1,(p->last-p->first+1)*512,1);
        }
    }
    copy(v->title,"SELECT VOLUME",sizeof(v->title));message(v,"READ ONLY - NTFS OR FAT32");return 1;
}
static void nt_entry(void *ctx,uint64_t record,int dir,const char *name){
    if(record<16||!name[0])return;
    add(ctx,name,record,0,dir);
}
static void fat_entry(void *ctx,uint32_t cluster,int dir,uint32_t size,const char *name){add(ctx,name,cluster,size,dir);}
static int files(struct storage_view *v){
    reset_rows(v);v->mode=ST_FILES;
    unsigned count=0;uint64_t id=dir_stack[depth];
    int ok=fs==VOL_NTFS?ntfs_list(&ntfs,id,nt_entry,v,&count):
           fs==VOL_FAT32?fatread_list(&fat,(uint32_t)id,fat_entry,v,&count):0;
    copy(v->title,"FILES AND FOLDERS",sizeof(v->title));
    if(!ok){reset_rows(v);message(v,"DIRECTORY REFUSED OR STORAGE REMOVED");return 0;}
    message(v,v->count?"READ ONLY - ENTER OR CLICK TO OPEN":"EMPTY FOLDER");return 1;
}
int storage_open(struct storage_view *v,unsigned row){
    if(row>=v->count)return 0;
    struct storage_row r=v->rows[row];
    if(v->mode==ST_DRIVES){
        is_usb=r.id==USB_ID;
        if(is_usb)disk_sectors=usb_sectors();
        else{if(r.id>=sata_count)return 0;current=sata[r.id];disk_sectors=current.sectors;}
        if(!disk_sectors)return 0;
        return volumes(v);
    }
    if(v->mode==ST_VOLUMES){
        if(!r.id){first=0;sectors=disk_sectors;}
        else{if(r.id>table.count)return 0;const struct partition *p=&table.entries[r.id-1];first=p->first;sectors=p->last-p->first+1;}
        uint8_t b[512];struct volume_info vi;
        fs=part(NULL,0,b)?volume_inspect(b,sectors,&vi):VOL_UNKNOWN;
        if(fs==VOL_NTFS&&ntfs_open(&ntfs,part,NULL,sectors))dir_stack[0]=5;
        else if(fs==VOL_FAT32&&fatread_open(&fat,part,NULL,sectors))dir_stack[0]=fat.root;
        else{fs=VOL_UNKNOWN;message(v,"UNSUPPORTED, DIRTY OR INVALID VOLUME");return 0;}
        depth=0;return files(v);
    }
    if(v->mode!=ST_FILES)return 0;
    if(r.directory){
        if(depth+1==sizeof(dir_stack)/sizeof(dir_stack[0])){message(v,"FOLDER DEPTH LIMIT");return 0;}
        for(unsigned i=0;i<=depth;i++)if(dir_stack[i]==r.id){message(v,"FOLDER CYCLE REFUSED");return 0;}
        dir_stack[++depth]=r.id;return files(v);
    }
    unsigned got=0;uint64_t size=r.bytes;
    int ok=fs==VOL_NTFS?ntfs_preview(&ntfs,r.id,v->preview,&got,&size):
        fatread_preview(&fat,(uint32_t)r.id,(uint32_t)size,v->preview,&got);
    if(!ok){message(v,"FILE PREVIEW REFUSED");return 0;}
    v->preview_len=got;v->preview_line=0;v->preview_size=size;v->mode=ST_PREVIEW;copy(v->title,r.name,sizeof(v->title));
    message(v,size>got?"PREVIEW TRUNCATED - READ ONLY":"FILE PREVIEW - READ ONLY");return 1;
}
int storage_back(struct storage_view *v){
    if(v->mode==ST_PREVIEW)return files(v);
    if(v->mode==ST_FILES){if(depth){depth--;return files(v);}return volumes(v);}
    if(v->mode==ST_VOLUMES)return storage_drives(v,0);
    return 0;
}
