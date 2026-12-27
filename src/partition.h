#ifndef NINJA_PARTITION_H
#define NINJA_PARTITION_H
#include <stdint.h>
#define PART_MAX 128
enum part_kind { PART_NONE, PART_MBR, PART_GPT, PART_INVALID, PART_IO, PART_UNSUPPORTED };
struct partition {
    uint64_t first,last;
    uint32_t index;
    uint8_t mbr_type;
    uint8_t guid_type[16];
};
struct partition_table {
    enum part_kind kind;
    unsigned count;
    struct partition entries[PART_MAX];
};
typedef int (*sector_read_fn)(void *ctx,uint64_t lba,uint8_t sector[512]);
/* No write path. Output entries returned only for validated primary tables. */
enum part_kind partition_read(sector_read_fn read,void *ctx,uint64_t sectors,struct partition_table *out);
#endif
