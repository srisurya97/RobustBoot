/*
 * rb-props: Android system properties for RobustBoot, without Android's init.
 *
 * Zip installers read properties: an updater-script asserts getprop("ro.product.device"), and the updater is a static
 * bionic program that reads the property area itself (it does not run getprop). So RobustBoot writes one in bionic's
 * own format: a single file /dev/__properties__ (bionic's "pre-split" layout, which every bionic since Android 5 still
 * reads), owned by root and not writable by group or others, as bionic requires. Its contents: a prop_area header and
 * a trie of the dotted names, exactly as bionic's prop_area.cpp lays it out (system/core/../bionic/system_properties).
 *
 *   rb-props init <file with key=value lines>...    a new area from these files (later files win)
 *   rb-props set <key> <value>                      add or change one property
 *   rb-props get <key> [default]                    print one value
 *   rb-props list                                   print "[key]: [value]" for every property
 * Called as "getprop" / "setprop" (a link), it behaves like Android's: getprop [key [default]], setprop key value.
 * setprop sys.powerctl <reason> restarts the phone (rb-reboot). ctl.restart / ctl.stop adbd end adbd, which busybox init
 * starts again (core/init/inittab: rb-adbd.sh, which reads service.adb.tcp.port); other services do nothing.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <signal.h>

#define AREA "/dev/__properties__"
#define PA_SIZE (128 * 1024)
#define PROP_AREA_MAGIC 0x504f5250
#define PROP_AREA_VERSION 0xfc6ed0ab
#define PROP_VALUE_MAX 92

/* bionic: struct prop_area { uint32 bytes_used, serial, magic, version, reserved[28]; char data[]; } */
#define HDR 128
/* struct prop_bt { uint32 namelen, prop, left, right, children; char name[]; } */
#define BT 20
/* struct prop_info { uint32 serial; char value[92]; char name[]; } */
#define PI (4 + PROP_VALUE_MAX)

static uint8_t *A;   /* the mapped area */
#define U32(o) (*(volatile uint32_t *)(A + (o)))
#define DATA(o) (HDR + (o))   /* offsets in the trie are relative to data[] */

