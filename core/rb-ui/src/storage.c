/* storage.c: see storage.h */
#include "storage.h"
#include "ostypes.h"
#include "model.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/statvfs.h>
#include <sys/klog.h>
#include <fcntl.h>
#include <unistd.h>
#include <limits.h>

/* The mount that holds a path: the longest mount point that is the path or a parent of it */
static void find_mount(rb_storage *s) {
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return;
    char dev[128], mnt[256], fs[32], line[512];
    size_t best = 0;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%127s %255s %31s", dev, mnt, fs) != 3) continue;
        size_t n = strlen(mnt);
        bool parent = !strcmp(mnt, "/") || (!strncmp(s->path, mnt, n) && (s->path[n] == 0 || s->path[n] == '/'));
        if (!parent || n < best) continue;
        best = n;
        /* A folder that only exists on the root filesystem (an empty /usb_otg) is not a mounted storage */
        s->mounted = strcmp(mnt, "/") && strcmp(fs, "rootfs") && strcmp(fs, "tmpfs");
        snprintf(s->fs, sizeof s->fs, "%s", fs);
        snprintf(s->dev, sizeof s->dev, "%s", dev);
    }
    fclose(f);
}

int rb_storage_load(rb_storage *out, int max) {
    int n = 0;
    const char *v;
    for (int k = 0; (v = rb_get_n("storage", k)) && n < max; k++) {
        rb_storage *s = &out[n];
        char fs_shown[16] = "";
        memset(s, 0, sizeof *s);
        if (sscanf(v, "%95[^|]|%255[^|]|%11[^|]|%15[^|]", s->name, s->path, s->kind, fs_shown) < 3) continue;
        struct stat st;
        /* "data": all of userdata. Before a system has made its folder there, internal storage is just that */
        if (!strcmp(s->kind, "data") && (stat("/data/media/0", &st) || (find_mount(s), !s->mounted))) continue;
        /* internal: /data/media/0 is made by a system at its first start; before that, /data itself (its top
         * folder is safe to use: only the folders that system makes are encrypted) */
        if (!strcmp(s->kind, "internal") && stat(s->path, &st) != 0 && !strncmp(s->path, "/data/", 6)) {
            snprintf(s->path, sizeof s->path, "/data");
            find_mount(s);   /* a /data that is only a folder of the root filesystem does not count */
        } else if (stat(s->path, &st) == 0 && S_ISDIR(st.st_mode)) find_mount(s);
        /* "pc": the folder in RAM a computer pushes zips to; there whenever it exists */
        if (!strcmp(s->kind, "pc") && stat(s->path, &st) == 0 && S_ISDIR(st.st_mode)) {
            s->mounted = true;
            snprintf(s->fs, sizeof s->fs, "RAM");
        }
        if (!s->mounted) s->fs[0] = 0;
        if (s->mounted && fs_shown[0]) snprintf(s->fs, sizeof s->fs, "%s", fs_shown);   /* previews */
        struct statvfs vf;
        if (s->mounted && statvfs(s->path, &vf) == 0) {
            s->total = (uint64_t)vf.f_blocks * vf.f_frsize;
            s->avail = (uint64_t)vf.f_bavail * vf.f_frsize;
        }
        n++;
    }
    return n;
}

static int cmp(const void *a, const void *b) {
    const rb_entry *x = a, *y = b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

int rb_dir_list(const char *path, rb_entry *e, int max) {
    DIR *d = opendir(path);
    if (!d) return -1;
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) && n < max) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        char full[512];
        struct stat st;
        snprintf(full, sizeof full, "%s/%s", path, de->d_name);
        if (stat(full, &st)) continue;
        snprintf(e[n].name, sizeof e[n].name, "%s", de->d_name);
        e[n].dir = S_ISDIR(st.st_mode);
        e[n].size = (uint64_t)st.st_size;
        n++;
    }
    closedir(d);
    qsort(e, (size_t)n, sizeof *e, cmp);
    return n;
}

const char *rb_file_kind(const char *name) {
    const char *dot = strrchr(name, '.');
    if (dot && !strcasecmp(dot, ".zip")) return "zip";
    if (rb_ostype_of_name(name) >= 0) return "zip";   /* a system package recognised by its name (os-types.conf) */
    if (dot && !strcasecmp(dot, ".img")) return "img";
    return "file";
}

