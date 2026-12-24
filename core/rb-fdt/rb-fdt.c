/* rb-fdt: the device tree a system started by kexec gets (core/scripts/rb-kexec-boot.sh).
 *   rb-fdt <running tree: /sys/firmware/fdt> <device trees, one after another> <out>
 * What the bootloader does at a normal start: from the trees appended to the system's kernel it takes the one for this
 * phone, then fills in the memory and what it knows about this start. Which tree fits is read from the running one (the
 * bootloader chose that by the same ids): a common qcom,msm-id and a common qcom,board-id; when several fit, the one
 * sharing the most names in "compatible". The memory's "reg" and the bootloader's numbers in /chosen are copied from it;
 * kexec sets the command line and the ramdisk. So RobustBoot's own kernel can be of any series.
 * Exit 0: written (prints the model, then the tree's own command line, which the bootloader puts first); 1: an error; 2: no tree for this phone. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAGIC 0xd00dfeedu
enum { BEGIN = 1, END = 2, PROP = 3, NOP = 4, FIN = 9 };
typedef struct { const uint8_t *b; uint32_t size, st, st_len, str, str_len, rsv; } fdt;
typedef struct { const uint8_t *p; uint32_t len; } val;

static uint32_t be(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void die(const char *m) { fprintf(stderr, "rb-fdt: %s\n", m); exit(1); }

static uint8_t *load(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) die("cannot open a file");
    size_t cap = 1 << 20, len = 0, r;
    uint8_t *b = malloc(cap);
    while (b && (r = fread(b + len, 1, cap - len, f)) > 0)
        if ((len += r) == cap) b = realloc(b, cap *= 2);
    if (!b) die("no memory");
    fclose(f);
    *n = len;
    return b;
}

static int open_fdt(fdt *t, const uint8_t *b, size_t room) {
    if (room < 40 || be(b) != MAGIC) return 0;
    t->b = b; t->size = be(b + 4); t->st = be(b + 8); t->str = be(b + 12); t->rsv = be(b + 16);
    t->str_len = be(b + 32); t->st_len = be(b + 36);
    if (be(b + 20) < 17 || t->size < 40 || t->size > room || t->st % 4 || t->rsv % 8 || t->rsv > t->size ||
        t->st > t->size || t->st_len > t->size - t->st || t->str > t->size || t->str_len > t->size - t->str) return 0;
    return !t->str_len || !t->b[t->str + t->str_len - 1];   /* names end inside the block */
}

/* One token at *o (an offset in the structure block); moves past it. */
typedef struct { uint32_t kind; const char *name; val v; } token;
static token next(const fdt *t, uint32_t *o) {
    const uint8_t *s = t->b + t->st;
    token k = {0};
    if (*o > t->st_len || t->st_len - *o < 4) die("damaged device tree");
    k.kind = be(s + *o); *o += 4;
    if (k.kind == BEGIN) {
        const void *z = memchr(s + *o, 0, t->st_len - *o);
        if (!z) die("damaged device tree");
        k.name = (const char *)s + *o;
        *o += ((uint32_t)strlen(k.name) + 4) & ~3u;
    } else if (k.kind == PROP) {
        if (t->st_len - *o < 8) die("damaged device tree");
        uint32_t len = be(s + *o), nm = be(s + *o + 4); *o += 8;
        if (len > t->st_len - *o || nm >= t->str_len) die("damaged device tree");
        k.name = (const char *)t->b + t->str + nm;
        k.v.p = s + *o; k.v.len = len;
        *o += (len + 3) & ~3u;
    } else if (k.kind != END && k.kind != NOP && k.kind != FIN) die("damaged device tree");
    return k;
}

static int is_memory(const char *n) { return !strcmp(n, "memory") || !strncmp(n, "memory@", 7); }

/* A property of the root (node NULL), of /chosen, or of the memory node (node "memory") */
static val get(const fdt *t, const char *node, const char *prop) {
    int depth = 0, in = 0;
    val none = {0};
    for (uint32_t o = 0;;) {
        token k = next(t, &o);
        if (k.kind == BEGIN) {
            if (++depth == 2) in = node && (!strcmp(node, "memory") ? is_memory(k.name) : !strcmp(node, k.name));
        } else if (k.kind == END) { if (--depth < 0) die("damaged device tree"); }
        else if (k.kind == FIN) return none;
        else if (k.kind == PROP && !strcmp(k.name, prop) && ((!node && depth == 1) || (node && depth == 2 && in))) return k.v;
    }
}

static int common_pair(val a, val b) {   /* ids are pairs of cells */
    for (uint32_t i = 0; i + 8 <= a.len; i += 8)
        for (uint32_t j = 0; j + 8 <= b.len; j += 8)
            if (!memcmp(a.p + i, b.p + j, 8)) return 1;
    return 0;
}
static int common_names(val a, val b) {
    int n = 0;
    if (!a.len || !b.len || a.p[a.len - 1] || b.p[b.len - 1]) return 0;
    for (uint32_t i = 0; i < a.len; i += strlen((const char *)a.p + i) + 1)
        for (uint32_t j = 0; j < b.len; j += strlen((const char *)b.p + j) + 1)
            n += !strcmp((const char *)a.p + i, (const char *)b.p + j);
    return n;
}
static int same(val a, val b) { return a.len == b.len && (!a.len || !memcmp(a.p, b.p, a.len)); }

