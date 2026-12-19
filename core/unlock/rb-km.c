/* rb-km: open a vold key with the phone's own Keymaster, for RobustBoot's /data unlock (docs/UNLOCK.md).
 *
 * Built with the Android NDK (bionic, not RobustBoot's musl): it runs inside a read-only chroot of the installed
 * Android's own system and vendor, where it loads the vendor's legacy Keymaster module (hw/keystore.<board>.so)
 * and so talks to TrustZone the way the Android does. Nothing proprietary is part of RobustBoot.
 *
 *   rb-km probe                     the module: name, API version (no key used)
 *   rb-km info <keydir> [secret]    what the key is bound to (OS version, patch level): it reads only
 *   rb-km unwrap <keydir> [secret]  the key, in hex, on stdout (keep it in RAM)
 *   env RB_KM_OS=170000 RB_KM_PATCH=202611   Keymaster's configure() values: those of the installed Android, so
 *                                            its keys need no upgrade (rb-km never upgrades or writes a key)
 *   env RB_KM_MODULE=/vendor/lib64/hw/keystore.msm8937.so
 *
 * A key directory is vold's: keymaster_key_blob, encrypted_key (GCM nonce + ciphertext + tag), secdiscardable,
 * stretching (nopassword: no secret). The Keymaster application id is SHA-512 of the secdiscardable file
 * (personalised with a prefix) followed by the secret. */
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ---- libhardware and keymaster2 ABI (hardware/libhardware/include/hardware/{hardware,keymaster2}.h) ---- */
typedef struct hw_module_t hw_module_t;
typedef struct hw_device_t hw_device_t;
typedef struct { int (*open)(const hw_module_t *, const char *, hw_device_t **); } hw_module_methods_t;
struct hw_module_t {
    uint32_t tag;
    uint16_t module_api_version, hal_api_version;
    const char *id, *name, *author;
    hw_module_methods_t *methods;
    void *dso;
    uint64_t reserved[32 - 7];
};
struct hw_device_t {
    uint32_t tag, version;
    hw_module_t *module;
    uint64_t reserved[12];
    int (*close)(hw_device_t *);
};

typedef int32_t km_error;
typedef uint32_t km_tag;
typedef struct { const uint8_t *data; size_t len; } km_blob;
typedef struct { const uint8_t *key_material; size_t size; } km_key_blob;
typedef struct {
    km_tag tag;
    union { uint32_t enumerated; bool boolean; uint32_t integer; uint64_t long_integer; uint64_t date_time; km_blob blob; };
} km_param;
typedef struct { km_param *params; size_t length; } km_param_set;
typedef struct { km_param_set hw_enforced, sw_enforced; } km_characteristics;
typedef uint64_t km_op;

typedef struct km2 km2;
struct km2 {
    hw_device_t common;
    void *context;
    uint32_t flags;
    km_error (*configure)(const km2 *, const km_param_set *);
    km_error (*add_rng_entropy)(const km2 *, const uint8_t *, size_t);
    km_error (*generate_key)(const km2 *, const km_param_set *, km_key_blob *, km_characteristics *);
    km_error (*get_key_characteristics)(const km2 *, const km_key_blob *, const km_blob *client_id,
                                        const km_blob *app_data, km_characteristics *);
    km_error (*import_key)(const km2 *, const km_param_set *, int, const km_blob *, km_key_blob *, km_characteristics *);
    km_error (*export_key)(const km2 *, int, const km_key_blob *, const km_blob *, const km_blob *, km_blob *);
    km_error (*attest_key)(const km2 *, const km_key_blob *, const km_param_set *, void *);
    km_error (*upgrade_key)(const km2 *, const km_key_blob *, const km_param_set *, km_key_blob *);
    km_error (*delete_key)(const km2 *, const km_key_blob *);
    km_error (*delete_all_keys)(const km2 *);
    km_error (*begin)(const km2 *, int purpose, const km_key_blob *, const km_param_set *in, km_param_set *out, km_op *);
    km_error (*update)(const km2 *, km_op, const km_param_set *in, const km_blob *input, size_t *consumed,
                       km_param_set *out, km_blob *output);
    km_error (*finish)(const km2 *, km_op, const km_param_set *in, const km_blob *input, const km_blob *signature,
                       km_param_set *out, km_blob *output);
    km_error (*abort)(const km2 *, km_op);
};

