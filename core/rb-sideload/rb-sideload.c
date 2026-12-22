/* rb-sideload: `adb sideload file.zip`, as TWRP does it. The zip stays on the computer: it appears here as a file (FUSE)
 * whose blocks are asked for over adb when the installer reads them, so its size does not matter.
 *   rb-sideload <socket fd> <size> <block size>      started by adbd (patch 0101) for the service "sideload-host:<size>:<block>"
 * It runs only while the Sideload screen waits for it (/tmp/rb-sideload.on): adb has no key check here, and a computer
 * must not be able to install by itself. Then: `rb-do.sh sideload <file>`, its exit code in /tmp/rb-op.exit.
 * Host protocol (adb, sideload_host): we send an 8-digit block number, it sends that block; DONEDONE or FAILFAIL ends it.
 * FUSE is spoken directly: one folder with one read-only file. */
#include <errno.h>
#include <fcntl.h>
#include <linux/fuse.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef DIR_
#define DIR_ "/tmp/rb-side"
#endif
#define NAME "package.zip"
#define SLOTS 256                 /* blocks kept: 16 MiB with adb's 64 KiB */
#define MAXREAD (128 * 1024)

static int host, dev;
static uint64_t size; static uint32_t block;
static struct { int64_t no; uint64_t used; uint8_t *data; } slot[SLOTS];
static uint64_t tick; static int lost, stop;   /* the computer is gone; cancelled on the phone */

static int all(int fd, void *p, size_t n, int out) {
    uint8_t *b = p;
    while (n) {
        ssize_t r = out ? write(fd, b, n) : read(fd, b, n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        b += r; n -= (size_t)r;
    }
    return 0;
}
static uint8_t *get(uint64_t no) {
    int old = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (slot[i].data && slot[i].no == (int64_t)no) { slot[i].used = ++tick; return slot[i].data; }
        if (slot[i].used < slot[old].used) old = i;
    }
    if (lost || stop) return NULL;
    if (!slot[old].data && !(slot[old].data = malloc(block))) return NULL;
    slot[old].no = -1;
    char q[16];
    snprintf(q, sizeof q, "%08llu", (unsigned long long)no);
    uint64_t at = no * block, n = size - at < block ? size - at : block;
    if (all(host, q, 8, 1)) { lost = 1; return NULL; }
    for (struct pollfd p = {.fd = host, .events = POLLIN}; poll(&p, 1, 300) == 0;)   /* a slow or stuck computer: still stoppable */
        if (!access("/tmp/rb-op.cancel", F_OK)) { stop = lost = 1; return NULL; }
    if (all(host, slot[old].data, n, 0)) { lost = 1; return NULL; }
    slot[old].no = (int64_t)no;
    slot[old].used = ++tick;
    return slot[old].data;
}
static void answer(uint64_t id, int err, const void *d, size_t n) {
    struct fuse_out_header h = {.len = (uint32_t)(sizeof h + n), .error = err, .unique = id};
    struct iovec v[2] = {{&h, sizeof h}, {(void *)d, n}};
    if (writev(dev, v, n ? 2 : 1) < 0 && errno != ENOENT) perror("rb-sideload: fuse");
}
static void attr(struct fuse_attr *a, uint64_t ino) {
    memset(a, 0, sizeof *a);
    a->ino = ino; a->nlink = 1; a->blksize = 4096;
    if (ino == 1) a->mode = S_IFDIR | 0555;
    else { a->mode = S_IFREG | 0444; a->size = size; a->blocks = (size + 511) / 512; }
}
static void serve(void) {
    static uint8_t in[MAXREAD + 8192], out[MAXREAD];
    ssize_t n = read(dev, in, sizeof in);
    if (n < (ssize_t)sizeof(struct fuse_in_header)) return;
    struct fuse_in_header *h = (void *)in;
    void *arg = in + sizeof *h;
    switch (h->opcode) {
    case FUSE_INIT: {
        struct fuse_init_in *i = arg;
        struct fuse_init_out o = {.major = FUSE_KERNEL_VERSION, .minor = i->minor < FUSE_KERNEL_MINOR_VERSION ? i->minor : FUSE_KERNEL_MINOR_VERSION,
                                  .max_readahead = MAXREAD, .max_write = 4096, .max_background = 2, .congestion_threshold = 1};
        answer(h->unique, 0, &o, o.minor < 23 ? FUSE_COMPAT_22_INIT_OUT_SIZE : sizeof o);
        return; }
    case FUSE_LOOKUP: {
        if (h->nodeid != 1 || strcmp(arg, NAME)) { answer(h->unique, -ENOENT, NULL, 0); return; }
        struct fuse_entry_out o = {.nodeid = 2, .generation = 1, .entry_valid = 60, .attr_valid = 60};
        attr(&o.attr, 2);
        answer(h->unique, 0, &o, sizeof o);
        return; }
    case FUSE_GETATTR: {
        struct fuse_attr_out o = {.attr_valid = 60};
        attr(&o.attr, h->nodeid);
        answer(h->unique, 0, &o, sizeof o);
        return; }
    case FUSE_OPEN: case FUSE_OPENDIR: {
        struct fuse_open_out o = {.open_flags = 0};
        if (h->opcode == FUSE_OPEN && (((struct fuse_open_in *)arg)->flags & O_ACCMODE) != O_RDONLY) { answer(h->unique, -EROFS, NULL, 0); return; }
        answer(h->unique, 0, &o, sizeof o);
        return; }
    case FUSE_READ: {
        struct fuse_read_in *r = arg;
        uint64_t at = r->offset, len = at >= size ? 0 : size - at < r->size ? size - at : r->size, d = 0;
        if (h->nodeid != 2) { answer(h->unique, -EISDIR, NULL, 0); return; }
        if (len > sizeof out) len = sizeof out;
        while (d < len) {
            uint64_t no = (at + d) / block, off = (at + d) % block, k = block - off < len - d ? block - off : len - d;
            uint8_t *b = get(no);
            if (!b) { answer(h->unique, -EIO, NULL, 0); return; }
            memcpy(out + d, b + off, k);
            d += k;
        }
        answer(h->unique, 0, out, len);
        return; }
    case FUSE_READDIR: {
        struct fuse_read_in *r = arg;
        union { struct fuse_dirent e; uint8_t raw[FUSE_DIRENT_ALIGN(FUSE_NAME_OFFSET + sizeof NAME)]; } u;
        memset(&u, 0, sizeof u);
        u.e.ino = 2; u.e.off = 1; u.e.namelen = sizeof NAME - 1; u.e.type = 8;
        memcpy(u.raw + FUSE_NAME_OFFSET, NAME, sizeof NAME - 1);
        answer(h->unique, 0, &u, r->offset ? 0 : FUSE_DIRENT_SIZE(&u.e));
        return; }
    case FUSE_STATFS: { struct fuse_statfs_out o = {.st = {.bsize = 4096, .namelen = 255, .frsize = 4096}}; answer(h->unique, 0, &o, sizeof o); return; }
    case FUSE_FORGET: case FUSE_BATCH_FORGET: case FUSE_INTERRUPT: return;   /* no answer wanted */
    case FUSE_RELEASE: case FUSE_RELEASEDIR: case FUSE_FLUSH: case FUSE_ACCESS: answer(h->unique, 0, NULL, 0); return;
    default: answer(h->unique, -ENOSYS, NULL, 0);
    }
}

