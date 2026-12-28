/* disks.c: see disks.h. Nothing here writes; block devices are opened read-only. */
#include "disks.h"
#include "model.h"
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* Filesystem (or content) by its magic numbers. Encrypted partitions read as "unknown". */
const char *rb_fs_probe(const char *blockdev, char *out, int len) {
    unsigned char b[8192];
    int fd = open(blockdev, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? pread(fd, b, sizeof b, 0) : -1;
    if (fd >= 0) close(fd);
    const char *fs = "unknown";
    if (n < (ssize_t)sizeof b) fs = "?";
    else if (!memcmp(b, "ANDROID!", 8)) fs = "boot image";
    else if (b[1080] == 0x53 && b[1081] == 0xEF) fs = "ext4";
    else if (le32(b + 1024) == 0xF2F52010) fs = "f2fs";
    else if (le32(b + 1024) == 0xE0F5E1E2) fs = "erofs";
    else if (le32(b + 4096) == 0x616c4467) fs = "super";
    else if (!memcmp(b + 3, "EXFAT", 5)) fs = "exfat";
    else if (!memcmp(b + 3, "NTFS    ", 8)) fs = "ntfs";
    else if (!memcmp(b + 0x52, "FAT32", 5) || !memcmp(b + 0x36, "FAT", 3)) fs = "vfat";
    else if (!memcmp(b, "hsqs", 4)) fs = "squashfs";
    else {
        int z = 1;
        for (size_t i = 0; i < sizeof b && z; i++) z = !b[i];
        if (z) fs = "empty";
    }
    snprintf(out, len, "%s", fs);
    return out;
}

static int disk_of(rb_disks *d, const char *dev) {
    for (int i = 0; i < d->ndisks; i++) {
        size_t l = strlen(d->disk[i].dev);
        if (!strncmp(dev, d->disk[i].dev, l) && dev[l] && (dev[l] == 'p' || isdigit((unsigned char)dev[l])))
            return i;
    }
    return -1;
}

static void read_line(const char *path, char *out, int len) {
    out[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return;
    if (fgets(out, len, f)) out[strcspn(out, "\n")] = 0;
    fclose(f);
}

static int table_entries(const char *dev) {   /* a GPT's header (sector 1) says how many entries it holds */
    char path[64];
    unsigned char h[512];
    snprintf(path, sizeof path, "/dev/block/%s", dev);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? pread(fd, h, sizeof h, 512) : -1;
    if (fd >= 0) close(fd);
    return n == sizeof h && !memcmp(h, "EFI PART", 8) ? (int)le32(h + 80) : 0;
}
static int by_kind(const void *a, const void *b) {   /* internal, SD card, USB */
    const char *x = ((const rb_disk *)a)->label, *y = ((const rb_disk *)b)->label;
    int i = *x == 'I' ? 0 : *x == 'S' ? 1 : 2, j = *y == 'I' ? 0 : *y == 'S' ? 1 : 2;
    return i != j ? i - j : strcmp(((const rb_disk *)a)->dev, ((const rb_disk *)b)->dev);
}
static void load_live(rb_disks *d) {
    FILE *f = fopen("/proc/partitions", "r");
    if (!f) return;
    char line[160], name[32];
    unsigned long long kib;
    int maj, min;
    /* disks first: mmcblkN (eMMC or SD, by the card type), sdX (USB) */
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "%d %d %llu %31s", &maj, &min, &kib, name) == 4 && d->ndisks < RB_MAX_DISKS) {
            bool mmc = !strncmp(name, "mmcblk", 6) && !strchr(name + 6, 'p') && isdigit((unsigned char)name[6]) &&
                       !strstr(name, "rpmb") && !strstr(name, "boot");
            bool usb = !strncmp(name, "sd", 2) && strlen(name) == 3;
            if (!mmc && !usb) continue;
            rb_disk *k = &d->disk[d->ndisks++];
            snprintf(k->dev, sizeof k->dev, "%s", name);
            k->bytes = kib * 1024;
            char p[96], t[16];
            snprintf(p, sizeof p, "/sys/block/%s/device/type", name);
            read_line(p, t, sizeof t);
            k->entries = table_entries(name);
            snprintf(k->label, sizeof k->label, "%s", usb ? "USB drive" : !strcmp(t, "SD") ? "SD card" : "Internal eMMC");
        }
    qsort(d->disk, d->ndisks, sizeof d->disk[0], by_kind);   /* the kernel lists them as they answered: the SD card may be first */
    rewind(f);
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "%d %d %llu %31s", &maj, &min, &kib, name) == 4 && d->nparts < RB_MAX_DPARTS) {
            int k = disk_of(d, name);
            if (k < 0 || !strcmp(name, d->disk[k].dev)) continue;
            rb_dpart *p = &d->part[d->nparts++];
            memset(p, 0, sizeof *p);
            p->disk = k;
            snprintf(p->dev, sizeof p->dev, "%s", name);
            p->bytes = kib * 1024;
            char path[96], v[128];
            snprintf(path, sizeof path, "/sys/class/block/%s/start", name);
            read_line(path, v, sizeof v);
            p->start = strtoull(v, NULL, 10) * 512;
            snprintf(path, sizeof path, "/sys/class/block/%s/uevent", name);
            FILE *u = fopen(path, "r");
            while (u && fgets(v, sizeof v, u))
                if (!strncmp(v, "PARTNAME=", 9)) { v[strcspn(v, "\n")] = 0; snprintf(p->name, sizeof p->name, "%s", v + 9); }
            if (u) fclose(u);
            if (!p->name[0]) {   /* added without a restart (partx): the kernel has no name yet; its by-name link has */
                DIR *bd = opendir("/dev/block/by-name");
                struct dirent *de;
                while (bd && (de = readdir(bd))) {
                    char lp[300], tg[128];
                    if (de->d_name[0] == '.') continue;
                    snprintf(lp, sizeof lp, "/dev/block/by-name/%s", de->d_name);
                    ssize_t n = readlink(lp, tg, sizeof tg - 1);
                    if (n <= 0) continue;
                    tg[n] = 0;
                    const char *b = strrchr(tg, '/');
                    if (!strcmp(b ? b + 1 : tg, name)) { snprintf(p->name, sizeof p->name, "%s", de->d_name); break; }
                }
                if (bd) closedir(bd);
            }
            snprintf(path, sizeof path, "/dev/block/%s", name);
            rb_fs_probe(path, p->fs, sizeof p->fs);
        }
    fclose(f);
}