/* keymaster1.h: Keymaster 1.0 modules (no configure(); OS version and patch level are not the module's business) */
typedef struct km1 km1;
struct km1 {
    hw_device_t common;
    uint32_t client_version, flags;
    void *context;
    void *km0[7];   /* generate_keypair ... verify_data: Keymaster 0.x */
    void *supported[6];   /* get_supported_algorithms ... get_supported_export_formats */
    km_error (*add_rng_entropy)(const km1 *, const uint8_t *, size_t);
    km_error (*generate_key)(const km1 *, const km_param_set *, km_key_blob *, km_characteristics **);
    km_error (*get_key_characteristics)(const km1 *, const km_key_blob *, const km_blob *client_id,
                                        const km_blob *app_data, km_characteristics **);
    km_error (*import_key)(const km1 *, const km_param_set *, int, const km_blob *, km_key_blob *, km_characteristics **);
    km_error (*export_key)(const km1 *, int, const km_key_blob *, const km_blob *, const km_blob *, km_blob *);
    km_error (*delete_key)(const km1 *, const km_key_blob *);
    km_error (*delete_all_keys)(const km1 *);
    km_error (*begin)(const km1 *, int purpose, const km_key_blob *, const km_param_set *in, km_param_set *out, km_op *);
    km_error (*update)(const km1 *, km_op, const km_param_set *in, const km_blob *input, size_t *consumed,
                       km_param_set *out, km_blob *output);
    km_error (*finish)(const km1 *, km_op, const km_param_set *in, const km_blob *signature, km_param_set *out,
                       km_blob *output);
    km_error (*abort)(const km1 *, km_op);
};

#define T_ENUM (1u << 28)
#define T_ENUM_REP (2u << 28)
#define T_UINT (3u << 28)
#define T_BYTES (9u << 28)
#define TAG_PURPOSE (T_ENUM_REP | 1)
#define TAG_ALGORITHM (T_ENUM | 2)
#define TAG_BLOCK_MODE (T_ENUM_REP | 4)
#define TAG_PADDING (T_ENUM_REP | 6)
#define TAG_APPLICATION_ID (T_BYTES | 601)
#define TAG_OS_VERSION (T_UINT | 705)
#define TAG_OS_PATCHLEVEL (T_UINT | 706)
#define TAG_NONCE (T_BYTES | 1001)
#define TAG_MAC_LENGTH (T_UINT | 1003)
#define PURPOSE_DECRYPT 1
#define MODE_GCM 32
#define PAD_NONE 1

/* ---- SHA-512 (FIPS 180-4) ---- */
static const uint64_t K512[80] = {
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538,
    0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe,
    0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235,
    0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5, 0x983e5152ee66dfab,
    0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
    0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed,
    0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218,
    0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8, 0x19a4c116b8d2d0c8, 0x1e376c085141ab53,
    0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373,
    0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c,
    0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6,
    0x113f9804bef90dae, 0x1b710b35131c471b, 0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc,
    0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817};
