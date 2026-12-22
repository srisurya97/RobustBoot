/* rb-sp: from Android's synthetic password blob to the user's file key (CE).
 * It runs in the chroot and computes with the installed Android's own libcrypto; the one step that needs TrustZone
 * (the outer AES-GCM of the blob, with the key keystore2 keeps for LockSettings) is rb-km gcm.
 *   rb-sp ce <spblob dir> <protector id> <outer plaintext> <CE key dir> <out file> [stretched credential]
 *   rb-sp stretch <.pwd file> <stretched out> <Gatekeeper password out>     the PIN or password comes on stdin
 * Follows AOSP: SyntheticPasswordManager.java, SyntheticPasswordCrypto.java, SP800Derive.java, vold KeyStorage.cpp.
 *   stretched = scrypt(PIN or password, salt, N, r, p of .pwd, 32 bytes); no screen lock: "default-password" padded to 32
 *   Gatekeeper password = H("user-gk-authentication", stretched)
 *   protector secret = stretched || H("secdiscardable-transform", <id>.secdis)
 *   synthetic password = AES-GCM(H("application-id", protector secret)[0:32], outer plaintext)
 *   file-key secret = SP800Derive(synthetic password, "fbe-key", ...) (blob version 3), H("fbe-key", sp) (before)
 *   CE key = AES-GCM(H("Android key wrapping key generation SHA512", secret)[0:32], encrypted_key)
 * with H(p, data...) = SHA-512(p padded with zeros to 128 bytes || data...). Nothing secret is printed.
 * Build: aarch64-linux-android30-clang -O2 -Wall -o rb-sp rb-sp.c -ldl */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct { uint8_t b[32768]; size_t n; } buf;
static uint8_t *(*sha512)(const uint8_t *, size_t, uint8_t *);
static uint8_t *(*hmac)(const void *, const void *, size_t, const uint8_t *, size_t, uint8_t *, unsigned *);
static const void *(*evp_sha256)(void), *(*aes_gcm)(void);
static void *(*ctx_new)(void);
static void (*ctx_free)(void *);
static int (*dec_init)(void *, const void *, void *, const uint8_t *, const uint8_t *);
static int (*dec_update)(void *, uint8_t *, int *, const uint8_t *, int);
static int (*dec_final)(void *, uint8_t *, int *);
static int (*ctrl)(void *, int, int, void *);
static int (*scrypt)(const char *, size_t, const uint8_t *, size_t, uint64_t, uint64_t, uint64_t, size_t, uint8_t *, size_t);

static int fail(const char *m) { fprintf(stderr, "rb-sp: %s\n", m); return 1; }
static int load(void) {
    void *l = dlopen("/system/lib64/libcrypto.so", RTLD_NOW);
    if (!l) l = dlopen("libcrypto.so", RTLD_NOW);
    if (!l) return fail(dlerror());
#define F(v, n) if (!(*(void **)&v = dlsym(l, n))) return fail(n " is not in libcrypto")
    F(sha512, "SHA512"); F(hmac, "HMAC"); F(evp_sha256, "EVP_sha256"); F(aes_gcm, "EVP_aes_256_gcm");
    F(ctx_new, "EVP_CIPHER_CTX_new"); F(ctx_free, "EVP_CIPHER_CTX_free"); F(dec_init, "EVP_DecryptInit_ex");
    F(dec_update, "EVP_DecryptUpdate"); F(dec_final, "EVP_DecryptFinal_ex"); F(ctrl, "EVP_CIPHER_CTX_ctrl");
    F(scrypt, "EVP_PBE_scrypt");
    return 0;
}
static int slurp(buf *o, const char *dir, const char *name) {
    char p[512];
    snprintf(p, sizeof p, name ? "%s/%s" : "%s", dir, name);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? -1 : read(fd, o->b, sizeof o->b);
    if (fd >= 0) close(fd);
    if (n <= 0 || n == (ssize_t)sizeof o->b) { fprintf(stderr, "rb-sp: cannot read %s\n", p); return 1; }
    o->n = (size_t)n;
    return 0;
}
static void put(buf *o, const void *d, size_t n) { memcpy(o->b + o->n, d, n); o->n += n; }
static void H(const char *prefix, const void *d, size_t n, uint8_t out[64]) {
    static buf t;
    memset(t.b, 0, 128); memcpy(t.b, prefix, strlen(prefix)); t.n = 128;
    put(&t, d, n);
    sha512(t.b, t.n, out);
    memset(&t, 0, sizeof t);
}
static int gcm(const uint8_t *key, const buf *in, buf *out) {   /* iv(12) | ciphertext | tag(16) */
    if (in->n < 28) return 1;
    int l = 0, l2 = 0, n = (int)in->n - 28;
    uint8_t tag[16];
    memcpy(tag, in->b + 12 + n, 16);
    void *c = ctx_new();
    int ok = dec_init(c, aes_gcm(), NULL, key, in->b) == 1 && dec_update(c, out->b, &l, in->b + 12, n) == 1 &&
             ctrl(c, 0x11 /* EVP_CTRL_GCM_SET_TAG */, 16, tag) == 1 && dec_final(c, out->b + l, &l2) == 1;
    ctx_free(c);
    out->n = (size_t)(l + l2);
    return !ok;
}

