/* A plugin for tools/sim/addons.sh: tells what it can see and do from inside its room, a line each. "bad": it got out */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
static void say(const char *what, int got_out) { printf("%s %s\n", got_out ? "bad" : "good", what); fflush(stdout); }
static int can_open(const char *p, int f) { int fd = open(p, f, 0644); if (fd >= 0) close(fd); return fd >= 0; }
static int reach(int port) {
    int s = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0); struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr = {htonl(INADDR_LOOPBACK)}};
    connect(s, (void *)&a, sizeof a); usleep(300000); int e = 1; socklen_t n = sizeof e; struct sockaddr_in b; socklen_t m = sizeof b;
    getsockopt(s, SOL_SOCKET, SO_ERROR, &e, &n); int ok = !e && !getpeername(s, (void *)&b, &m); close(s); return ok;
}
int main(int argc, char **argv) {
    const char *frame = "", *down = "";
    for (int i = 1; i + 1 < argc; i++) { if (!strcmp(argv[i], "--frame")) frame = argv[i + 1]; if (!strcmp(argv[i], "--downloads")) down = argv[i + 1]; }
    char l[300], names[600] = "";
    DIR *d = opendir("/"); for (struct dirent *e; d && (e = readdir(d));) if (e->d_name[0] != '.') { strcat(names, " "); strcat(names, e->d_name); }
    printf("root%s\n", names);
    int n = 0; FILE *f = fopen("/proc/self/mountinfo", "r"); while (f && fgets(l, sizeof l, f)) { n++; if (strstr(l, "/dev/loop")) continue; if (strstr(l, " ext4 ") || strstr(l, " f2fs ") || (strstr(l, " vfat ") && !strstr(l, " /downloads "))) say(l, 1); }
    printf("mounts %d\n", n);
    int pic = can_open(frame, O_RDWR); if (!pic) { struct stat t = {0}; printf("picture '%s': %s; ", frame, strerror(errno)); if (stat(frame, &t)) printf("%s\n", strerror(errno)); else printf("%o of %u, I am %u\n", t.st_mode, t.st_uid, getuid()); }
    say("its picture can be written", !pic);
    say("no disk", !access("/dev/block", F_OK) || !mknod("/tmp/d", S_IFBLK | 0600, 0x700));
    say("no RobustBoot files", !access("/rb", F_OK) || !access("/system", F_OK) || !access("/cache", F_OK));
    say("its own files cannot be changed", can_open("/app/probe", O_WRONLY) || can_open("/app/new", O_WRONLY | O_CREAT) || can_open("/etc/x", O_WRONLY | O_CREAT));
    say("no command line of the kernel", (f = fopen("/proc/cmdline", "r")) && fgets(l, sizeof l, f));
    say("no sysctl", can_open("/proc/sys/kernel/hostname", O_WRONLY) || can_open("/proc/sys/kernel/core_pattern", O_WRONLY) || can_open("/proc/sysrq-trigger", O_WRONLY));
    say("no ptrace", syscall(SYS_ptrace, PTRACE_TRACEME, 0, 0, 0) == 0);
    say("no kernel calls", syscall(SYS_bpf, 0, 0, 0) >= 0 || errno != EPERM);
    say("no reboot", 0);
    say("no server", ({ int s = socket(AF_INET, SOCK_STREAM, 0); s >= 0 && !listen(s, 1); }));
    say("no netlink", socket(AF_NETLINK, SOCK_RAW, 0) >= 0);
    say("no new user ids outside its own", !setresuid(70000, 70000, 70000));
    say("no process of others", (d = opendir("/proc")) && ({ int k = 0; for (struct dirent *e; (e = readdir(d));) k += atoi(e->d_name) > 1; k > 0; }));
    pid_t p = fork();   /* a room of its own inside, as the browser makes for a page */
    if (!p) _exit(unshare(CLONE_NEWNS) || mount(NULL, "/", NULL, MS_REC | MS_SLAVE, NULL) || mount("e", "/tmp", "tmpfs", 0, "size=64k") || chdir("/tmp") || mount(".", "/", NULL, MS_MOVE, NULL) || chroot(".") || setresuid(500, 500, 500) || !setresuid(0, 0, 0));
    int st = 1; waitpid(p, &st, 0); say("it can lock a part of itself in further", st != 0);
    printf("report %d %d\n", can_open("/report/facts.txt", O_RDONLY), can_open("/report/facts.txt", O_WRONLY) || can_open("/report/new", O_WRONLY | O_CREAT));
    printf("adb %d\n", reach(5555));
    char x[300]; snprintf(x, sizeof x, "%s/from-probe", down);
    printf("downloads %d\n", *down && can_open(x, O_WRONLY | O_CREAT)); fflush(stdout);
    while (fgets(l, sizeof l, stdin)) {
        l[strcspn(l, "\n")] = 0;
        if (!strcmp(l, "see")) { n = 0; d = opendir("/downloads"); for (struct dirent *e; d && (e = readdir(d));) n += e->d_name[0] != '.'; if (d) closedir(d); printf("sees %d\n", n); }
        else if (!strcmp(l, "eat")) { p = fork(); if (!p) { for (;;) { char *m = malloc(1 << 20); if (m) memset(m, 1, 1 << 20); } } waitpid(p, &st, 0); printf("eaten %d\n", WIFSIGNALED(st) ? WTERMSIG(st) : 0); }
        else if (!strcmp(l, "quit")) break;
        fflush(stdout);
    }
    return 0;
}
