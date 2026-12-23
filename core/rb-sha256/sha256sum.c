/* sha256sum [--first=<bytes>] [file...]: as busybox's, with the CPU's own SHA-256 instructions (ARMv8 crypto extensions) when it has them.
 * --first: only that much of it (an image in a bigger partition; `head -c` reads a character at a time, 32 MB/s).
 * RobustBoot checks everything it writes: at busybox's 35 MB/s that took longer than the writing (santoni). Without the
 * instructions, or for any option (-c...), busybox's own does it. Files are read by a second thread, so reading and hashing overlap. */
#define _GNU_SOURCE
#include <arm_neon.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <unistd.h>

#ifndef HWCAP_SHA2
#define HWCAP_SHA2 (1 << 6)
#endif
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

/* Four rounds at a time, written out: on an in-order core (Cortex-A53) the next words are worked out while the rounds wait */
#define R4(k, m0, m1, m2, m3, more) do { \
        uint32x4_t w = vaddq_u32(m0, vld1q_u32(K + 4 * (k))), t = a; \
        if (more) m0 = vsha256su0q_u32(m0, m1); \
        a = vsha256hq_u32(a, e, w); \
        if (more) m0 = vsha256su1q_u32(m0, m2, m3); \
        e = vsha256h2q_u32(e, t, w); \
    } while (0)
#define R16(k, more) do { R4(k, m0, m1, m2, m3, more); R4(k + 1, m1, m2, m3, m0, more); \
                          R4(k + 2, m2, m3, m0, m1, more); R4(k + 3, m3, m0, m1, m2, more); } while (0)
#define LOAD(i) vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16 * (i))))
__attribute__((target("arch=armv8-a+crypto"), optimize("O3"))) static void blocks(uint32_t st[8], const uint8_t *p, size_t n) {
    uint32x4_t a = vld1q_u32(st), e = vld1q_u32(st + 4);
    for (; n; n--, p += 64) {
        __builtin_prefetch(p + 384);
        uint32x4_t a0 = a, e0 = e, m0 = LOAD(0), m1 = LOAD(1), m2 = LOAD(2), m3 = LOAD(3);
        R16(0, 1); R16(4, 1); R16(8, 1); R16(12, 0);
        a = vaddq_u32(a, a0);
        e = vaddq_u32(e, e0);
    }
    vst1q_u32(st, a);
    vst1q_u32(st + 4, e);
}

enum { BUF = 1 << 20, NB = 4 };
static struct { uint8_t *b[NB]; ssize_t n[NB]; int head, tail, fd; uint64_t left; pthread_mutex_t l; pthread_cond_t c; } q = {
    .l = PTHREAD_MUTEX_INITIALIZER, .c = PTHREAD_COND_INITIALIZER};
static void *reader(void *x) {
    for (;;) {
        pthread_mutex_lock(&q.l);
        while (q.head - q.tail == NB) pthread_cond_wait(&q.c, &q.l);
        pthread_mutex_unlock(&q.l);
        int i = q.head % NB;
        ssize_t n = 0, r = 0;   /* full buffers, so that only the last one is not a multiple of 64 */
        while (n < BUF && q.left) {
            size_t want = (size_t)(BUF - n);
            r = read(q.fd, q.b[i] + n, want < q.left ? want : (size_t)q.left);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) break;
            n += r;
            q.left -= (uint64_t)r;
        }
        q.n[i] = r < 0 ? -1 : n;
        pthread_mutex_lock(&q.l);
        q.head++;
        pthread_cond_signal(&q.c);
        pthread_mutex_unlock(&q.l);
        if (r < 0 || n < BUF) return x;
    }
}
static int sum(int fd, uint64_t first, uint8_t out[32]) {
    uint32_t st[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint64_t total = 0;
    pthread_t t;
    q.head = q.tail = 0;
    q.fd = fd;
    q.left = first;
    if (pthread_create(&t, NULL, reader, NULL)) return -1;
    ssize_t n;
    do {
        pthread_mutex_lock(&q.l);
        while (q.head == q.tail) pthread_cond_wait(&q.c, &q.l);
        pthread_mutex_unlock(&q.l);
        const uint8_t *b = q.b[q.tail % NB];
        n = q.n[q.tail % NB];
        if (n >= 0) {
            total += (uint64_t)n;
            blocks(st, b, (size_t)n / 64);
            if (n < BUF) {
                uint8_t e[128] = {0};
                size_t k = (size_t)n % 64, len = k < 56 ? 64 : 128;
                memcpy(e, b + ((size_t)n - k), k);
                e[k] = 0x80;
                for (int i = 0; i < 8; i++) e[len - 1 - (size_t)i] = (uint8_t)(total * 8 >> (8 * i));
                blocks(st, e, len / 64);
            }
        }
        pthread_mutex_lock(&q.l);
        q.tail++;
        pthread_cond_signal(&q.c);
        pthread_mutex_unlock(&q.l);
    } while (n == BUF);
    pthread_join(t, NULL);
    for (int i = 0; i < 32; i++) out[i] = (uint8_t)(st[i / 4] >> (24 - 8 * (i % 4)));
    return n < 0 ? -1 : 0;
}
int main(int argc, char **argv) {
    int plain = (getauxval(AT_HWCAP) & HWCAP_SHA2) != 0, bad = 0;
    uint64_t first = UINT64_MAX;
    if (argc > 1 && !strncmp(argv[1], "--first=", 8)) {
        char *end;
        first = strtoull(argv[1] + 8, &end, 10);
        if (*end || !argv[1][8] || !plain) { fprintf(stderr, "sha256sum: --first=<bytes>%s\n", plain ? "" : " needs the CPU's SHA-256"); return 2; }
        argv[1] = argv[0];
        argv++;
        argc--;
    }
    for (int i = 1; i < argc; i++) if (argv[i][0] == '-' && argv[i][1]) plain = 0;
    for (int i = 0; i < NB && plain; i++) if (!(q.b[i] = malloc(BUF))) plain = 0;
    if (!plain) {
        argv[0] = (char *)"sha256sum";
        execv("/rb/bin/busybox", argv);
        perror("sha256sum: busybox");
        return 1;
    }
    for (int i = argc > 1 ? 1 : 0; i < argc; i++) {
        const char *f = i ? argv[i] : "-";
        int fd = strcmp(f, "-") ? open(f, O_RDONLY | O_CLOEXEC) : 0;
        uint8_t h[32];
        if (fd < 0 || sum(fd, first, h)) { fprintf(stderr, "sha256sum: %s: %s\n", f, strerror(errno)); bad = 1; }
        else {
            for (int k = 0; k < 32; k++) printf("%02x", h[k]);
            printf("  %s\n", f);
        }
        if (fd > 0) close(fd);
        if (i == 0) break;
    }
    return bad || fflush(stdout) ? 1 : 0;
}
