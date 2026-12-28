/* storage.h: the places files live (internal storage, SD card, USB drive) and what is in them.
 * Read-only: listing directories and asking the kernel how full a filesystem is. Changing anything
 * (format, install, flash, delete) is rbd's job.
 * Which paths are which storage comes from the model (storage=<name>|<path>|<kind>[|<fs shown>]), which
 * rbd fills from the device profile; everything else is read live. */
#ifndef RB_STORAGE_H
#define RB_STORAGE_H
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#define RB_MAX_STORAGE 16
#define RB_MAX_ENTRIES 200

typedef struct {
    char name[96];          /* "SD card"; a system's own is named after it ("<name> (deleted) storage") */
    char path[256];         /* where its files are, e.g. /sdcard1 */
    char kind[12];          /* internal | sd | usb */
    char fs[16];            /* vfat, ext4 ... ("" when not mounted) */
    char dev[64];           /* block device it is mounted from */
    bool mounted;
    uint64_t total, avail;  /* bytes */
} rb_storage;

typedef struct {
    char name[256];
    bool dir;
    uint64_t size;
} rb_entry;

int rb_storage_load(rb_storage *s, int max);                 /* number of storages */
int rb_dir_list(const char *path, rb_entry *e, int max);     /* folders first, then files, by name; -1 if unreadable */
const char *rb_file_kind(const char *name);                   /* "zip", "img" or "file" */

/* One partition, read-only: its block device, the filesystem found in its superblock (ext4, f2fs, vfat,
 * erofs; "" = raw data) and where it is mounted ("" = not mounted). byname: the profile's BYNAME dir. */
typedef struct { char dev[64], fs[12], mnt[128]; } rb_part_info;
/* Where a block device ("mmcblk1p1", or a path) is mounted, by its number: /proc/mounts has the path it was mounted by, and
 * /dev/block/by-name/x, /dev/block/x and /dev/x are the same device. false: not mounted */
bool rb_dev_mount(const char *dev, char *mnt, size_t len);
int rb_part_probe(const char *byname, const char *part, rb_part_info *out);

/* The last n lines of the kernel log (read-only). Returns the number of bytes written to out. */
int rb_kernel_log_tail(char *out, int len, int lines);

#endif
