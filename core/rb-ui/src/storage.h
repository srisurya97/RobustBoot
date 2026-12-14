/* storage.h: the places files live (internal storage, SD card, USB drive) and what is in them.
 * Read-only: listing directories and asking the kernel how full a filesystem is. Changing anything
 * (format, install, flash, delete) is rbd's job.
 * Which paths are which storage comes from the model (storage=<name>|<path>|<kind>[|<fs shown>]), which
 * rbd fills from the device profile; everything else is read live. */
#ifndef RB_STORAGE_H
#define RB_STORAGE_H
#include <stdbool.h>
#include <stdint.h>

#define RB_MAX_STORAGE 6
#define RB_MAX_ENTRIES 200

typedef struct {
    char name[32];          /* "SD card" */
    char path[256];         /* where its files are, e.g. /sdcard1 */
    char kind[12];          /* internal | sd | usb */
    char fs[16];            /* vfat, ext4 ... ("" when not mounted) */
    char dev[64];           /* block device it is mounted from */
    bool mounted;
    uint64_t total, avail;  /* bytes */
} rb_storage;

typedef struct {
    char name[128];
    bool dir;
    uint64_t size;
} rb_entry;

int rb_storage_load(rb_storage *s, int max);                 /* number of storages */
int rb_dir_list(const char *path, rb_entry *e, int max);     /* folders first, then files, by name; -1 if unreadable */
const char *rb_file_kind(const char *name);                   /* "zip", "img" or "file" */

#endif
