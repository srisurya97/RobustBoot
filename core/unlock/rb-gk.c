/* rb-gk: ask the phone's own Gatekeeper (TrustZone) whether a screen lock credential is right, as LockSettings does,
 * through the vendor's gatekeeper module. Wrong tries count in TrustZone, which then makes everyone wait.
 *   rb-gk verify <uid> <.pwd file> <64-byte stretched password file> <auth token out>
 * Exit: 0 right (the token is written), 3 wrong, 4 wait ("wait <seconds>" on stdout), else an error.
 * Build: aarch64-linux-android30-clang -O2 -Wall -o rb-gk rb-gk.c -ldl */
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* hardware/libhardware: hardware.h, gatekeeper.h */
struct hw_module;
typedef struct { uint32_t tag, version; struct hw_module *module; uint64_t reserved[12]; int (*close)(void *); } hw_device;
typedef struct hw_module { uint32_t tag; uint16_t module_api, hal_api; const char *id, *name, *author;
    struct { int (*open)(const struct hw_module *, const char *, hw_device **); } *methods; } hw_module;
typedef struct gk { hw_device common; void *enroll;
    int (*verify)(const struct gk *, uint32_t uid, uint64_t challenge, const uint8_t *handle, uint32_t handle_len,
                  const uint8_t *pw, uint32_t pw_len, uint8_t **token, uint32_t *token_len, bool *reenroll); } gk;

static int slurp(const char *p, uint8_t *b, size_t max) {
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? -1 : read(fd, b, max);
    if (fd >= 0) close(fd);
    if (n <= 0) fprintf(stderr, "rb-gk: cannot read %s\n", p);
    return (int)n;
}
static uint32_t be32(const uint8_t *b) { return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }

int main(int argc, char **argv) {
    if (argc != 6 || strcmp(argv[1], "verify")) { fprintf(stderr, "usage: rb-gk verify <uid> <pwd> <password> <token>\n"); return 2; }
    uint8_t pwd[1024], pw[65];
    int n = slurp(argv[3], pwd, sizeof pwd), pl = slurp(argv[4], pw, sizeof pw);
    /* PasswordData: type(4) logN logR logP salt length(4) salt, handle length(4) handle, PIN length(4) */
    if (n < 15 || pl != 64) return 2;
    uint32_t sl = be32(pwd + 7);
    if (sl > 64 || 15 + sl > (uint32_t)n) { fprintf(stderr, "rb-gk: password data of an unknown layout\n"); return 2; }
    uint32_t hl = be32(pwd + 11 + sl);
    if (!hl || hl > 512 || 15 + sl + hl > (uint32_t)n) { fprintf(stderr, "rb-gk: no Gatekeeper handle\n"); return 2; }

    char path[300] = "";
    DIR *d = opendir("/vendor/lib64/hw");
    for (struct dirent *e; d && (e = readdir(d));)
        if (!strncmp(e->d_name, "gatekeeper.", 11) && strstr(e->d_name, ".so")) snprintf(path, sizeof path, "/vendor/lib64/hw/%s", e->d_name);
    if (d) closedir(d);
    void *so = path[0] ? dlopen(path, RTLD_NOW) : NULL;
    hw_module *m = so ? dlsym(so, "HMI") : NULL;
    hw_device *dev = NULL;
    if (!m || m->methods->open(m, "gatekeeper", &dev) || !dev) { fprintf(stderr, "rb-gk: no usable gatekeeper module (%s)\n", so ? path : dlerror()); return 2; }
    const gk *g = (const gk *)dev;
    uint8_t *tok = NULL; uint32_t tl = 0; bool again = false;
    int r = g->verify(g, (uint32_t)strtoul(argv[2], NULL, 10), 0, pwd + 15 + sl, hl, pw, 64, &tok, &tl, &again);
    memset(pw, 0, sizeof pw);
    if (r > 0) { printf("wait %d\n", (r + 999) / 1000); return 4; }
    if (r < 0) { fprintf(stderr, "rb-gk: refused (%d)\n", r); return 3; }
    if (tl != 69) { fprintf(stderr, "rb-gk: auth token of %u bytes\n", tl); return 2; }
    umask(077);
    int o = open(argv[5], O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    return o >= 0 && write(o, tok, tl) == (ssize_t)tl ? 0 : 2;
}
