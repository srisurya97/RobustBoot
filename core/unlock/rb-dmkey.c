/* rb-dmkey: Android metadata encryption's mapping (dm-default-key), as vold sets it up. The key is read from a file
 * and never printed; the kernel is told to wipe its copy of the request (DM_SECURE_DATA_FLAG).
 *   rb-dmkey map <name> <block device> <64-byte key file> [ro]    prints the new device's node
 *   rb-dmkey unmap <name>                                         (it must not be mounted)
 * Build: aarch64-linux-android30-clang -static -O2 -Wall -o rb-dmkey rb-dmkey.c */
#include <errno.h>
#include <fcntl.h>
#include <linux/dm-ioctl.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

static union { struct dm_ioctl io; char raw[4096]; } u;
static void wipe(void *p, size_t n) { volatile char *c = p; while (n--) *c++ = 0; }
static void init(const char *name, uint32_t flags) {
    wipe(&u, sizeof u);
    u.io.version[0] = 4;
    u.io.data_size = sizeof u;
    u.io.data_start = sizeof u.io;
    u.io.flags = flags;
    snprintf(u.io.name, sizeof u.io.name, "%s", name);
}
static int die(const char *what) { fprintf(stderr, "rb-dmkey: %s: %s\n", what, strerror(errno)); return 1; }

int main(int argc, char **argv) {
    int fd = open("/dev/device-mapper", O_RDWR | O_CLOEXEC);
    if (fd < 0) fd = open("/dev/mapper/control", O_RDWR | O_CLOEXEC);
    if (argc == 3 && !strcmp(argv[1], "unmap")) {
        if (fd < 0) return die("device-mapper");
        init(argv[2], 0);
        return ioctl(fd, DM_DEV_REMOVE, &u) ? die("remove") : 0;
    }
    if (argc < 5 || strcmp(argv[1], "map")) {
        fprintf(stderr, "usage: rb-dmkey map <name> <block device> <key file> [ro] | unmap <name>\n");
        return 2;
    }
    if (fd < 0) return die("device-mapper");
    const char *name = argv[2], *dev = argv[3];
    uint32_t ro = argc > 5 && !strcmp(argv[5], "ro") ? DM_READONLY_FLAG : 0;
    unsigned char key[65];
    int kf = open(argv[4], O_RDONLY | O_CLOEXEC);
    ssize_t n = kf < 0 ? -1 : read(kf, key, sizeof key);
    if (n != 64) { wipe(key, sizeof key); fprintf(stderr, "rb-dmkey: the key file does not hold 64 bytes\n"); return 1; }
    struct stat st;
    uint64_t bytes;
    int bd = open(dev, O_RDONLY | O_CLOEXEC);
    if (bd < 0 || fstat(bd, &st) || !S_ISBLK(st.st_mode) || ioctl(bd, BLKGETSIZE64, &bytes)) { wipe(key, sizeof key); return die(dev); }

    init(name, ro);
    if (ioctl(fd, DM_DEV_CREATE, &u)) { wipe(key, sizeof key); return die("create"); }
    init(name, ro | DM_SECURE_DATA_FLAG);
    u.io.target_count = 1;
    struct dm_target_spec *t = (void *)(u.raw + sizeof u.io);
    t->length = bytes / 4096 * 8;   /* whole 4096-byte crypto sectors */
    strcpy(t->target_type, "default-key");
    char *p = (char *)(t + 1);
    p += sprintf(p, "aes-xts-plain64 ");
    for (int i = 0; i < 64; i++) p += sprintf(p, "%02x", key[i]);
    p += sprintf(p, " 0 %u:%u 0 3 allow_discards sector_size:4096 iv_large_sectors", major(st.st_rdev), minor(st.st_rdev));
    t->next = (uint32_t)(((p + 1 - (char *)t) + 7) & ~7);
    wipe(key, sizeof key);
    int r = ioctl(fd, DM_TABLE_LOAD, &u), e = errno;
    if (!r) { init(name, ro); r = ioctl(fd, DM_DEV_SUSPEND, &u); e = errno; }   /* without DM_SUSPEND_FLAG: resume */
    uint64_t d = u.io.dev;
    if (r) { init(name, 0); ioctl(fd, DM_DEV_REMOVE, &u); wipe(&u, sizeof u); errno = e; return die("table"); }
    wipe(&u, sizeof u);
    printf("/dev/block/dm-%u\n", (unsigned)((d & 0xff) | ((d >> 12) & 0xfff00)));
    return 0;
}
