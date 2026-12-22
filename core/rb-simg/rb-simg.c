/* rb-simg: Android sparse images (fastboot's system.img): written out as the partition's real contents, then read back
 * and compared.
 *   rb-simg size <image>             the size it unpacks to, in bytes
 *   rb-simg write <image> <target>   chunks marked "don't care" are left as they are, as fastboot does
 * Format: system/core/libsparse/sparse_format.h */
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { uint32_t magic; uint16_t major, minor, file_hdr, chunk_hdr; uint32_t blk, blks, chunks, crc; } head;
typedef struct { uint16_t type, res; uint32_t blks, bytes; } chunk;
enum { RAW = 0xCAC1, FILL = 0xCAC2, SKIP = 0xCAC3, CRC = 0xCAC4 };
static uint8_t a[1 << 20], b[1 << 20];

static int die(const char *m) { fprintf(stderr, "rb-simg: %s%s%s\n", m, errno ? ": " : "", errno ? strerror(errno) : ""); return 1; }
static int full(int fd, uint8_t *p, size_t n, off_t at, int out) {
    while (n) {
        ssize_t r = out ? pwrite(fd, p, n, at) : pread(fd, p, n, at);
        if (r <= 0) return -1;
        p += r; n -= (size_t)r; at += r;
    }
    return 0;
}
/* one pass over the chunks: write them, or compare them with what the target holds now */
static int pass(int in, int out, const head *h, int check) {
    off_t at = h->file_hdr; uint64_t blk = 0;
    for (uint32_t i = 0; i < h->chunks; i++) {
        chunk c;
        if (full(in, (uint8_t *)&c, sizeof c, at, 0)) return die("the image is cut short");
        off_t data = at + h->chunk_hdr;
        uint64_t len = (uint64_t)c.blks * h->blk, off = blk * h->blk;
        if (c.bytes < h->chunk_hdr || (c.type != CRC && blk + c.blks > h->blks)) return die("a damaged chunk");
        if (c.type == RAW || c.type == FILL) {
            if (c.type == RAW ? c.bytes - h->chunk_hdr != len : c.bytes - h->chunk_hdr != 4) return die("a damaged chunk");
            if (c.type == FILL) {
                if (full(in, a, 4, data, 0)) return die("the image is cut short");
                for (size_t k = 4; k < sizeof a; k += 4) memcpy(a + k, a, 4);
            }
            for (uint64_t d = 0; d < len;) {
                size_t n = len - d < sizeof a ? (size_t)(len - d) : sizeof a;
                if (c.type == RAW && full(in, a, n, data + (off_t)d, 0)) return die("the image is cut short");
                if (!check && full(out, a, n, (off_t)(off + d), 1)) return die("write");
                if (check && (full(out, b, n, (off_t)(off + d), 0) || memcmp(a, b, n))) { errno = 0; return die("read back differs"); }
                d += n;
            }
        } else if (c.type != SKIP && c.type != CRC) return die("a chunk of an unknown type");
        if (c.type != CRC) blk += c.blks;
        at += c.bytes;
    }
    return 0;
}
int main(int argc, char **argv) {
    int size = argc == 3 && !strcmp(argv[1], "size");
    if (!size && (argc != 4 || strcmp(argv[1], "write"))) { fprintf(stderr, "usage: rb-simg size <image> | write <image> <target>\n"); return 2; }
    head h;
    int in = open(argv[2], O_RDONLY | O_CLOEXEC);
    if (in < 0 || full(in, (uint8_t *)&h, sizeof h, 0, 0)) return die(argv[2]);
    if (h.magic != 0xed26ff3a || h.major != 1 || h.file_hdr < sizeof h || h.chunk_hdr < sizeof(chunk) || !h.blk || h.blk % 4)
        { errno = 0; return die("not a sparse image"); }
    if (size) { printf("%llu\n", (unsigned long long)h.blks * h.blk); return 0; }
    int out = open(argv[3], O_RDWR | O_CLOEXEC);
    if (out < 0) return die(argv[3]);
    off_t end = lseek(out, 0, SEEK_END); errno = 0;
    if ((uint64_t)end < (uint64_t)h.blks * h.blk) return die("it unpacks to more than the target holds");
    if (pass(in, out, &h, 0)) return 1;
    if (fsync(out)) return die("flush");
    posix_fadvise(out, 0, 0, POSIX_FADV_DONTNEED);
    FILE *f = fopen("/proc/sys/vm/drop_caches", "w"); if (f) { fputs("3", f); fclose(f); } errno = 0;
    return pass(in, out, &h, 1);
}
