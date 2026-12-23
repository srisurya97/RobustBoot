/* rb-writeback <command> [args]: runs it with fsync, fdatasync, sync, syncfs and sync_file_range answering "done" at once.
 * An Android installer (block_image_update) forces every 4 MiB onto the storage and waits before it unpacks the next: the
 * processor and the eMMC take turns. With this the kernel writes in the background while it unpacks. Whoever uses it has to
 * flush at the end and check that (rb-do.sh, flush_checked). A seccomp filter, because installers are static programs, 32
 * or 64 bit; without seccomp in the kernel the command just runs as it is. */
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <unistd.h>

#ifndef SECCOMP_RET_ERRNO
#define SECCOMP_RET_ERRNO 0x00050000U
#endif
#define LOAD(f) BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, f))
#define IS(v, yes, no) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, v, yes, no)

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: rb-writeback <command> [args]\n"); return 2; }
    struct sock_filter f[] = {
        LOAD(arch),
        IS(AUDIT_ARCH_AARCH64, 0, 7),
        LOAD(nr),
        IS(82, 13, 0), IS(83, 12, 0), IS(81, 11, 0), IS(267, 10, 0), IS(84, 9, 0),   /* fsync fdatasync sync syncfs s_f_range */
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        IS(AUDIT_ARCH_ARM, 0, 6),
        LOAD(nr),
        IS(118, 5, 0), IS(148, 4, 0), IS(36, 3, 0), IS(373, 2, 0), IS(341, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO),   /* errno 0: the call is not made and returns 0 */
    };
    struct sock_fprog p = {sizeof f / sizeof *f, f};
    if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &p)) perror("rb-writeback: no filter");
    execvp(argv[1], argv + 1);
    perror(argv[1]);
    return 127;
}
