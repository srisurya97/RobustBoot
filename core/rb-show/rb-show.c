/* rb-show: three things as text that a shell reads badly or slowly.
 *   rb-show android-log < pmsg-ramoops     Android's own log as its kernel keeps it over a restart (pmsg): a line each,
 *                                          "month-day time uid pid tid level tag: message". Not the telephone's, the
 *                                          events' and the statistics' buffers. Ends with 1 when there is none in it.
 *   rb-show tree <folder> < file names     a device tree's properties: "/node/property = value", bytes as <hex>
 *   rb-show config < kernel, unpacked      the configuration a kernel carries in itself, still gzipped; 1: it has none
 * Needs nothing but libc; reads only. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* liblog's two headers, packed, little endian: 'l', length of all, uid, pid; buffer, tid, seconds, nanoseconds */
#define HEAD 18
static unsigned u16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | (uint32_t)u16(p + 2) << 16; }

static size_t record(const uint8_t *p, size_t left) {   /* its length, 0: none begins here */
    if (left < HEAD + 3 || p[0] != 'l') return 0;
    size_t n = u16(p + 1);
    if (n < HEAD + 2 || n > HEAD + 4096 || n > left || p[7] > 7 || u32(p + 14) >= 1000000000u) return 0;
    return n;
}

static int android_log(void) {
    size_t n = 0, room = 1 << 20, r;
    uint8_t *b = malloc(room);
    if (!b) return 2;
    while ((r = fread(b + n, 1, room - n, stdin)) > 0)
        if ((n += r) == room) {
            uint8_t *m = room < (64u << 20) ? realloc(b, room * 2) : NULL;
            if (!m) break;
            b = m; room *= 2;
        }
    long lines = 0;
    for (size_t i = 0; i < n;) {   /* the oldest record is cut: go on byte by byte to the next whole one */
        size_t len = record(b + i, n - i);
        if (!len) { i++; continue; }
        const uint8_t *p = b + i, *t = p + HEAD + 1, *end = p + len;
        i += len;
        int prio = p[HEAD];
        if (p[7] == 1 || p[7] == 2 || p[7] == 5 || p[7] == 6 || prio < 2 || prio > 7) continue;
        const uint8_t *z = memchr(t, 0, (size_t)(end - t));
        if (!z) continue;
        time_t s = u32(p + 10);
        struct tm tm;
        char when[24] = "?";
        if (gmtime_r(&s, &tm)) strftime(when, sizeof when, "%m-%d %H:%M:%S", &tm);
        for (const uint8_t *m = z + 1; m < end && *m;) {   /* a message of several lines: each with its head */
            printf("%s.%03u %5u %5u %5u %c %.*s: ", when, u32(p + 14) / 1000000, u16(p + 3), u16(p + 5), u16(p + 8), "??VDIWEF"[prio], (int)(z - t), (const char *)t);
            for (; m < end && *m && *m != '\n'; m++) putchar(*m >= 32 && *m < 127 ? *m : *m == '\t' ? ' ' : '?');
            putchar('\n');
            lines++;
            if (m < end && *m == '\n') m++;
        }
    }
    return lines ? 0 : 1;
}

static int tree(const char *top) {
    char f[1024];
    static uint8_t v[3000];
    size_t cut = strlen(top);
    while (fgets(f, sizeof f, stdin)) {
        f[strcspn(f, "\n")] = 0;
        FILE *in = fopen(f, "rb");
        if (!in) continue;
        size_t n = fread(v, 1, sizeof v, in), i;
        fclose(in);
        printf("%s =", strncmp(f, top, cut) ? f : f + cut);
        int text = n > 0 && v[0] && !v[n - 1];
        for (i = 0; i < n && text; i++) if ((v[i] && (v[i] < 32 || v[i] > 126)) || (i && !v[i] && !v[i - 1])) text = 0;
        if (text) { putchar(' '); for (i = 0; i + 1 < n; i++) putchar(v[i] ? v[i] : ' '); }
        else if (n) { printf(" <"); for (i = 0; i < n; i++) printf("%s%02x", i && !(i % 4) ? " " : "", v[i]); putchar('>'); }
        putchar('\n');
    }
    return 0;
}

static int config(void) {
    /* spelled in two parts: the marks must not be found in this program itself */
    static const char from[] = "IKCFG" "_ST", to[] = "IKCFG" "_ED";
    size_t at = 0;
    int c, in = 0;
    while ((c = getchar()) != EOF) {
        const char *m = in ? to : from;
        if (c == m[at]) { if (++at == 8) { if (in) return 0; in = 1; at = 0; } continue; }
        if (in) fwrite(m, 1, at, stdout);
        at = c == 'I';   /* no other letter of a mark begins one */
        if (in && !at) putchar(c);
    }
    return 1;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "android-log")) return android_log();
    if (argc == 2 && !strcmp(argv[1], "config")) return config();
    if (argc == 3 && !strcmp(argv[1], "tree")) return tree(argv[2]);
    fprintf(stderr, "rb-show android-log < pmsg | rb-show config < kernel | rb-show tree <folder> < file names\n");
    return 2;
}