/* The output: header, reservations, structure, names */
static uint8_t *st, *names;
static uint32_t st_n, names_n;
static void cell(uint32_t v) { put(st + st_n, v); st_n += 4; }
static void bytes(const void *p, uint32_t n) {
    memcpy(st + st_n, p, n);
    st_n += n;
    while (st_n % 4) st[st_n++] = 0;
}
static uint32_t name_of(const char *n) {
    for (uint32_t i = 0; i < names_n; i += strlen((char *)names + i) + 1)
        if (!strcmp((char *)names + i, n)) return i;
    uint32_t at = names_n;
    memcpy(names + names_n, n, strlen(n) + 1);
    names_n += strlen(n) + 1;
    return at;
}
static void prop(const char *n, val v) { cell(PROP); cell(v.len); cell(name_of(n)); bytes(v.p, v.len); }

int main(int argc, char **argv) {
    if (argc != 4) die("usage: rb-fdt <running tree> <device trees> <out>");
    size_t rn, tn;
    uint8_t *rb = load(argv[1], &rn), *tb = load(argv[2], &tn);
    fdt run, t, best = {0};
    if (!open_fdt(&run, rb, rn)) die("the running device tree cannot be read");
    val msm = get(&run, NULL, "qcom,msm-id"), board = get(&run, NULL, "qcom,board-id");
    val comp = get(&run, NULL, "compatible"), mem = get(&run, "memory", "reg");
    if (!msm.len || !board.len || !mem.len) die("the running device tree has no ids or no memory");
    int score = -1, seen = 0;
    for (size_t o = 0; o + 40 <= tn;) {
        if (be(tb + o) != MAGIC) { o++; continue; }   /* padding between trees */
        if (!open_fdt(&t, tb + o, tn - o)) { o++; continue; }
        seen++;
        if (common_pair(msm, get(&t, NULL, "qcom,msm-id")) && common_pair(board, get(&t, NULL, "qcom,board-id"))) {
            int n = common_names(comp, get(&t, NULL, "compatible"));
            if (n > score) { score = n; best = t; }
        }
        o += t.size;
    }
    if (score < 0) { fprintf(stderr, "rb-fdt: none of %d device trees is for this phone\n", seen); return 2; }
    if (!same(get(&run, NULL, "#address-cells"), get(&best, NULL, "#address-cells")) ||
        !same(get(&run, NULL, "#size-cells"), get(&best, NULL, "#size-cells"))) die("the trees count memory differently");

    /* the bootloader's numbers about this start (chargers, power-on reason), not its command line or ramdisk */
    static const char *const from_lk[] = {"pureason"};
    val extra = get(&run, "chosen", from_lk[0]);
    uint32_t rsv_n = 0;
    do {
        if (best.size - best.rsv < rsv_n + 16) die("damaged device tree");
        rsv_n += 16;
    } while (memcmp(best.b + best.rsv + rsv_n - 16, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 16));

    st = calloc(1, best.st_len + mem.len + extra.len + 256);
    names = calloc(1, best.str_len + 256);
    if (!st || !names) die("no memory");
    memcpy(names, best.b + best.str, names_n = best.str_len);
    int depth = 0, in_mem = 0, in_chosen = 0, did_mem = 0, did_chosen = 0;
    for (uint32_t o = 0;;) {
        token k = next(&best, &o);
        if (k.kind == NOP) continue;
        if (k.kind == PROP) {
            if (depth == 2 && in_mem && !strcmp(k.name, "reg")) continue;
            if (depth == 2 && in_chosen && !strcmp(k.name, from_lk[0])) continue;
            prop(k.name, k.v);
            continue;
        }
        cell(k.kind);
        if (k.kind == BEGIN) {
            bytes(k.name, strlen(k.name) + 1);
            if (++depth != 2) continue;
            in_mem = is_memory(k.name) && !did_mem;
            in_chosen = !strcmp(k.name, "chosen");
            if (in_mem) { prop("reg", mem); did_mem = 1; }
            if (in_chosen) { if (extra.len) prop(from_lk[0], extra); did_chosen = 1; }
        } else if (k.kind == END) {
            if (depth-- == 2) in_mem = in_chosen = 0;
        } else break;   /* FIN */
    }
    if (!did_mem || !did_chosen) die("the system's device tree has no memory or chosen node");

    uint8_t h[40] = {0};
    uint32_t total = 40 + rsv_n + st_n + names_n;
    const uint32_t f[10] = {MAGIC, total, 40 + rsv_n, 40 + rsv_n + st_n, 40, 17, 16, be(best.b + 28), names_n, st_n};
    for (int i = 0; i < 10; i++) put(h + 4 * i, f[i]);
    FILE *out = fopen(argv[3], "wb");
    if (!out || fwrite(h, 40, 1, out) != 1 || fwrite(best.b + best.rsv, rsv_n, 1, out) != 1 ||
        fwrite(st, st_n, 1, out) != 1 || fwrite(names, names_n, 1, out) != 1 || fclose(out)) die("cannot write");
    val m = get(&best, NULL, "model");
    val a = get(&best, "chosen", "bootargs");
    printf("%.*s\n%.*s\n", (int)m.len, m.len ? (const char *)m.p : "", (int)a.len, a.len ? (const char *)a.p : "");
    return 0;
}