typedef struct { uint64_t h[8]; uint8_t buf[128]; size_t n; uint64_t total; } sha512;
static uint64_t ror(uint64_t x, int n) { return x >> n | x << (64 - n); }
static void sha512_block(sha512 *c, const uint8_t *p) {
    uint64_t w[80], a[8];
    for (int i = 0; i < 16; i++) { w[i] = 0; for (int j = 0; j < 8; j++) w[i] = w[i] << 8 | p[i * 8 + j]; }
    for (int i = 16; i < 80; i++) {
        uint64_t s0 = ror(w[i - 15], 1) ^ ror(w[i - 15], 8) ^ (w[i - 15] >> 7);
        uint64_t s1 = ror(w[i - 2], 19) ^ ror(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    memcpy(a, c->h, sizeof a);
    for (int i = 0; i < 80; i++) {
        uint64_t S1 = ror(a[4], 14) ^ ror(a[4], 18) ^ ror(a[4], 41), ch = (a[4] & a[5]) ^ (~a[4] & a[6]);
        uint64_t t1 = a[7] + S1 + ch + K512[i] + w[i];
        uint64_t S0 = ror(a[0], 28) ^ ror(a[0], 34) ^ ror(a[0], 39), mj = (a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]);
        uint64_t t2 = S0 + mj;
        memmove(a + 1, a, 7 * sizeof a[0]);
        a[4] += t1; a[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) c->h[i] += a[i];
}
static void sha512_init(sha512 *c) {
    static const uint64_t iv[8] = {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
                                   0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179};
    memcpy(c->h, iv, sizeof iv); c->n = 0; c->total = 0;
}
static void sha512_update(sha512 *c, const uint8_t *p, size_t len) {
    c->total += len;
    while (len) {
        size_t k = 128 - c->n < len ? 128 - c->n : len;
        memcpy(c->buf + c->n, p, k); c->n += k; p += k; len -= k;
        if (c->n == 128) { sha512_block(c, c->buf); c->n = 0; }
    }
}
static void sha512_final(sha512 *c, uint8_t out[64]) {
    uint64_t bits = c->total * 8;
    uint8_t pad = 0x80, z = 0, lenb[16] = {0};
    sha512_update(c, &pad, 1);
    while (c->n != 112) sha512_update(c, &z, 1);
    for (int i = 0; i < 8; i++) lenb[15 - i] = (uint8_t)(bits >> (8 * i));
    sha512_update(c, lenb, 16);
    for (int i = 0; i < 8; i++) for (int j = 0; j < 8; j++) out[i * 8 + j] = (uint8_t)(c->h[i] >> (56 - 8 * j));
}

/* ---- files ---- */
static uint8_t *slurp(const char *dir, const char *name, size_t *len) {
    char p[512];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    size_t cap = 4096, n = 0;
    uint8_t *b = malloc(cap);
    ssize_t r;
    while (b && (r = read(fd, b + n, cap - n)) > 0) {
        n += (size_t)r;
        if (n == cap) { cap *= 2; b = realloc(b, cap); }
    }
    close(fd);
    *len = n;
    return b;
}
static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static const km2 *km;
static const km1 *km_1;
static int km_api;
static int open_km(void) {
    const char *path = getenv("RB_KM_MODULE");
    char found[256] = "";
    if (!path) {   /* the board's legacy Keymaster module */
        DIR *d = opendir("/vendor/lib64/hw");
        struct dirent *e;
        while (d && (e = readdir(d)))
            if (!strncmp(e->d_name, "keystore.", 9) && strstr(e->d_name, ".so"))
                snprintf(found, sizeof found, "/vendor/lib64/hw/%s", e->d_name);
        if (d) closedir(d);
        path = found;
    }
    void *so = dlopen(path, RTLD_NOW);
    if (!so) { fprintf(stderr, "rb-km: %s: %s\n", path, dlerror()); return -1; }
    hw_module_t *m = dlsym(so, "HMI");
    if (!m) { fprintf(stderr, "rb-km: %s has no HMI\n", path); return -1; }
    fprintf(stderr, "rb-km: module %s \"%s\" by %s, module API %u.%u\n", path, m->name, m->author,
            m->module_api_version >> 8, m->module_api_version & 255);
    km_api = m->module_api_version >> 8;
    if (km_api != 1 && km_api != 2) { fprintf(stderr, "rb-km: Keymaster module API %d is not handled\n", km_api); return -1; }
    hw_device_t *dev = NULL;
    int r = m->methods->open(m, "keymaster", &dev);   /* KEYSTORE_KEYMASTER */
    if (r || !dev) { fprintf(stderr, "rb-km: open: %d\n", r); return -1; }
    km = (const km2 *)dev;
    km_1 = (const km1 *)dev;
    fprintf(stderr, "rb-km: device version %u, flags 0x%x\n", dev->version, km_api == 1 ? km_1->flags : km->flags);
    return 0;
}
static int configure(void) {
    if (km_api == 1) return 0;   /* Keymaster 1.0 has no configure() */
    const char *os = getenv("RB_KM_OS"), *pl = getenv("RB_KM_PATCH");
    if (!os || !pl) { fprintf(stderr, "rb-km: RB_KM_OS and RB_KM_PATCH are needed (the installed Android's)\n"); return -1; }
    km_param p[2] = {{.tag = TAG_OS_VERSION, .integer = (uint32_t)strtoul(os, NULL, 10)},
                     {.tag = TAG_OS_PATCHLEVEL, .integer = (uint32_t)strtoul(pl, NULL, 10)}};
    km_param_set s = {p, 2};
    km_error e = km->configure(km, &s);
    fprintf(stderr, "rb-km: configure os %s patch %s: %d\n", os, pl, e);
    return 0;   /* a second configure in one power cycle may be refused: the first one stays */
}

struct key { uint8_t *blob, *enc; size_t blob_len, enc_len; uint8_t appid[64 + 256]; size_t appid_len; };
static int load_key(const char *dir, const char *secret_hex, struct key *k) {
    size_t sd_len, st_len = 0;
    k->blob = slurp(dir, "keymaster_key_blob", &k->blob_len);
    k->enc = slurp(dir, "encrypted_key", &k->enc_len);
    uint8_t *sd = slurp(dir, "secdiscardable", &sd_len);
    uint8_t *st = slurp(dir, "stretching", &st_len);
    if (!k->blob || !k->enc || !sd) { fprintf(stderr, "rb-km: %s: not a vold key directory\n", dir); return -1; }
    if (st && !(st_len >= 10 && !memcmp(st, "nopassword", 10)) && !(st_len >= 4 && !memcmp(st, "none", 4))) {
        fprintf(stderr, "rb-km: stretching \"%.*s\" is not handled\n", (int)st_len, st); return -1;
    }
    /* keystore2's KeyMint-over-Keymaster layer marks its blobs with a prefix: Keymaster wants the blob itself */
    if (k->blob_len > 8 && !memcmp(k->blob, "pKMblob\0", 8)) {
        fprintf(stderr, "rb-km: blob has keystore2's pKMblob prefix: removed\n");
        memmove(k->blob, k->blob + 8, k->blob_len - 8); k->blob_len -= 8;
    }
    uint8_t prefix[128] = "Android secdiscardable SHA512";
    sha512 c;
    sha512_init(&c);
    sha512_update(&c, prefix, sizeof prefix);
    sha512_update(&c, sd, sd_len);
    sha512_final(&c, k->appid);
    k->appid_len = 64;
    for (const char *h = secret_hex; h && h[0] && h[1] && k->appid_len < sizeof k->appid; h += 2)
        k->appid[k->appid_len++] = (uint8_t)(hexval(h[0]) << 4 | hexval(h[1]));
    fprintf(stderr, "rb-km: key blob %zu bytes, encrypted key %zu bytes\n", k->blob_len, k->enc_len);
    return 0;
}

static void print_params(const char *what, const km_param_set *s) {
    for (size_t i = 0; i < s->length; i++) {
        const km_param *p = &s->params[i];
        uint32_t type = p->tag & 0xf0000000u, id = p->tag & 0x0fffffffu;
        if (type == T_BYTES || type == (8u << 28)) fprintf(stderr, "  %s tag %u: %zu bytes\n", what, id, p->blob.len);
        else if (type == (5u << 28) || type == (6u << 28) || type == (10u << 28)) fprintf(stderr, "  %s tag %u: %llu\n", what, id, (unsigned long long)p->long_integer);
        else fprintf(stderr, "  %s tag %u: %u\n", what, id, p->integer);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: rb-km probe | info <keydir> [secret] | unwrap <keydir> [secret]\n"); return 2; }
    if (open_km()) return 1;
    if (!strcmp(argv[1], "probe")) {   /* what the module supports: also checks the function table */
        if (km_api != 1) return 0;
        typedef km_error (*algs_fn)(const km1 *, uint32_t **, size_t *);
        typedef km_error (*modes_fn)(const km1 *, uint32_t, int, uint32_t **, size_t *);
        uint32_t *a = NULL, *mo = NULL;
        size_t na = 0, nm = 0;
        km_error e = ((algs_fn)km_1->supported[0])(km_1, &a, &na);
        fprintf(stderr, "rb-km: algorithms (%d):", e);
        for (size_t i = 0; i < na; i++) fprintf(stderr, " %u", a[i]);
        e = ((modes_fn)km_1->supported[1])(km_1, 32, PURPOSE_DECRYPT, &mo, &nm);
        fprintf(stderr, "\nrb-km: AES decrypt block modes (%d):", e);
        for (size_t i = 0; i < nm; i++) fprintf(stderr, " %u", mo[i]);
        fprintf(stderr, "\n");
        return 0;
    }
    if (!strcmp(argv[1], "gentest") && km_api == 1) {   /* throwaway keys (never stored): which parameters it takes */
        for (int v = 0; v < 4; v++) {
            km_param g[8] = {{.tag = TAG_ALGORITHM, .enumerated = 32}, {.tag = T_UINT | 3, .integer = 256},
                             {.tag = TAG_PURPOSE, .enumerated = 0}, {.tag = TAG_PURPOSE, .enumerated = 1},
                             {.tag = TAG_BLOCK_MODE, .enumerated = MODE_GCM}, {.tag = TAG_PADDING, .enumerated = PAD_NONE},
                             {.tag = (7u << 28) | 503, .boolean = true}, {.tag = T_UINT | 8, .integer = 128}};
            size_t n = v == 0 ? 7 : v == 1 ? 8 : v == 2 ? 4 : 2;
            km_param_set gs = {g, n};
            km_key_blob nb = {0};
            km_characteristics *ch = NULL;
            km_error e = km_1->generate_key(km_1, &gs, &nb, &ch);
            fprintf(stderr, "rb-km: generate with %zu params: %d (blob %zu bytes)\n", n, e, nb.size);
        }
        return 0;
    }
    if (!strcmp(argv[1], "timetest") && argc > 2 && km_api == 1) {   /* a throwaway key (never stored) made "at" argv[2] ms */
        km_param g[7] = {{.tag = TAG_ALGORITHM, .enumerated = 32}, {.tag = T_UINT | 3, .integer = 256},
                         {.tag = TAG_BLOCK_MODE, .enumerated = MODE_GCM}, {.tag = TAG_PADDING, .enumerated = PAD_NONE},
                         {.tag = T_UINT | 8, .integer = 128}, {.tag = (7u << 28) | 503, .boolean = true},
                         {.tag = (6u << 28) | 701, .date_time = strtoull(argv[2], NULL, 10)}};
        km_param_set gs = {g, strtoull(argv[2], NULL, 10) ? 7 : 6};   /* 0: no creation date */
        km_key_blob nb = {0};
        km_characteristics *ch = NULL;
        km_error e = km_1->generate_key(km_1, &gs, &nb, &ch);
        fprintf(stderr, "rb-km: generate (created %s): %d\n", argv[2], e);
        if (e) return 1;
        km_param in[4] = {{.tag = TAG_BLOCK_MODE, .enumerated = MODE_GCM}, {.tag = TAG_MAC_LENGTH, .integer = 128},
                          {.tag = TAG_PADDING, .enumerated = PAD_NONE}, {.tag = TAG_PURPOSE, .enumerated = 0}};
        km_param_set ins = {in, 3}, outs = {0};
        km_op op = 0;
        e = km_1->begin(km_1, 0 /* encrypt */, &nb, &ins, &outs, &op);
        fprintf(stderr, "rb-km: begin with it: %d\n", e);
        if (!e) km_1->abort(km_1, op);
        return 0;
    }
    if (argc < 3) return 2;
    if (configure()) return 1;
    struct key k;
    if (load_key(argv[2], argc > 3 ? argv[3] : NULL, &k)) return 1;
    km_key_blob kb = {k.blob, k.blob_len};
    km_blob app = {k.appid, k.appid_len};
    if (!strcmp(argv[1], "info")) {
        km_characteristics ch = {{0}, {0}}, *chp = &ch;
        km_error e = km_api == 1 ? km_1->get_key_characteristics(km_1, &kb, &app, NULL, &chp)
                                 : km->get_key_characteristics(km, &kb, &app, NULL, &ch);
        fprintf(stderr, "rb-km: characteristics: %d\n", e);
        if (e) return 1;
        print_params("hw", &chp->hw_enforced);
        print_params("sw", &chp->sw_enforced);
        return 0;
    }
    if (!strcmp(argv[1], "unwrap")) {
        if (k.enc_len < 12 + 16) { fprintf(stderr, "rb-km: encrypted key too short\n"); return 1; }
        km_param in[5] = {{.tag = TAG_BLOCK_MODE, .enumerated = MODE_GCM}, {.tag = TAG_MAC_LENGTH, .integer = 128},
                          {.tag = TAG_PADDING, .enumerated = PAD_NONE}, {.tag = TAG_APPLICATION_ID, .blob = app},
                          {.tag = TAG_NONCE, .blob = {k.enc, 12}}};
        km_param_set ins = {in, 5}, outs = {0};
        km_op op = 0;
        km_error e = km_api == 1 ? km_1->begin(km_1, PURPOSE_DECRYPT, &kb, &ins, &outs, &op)
                                 : km->begin(km, PURPOSE_DECRYPT, &kb, &ins, &outs, &op);
        if (e) {
            fprintf(stderr, "rb-km: begin: %d%s\n", e, e == -62 ? " (the key needs an upgrade: other OS version or patch level)" : "");
            return 1;
        }
        uint8_t *plain = malloc(k.enc_len);
        size_t pn = 0, off = 12;
        while (off < k.enc_len) {
            km_blob inb = {k.enc + off, k.enc_len - off}, outb = {0};
            size_t used = 0;
            km_param_set o2 = {0};
            e = km_api == 1 ? km_1->update(km_1, op, NULL, &inb, &used, &o2, &outb)
                            : km->update(km, op, NULL, &inb, &used, &o2, &outb);
            if (e) {
                fprintf(stderr, "rb-km: update: %d\n", e);
                if (km_api == 1) km_1->abort(km_1, op); else km->abort(km, op);
                return 1;
            }
            if (outb.len) { memcpy(plain + pn, outb.data, outb.len); pn += outb.len; }
            if (!used) break;
            off += used;
        }
        km_blob fin = {0};
        km_param_set o3 = {0};
        e = km_api == 1 ? km_1->finish(km_1, op, NULL, NULL, &o3, &fin) : km->finish(km, op, NULL, NULL, NULL, &o3, &fin);
        if (e) { fprintf(stderr, "rb-km: finish: %d (wrong key or secret)\n", e); return 1; }
        if (fin.len) { memcpy(plain + pn, fin.data, fin.len); pn += fin.len; }
        for (size_t i = 0; i < pn; i++) printf("%02x", plain[i]);
        printf("\n");
        memset(plain, 0, pn);
        fprintf(stderr, "rb-km: key %zu bytes\n", pn);
        return 0;
    }
    return 2;
}
