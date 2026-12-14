/* storage.c: see storage.h */
#include "storage.h"
#include "model.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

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
        if (sscanf(v, "%31[^|]|%255[^|]|%11[^|]|%15[^|]", s->name, s->path, s->kind, fs_shown) < 3) continue;
        struct stat st;
        if (stat(s->path, &st) == 0 && S_ISDIR(st.st_mode)) find_mount(s);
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
    if (dot && !strcasecmp(dot, ".img")) return "img";
    return "file";
}
