#ifndef NINJA_NTFS_H
#define NINJA_NTFS_H
#include <stdint.h>
/* Bounded read-only NTFS 3.1 subset: 512-byte sectors, 4 KiB clusters/index
 * buffers, up to 4 KiB FILE records; no journal replay or attribute lists. */
#define NTFS_RUN_LIMIT 128
#define NTFS_RECORD_LIMIT 4096
#define NTFS_PREVIEW_LIMIT 1024
#define NTFS_COMPLETE_LIMIT (64u*1024u)
#define NTFS_CREATE_MAX 512
#define NTFS_LARGE_MAX 4096
#define NTFS_DIR_LIMIT 256
typedef int (*ntfs_reader)(void *ctx,uint64_t sector,uint8_t data[512]);
struct ntfs_run {uint64_t vcn,lcn,count;};
struct ntfs_stream {
    uint64_t size,initialized;
    const uint8_t *resident;
    unsigned count;
    struct ntfs_run run[NTFS_RUN_LIMIT];
};
struct ntfs_fs {
    ntfs_reader read;
    void *ctx;
    uint64_t sectors,clusters,mft_lcn;
    unsigned record_bytes;
    struct ntfs_stream mft;
    const char *error;
};
typedef void (*ntfs_entry_fn)(void *ctx,uint64_t record,int directory,const char *name);
/* Reader has no write callback. A separate bounded report-file writer uses the validated mapping. */
int ntfs_open(struct ntfs_fs *fs,ntfs_reader read,void *ctx,uint64_t sectors);
int ntfs_resolve(struct ntfs_fs *,const char *,int directory,uint64_t *);
int ntfs_list(struct ntfs_fs *fs,uint64_t record,ntfs_entry_fn entry,void *ctx,unsigned *count);
/* Complete, fully initialized ordinary file, bounded by capacity and limit. */
int ntfs_read_complete(struct ntfs_fs *fs,uint64_t record,uint8_t *out,unsigned capacity,unsigned *n);
int ntfs_preview(struct ntfs_fs *fs,uint64_t record,uint8_t out[NTFS_PREVIEW_LIMIT],unsigned *n,uint64_t *size);
/* Locate the one reserved root report file. The output is partition-relative
 * sector address for a checked 64 KiB ordinary, contiguous file. */
int ntfs_report_location(struct ntfs_fs *fs,uint64_t *first_sector,uint64_t *record_id);
int ntfs_app_location(struct ntfs_fs *,uint64_t *,uint64_t *);
/* A NULL writer+flusher previews only. Return 1 on success, 0 on refusal
 * before writes, -1 if a metadata write may have been incomplete. */
typedef int (*ntfs_writer)(void *,uint64_t,unsigned,const uint8_t *);
typedef int (*ntfs_flusher)(void *);
int ntfs_create_small(struct ntfs_fs *,const char *,const uint8_t *,unsigned,
                      ntfs_writer,ntfs_flusher,uint64_t *);
int ntfs_create_large(struct ntfs_fs *,const char *,const uint8_t *,unsigned,
                      ntfs_writer,ntfs_flusher,uint64_t *);
int ntfs_create_directory(struct ntfs_fs *,const char *,ntfs_writer,ntfs_flusher,uint64_t *);
#endif