static uint32_t alloc(uint32_t size) {
    uint32_t a = (size + 3) & ~3u, used = U32(0);
    if (HDR + used + a > PA_SIZE) { fprintf(stderr, "rb-props: area full\n"); exit(1); }
    U32(0) = used + a;
    return used;
}
static uint32_t new_bt(const char *name, uint32_t len) {
    uint32_t o = alloc(BT + len + 1);
    U32(DATA(o)) = len;
    memcpy(A + DATA(o) + BT, name, len);
    A[DATA(o) + BT + len] = 0;
    return o;
}
static int cmp(const char *a, uint32_t al, const char *b, uint32_t bl) {
    if (al < bl) return -1;
    if (al > bl) return 1;
    return strncmp(a, b, al);
}
/* the child named name[0..len) of the node at bt, in its binary search tree of children; made when absent */
static uint32_t find_child(uint32_t bt, const char *name, uint32_t len, int make) {
    uint32_t *slot = (uint32_t *)(A + DATA(bt) + 16);   /* children */
    for (;;) {
        uint32_t c = *slot;
        if (!c) {
            if (!make) return 0;
            uint32_t n = new_bt(name, len);   /* slot stays valid: the mapping is fixed, the area never moves */
            __sync_synchronize();               /* the node is complete before readers can reach it */
            *slot = n;
            return n;
        }
        int r = cmp(name, len, (const char *)A + DATA(c) + BT, U32(DATA(c)));
        if (r == 0) return c;
        slot = (uint32_t *)(A + DATA(c) + (r < 0 ? 8 : 12));   /* left : right */
    }
}
static uint32_t find_node(const char *key, int make) {
    uint32_t bt = 0;   /* the root node, made with the area */
    for (const char *p = key;;) {
        const char *dot = strchr(p, '.');
        uint32_t len = dot ? (uint32_t)(dot - p) : (uint32_t)strlen(p);
        if (!len) return 0;
        bt = find_child(bt, p, len, make);
        if (!bt || !dot) return bt;
        p = dot + 1;
    }
}
static void set(const char *key, const char *val) {
    size_t vl = strlen(val);
    if (vl >= PROP_VALUE_MAX) vl = PROP_VALUE_MAX - 1;   /* bionic's limit for ordinary properties */
    uint32_t bt = find_node(key, 1);
    if (!bt) { fprintf(stderr, "rb-props: bad name %s\n", key); exit(1); }
    uint32_t pi = U32(DATA(bt) + 4);
    if (!pi) {
        size_t kl = strlen(key);
        pi = alloc(PI + kl + 1);
        memcpy(A + DATA(pi) + PI, key, kl + 1);
        memset(A + DATA(pi) + 4, 0, PROP_VALUE_MAX);
        memcpy(A + DATA(pi) + 4, val, vl);
        U32(DATA(pi)) = (uint32_t)vl << 24;
        __sync_synchronize();
        U32(DATA(bt) + 4) = pi;
    } else {   /* as bionic: the serial is odd (dirty) while the value changes */
        uint32_t s = U32(DATA(pi));
        U32(DATA(pi)) = s | 1;
        __sync_synchronize();
        memset(A + DATA(pi) + 4, 0, PROP_VALUE_MAX);
        memcpy(A + DATA(pi) + 4, val, vl);
        __sync_synchronize();
        U32(DATA(pi)) = ((uint32_t)vl << 24) | (((s & 0xffffff) + 2) & 0xfffffe);
    }
    U32(4) = U32(4) + 1;   /* the area serial: waiters see a change */
}
static const char *get(const char *key) {
    uint32_t bt = find_node(key, 0);
    if (!bt || !U32(DATA(bt) + 4)) return NULL;
    return (const char *)A + DATA(U32(DATA(bt) + 4)) + 4;
}
static void list(uint32_t bt) {
    if (!bt && U32(DATA(0) + 16) == 0) return;
    uint32_t pi = U32(DATA(bt) + 4);
    if (pi) printf("[%s]: [%s]\n", (const char *)A + DATA(pi) + PI, (const char *)A + DATA(pi) + 4);
    for (int k = 8; k <= 16; k += 4) {   /* left, right, children */
        uint32_t c = U32(DATA(bt) + k);
        if (c) list(c);
    }
}
static int map(int create) {
    int fd = open(AREA, create ? O_RDWR | O_CREAT | O_TRUNC : O_RDWR, 0644);
    if (fd < 0 && !create) fd = open(AREA, O_RDONLY);
    if (fd < 0) { fprintf(stderr, "rb-props: %s: %s\n", AREA, strerror(errno)); return -1; }
    if (create && ftruncate(fd, PA_SIZE)) return -1;
    int rw = (fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDWR;
    A = mmap(NULL, PA_SIZE, PROT_READ | (rw ? PROT_WRITE : 0), MAP_SHARED, fd, 0);
    close(fd);
    if (A == MAP_FAILED) return -1;
    if (create) {
        memset(A, 0, HDR + BT);
        U32(8) = PROP_AREA_MAGIC;
        U32(12) = PROP_AREA_VERSION;
        U32(0) = BT;   /* the root node */
    }
    return U32(8) == PROP_AREA_MAGIC ? 0 : -1;
}
static void load(const char *file) {
    FILE *f = fopen(file, "r");
    if (!f) { fprintf(stderr, "rb-props: %s: %s\n", file, strerror(errno)); return; }
    char l[512];
    while (fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        char *k = l;
        while (*k == ' ' || *k == '\t') k++;
        char *e = strchr(k, '=');
        if (*k == '#' || !e) continue;
        *e = 0;
        set(k, e + 1);
    }
    fclose(f);
}
static int powerctl(const char *how) {   /* sys.powerctl: "reboot,<reason>", "reboot", "shutdown,..." */
    const char *r = "";
    if (!strncmp(how, "shutdown", 8)) r = "poweroff";
    else if (!strncmp(how, "reboot,", 7)) r = how + 7;
    if (!strcmp(r, "fastboot")) {   /* as Android does it: a word in misc, then recovery (rb-ui-start.sh reads it) */
        static const char w[32] = "boot-fastboot";
        int fd = open("/dev/block/by-name/misc", O_WRONLY | O_CLOEXEC);
        if (fd < 0 || pwrite(fd, w, sizeof w, 0) != sizeof w || fsync(fd)) perror("misc");
        if (fd >= 0) close(fd);
        r = "recovery";
    }
    execl("/rb/bin/rb-reboot", "rb-reboot", *r ? r : "", (char *)NULL);
    perror("rb-reboot");
    return 1;
}

static void stop_named(const char *name) {   /* SIGTERM to every process whose name (comm) is <name> */
    DIR *d = opendir("/proc");
    struct dirent *e;
    if (!d) return;
    while ((e = readdir(d))) {
        char p[64], c[64] = "";
        int pid = atoi(e->d_name);
        if (pid <= 1) continue;
        snprintf(p, sizeof p, "/proc/%d/comm", pid);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        if (fgets(c, sizeof c, f)) c[strcspn(c, "\n")] = 0;
        fclose(f);
        if (!strcmp(c, name)) kill(pid, SIGTERM);
    }
    closedir(d);
}

int main(int argc, char **argv) {
    const char *me = strrchr(argv[0], '/') ? strrchr(argv[0], '/') + 1 : argv[0];
    if (!strcmp(me, "getprop")) {
        if (map(0)) return argc > 2 ? (puts(argv[2]), 0) : 0;
        if (argc == 1) { list(0); return 0; }
        const char *v = get(argv[1]);
        puts(v && *v ? v : argc > 2 ? argv[2] : "");
        return 0;
    }
    if (!strcmp(me, "setprop")) {
        if (argc != 3) { fprintf(stderr, "usage: setprop <key> <value>\n"); return 1; }
        if (!strcmp(argv[1], "sys.powerctl")) return powerctl(argv[2]);
        if (!strcmp(argv[1], "ctl.restart") || !strcmp(argv[1], "ctl.stop")) {
            if (!strcmp(argv[2], "adbd")) stop_named("adbd");   /* respawned by init with the current settings */
            return 0;
        }
        if (!strncmp(argv[1], "ctl.", 4)) return 0;   /* no other services here */
        if (map(0)) return 1;
        set(argv[1], argv[2]);
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "init")) {
        if (map(1)) return 1;
        for (int i = 2; i < argc; i++) load(argv[i]);
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "set")) return map(0) ? 1 : (set(argv[2], argv[3]), 0);
    if ((argc == 3 || argc == 4) && !strcmp(argv[1], "get")) {
        const char *v = map(0) ? NULL : get(argv[2]);
        puts(v && *v ? v : argc == 4 ? argv[3] : "");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "list")) return map(0) ? 1 : (list(0), 0);
    fprintf(stderr, "usage: rb-props init <files>... | set <k> <v> | get <k> [default] | list\n");
    return 2;
}
