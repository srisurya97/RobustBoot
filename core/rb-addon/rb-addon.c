/* rb-addon: runs a plugin in a locked room (docs/design/ADDONS.md). The program is not trusted, signed or not.
 *   rb-addon <id> <image> <program> <rights> <memory MiB> <frame file> <folder file> [arguments]
 * image: an EROFS image, already checked by rb-addon.sh. folder file: one line, the folder the user gave it for downloads.
 * What it sees, by the kernel:
 *   files     a root of its own: /app (the image, read-only), /tmp (in memory), /run/frame (its picture), /downloads, a small
 *             /dev and /proc. No storage, no partition, no key is there; the other mounts are taken out of its view
 *   rights    an own range of user ids that owns nothing here. It is "root" only in its own room, so it can lock parts of itself in further
 *   report    only with "report": /report, what core/scripts/rb-report.sh collected, read-only
 *   network   only with "network"; it cannot be reached from outside
 *   memory    a limit of its own, and a limit of processes
 *   calls     those that change the kernel, the clock or other programs are refused
 * If a step fails it does not run at all. This program stays outside and waits: SIGUSR1 takes /downloads away (a storage is to
 * be unmounted), SIGUSR2 puts the folder in the folder file there; it says "closed" or "opened <0|1>" on standard output. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/loop.h>
#include <linux/mount.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <grp.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* sys/mount.h and linux/mount.h do not go together everywhere */
extern int mount(const char *, const char *, const char *, unsigned long, const void *);
extern int umount2(const char *, int);
#ifndef MNT_DETACH
#define MNT_DETACH 2
#endif
#define ROOM "/tmp/.rb-addon-room"
#define IDS 0x10000000u        /* plugins' user ids: from here, 65536 for each */

static void die(const char *what) { fprintf(stderr, "rb-addon: not started: %s: %s\n", what, strerror(errno)); _exit(9); }
#define DO(x) do { if (x) die(#x); } while (0)

static bool put(const char *path, const char *s) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    bool ok = write(fd, s, strlen(s)) == (ssize_t)strlen(s);
    close(fd);
    return ok;
}
static char *text_of(const char *path, char *s, size_t n) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t k = fd < 0 ? -1 : read(fd, s, n - 1);
    if (fd >= 0) close(fd);
    s[k > 0 ? k : 0] = 0;
    return s;
}
static bool has(const char *rights, const char *w) {
    size_t n = strlen(w);
    for (const char *p = rights; (p = strstr(p, w)); p += n) if ((p == rights || p[-1] == ',') && (!p[n] || p[n] == ',')) return true;
    return false;
}

/* Before Linux 5.12 a folder cannot be handed over with ids of its own. There it goes through a small shared mount (GATE), of
 * which the room has a copy that only receives: a folder bound onto it outside appears inside, and goes when it goes there. */
static char GATE[80];             /* empty: not needed (a newer kernel), or no right to downloads */
#define MEDIA 1023                /* Android's id for the files of its shared storage (media_rw) */
static bool gate_open;
static bool old_kernel(void) { return syscall(SYS_mount_setattr, -1, "", 0, NULL, 0) && errno == ENOSYS; }

