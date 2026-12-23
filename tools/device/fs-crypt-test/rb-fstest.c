/* rb-fstest: random writes to a folder against a model in memory, and a check of the result by another kernel.
 *   rb-fstest policy <empty folder> <key identifier>       encrypt it as Android does (AES-256-XTS/CTS, IV_INO_LBLK_64)
 *   rb-fstest work <folder> <list> <seed> <ops> <files> <max KB> [fsync]   change files, check them, write the list
 *                                                          fsync: only overwrite and append, an fsync after each
 *   rb-fstest check <folder> <list>                        every file, name, size, content and link as in the list
 *   rb-fstest gc <mount point> <rounds>                    f2fs moves its blocks
 *   rb-fstest cut <mount point>                            as if the power went: nothing more is written
 * The model holds files*max KB of memory. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fscrypt.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define ATOMIC_START  _IO(0xf5, 1)
#define ATOMIC_COMMIT _IO(0xf5, 2)
#define GC            _IOW(0xf5, 6, uint32_t)
#define SHUTDOWN      _IOR('X', 125, uint32_t)

static uint64_t s;
static uint64_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s * 0x2545F4914F6CDD1DULL; }
static size_t below(size_t n) { return n ? (rnd() >> 11) % n : 0; }
static void fill(unsigned char *p, size_t n) { while (n >= 8) { uint64_t v = rnd(); memcpy(p, &v, 8); p += 8; n -= 8; } while (n--) *p++ = rnd() >> 30; }
static uint64_t hash(const unsigned char *p, size_t n) {
    uint64_t h = 14695981039346656037ULL;
    while (n--) h = (h ^ *p++) * 1099511628211ULL;
    return h;
}
#define DIE(...) do { int e = errno; fprintf(stderr, "FAILED: " __VA_ARGS__); fprintf(stderr, " (%s)\n", strerror(e)); exit(1); } while (0)

/* names and link targets of many lengths, as their encryption depends on it */
static void name(char *o, int i) { int n = sprintf(o, "f%04d", i), l = (i * 37) % 200; memset(o + n, 'a' + i % 26, l); o[n + l] = 0; }
static void target(char *o, int i) { int n = sprintf(o, "/t%04d/", i), l = (i * 53) % 900; memset(o + n, 'A' + i % 26, l); o[n + l] = 0; }

static unsigned char *slurp(const char *f, size_t *n, size_t max) {
    int fd = open(f, O_RDONLY); struct stat st;
    if (fd < 0 || fstat(fd, &st)) DIE("open %s", f);
    if ((size_t)st.st_size > max) DIE("%s: larger than expected", f);
    posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
    unsigned char *b = malloc(st.st_size + 1); size_t got = 0; ssize_t r;
    while ((r = read(fd, b + got, st.st_size + 1 - got)) > 0) got += r;
    if (r < 0 || got != (size_t)st.st_size) DIE("read %s", f);
    close(fd); *n = got; return b;
}

static int check(const char *list) {
    FILE *l = fopen(list, "r"); if (!l) DIE("%s", list);
    char n[256], t[1024], g[1024], ln[16]; int i, files = 0, bad = 0, seen = 0, max = 0; size_t size, got; unsigned long long h;
    static char known[100000];
    while (fscanf(l, "%d %zu %llx", &i, &size, &h) == 3) {
        files++; known[i] = 1; if (i > max) max = i;
        name(n, i); struct stat st;
        if (stat(n, &st)) { printf("BAD: file %d is missing (%s)\n", i, strerror(errno)); bad++; continue; }
        unsigned char *b = slurp(n, &got, 1 << 30);
        if (got != size || hash(b, got) != h) { printf("BAD: file %d: %zu bytes, expected %zu, or other content\n", i, got, size); bad++; }
        free(b);
        sprintf(ln, "l%04d", i); target(t, i); ssize_t r = readlink(ln, g, sizeof g - 1);
        if (r < 0 || (g[r] = 0, strcmp(g, t))) { printf("BAD: link %d\n", i); bad++; }
    }
    fclose(l);
    DIR *d = opendir("."); struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] != 'f') continue;
        i = atoi(e->d_name + 1); name(n, i); seen++;
        if (strcmp(n, e->d_name) || !known[i]) { printf("BAD: a file that should not be there: %.12s\n", e->d_name); bad++; }
    }
    closedir(d);
    if (!files || seen != files) { printf("BAD: %d files in the folder, %d in the list\n", seen, files); bad++; }
    printf("%d of %d files right\n", files - bad, files);
    return bad ? 1 : 0;
}

