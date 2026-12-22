/* rb-fskey: Android file-based encryption keys (fscrypt v2 policies), given to the kernel as vold does. The key comes
 * from a file and is never printed; its identifier (public: it is in every encrypted folder's policy) is.
 *   rb-fskey add <mount point> <64-byte key file>     prints the key's identifier
 *   rb-fskey policy <folder>                          prints the identifier of the key a folder needs
 * Build: aarch64-linux-android30-clang -static -O2 -Wall -o rb-fskey rb-fskey.c */
#include <errno.h>
#include <fcntl.h>
#include <linux/fscrypt.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static void wipe(void *p, size_t n) { volatile char *c = p; while (n--) *c++ = 0; }
static void show(const unsigned char *id) { for (int i = 0; i < 16; i++) printf("%02x", id[i]); printf("\n"); }
static int die(const char *what) { fprintf(stderr, "rb-fskey: %s: %s\n", what, strerror(errno)); return 1; }

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "add")) {
        union { struct fscrypt_add_key_arg a; unsigned char raw[sizeof(struct fscrypt_add_key_arg) + 65]; } u;
        wipe(&u, sizeof u);
        int k = open(argv[3], O_RDONLY | O_CLOEXEC), d = open(argv[2], O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (d < 0) return die(argv[2]);
        ssize_t n = k < 0 ? -1 : read(k, u.a.raw, 65);
        if (n != 64) { wipe(&u, sizeof u); fprintf(stderr, "rb-fskey: the key file does not hold 64 bytes\n"); return 1; }
        u.a.key_spec.type = FSCRYPT_KEY_SPEC_TYPE_IDENTIFIER;
        u.a.raw_size = 64;
        int r = ioctl(d, FS_IOC_ADD_ENCRYPTION_KEY, &u.a), e = errno;
        wipe(u.a.raw, 64);
        if (r) { errno = e; return die("add key"); }
        show(u.a.key_spec.u.identifier);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "policy")) {
        struct fscrypt_get_policy_ex_arg p = {.policy_size = sizeof p.policy};
        int d = open(argv[2], O_RDONLY | O_CLOEXEC);
        if (d < 0 || ioctl(d, FS_IOC_GET_ENCRYPTION_POLICY_EX, &p)) return die(argv[2]);
        if (p.policy.version != FSCRYPT_POLICY_V2) { fprintf(stderr, "rb-fskey: %s: not a v2 policy\n", argv[2]); return 1; }
        show(p.policy.v2.master_key_identifier);
        return 0;
    }
    fprintf(stderr, "usage: rb-fskey add <mount point> <key file> | policy <folder>\n");
    return 2;
}