/* ---- inside ---- */
static void image_mount(const char *img, const char *at) {
    int ctl = open("/dev/loop-control", O_RDWR | O_CLOEXEC), f = open(img, O_RDONLY | O_CLOEXEC);
    DO(ctl < 0 || f < 0);
    for (int i = 0; i < 16; i++) {
        char dev[32];
        int k = ioctl(ctl, LOOP_CTL_GET_FREE), l = -1;
        DO(k < 0);
        for (int j = 0; j < 2 && l < 0; j++) { snprintf(dev, sizeof dev, j ? "/dev/block/loop%d" : "/dev/loop%d", k); l = open(dev, O_RDONLY | O_CLOEXEC); }
        DO(l < 0);
        struct loop_config c = {.fd = (uint32_t)f, .info = {.lo_flags = LO_FLAGS_READ_ONLY | LO_FLAGS_AUTOCLEAR}};
        if (ioctl(l, LOOP_CONFIGURE, &c)) { close(l); if (errno == EBUSY) continue; die("LOOP_CONFIGURE"); }
        DO(mount(dev, at, "erofs", MS_RDONLY | MS_NOSUID | MS_NODEV, NULL));
        close(l); close(f); close(ctl);
        unlink(img);     /* the copy in memory; it lives as long as it is mounted */
        return;
    }
    errno = EBUSY; die("no free loop device");
}
static void node(const char *name, int ma, int mi) {
    char p[64]; snprintf(p, sizeof p, "dev/%s", name);
    DO(mknod(p, S_IFCHR | 0666, makedev((unsigned)ma, (unsigned)mi)) || chmod(p, 0666));
}
static void copy_text(const char *from, const char *to) {   /* a small file: resolv.conf, hosts */
    static char s[65536];
    int fd = open(to, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    text_of(from, s, sizeof s);
    if (fd >= 0) { if (write(fd, s, strlen(s)) < 0) {} close(fd); }
}
/* the room, put over the old root; then every other mount is let go, so that none of them is kept busy from in here */
static void room(const char *img, const char *frame, bool net, bool report) {
    static char line[4096], *at[1024];
    int n = 0;
    umask(022);              /* whoever starts this may have a stricter one: the plugin could not enter its own folders */
    DO(mount(NULL, "/", NULL, MS_REC | (*GATE ? MS_SLAVE : MS_PRIVATE), NULL));
    FILE *mi = fopen("/proc/self/mountinfo", "re");
    DO(!mi);
    while (n < 1024 && fgets(line, sizeof line, mi)) {
        char p[2048];
        if (sscanf(line, "%*s %*s %*s %*s %2047s", p) != 1 || !strcmp(p, "/")) continue;
        char *o = at[n++] = strdup(p);
        for (char *i = o; *i; i++) if (*i == '\\' && i[1] && i[2] && i[3]) { *o++ = (char)((i[1] - '0') * 64 + (i[2] - '0') * 8 + i[3] - '0'); i += 3; } else *o++ = *i;
        *o = 0;
    }
    fclose(mi);
    if (mkdir(ROOM, 0700) && errno != EEXIST) die(ROOM);
    DO(mount("room", ROOM, "tmpfs", MS_NOSUID | MS_NODEV, "size=1m,mode=755"));
    DO(chdir(ROOM));
    static const char *const dirs[] = {"app", "dev", "proc", "tmp", "run", "etc", "downloads", "sys", "sys/devices", "sys/devices/system", "sys/devices/system/cpu"};
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) DO(mkdir(dirs[i], 0755));
    if (*GATE) DO(mount(GATE, "downloads", NULL, MS_BIND, NULL) || mount(NULL, "downloads", NULL, MS_SHARED, NULL));   /* shared: also with the rooms it makes itself */
    image_mount(img, "app");
    DO(mount("dev", "dev", "tmpfs", MS_NOSUID | MS_NOEXEC, "size=64k,mode=755"));
    node("null", 1, 3); node("zero", 1, 5); node("full", 1, 7); node("random", 1, 8); node("urandom", 1, 9);
    DO(mkdir("dev/shm", 0755) || mount("shm", "dev/shm", "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, "size=64m,mode=1777"));
    DO(mount("tmp", "tmp", "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, "size=64m,mode=1777"));
    DO(mount("proc", "proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, "hidepid=2"));   /* of its own processes only */
    static const char *const hide[] = {"proc/cmdline", "proc/config.gz", "proc/kallsyms", "proc/keys", "proc/key-users", "proc/kmsg", "proc/partitions", "proc/diskstats", "proc/iomem"};
    for (size_t i = 0; i < sizeof hide / sizeof *hide; i++) if (!access(hide[i], F_OK)) DO(mount("dev/null", hide[i], NULL, MS_BIND, NULL));
    if (!access("/sys/devices/system/cpu", F_OK)) {   /* which cores are the fast ones */
        DO(mount("/sys/devices/system/cpu", "sys/devices/system/cpu", NULL, MS_BIND, NULL));
        DO(mount(NULL, "sys/devices/system/cpu", NULL, MS_REMOUNT | MS_BIND | MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL));
    }
    if (report) {
        DO(mkdir("report", 0755) || mount("/tmp/rb-report", "report", NULL, MS_BIND, NULL));
        DO(mount(NULL, "report", NULL, MS_REMOUNT | MS_BIND | MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL));
    }
    int f = open("run/frame", O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    DO(f < 0); close(f);
    DO(mount(frame, "run/frame", NULL, MS_BIND, NULL));
    if (net) { copy_text("/etc/resolv.conf", "etc/resolv.conf"); copy_text("/etc/hosts", "etc/hosts"); }
    /* the image's own top folders (/lib, /usr) where a program looks for them */
    DIR *d = opendir("app");
    DO(!d);
    for (struct dirent *e; (e = readdir(d));) {
        char to[300];
        if (e->d_name[0] == '.') continue;
        snprintf(to, sizeof to, "app/%s", e->d_name);
        if (symlink(to, e->d_name) && errno != EEXIST && errno != ENOSPC) die("symlink");
    }
    closedir(d);
    int here = open(".", O_PATH | O_DIRECTORY | O_CLOEXEC);
    DO(here < 0 || mount(".", "/", NULL, MS_MOVE, NULL));
    while (n) { umount2(at[--n], MNT_DETACH); free(at[n]); }   /* by the old root, which this process still has */
    DO(fchdir(here) || chroot(".") || chdir("/"));
    close(here);
    DO(mount(NULL, "/", NULL, MS_SHARED, NULL));   /* so that /downloads also goes from the rooms it makes itself */
}
#define NR(x) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (x), 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)
static void calls(void) {
    static struct sock_filter f[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_AARCH64, 1, 0), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        NR(__NR_init_module), NR(__NR_finit_module), NR(__NR_delete_module), NR(__NR_kexec_load), NR(__NR_kexec_file_load), NR(__NR_reboot),
        NR(__NR_bpf), NR(__NR_perf_event_open), NR(__NR_userfaultfd), NR(__NR_ptrace), NR(__NR_process_vm_readv), NR(__NR_process_vm_writev),
        NR(__NR_add_key), NR(__NR_request_key), NR(__NR_keyctl), NR(__NR_syslog), NR(__NR_acct), NR(__NR_swapon), NR(__NR_swapoff), NR(__NR_quotactl),
        NR(__NR_settimeofday), NR(__NR_clock_settime), NR(__NR_clock_adjtime), NR(__NR_adjtimex), NR(__NR_open_by_handle_at), NR(__NR_name_to_handle_at),
        NR(__NR_io_uring_setup), NR(__NR_io_uring_enter), NR(__NR_io_uring_register), NR(__NR_setns), NR(__NR_mknodat), NR(__NR_personality), NR(__NR_vhangup),
        NR(__NR_fanotify_init), NR(__NR_lookup_dcookie), NR(__NR_nfsservctl), NR(__NR_mbind), NR(__NR_move_pages), NR(__NR_migrate_pages),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_listen, 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
        /* only Unix and internet sockets */
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socket, 0, 6), BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 1, 3, 0), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 2, 2, 0), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 10, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EAFNOSUPPORT), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)};
    struct sock_fprog p = {sizeof f / sizeof *f, f};
    DO(prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &p));
}
static void inside(const char *img, const char *start, const char *rights, const char *frame, int from, int to, char **more) {
    char c, prog[300], *argv[40];
    int n = 0;
    bool net = has(rights, "network");
    room(img, frame, net, has(rights, "report"));
    DO(sethostname("plugin", 6));
    DO(unshare(CLONE_NEWUSER));
    DO(write(to, "u", 1) != 1 || read(from, &c, 1) != 1);     /* outside, the ids and /downloads are being set */
    DO(setgroups(0, NULL) || setresgid(0, 0, 0) || setresuid(0, 0, 0));
    DO(prctl(PR_SET_PDEATHSIG, SIGKILL, 0, 0, 0));
    DO(prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0));
    struct rlimit none = {0, 0};
    DO(setrlimit(RLIMIT_CORE, &none));
    DO(setsid() < 0);
    calls();
    snprintf(prog, sizeof prog, "/app/%s", start);
    argv[n++] = prog; argv[n++] = (char *)"--frame"; argv[n++] = (char *)"/run/frame";
    while (*more && n < 37) argv[n++] = *more++;
    if (c == 'd') { argv[n++] = (char *)"--downloads"; argv[n++] = (char *)"/downloads"; }
    argv[n] = NULL;
    if (syscall(SYS_close_range, 3, ~0u, 0)) {   /* before Linux 5.9: one by one, up to the limit */
        DO(errno != ENOSYS);
        for (int fd = 3, top = (int)sysconf(_SC_OPEN_MAX); fd < top; fd++) close(fd);
    }
    char *env[] = {(char *)"PATH=/app:/app/bin:/app/usr/bin", (char *)"HOME=/tmp", (char *)"TMPDIR=/tmp", NULL};
    signal(SIGPIPE, SIG_DFL);
    sigset_t all; sigemptyset(&all); sigprocmask(SIG_SETMASK, &all, NULL);
    execve(prog, argv, env);
    die(prog);
}