int main(int c, char **v) {
    setvbuf(stdout, 0, _IOLBF, 0);
    if (c == 4 && !strcmp(v[1], "policy")) {
        struct fscrypt_policy_v2 p = {.version = FSCRYPT_POLICY_V2, .contents_encryption_mode = FSCRYPT_MODE_AES_256_XTS,
            .filenames_encryption_mode = FSCRYPT_MODE_AES_256_CTS, .flags = FSCRYPT_POLICY_FLAGS_PAD_16 | FSCRYPT_POLICY_FLAG_IV_INO_LBLK_64};
        for (int i = 0; i < 16; i++) { unsigned x; if (sscanf(v[3] + 2 * i, "%2x", &x) != 1) return 2; p.master_key_identifier[i] = x; }
        int d = open(v[2], O_RDONLY | O_DIRECTORY);
        if (d < 0 || ioctl(d, FS_IOC_SET_ENCRYPTION_POLICY, &p)) DIE("policy");
        return 0;
    }
    if (c == 4 && !strcmp(v[1], "gc")) {
        int d = open(v[2], O_RDONLY), ok = 0, last = 0;
        for (int i = atoi(v[3]); i--;) { uint32_t sync = 1; if (ioctl(d, GC, &sync)) last = errno; else ok++; }
        printf("gc: %d of %s rounds moved blocks%s%s\n", ok, v[3], last ? ", else: " : "", last ? strerror(last) : "");
        return ok ? 0 : 1;
    }
    if (c == 3 && !strcmp(v[1], "cut")) {
        int d = open(v[2], O_RDONLY); uint32_t how = 2;   /* F2FS_GOING_DOWN_NOSYNC */
        if (ioctl(d, SHUTDOWN, &how)) DIE("shutdown");
        return 0;
    }
    if (c == 4 && !strcmp(v[1], "check")) { if (chdir(v[2])) DIE("%s", v[2]); return check(v[3]); }
    if (c < 8 || strcmp(v[1], "work")) return 2;

    if (chdir(v[2])) DIE("%s", v[2]);
    s = strtoull(v[4], 0, 10) * 0x9E3779B97F4A7C15ULL + 1;
    int ops = atoi(v[5]), files = atoi(v[6]), only = c > 8; size_t max = strtoul(v[7], 0, 10) * 1024;
    unsigned char **m = calloc(files, sizeof *m); size_t *len = calloc(files, sizeof *len); char *there = calloc(files, 1);
    unsigned count[10] = {0}, atomic_no = 0, direct_no = 0; char n[256], t[1024], ln[16];
    void *dio; if (posix_memalign(&dio, 4096, 256 * 1024)) return 1;
    for (int i = 0; i < files; i++) {
        if (!(m[i] = calloc(1, max))) DIE("memory");
        name(n, i); struct stat st;
        if (!stat(n, &st)) { size_t g; unsigned char *b = slurp(n, &g, max); memcpy(m[i], b, g); free(b); len[i] = g; there[i] = 1; }
    }
    for (int k = 0; k < ops; k++) {
        int i = below(files), op = only ? below(2) : (int)below(10); name(n, i);
        if (!there[i]) {   /* create, with its link */
            if (only) continue;
            int fd = open(n, O_CREAT | O_EXCL | O_RDWR, 0600); if (fd < 0) DIE("create");
            size_t z = below(3) ? below(max / 2) : below(3000);   /* a third small: inside the inode */
            fill(m[i], z); if (pwrite(fd, m[i], z, 0) != (ssize_t)z) DIE("write");
            close(fd); len[i] = z; there[i] = 1;
            sprintf(ln, "l%04d", i); target(t, i); if (symlink(t, ln)) DIE("symlink"); continue;
        }
        int fd = open(n, O_RDWR); if (fd < 0) DIE("open %d", i);
        size_t z = 1 + (below(2) ? below(200 * 1024) : below(6000)), at = below(len[i] + 1);
        count[op]++;
        switch (op) {
        case 0: overwrite:                                                    /* anywhere, up to the end or past it */
            if (at + z > max) z = max - at;
            fill(m[i] + at, z); if (pwrite(fd, m[i] + at, z, at) != (ssize_t)z) DIE("write");
            if (at + z > len[i]) len[i] = at + z; break;
        case 1: at = len[i]; goto overwrite;                                  /* append */
        case 2: {                                                             /* direct */
            at &= ~4095UL; z = (z + 4095) & ~4095UL; if (at + z > max) break;
            int f = open(n, O_RDWR | O_DIRECT); if (f < 0) { direct_no++; break; }
            fill(m[i] + at, z); memcpy(dio, m[i] + at, z);
            if (pwrite(f, dio, z, at) != (ssize_t)z) DIE("direct write");
            close(f); if (at + z > len[i]) len[i] = at + z; break; }
        case 3: {                                                             /* through a mapping */
            if (at + z > len[i]) z = len[i] - at;
            if (!z) break;
            unsigned char *p = mmap(0, len[i], PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); if (p == MAP_FAILED) DIE("mmap");
            fill(m[i] + at, z); memcpy(p + at, m[i] + at, z); munmap(p, len[i]); break; }
        case 4: if (ftruncate(fd, at)) DIE("truncate");                       /* shorter, then longer with zeros */
            memset(m[i] + at, 0, max - at); len[i] = at;
            if (below(2)) { size_t e = at + below(max - at); if (ftruncate(fd, e)) DIE("extend"); len[i] = e; } break;
        case 5: if (at + z > len[i]) z = len[i] - at;                         /* a hole */
            if (z && fallocate(fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, at, z)) DIE("hole");
            memset(m[i] + at, 0, z); break;
        case 6: if (unlink(n)) DIE("unlink");                                 /* delete */
            sprintf(ln, "l%04d", i); if (unlink(ln)) DIE("unlink link");
            memset(m[i], 0, max); len[i] = 0; there[i] = 0; break;
        case 7: {                                                             /* rename over another file */
            int j = below(files); char o[256]; if (j == i || !there[j]) break;
            name(o, j); if (rename(n, o)) DIE("rename");
            unsigned char *x = m[j]; m[j] = m[i]; len[j] = len[i]; m[i] = x; memset(x, 0, max); len[i] = 0; there[i] = 0;
            sprintf(ln, "l%04d", i); if (unlink(ln)) DIE("unlink link"); break; }
        case 8: {                                                             /* f2fs atomic write, as SQLite on Android */
            int f = open(n, O_RDWR); if (ioctl(f, ATOMIC_START)) { atomic_no++; close(f); break; }
            for (int q = 0; q < 5; q++) { at = below(len[i] + 1) & ~4095UL; if (at + 4096 > len[i]) continue;
                fill(m[i] + at, 4096); if (pwrite(f, m[i] + at, 4096, at) != 4096) DIE("atomic write"); }
            if (ioctl(f, ATOMIC_COMMIT)) DIE("atomic commit"); close(f); break; }
        case 9: if (below(4) == 0) sync(); break;
        }
        if ((only || below(4) == 0) && fsync(fd)) DIE("fsync");
        close(fd);
    }
    if (!only) sync();
    FILE *l = fopen(v[3], "w"); int have = 0, bad = 0; if (!l) DIE("%s", v[3]);
    for (int i = 0; i < files; i++) if (there[i]) {
        size_t g; name(n, i); unsigned char *b = slurp(n, &g, max); have++;
        if (g != len[i] || memcmp(b, m[i], g)) { printf("BAD: file %d differs from the model on this kernel\n", i); bad++; }
        free(b); fprintf(l, "%d %zu %llx\n", i, len[i], (unsigned long long)hash(m[i], len[i]));
    }
    fflush(l); fsync(fileno(l)); fclose(l);
    printf("write %u append %u direct %u (refused %u) map %u truncate %u hole %u delete %u rename %u atomic %u (refused %u); %d files, %d bad\n",
           count[0], count[1], count[2], direct_no, count[3], count[4], count[5], count[6], count[7], count[8], atomic_no, have, bad);
    return bad ? 1 : 0;
}
