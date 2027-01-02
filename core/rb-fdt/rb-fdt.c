/* rb-fdt: the device tree a system started by kexec gets (core/scripts/rb-kexec-boot.sh).
 *   rb-fdt <running tree: /sys/firmware/fdt> <device trees, one after another> <out> [second bootloader]
 * What the bootloader does at a normal start: from the trees appended to the system's kernel it takes the one for this
 * phone, then fills in the memory and what it knows about this start. Which tree fits is read from the running one (the
 * bootloader chose that by the same ids): a common qcom,msm-id and a common qcom,board-id; when several fit, the one
 * sharing the most names in "compatible". The memory's "reg" and the bootloader's numbers in /chosen are copied from it;
 * kexec sets the command line and the ramdisk. So RobustBoot's own kernel can be of any series.
 * A system made for a second bootloader (lk2nd) counts on it for two more things, which panel the phone has and the touch
 * controller that belongs to it. That bootloader's own device trees say it: a node with the panel's name (as the first
 * bootloader gives it, "mdss_mdp.panel=1:dsi:0:<name>:...") holds the panel's "compatible", its parent the one the system's
 * tree has in its place, and "touchscreen-compatible" the controller to switch on. Done here as it does them.
 * The memory where a kernel's last words survive a restart (ramoops): a system whose tree names none gets the running
 * one's, so RobustBoot can read why it stopped.
 *   rb-fdt as-is <running tree> <boot image> <out>
 * The tree picked the same way, as it is in the image: how its maker says this phone is wired (for the report).
 *   rb-fdt fstab <boot image> [from:to ...]
 * Androids of some years keep the first lines of their fstab (system, vendor) in the kernel's device trees, under
 * /firmware/android/fstab. Prints them, "<mount point> <partition>" each, once; with pairs, the partitions are renamed
 * in place in every tree first. A name can only get shorter or stay as long. Exit 2: the image has none.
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

/* The second bootloader's table: its trees lie anywhere in the file */
static struct { const char *was, *is, *ts; } panel;
static const char *str_of(val v) { return v.len && memchr(v.p, 0, v.len) ? (const char *)v.p : NULL; }
static int panel_name(const fdt *run, char *out, size_t len) {
    val a = get(run, "chosen", "bootargs");
    const char *s = str_of(a), *p = s ? strstr(s, ".panel=") : NULL, *e = p ? p + strcspn(p, " ") : NULL;
    if (!p || !(p = strstr(p, "dsi:")) || p >= e || !(p = strchr(p + 4, ':')) || p >= e) return 0;
    size_t n = strcspn(++p, ": ");
    if (!n || n >= len) return 0;
    memcpy(out, p, n);
    out[n] = 0;
    return 1;
}
static int has_name(val v, const char *n) {   /* a list of names holds n */
    if (!v.len || v.p[v.len - 1]) return 0;
    for (uint32_t i = 0; i < v.len; i += strlen((const char *)v.p + i) + 1) if (!strcmp((const char *)v.p + i, n)) return 1;
    return 0;
}
/* where the first node with this "compatible" begins (its offset in the structure block), -1: none */
static int64_t node_with(const fdt *t, const char *compat) {
    int64_t at[32];
    int depth = 0;
    for (uint32_t o = 0;;) {
        uint32_t was = o;
        token k = next(t, &o);
        if (k.kind == BEGIN) { if (depth >= 32) die("damaged device tree"); at[depth++] = was; }
        else if (k.kind == END) { if (--depth < 0) die("damaged device tree"); }
        else if (k.kind == FIN) return -1;
        else if (k.kind == PROP && depth && !strcmp(k.name, "compatible") && has_name(k.v, compat)) return at[depth - 1];
    }
}
static int panel_find(const uint8_t *b, size_t n, const char *name, const fdt *sys) {
    fdt t;
    for (size_t f = 0; f + 40 <= n; f++) {
        if (be(b + f) != MAGIC || !open_fdt(&t, b + f, n - f)) continue;
        const char *comp[32] = {0};
        int depth = 0, in = 0;
        panel.was = panel.is = panel.ts = NULL;
        for (uint32_t o = 0;;) {
            token k = next(&t, &o);
            if (k.kind == BEGIN) {
                if (++depth >= 32) die("damaged device tree");
                comp[depth] = NULL;
                if (!in && !strcmp(k.name, name)) { in = depth; panel.was = comp[depth - 1]; }
            } else if (k.kind == END) {
                if (in == depth) {
                    if (panel.was && panel.is && node_with(sys, panel.was) >= 0) return 1;
                    in = 0; panel.is = panel.ts = NULL;
                }
                if (--depth < 0) die("damaged device tree");
            } else if (k.kind == PROP && depth) {
                if (!strcmp(k.name, "compatible")) { comp[depth] = str_of(k.v); if (in == depth) panel.is = comp[depth]; }
                if (in == depth && !strcmp(k.name, "touchscreen-compatible")) panel.ts = str_of(k.v);
            } else if (k.kind == FIN) break;
        }
        f += t.size - 1;
    }
    return 0;
}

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