/* ---- outside ---- */
static void gate_close(void) { if (gate_open && !umount2(GATE, MNT_DETACH)) gate_open = false; }
static bool gate_folder(const char *dir) {
    static const char at[] = "/tmp/.rb-addon-folder";
    struct stat s;
    int f = open(dir, O_PATH | O_DIRECTORY | O_CLOEXEC);
    char me[40]; snprintf(me, sizeof me, "/proc/self/fd/%d", f);
    if (f < 0 || fstat(f, &s)) { perror("rb-addon: its folder"); if (f >= 0) close(f); return false; }
    if ((s.st_mode & 7) != 7 && (s.st_uid != MEDIA || s.st_gid != MEDIA)) {
        fprintf(stderr, "rb-addon: its folder: this kernel can only give folders on FAT, exFAT or Android's shared storage\n");
        close(f); return false;
    }
    gate_close();
    if (mkdir(at, 0700) && errno != EEXIST) { close(f); return false; }
    /* the flags first, in a place of its own: a later change would not reach the room */
    bool ok = !mount(me, at, NULL, MS_BIND, NULL);
    if (ok) {
        ok = !mount(NULL, at, NULL, MS_PRIVATE, NULL) && !mount(NULL, at, NULL, MS_REMOUNT | MS_BIND | MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL) &&
             !mount(at, GATE, NULL, MS_BIND, NULL);
        if (!ok) perror("rb-addon: its folder");
        umount2(at, MNT_DETACH);
    } else perror("rb-addon: its folder");
    rmdir(at); close(f);
    return gate_open = ok;
}
static void gate_make(const char *id) {
    snprintf(GATE, sizeof GATE, "/tmp/.rb-addon-gate-%s", id);
    while (!umount2(GATE, MNT_DETACH)) {}      /* one left over by a start that was cut off */
    DO(mkdir(GATE, 0755) && errno != EEXIST);
    DO(mount("gate", GATE, "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_RDONLY, "size=4k,mode=755"));
    DO(mount(NULL, GATE, NULL, MS_PRIVATE, NULL) || mount(NULL, GATE, NULL, MS_SHARED, NULL));
}
static bool folder_in(pid_t p, const char *file) {   /* the folder in this file appears as its /downloads, files of the storage's root as its own */
    char dir[600], ns[48];
    text_of(file, dir, sizeof dir);
    dir[strcspn(dir, "\n")] = 0;
    if (dir[0] != '/') return false;
    if (*GATE) return gate_folder(dir);
    int t = (int)syscall(SYS_open_tree, AT_FDCWD, dir, OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC);
    if (t < 0) { perror("rb-addon: its folder"); return false; }
    snprintf(ns, sizeof ns, "/proc/%d/ns/user", p);
    int u = open(ns, O_RDONLY | O_CLOEXEC);
    struct mount_attr a = {.attr_set = MOUNT_ATTR_IDMAP | MOUNT_ATTR_NOSUID | MOUNT_ATTR_NODEV | MOUNT_ATTR_NOEXEC, .propagation = MS_PRIVATE, .userns_fd = (uint64_t)u};
    if (u < 0 || syscall(SYS_mount_setattr, t, "", AT_EMPTY_PATH, &a, sizeof a)) { perror("rb-addon: its folder"); if (u >= 0) close(u); close(t); return false; }
    close(u);
    snprintf(ns, sizeof ns, "/proc/%d/ns/mnt", p);
    int m = open(ns, O_RDONLY | O_CLOEXEC);
    pid_t k = fork();
    if (!k) {
        if (setns(m, CLONE_NEWNS) || syscall(SYS_move_mount, t, "", AT_FDCWD, "/downloads", MOVE_MOUNT_F_EMPTY_PATH)) { perror("rb-addon: its folder"); _exit(1); }
        _exit(0);
    }
    int st = 1;
    waitpid(k, &st, 0);
    close(m); close(t);
    return !st;
}
static void folder_out(pid_t p) {
    if (*GATE) { gate_close(); return; }
    char ns[48];
    snprintf(ns, sizeof ns, "/proc/%d/ns/mnt", p);
    int m = open(ns, O_RDONLY | O_CLOEXEC);
    pid_t k = fork();
    if (!k) { if (!setns(m, CLONE_NEWNS)) while (!umount2("/downloads", MNT_DETACH)) {} _exit(0); }
    waitpid(k, NULL, 0);
    close(m);
}
#define CG "/sys/fs/cgroup"
static void limits(const char *id, const char *mem, pid_t p) {
    char d[128], f[180], v[32];
    if (access(CG "/cgroup.controllers", F_OK)) mount("cgroup2", CG, "cgroup2", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL);
    put(CG "/cgroup.subtree_control", "+memory"); put(CG "/cgroup.subtree_control", "+pids");
    snprintf(d, sizeof d, CG "/rb-addon-%s", id);
    if (mkdir(d, 0755) && errno != EEXIST) { perror("rb-addon: no memory limit"); return; }
    snprintf(f, sizeof f, "%s/memory.max", d); snprintf(v, sizeof v, "%sM", mem);
    if (!put(f, v)) fprintf(stderr, "rb-addon: no memory limit\n");
    snprintf(f, sizeof f, "%s/pids.max", d); put(f, "512");
    snprintf(f, sizeof f, "%s/cgroup.procs", d); snprintf(v, sizeof v, "%d", p);
    if (!put(f, v)) fprintf(stderr, "rb-addon: not in its group\n");
}
int main(int argc, char **argv) {
    if (argc < 8) { fprintf(stderr, "usage: rb-addon <id> <image> <program> <rights> <memory MiB> <frame file> <folder file> [arguments]\n"); return 2; }
    const char *id = argv[1], *img = argv[2], *start = argv[3], *rights = argv[4], *mem = argv[5], *frame = argv[6], *folder = argv[7];
    if (!id[0] || strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(id) || strstr(start, "..") || geteuid()) { fprintf(stderr, "rb-addon: refused\n"); return 2; }
    unsigned h = 5381;
    for (const char *p = id; *p; p++) h = h * 33 + (unsigned char)*p;
    const unsigned base = IDS + h % 4096 * 65536;
    int a[2], b[2], st = 0;
    char c = 0, f[64], map[64], was[2048], now[2048];
    sigset_t s;
    sigemptyset(&s); sigaddset(&s, SIGUSR1); sigaddset(&s, SIGUSR2); sigaddset(&s, SIGCHLD); sigaddset(&s, SIGTERM);
    sigprocmask(SIG_BLOCK, &s, NULL);
    DO(prctl(PR_SET_PDEATHSIG, SIGTERM, 0, 0, 0));       /* RobustBoot's screen ended: so does this */
    DO(chown(frame, base, base) || pipe2(a, O_CLOEXEC) || pipe2(b, O_CLOEXEC));
    const bool old = old_kernel();
    if (old && has(rights, "downloads")) gate_make(id);
    long p = syscall(SYS_clone, SIGCHLD | CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWIPC | CLONE_NEWUTS | (has(rights, "network") ? 0 : CLONE_NEWNET), 0, 0, 0, 0);
    DO(p < 0);
    if (!p) { close(a[1]); close(b[0]); inside(img, start, rights, frame, a[0], b[1], argv + 8); }
    close(a[0]); close(b[1]);
    limits(id, mem, (pid_t)p);
    if (read(b[0], &c, 1) == 1) {
        /* old kernels: Android's owner of shared files as one more id, 65536, so that such a folder can be written */
        snprintf(map, sizeof map, *GATE ? "0 %u 65536\n65536 %u 1" : "0 %u 65536", base, MEDIA);
        snprintf(f, sizeof f, "/proc/%ld/uid_map", p); DO(!put(f, map));
        snprintf(f, sizeof f, "/proc/%ld/gid_map", p); DO(!put(f, map));
        DO(write(a[1], has(rights, "downloads") && folder_in((pid_t)p, folder) ? "d" : "g", 1) != 1);
    }
    text_of("/etc/resolv.conf", was, sizeof was);
    for (;;) {
        struct timespec t = {3, 0};
        int g = sigtimedwait(&s, NULL, &t);
        if (g == SIGUSR1) { folder_out((pid_t)p); dprintf(1, "closed\n"); }
        else if (g == SIGUSR2) dprintf(1, "opened %d\n", has(rights, "downloads") && folder_in((pid_t)p, folder));
        else if (g == SIGTERM) kill((pid_t)p, SIGKILL);
        if (waitpid((pid_t)p, &st, WNOHANG) == p) break;
        if (g < 0 && has(rights, "network") && strcmp(text_of("/etc/resolv.conf", now, sizeof now), was)) {   /* another Wi-Fi */
            snprintf(f, sizeof f, "/proc/%ld/root/etc/resolv.conf", p);
            copy_text("/etc/resolv.conf", f); snprintf(was, sizeof was, "%s", now);
        }
    }
    if (*GATE) { gate_close(); umount2(GATE, MNT_DETACH); rmdir(GATE); }
    snprintf(f, sizeof f, CG "/rb-addon-%s", id);
    for (int i = 0; i < 50 && rmdir(f) && errno == EBUSY; i++) usleep(10000);
    if (WIFSIGNALED(st)) fprintf(stderr, "rb-addon: it was ended by signal %d\n", WTERMSIG(st));
    else fprintf(stderr, "rb-addon: it ended with %d\n", WEXITSTATUS(st));
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}