static void load_model(rb_disks *d) {
    const char *v;
    for (int i = 0; (v = rb_get_n("disk", i)) && d->ndisks < RB_MAX_DISKS; i++) {
        rb_disk *k = &d->disk[d->ndisks];
        unsigned long long b = 0;
        if (sscanf(v, "%15[^|]|%23[^|]|%llu", k->dev, k->label, &b) == 3) { k->bytes = b; d->ndisks++; }
    }
    for (int i = 0; (v = rb_get_n("dpart", i)) && d->nparts < RB_MAX_DPARTS; i++) {
        rb_dpart *p = &d->part[d->nparts];
        memset(p, 0, sizeof *p);
        unsigned long long s = 0, b = 0;
        if (sscanf(v, "%19[^|]|%39[^|]|%llu|%llu|%15[^|]", p->dev, p->name, &s, &b, p->fs) == 5 &&
            (p->disk = disk_of(d, p->dev)) >= 0) {
            p->start = s;
            p->bytes = b;
            d->nparts++;
        }
    }
}

static int by_start(const void *a, const void *b) {
    const rb_dpart *x = a, *y = b;
    if (x->disk != y->disk) return x->disk - y->disk;
    return x->start < y->start ? -1 : x->start > y->start;
}

int rb_disks_load(rb_disks *d, bool live) {
    memset(d, 0, sizeof *d);
    if (live) load_live(d);
    if (!d->ndisks) load_model(d);
    qsort(d->part, d->nparts, sizeof d->part[0], by_start);
    /* free space of 1 GiB or more: between partitions, and after the last one (the GPT's backup copy needs
     * the last 33 sectors) */
    const uint64_t big = 1ull << 30;
    int n = d->nparts;
    for (int k = 0; k < d->ndisks; k++) {
        uint64_t at = 1ull << 20;
        for (int i = 0; i <= n; i++) {
            bool last = i == n || d->part[i].disk != k;
            if (i < n && d->part[i].disk != k) continue;
            uint64_t next = last ? d->disk[k].bytes - 33 * 512 : d->part[i].start;
            if (next > at && next - at >= big && d->nparts < RB_MAX_DPARTS) {
                rb_dpart *g = &d->part[d->nparts++];
                memset(g, 0, sizeof *g);
                g->disk = k;
                g->gap = true;
                g->start = at;
                g->bytes = next - at;
                snprintf(g->fs, sizeof g->fs, "free");
            }
            if (last) break;
            if (d->part[i].start + d->part[i].bytes > at) at = d->part[i].start + d->part[i].bytes;
        }
    }
    qsort(d->part, d->nparts, sizeof d->part[0], by_start);
    return d->ndisks;
}