/* Filesystem magic numbers, as blkid finds them */
static void probe_fs(const char *dev, char *fs, size_t len) {
    unsigned char b[2048];
    fs[0] = 0;
    int fd = open(dev, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    ssize_t n = pread(fd, b, sizeof b, 0);
    close(fd);
    if (n < (ssize_t)sizeof b) return;
    if (b[1080] == 0x53 && b[1081] == 0xEF) snprintf(fs, len, "ext4");
    else if (b[1024] == 0x10 && b[1025] == 0x20 && b[1026] == 0xF5 && b[1027] == 0xF2) snprintf(fs, len, "f2fs");
    else if (b[1024] == 0xE2 && b[1025] == 0xE1 && b[1026] == 0xF5 && b[1027] == 0xE0) snprintf(fs, len, "erofs");
    else if (b[510] == 0x55 && b[511] == 0xAA && (!memcmp(b + 54, "FAT", 3) || !memcmp(b + 82, "FAT32", 5)))
        snprintf(fs, len, "vfat");
}

bool rb_dev_mount(const char *dev, char *mnt, size_t len) {
    char p[300], l[640], m[256];
    struct stat st;
    snprintf(p, sizeof p, "%s%s", dev[0] == '/' ? "" : "/dev/block/", dev);
    if (stat(p, &st) || !S_ISBLK(st.st_mode)) return false;
    FILE *f = fopen("/proc/self/mountinfo", "r");
    bool on = false;
    unsigned a, b;
    while (f && !on && fgets(l, sizeof l, f))   /* 36 35 179:97 / /sdcard1 rw,... */
        if (sscanf(l, "%*d %*d %u:%u %*s %255s", &a, &b, m) == 3 && a == major(st.st_rdev) && b == minor(st.st_rdev)) {
            snprintf(mnt, len, "%s", m);
            on = true;
        }
    if (f) fclose(f);
    return on;
}

/* upper lies directly on lower: an encrypted partition is mounted through a mapping (dm-N) of it */
static bool lies_on(const char *upper, const char *lower) {
    const char *u = strrchr(upper, '/'), *l = strrchr(lower, '/');
    char p[300];
    snprintf(p, sizeof p, "/sys/class/block/%.100s/holders/%.100s", l ? l + 1 : lower, u ? u + 1 : upper);
    return !access(p, F_OK);
}
int rb_part_probe(const char *byname, const char *part, rb_part_info *o) {
    memset(o, 0, sizeof *o);
    char link[256], real[PATH_MAX];
    snprintf(link, sizeof link, "%s/%s", byname, part);
    if (!realpath(link, real)) return -1;
    snprintf(o->dev, sizeof o->dev, "%s", real);
    probe_fs(real, o->fs, sizeof o->fs);
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return 0;
    char dev[256], mnt[256], fs[32], line[640], rd[PATH_MAX];
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "%255s %255s %31s", dev, mnt, fs) == 3 && realpath(dev, rd) && (!strcmp(rd, real) || lies_on(rd, real))) {
            snprintf(o->mnt, sizeof o->mnt, "%s", mnt);
            if (!o->fs[0]) snprintf(o->fs, sizeof o->fs, "%s", strcmp(rd, real) ? "encrypted" : fs);   /* its own blocks are no file system */
            break;
        }
    fclose(f);
    return 0;
}

int rb_kernel_log_tail(char *out, int len, int lines) {
    int size = klogctl(10 /* SYSLOG_ACTION_SIZE_BUFFER */, NULL, 0);
    if (size <= 0 || len <= 0) return 0;
    char *buf = malloc((size_t)size + 1);
    if (!buf) return 0;
    int n = klogctl(3 /* SYSLOG_ACTION_READ_ALL */, buf, size);
    if (n <= 0) { free(buf); return 0; }
    buf[n] = 0;
    int start = n, seen = 0;
    while (start > 0 && seen <= lines) if (buf[--start] == '\n') seen++;
    if (buf[start] == '\n') start++;
    int w = 0;
    for (char *p = buf + start; *p && w < len - 1;) {       /* drop the "<6>" priority prefixes */
        if (*p == '<' && p[1] >= '0' && p[1] <= '9' && p[2] == '>') { p += 3; continue; }
        char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p + 1) : strlen(p);
        /* A message that ends in its own newline leaves an empty "[  123.456789]" line behind: skip it */
        size_t q = 0;
        if (p[0] == '[') { while (q < l && p[q] != ']') q++; q++; while (q < l && (p[q] == ' ' || p[q] == '\n')) q++; }
        if (p[0] == '[' && q >= l) { p += l; continue; }
        if (l > 90) {                                        /* keep lines short enough for the screen */
            size_t k = (size_t)(len - 1 - w) < 87 ? (size_t)(len - 1 - w) : 87;
            memcpy(out + w, p, k); w += (int)k;
            if (w < len - 4) { memcpy(out + w, "...\n", 4); w += 4; }
        } else {
            size_t k = (size_t)(len - 1 - w) < l ? (size_t)(len - 1 - w) : l;
            memcpy(out + w, p, k); w += (int)k;
        }
        p += l;
    }
    out[w] = 0;
    free(buf);
    return w;
}