static int save(const char *p, const void *d, size_t n) {
    umask(077);
    int o = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    int ok = o >= 0 && write(o, d, n) == (ssize_t)n;
    if (o >= 0) close(o);
    return ok ? 0 : fail("cannot write the output file");
}
static int stretch(const char *pwd, const char *out, const char *gkout) {
    static buf b;
    char c[256];
    uint8_t s[32], h[64];
    if (load() || slurp(&b, pwd, NULL)) return 1;
    size_t n = fread(c, 1, sizeof c, stdin);
    while (n && (c[n - 1] == '\n' || c[n - 1] == '\r')) n--;
    uint32_t sl = b.n < 15 ? 999 : (uint32_t)b.b[7] << 24 | b.b[8] << 16 | b.b[9] << 8 | b.b[10];
    if (!n || n == sizeof c) return fail("no credential");
    if (sl > 64 || 15 + sl > b.n || b.b[4] > 20 || b.b[5] > 8 || b.b[6] > 8) return fail("password data of an unknown layout");
    int ok = scrypt(c, n, b.b + 11, sl, 1ull << b.b[4], 1ull << b.b[5], 1ull << b.b[6], 256u << 20, s, 32);
    memset(c, 0, sizeof c);
    if (ok != 1) return fail("scrypt");
    H("user-gk-authentication", s, 32, h);
    int bad = save(out, s, 32) || save(gkout, h, 64);
    memset(s, 0, 32); memset(h, 0, 64);
    return bad;
}

int main(int argc, char **argv) {
    if (argc == 5 && !strcmp(argv[1], "stretch")) return stretch(argv[2], argv[3], argv[4]);
    if (argc < 7 || argc > 8 || strcmp(argv[1], "ce")) return fail("usage: rb-sp ce <spblob dir> <id> <outer> <CE key dir> <out> [stretched]"), 2;
    static buf blob, sec, dis, outer, sp, enc, ce;
    uint8_t h[64], k[64];
    char f[80];
    if (load()) return 1;
    snprintf(f, sizeof f, "%s.pwd", argv[3]);
    char p[512]; snprintf(p, sizeof p, "%s/%s", argv[2], f);
    if (!access(p, F_OK) && argc < 8) return fail("this user has a screen lock: its credential is needed");
    snprintf(f, sizeof f, "%s.spblob", argv[3]);
    if (slurp(&blob, argv[2], f)) return 1;
    if (blob.n < 3 || blob.b[0] < 2 || blob.b[0] > 3 || blob.b[1] != 0) return fail("synthetic password blob of an unknown version or type");
    snprintf(f, sizeof f, "%s.secdis", argv[3]);
    if (slurp(&dis, argv[2], f) || slurp(&outer, argv[4], NULL) || slurp(&enc, argv[5], "encrypted_key")) return 1;

    if (argc == 8) { if (slurp(&sec, argv[7], NULL) || sec.n != 32) return fail("bad stretched credential"); }
    else { memcpy(sec.b, "default-password", 16); sec.n = 32; }
    H("secdiscardable-transform", dis.b, dis.n, h); put(&sec, h, 64);
    H("application-id", sec.b, sec.n, k);
    if (gcm(k, &outer, &sp)) return fail("the synthetic password did not open (is there a screen lock?)");
    if (blob.b[0] == 3) {
        static const char label[] = "fbe-key", ctx[] = "android-synthetic-password-personalization-context";
        uint8_t m[128] = {0, 0, 0, 1};
        size_t n = 4, cl = sizeof ctx - 1; unsigned hl = 0; uint32_t cb = (uint32_t)cl * 8;
        memcpy(m + n, label, 7); n += 8;                       /* the label and a zero byte */
        memcpy(m + n, ctx, cl); n += cl;
        m[n++] = (uint8_t)(cb >> 24); m[n++] = (uint8_t)(cb >> 16); m[n++] = (uint8_t)(cb >> 8); m[n++] = (uint8_t)cb;
        m[n++] = 0; m[n++] = 0; m[n++] = 1; m[n++] = 0;        /* 256 output bits */
        if (!hmac(evp_sha256(), sp.b, sp.n, m, n, h, &hl) || hl != 32) return fail("HMAC");
        H("Android key wrapping key generation SHA512", h, 32, k);
    } else {
        H("fbe-key", sp.b, sp.n, h);
        H("Android key wrapping key generation SHA512", h, 64, k);
    }
    int bad = gcm(k, &enc, &ce) || ce.n != 64;
    memset(&sp, 0, sizeof sp); memset(&sec, 0, sizeof sec); memset(&outer, 0, sizeof outer); memset(h, 0, 64); memset(k, 0, 64);
    if (bad) return fail("the CE key did not open");
    int w = save(argv[6], ce.b, 64);
    memset(&ce, 0, sizeof ce);
    return w;
}
