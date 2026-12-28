/* disks.h: the phone's disks and their partitions, for preparing a boot item's space.
 * On the phone it is read live: /proc/partitions, /sys/class/block/<p>/{start,uevent}, and each partition's
 * superblock (read-only) for its filesystem. In previews it comes from the model:
 *   disk=<dev>|<label>|<bytes>                 e.g. disk=mmcblk1|SD card|7948206080
 *   dpart=<dev>|<name>|<start>|<bytes>|<fs>    start and size in bytes
 * Free space of at least 1 GiB between or after partitions is listed as a gap (name ""). */
#ifndef RB_DISKS_H
#define RB_DISKS_H
#include <stdbool.h>
#include <stdint.h>

#define RB_MAX_DISKS 4
#define RB_MAX_DPARTS 96

typedef struct { char dev[16], label[24]; uint64_t bytes; int entries; } rb_disk;   /* entries: how many partitions its table can name; 0: not known */
typedef struct { int disk; char dev[20], name[40], fs[16]; uint64_t start, bytes; bool gap; } rb_dpart;

typedef struct {
    rb_disk disk[RB_MAX_DISKS];
    int ndisks;
    rb_dpart part[RB_MAX_DPARTS];
    int nparts;
} rb_disks;

int rb_disks_load(rb_disks *d, bool live);   /* returns the number of disks */
const char *rb_fs_probe(const char *blockdev, char *out, int len);
#endif