int main(int argc, char **argv) {
    if (argc != 4) { fprintf(stderr, "usage: rb-sideload <fd> <size> <block>   (started by adbd)\n"); return 2; }
    host = atoi(argv[1]); size = strtoull(argv[2], NULL, 10); block = (uint32_t)strtoul(argv[3], NULL, 10);
    signal(SIGPIPE, SIG_IGN);
    if (!size || !block || block > 1 << 20) return 2;
    if (access("/tmp/rb-sideload.on", F_OK)) { fprintf(stderr, "rb-sideload: refused: the Sideload screen is not waiting\n"); all(host, "FAILFAIL", 8, 1); return 1; }
    char opt[96];
    dev = open("/dev/fuse", O_RDWR | O_CLOEXEC);
    umount2(DIR_, MNT_DETACH);
    mkdir(DIR_, 0755);
    snprintf(opt, sizeof opt, "fd=%d,rootmode=40000,user_id=0,group_id=0,allow_other,max_read=%d", dev, MAXREAD);
    if (dev < 0 || mount("rb-sideload", DIR_, "fuse", MS_NOSUID | MS_NODEV | MS_RDONLY | MS_NOEXEC, opt)) { perror("rb-sideload: fuse mount"); all(host, "FAILFAIL", 8, 1); return 1; }
    unlink("/tmp/rb-op.exit");
    pid_t pid = fork();
    if (!pid) {
        setsid();
        int z = open("/dev/null", O_RDWR);
        dup2(z, 0); dup2(z, 1); dup2(z, 2); close(host);
        signal(SIGPIPE, SIG_DFL);
        execl("/system/bin/sh", "sh", "/system/bin/rb-do.sh", "sideload", DIR_ "/" NAME, (char *)NULL);
        _exit(127);
    }
    int st = -1;
    for (struct pollfd p = {.fd = dev, .events = POLLIN};;) {
        int r = poll(&p, 1, 200);
        if (r > 0 && p.revents & POLLIN) serve();
        else if (r > 0) break;                 /* unmounted by somebody */
        if (!stop && !access("/tmp/rb-op.cancel", F_OK)) stop = 1;   /* Cancel: the installer reads errors from here on */
        if (waitpid(pid, &st, WNOHANG) == pid) { pid = 0; break; }
    }
    if (pid > 0) waitpid(pid, &st, 0);
    umount2(DIR_, MNT_DETACH);
    int rc = lost || stop ? 1 : WIFEXITED(st) ? WEXITSTATUS(st) : 1;   /* a cut cable is a failed install */
    FILE *f = fopen("/tmp/rb-op.exit", "w");
    if (f) { fprintf(f, "%d\n", rc); fclose(f); }
    if (!lost) all(host, rc ? "FAILFAIL" : "DONEDONE", 8, 1);
    return rc;
}
