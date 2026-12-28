/* rb-pack: a partition to a compressed image and back, for backups.
 *   rb-pack c <partition or file> <out.gz>    compress; more than SPLIT bytes go on in <out.gz>.1, .2 ... (FAT32: 4 GiB a file)
 *   rb-pack d <in.gz> <partition, file or ->  decompress (its parts too)
 * Ordinary gzip, one member for each MiB, so that several cores compress at once: on any computer
 *   cat system.img.gz* | gunzip > system.img
 * gives the raw image. Empty space (zeros) is recognised and costs about 1 KiB a MiB.
 * Exit: 0 fine, 1 failed, 3 the storage is full.
 * Build: gcc -static -Os -o rb-pack rb-pack.c -lz -lpthread */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#define CHUNK (1u << 20)
#define OUTMAX (CHUNK + (CHUNK >> 9) + 256)
#define MAXT 8
static uint64_t split = 4000000000ull;   /* under FAT32's 4 GiB - 1 (RB_PACK_SPLIT: tests) */

static int fail(const char *what) {
    int full = errno == ENOSPC || errno == EFBIG;
    fprintf(stderr, "rb-pack: %s: %s\n", what, strerror(errno));
    return full ? 3 : 1;
}
static ssize_t fill(int fd, uint8_t *b, size_t n) {   /* n bytes, fewer only at the end */
    size_t g = 0;
    while (g < n) {
        ssize_t r = read(fd, b + g, n - g);
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) return -1;
        if (!r) break;
        g += (size_t)r;
    }
    return (ssize_t)g;
}
static int put(int fd, const uint8_t *b, size_t n) {
    while (n) {
        ssize_t w = write(fd, b, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { if (!w) errno = EIO; return -1; }
        b += w; n -= (size_t)w;
    }
    return 0;
}
static void part_name(char *o, size_t n, const char *base, int k) {
    if (k) snprintf(o, n, "%s.%d", base, k); else snprintf(o, n, "%s", base);
}

/* ---- compress: each thread reads a chunk (in turn), packs it, and writes it when its turn comes ---- */
static struct {
    pthread_mutex_t rl, wl;
    pthread_cond_t turn;
    int in, out, part, err;
    uint64_t next_in, next_out, part_bytes;
    const char *name;
} P = {.rl = PTHREAD_MUTEX_INITIALIZER, .wl = PTHREAD_MUTEX_INITIALIZER, .turn = PTHREAD_COND_INITIALIZER};

static int deflate_chunk(z_stream *z, uint8_t *in, size_t n, uint8_t *out) {   /* packed size, 0 failed */
    if (deflateReset(z) != Z_OK) return 0;
    z->next_in = in; z->avail_in = (uInt)n; z->next_out = out; z->avail_out = OUTMAX;
    return deflate(z, Z_FINISH) == Z_STREAM_END ? (int)(OUTMAX - z->avail_out) : 0;
}
static int out_open(int part) {
    char f[1024];
    part_name(f, sizeof f, P.name, part);
    return open(f, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
}
static void stop(int code) {   /* P.wl held */
    if (!P.err) P.err = code;
    pthread_cond_broadcast(&P.turn);
}
static void *worker(void *arg) {
    (void)arg;
    uint8_t *in = malloc(CHUNK), *out = malloc(OUTMAX), *zero = malloc(OUTMAX);
    z_stream z = {0};
    int zero_n = 0;
    if (!in || !out || !zero || deflateInit2(&z, 1, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        pthread_mutex_lock(&P.wl); fprintf(stderr, "rb-pack: out of memory\n"); stop(1); pthread_mutex_unlock(&P.wl);
        return NULL;
    }
    for (;;) {
        pthread_mutex_lock(&P.rl);
        ssize_t n = fill(P.in, in, CHUNK);
        int e = errno;
        uint64_t seq = P.next_in++;
        pthread_mutex_unlock(&P.rl);
        int m = 0;
        const uint8_t *src = out;
        if (n == CHUNK && !in[0] && !memcmp(in, in + 1, CHUNK - 1)) {
            if (!zero_n) zero_n = deflate_chunk(&z, in, CHUNK, zero);
            m = zero_n; src = zero;
        } else if (n > 0) m = deflate_chunk(&z, in, (size_t)n, out);
        pthread_mutex_lock(&P.wl);
        while (P.next_out != seq && !P.err) pthread_cond_wait(&P.turn, &P.wl);
        if (P.err) { pthread_mutex_unlock(&P.wl); break; }
        if (n < 0) { errno = e; stop(fail("read")); }
        else if (n > 0 && !m) { fprintf(stderr, "rb-pack: cannot compress\n"); stop(1); }
        else if (n > 0) {
            if (P.part_bytes + (uint64_t)m > split) {
                if (fsync(P.out) || close(P.out)) stop(fail("write"));
                P.out = out_open(++P.part);
                P.part_bytes = 0;
                if (P.out < 0) stop(fail("open the next part"));
            }
            if (!P.err && put(P.out, src, (size_t)m)) stop(fail("write"));
            P.part_bytes += (uint64_t)m;
        }
        P.next_out++;
        pthread_cond_broadcast(&P.turn);
        int end = n <= 0 || P.err;
        pthread_mutex_unlock(&P.wl);
        if (end) break;
    }
    deflateEnd(&z);
    free(in); free(out); free(zero);
    return NULL;
}
static int pack(const char *in, const char *out) {
    char f[1024];
    P.name = out;
    if ((P.in = open(in, O_RDONLY | O_CLOEXEC)) < 0) return fail(in);
    for (int k = 1; k < 100; k++) { part_name(f, sizeof f, out, k); if (unlink(f)) break; }   /* an older one's parts */
    if ((P.out = out_open(0)) < 0) return fail(out);
    posix_fadvise(P.in, 0, 0, POSIX_FADV_SEQUENTIAL);
    long c = sysconf(_SC_NPROCESSORS_ONLN);
    int nt = c < 1 ? 1 : c > MAXT ? MAXT : (int)c, started = 0;
    pthread_t t[MAXT];
    for (int i = 0; i < nt; i++) if (!pthread_create(&t[started], NULL, worker, NULL)) started++;
    if (!started) worker(NULL);
    for (int i = 0; i < started; i++) pthread_join(t[i], NULL);
    if (P.out >= 0 && P.err) close(P.out);   /* it is removed next: not flushed to a slow card first */
    else if (P.out >= 0 && (fsync(P.out) || close(P.out))) P.err = fail("write");
    return P.err;
}

/* ---- decompress ---- */
static int unpack(const char *in, const char *out) {
    static uint8_t ib[1 << 18], ob[CHUNK];
    int part = 0, fd = open(in, O_RDONLY | O_CLOEXEC), isout = !strcmp(out, "-"), rc = 1, ended = 1;
    if (fd < 0) return fail(in);
    struct stat st;
    int dev = !isout && !stat(out, &st) && S_ISBLK(st.st_mode);
    int o = isout ? 1 : open(out, O_WRONLY | O_CLOEXEC | (dev ? 0 : O_CREAT | O_TRUNC), 0644);
    if (o < 0) return fail(out);
    z_stream z = {0};
    if (inflateInit2(&z, 15 + 16) != Z_OK) return 1;
    size_t have = 0;
    for (;;) {
        if (!z.avail_in) {
            ssize_t r = fill(fd, ib, sizeof ib);
            if (r < 0) { rc = fail("read"); goto end; }
            if (!r) {   /* the next part, when there is one */
                char f[1024];
                part_name(f, sizeof f, in, ++part);
                close(fd);
                fd = open(f, O_RDONLY | O_CLOEXEC);
                if (fd < 0) { if (errno == ENOENT) break; rc = fail(f); goto end; }
                continue;
            }
            z.next_in = ib; z.avail_in = (uInt)r;
        }
        if (ended) { inflateReset(&z); ended = 0; }
        z.next_out = ob + have; z.avail_out = (uInt)(CHUNK - have);
        int k = inflate(&z, Z_NO_FLUSH);
        have = CHUNK - z.avail_out;
        if (k == Z_STREAM_END) ended = 1;
        else if (k != Z_OK && k != Z_BUF_ERROR) { fprintf(stderr, "rb-pack: the file is damaged\n"); goto end; }
        if (have == CHUNK) { if (put(o, ob, have)) { rc = fail("write"); goto end; } have = 0; }
    }
    if (!ended) { fprintf(stderr, "rb-pack: the file ends too early\n"); goto end; }
    if (have && put(o, ob, have)) { rc = fail("write"); goto end; }
    rc = !isout && fsync(o) ? fail("write") : 0;
end:
    inflateEnd(&z);
    if (fd >= 0) close(fd);
    if (!isout && close(o) && !rc) rc = fail("write");
    return rc;
}

int main(int argc, char **argv) {
    const char *s = getenv("RB_PACK_SPLIT");
    if (s && atoll(s) > 0) split = (uint64_t)atoll(s);
    if (argc == 4 && !strcmp(argv[1], "c")) return pack(argv[2], argv[3]);
    if (argc == 4 && !strcmp(argv[1], "d")) return unpack(argv[2], argv[3]);
    fprintf(stderr, "usage: rb-pack c <in> <out.gz> | d <in.gz> <out or ->\n");
    return 2;
}