/* The entries of /firmware/android/fstab in one tree (inside the writable buffer b): renamed, then handed to line() */
static void fstab_tree(const fdt *t, uint8_t *b, char **pair, int pairs, void (*line)(const char *, const char *)) {
    const char *path[4] = {0};
    int depth = 0;
    for (uint32_t o = 0;;) {
        token k = next(t, &o);
        if (k.kind == FIN) return;
        if (k.kind == BEGIN) { if (depth < 5 && depth > 0) path[depth - 1] = k.name; depth++; continue; }
        if (k.kind == END) { if (--depth < 0) die("damaged device tree"); continue; }
        if (k.kind != PROP || depth != 5 || strcmp(k.name, "dev") || strcmp(path[0], "firmware") || strcmp(path[1], "android") ||
            strcmp(path[2], "fstab") || !str_of(k.v)) continue;
        char *dev = (char *)b + (k.v.p - t->b), *nm = strstr(dev, "/by-name/");
        if (!nm) continue;
        nm += 9;
        for (int i = 0; i < pairs; i++) {
            char *to = strchr(pair[i], ':');
            size_t fl = to ? (size_t)(to - pair[i]) : 0;
            if (!fl || strlen(nm) != fl || strncmp(nm, pair[i], fl)) continue;
            if (strlen(++to) > fl) die("a name is longer than the one it replaces");
            memset(nm, 0, fl); memcpy(nm, to, strlen(to));
            uint32_t was = (k.v.len + 3) & ~3u, len = (uint32_t)strlen(dev) + 1, now = (len + 3) & ~3u;
            put((uint8_t *)dev - 8, len);
            for (; now < was; now += 4) put((uint8_t *)dev + now, NOP);   /* the words it no longer needs */
            break;
        }
        line(path[3], nm);
    }
}
static char fs_seen[2048];
static void fs_line(const char *mount, const char *part) {
    char l[256];
    snprintf(l, sizeof l, "/%s %s\n", mount, part);
    if (strstr(fs_seen, l) || strlen(fs_seen) + strlen(l) >= sizeof fs_seen) return;
    strcat(fs_seen, l);
}
static int fstab_mode(int argc, char **argv) {
    size_t n;
    uint8_t *b = load(argv[2], &n);
    fdt t;
    for (size_t o = 0; o + 40 <= n;) {
        if (be(b + o) != MAGIC || !open_fdt(&t, b + o, n - o)) { o++; continue; }
        fstab_tree(&t, b + o, argv + 3, argc - 3, fs_line);
        o += t.size;
    }
    if (!fs_seen[0]) return 2;
    if (argc > 3) {
        FILE *f = fopen(argv[2], "r+b");
        if (!f || fwrite(b, 1, n, f) != n || fclose(f)) die("cannot write the image");
    }
    fputs(fs_seen, stdout);
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 3 && !strcmp(argv[1], "fstab")) return fstab_mode(argc, argv);
    int as_is = argc == 5 && !strcmp(argv[1], "as-is");
    if (as_is) { argv++; argc--; }
    if (argc != 4 && argc != 5) die("usage: rb-fdt <running tree> <device trees> <out> [second bootloader]");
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
    if (as_is) {
        FILE *f = fopen(argv[3], "wb");
        int ok = f && fwrite(best.b, 1, best.size, f) == best.size;
        if (!f || fclose(f) || !ok) die("cannot write");
        val m = get(&best, NULL, "model");
        printf("%.*s\n", (int)m.len, m.len ? (const char *)m.p : "");
        return 0;
    }
    if (!same(get(&run, NULL, "#address-cells"), get(&best, NULL, "#address-cells")) ||
        !same(get(&run, NULL, "#size-cells"), get(&best, NULL, "#size-cells"))) die("the trees count memory differently");

    int64_t at_panel = -1, at_ts = -1;
    char pn[128] = "";
    if (argc == 5) {
        size_t ln;
        uint8_t *lb = load(argv[4], &ln);
        if (!panel_name(&run, pn, sizeof pn) || !panel_find(lb, ln, pn, &best))
            fprintf(stderr, "panel: the second bootloader does not know %s: the screen may stay dark\n", pn[0] ? pn : "it");
        else {
            at_panel = node_with(&best, panel.was);
            if (panel.ts) at_ts = node_with(&best, panel.ts);
            fprintf(stderr, "panel: %s%s%s\n", panel.is, at_ts >= 0 ? ", touch: " : "", at_ts >= 0 ? panel.ts : "");
        }
    }

    /* the bootloader's numbers about this start (chargers, power-on reason), not its command line or ramdisk */
    static const char *const from_lk[] = {"pureason"};
    val extra = get(&run, "chosen", from_lk[0]);
    uint32_t rsv_n = 0;
    do {
        if (best.size - best.rsv < rsv_n + 16) die("damaged device tree");
        rsv_n += 16;
    } while (memcmp(best.b + best.rsv + rsv_n - 16, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 16));

    int64_t log = node_with(&best, "ramoops") < 0 ? node_with(&run, "ramoops") : -1;   /* the running tree's, copied */
    if (!same(get(&run, "reserved-memory", "#address-cells"), get(&best, "reserved-memory", "#address-cells")) ||
        !same(get(&run, "reserved-memory", "#size-cells"), get(&best, "reserved-memory", "#size-cells"))) log = -1;

    st = calloc(1, best.st_len + mem.len + extra.len + 1024 + (log >= 0 ? run.st_len : 0));
    names = calloc(1, best.str_len + 256 + (log >= 0 ? run.str_len * 2 : 0));
    if (!st || !names) die("no memory");
    memcpy(names, best.b + best.str, names_n = best.str_len);
    int depth = 0, in_mem = 0, in_chosen = 0, in_rsv = 0, did_mem = 0, did_chosen = 0, d_panel = 0, d_ts = 0;
    for (uint32_t o = 0;;) {
        uint32_t was = o;
        token k = next(&best, &o);
        if (k.kind == NOP) continue;
        if (k.kind == PROP) {
            if (depth == 2 && in_mem && !strcmp(k.name, "reg")) continue;
            if (depth == 2 && in_chosen && !strcmp(k.name, from_lk[0])) continue;
            if (d_ts && depth == d_ts && !strcmp(k.name, "status")) continue;   /* without one, a device is on */
            if (d_panel && depth == d_panel && !strcmp(k.name, "compatible")) {   /* the panel's own first, then the old one */
                char two[512];
                size_t a = strlen(panel.is) + 1, z = strlen(panel.was) + 1;
                if (a + z > sizeof two) die("damaged device tree");
                memcpy(two, panel.is, a); memcpy(two + a, panel.was, z);
                prop(k.name, (val){(uint8_t *)two, (uint32_t)(a + z)});
                continue;
            }
            prop(k.name, k.v);
            continue;
        }
        if (k.kind == END && depth == 2 && in_rsv && log >= 0) {   /* as the last one in reserved-memory */
            int d = 0;
            for (uint32_t r = (uint32_t)log;;) {
                token c = next(&run, &r);
                if (c.kind == NOP) continue;
                if (c.kind == PROP) { prop(c.name, c.v); continue; }
                cell(c.kind);
                if (c.kind == BEGIN) { bytes(c.name, strlen(c.name) + 1); d++; }
                else if (c.kind != END) die("damaged device tree");
                else if (!--d) break;
            }
        }
        cell(k.kind);
        if (k.kind == BEGIN) {
            bytes(k.name, strlen(k.name) + 1);
            ++depth;
            if (was == at_panel) d_panel = depth;
            if (was == at_ts) d_ts = depth;
            if (depth != 2) continue;
            in_mem = is_memory(k.name) && !did_mem;
            in_chosen = !strcmp(k.name, "chosen");
            in_rsv = !strcmp(k.name, "reserved-memory");
            if (in_mem) { prop("reg", mem); did_mem = 1; }
            if (in_chosen) { if (extra.len) prop(from_lk[0], extra); did_chosen = 1; }
        } else if (k.kind == END) {
            if (depth == d_panel) d_panel = 0;
            if (depth == d_ts) d_ts = 0;
            if (depth-- == 2) in_mem = in_chosen = in_rsv = 0;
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
