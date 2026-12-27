#ifndef NINJA_VOLUME_H
#define NINJA_VOLUME_H
#include <stdint.h>
enum volume_kind { VOL_UNKNOWN,VOL_NTFS,VOL_FAT32 };
struct volume_info { enum volume_kind kind; uint32_t sector_bytes; uint64_t cluster_bytes,total_sectors,mft_lcn,mft_mirror_lcn; };
/* Checks boot-sector consistency; does not mount or prove the filesystem intact. */
enum volume_kind volume_inspect(const uint8_t sector[512],uint64_t partition_sectors,struct volume_info *v);
#endif
