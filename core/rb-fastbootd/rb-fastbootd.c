/* rb-fastbootd: fastboot while RobustBoot runs (Android's "fastbootd"): flash, erase and the partitions inside super,
 * from the ordinary fastboot program of any computer.
 *   rb-fastbootd usb <functionfs folder>   the USB function; rb-do.sh fastbootd puts it next to adb
 *   rb-fastbootd tcp <port>                on 127.0.0.1 only: tests (fastboot -s tcp:127.0.0.1:<port>)
 * This program only speaks the protocol. What a command does is rb-fastboot.sh's business (RB_FASTBOOT_SH): it prints
 * "i <text>" (shown on the computer), then "o <text>" (done) or "f <text>" (refused, failed).
 * Protocol: system/core/fastboot/README.md. Build: gcc -static -Os -o rb-fastbootd rb-fastbootd.c -lpthread */
#include <arpa/inet.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/functionfs.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#define FILE_ "/tmp/rb-fastboot.img"
#define LOG_ "/tmp/rb-fastbootd.log"
#define CMD 4096
static const char *sh = "/system/bin/rb-fastboot.sh";
static int in = -1, out = -1, tcp;          /* from the computer, to it */
static uint64_t tcp_left;                   /* what is left of the current TCP packet */
static uint32_t have;                       /* bytes in FILE_ */
static char next_[CMD + 1];                    /* a command that came instead of data */
static ssize_t next_n;

static void note(const char *f, ...) {
    FILE *l = fopen(LOG_, "a");
    if (!l) return;
    va_list a;
    va_start(a, f);
    vfprintf(l, f, a);
    va_end(a);
    fputc('\n', l);
    fclose(l);
}

/* ---- USB: a FunctionFS interface as fastboot looks for it (vendor class, subclass 0x42, protocol 3) ---- */
#define EP(n, dir, size) {sizeof(struct usb_endpoint_descriptor_no_audio), USB_DT_ENDPOINT, (n) | (dir), USB_ENDPOINT_XFER_BULK, htole16(size), 0}
struct descs { struct usb_interface_descriptor i; struct usb_endpoint_descriptor_no_audio o, n; } __attribute__((packed));
#define DESCS(size) {{sizeof(struct usb_interface_descriptor), USB_DT_INTERFACE, 0, 0, 2, 0xff, 0x42, 3, 1}, EP(1, USB_DIR_OUT, size), EP(2, USB_DIR_IN, size)}
static const struct {
    struct usb_functionfs_descs_head_v2 h; __le32 fs, hs; struct descs f, s;
} __attribute__((packed)) D = {
    {htole32(FUNCTIONFS_DESCRIPTORS_MAGIC_V2), htole32(sizeof D), htole32(FUNCTIONFS_HAS_FS_DESC | FUNCTIONFS_HAS_HS_DESC)},
    htole32(3), htole32(3), DESCS(64), DESCS(512)};
static const struct {
    struct usb_functionfs_strings_head h; __le16 lang; char s[9];
} __attribute__((packed)) STR = {
    {htole32(FUNCTIONFS_STRINGS_MAGIC), htole32(sizeof STR), htole32(1), htole32(1)}, htole16(0x409), "fastboot"};

static void *control(void *arg) {   /* ep0: nothing is asked of us there; a request we do not know is refused */
    int fd = (int)(intptr_t)arg;
    struct usb_functionfs_event e;
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGALRM);
    pthread_sigmask(SIG_BLOCK, &s, NULL);   /* that one is for the transfers */
    for (;;) {
        ssize_t n = read(fd, &e, sizeof e);
        if (n < 0 && errno == EINTR) continue;
        if (n < (ssize_t)sizeof e) return NULL;
        if (e.type == FUNCTIONFS_SETUP) {   /* the transfer in the wrong direction: a stall */
            if (e.u.setup.bRequestType & USB_DIR_IN) n = read(fd, &e, 0); else n = write(fd, &e, 0);
            (void)n;
        }
    }
}
static int usb_open(const char *dir) {
    char p[256];
    pthread_t t;
    snprintf(p, sizeof p, "%s/ep0", dir);
    int c = open(p, O_RDWR | O_CLOEXEC);
    if (c < 0 || write(c, &D, sizeof D) != sizeof D || write(c, &STR, sizeof STR) != sizeof STR) { perror(p); return -1; }
    snprintf(p, sizeof p, "%s/ep1", dir);
    in = open(p, O_RDWR | O_CLOEXEC);
    snprintf(p, sizeof p, "%s/ep2", dir);
    out = open(p, O_RDWR | O_CLOEXEC);
    if (in < 0 || out < 0) { perror(p); return -1; }
    return pthread_create(&t, NULL, control, (void *)(intptr_t)c);
}

/* A computer that stops in the middle (Ctrl-C) neither reads our answer nor sends the rest: the transfer would wait for
 * ever, and the next fastboot with it. A signal ends such a wait (again and again: one may come just before it). */
static volatile sig_atomic_t late;
static void on_late(int s) { (void)s; late = 1; }
static void limit(int sec) {   /* 0: none */
    late = 0;
    struct itimerval t = {{sec ? 1 : 0, 0}, {sec, 0}};
    setitimer(ITIMER_REAL, &t, NULL);
}

/* ---- both ways in: at least one byte, or -1 when the computer is gone ---- */
static ssize_t some(void *b, size_t n) {
    for (;;) {
        ssize_t r;
        if (tcp) {
            if (!tcp_left) {
                uint64_t l;
                size_t g = 0;
                while (g < 8) { r = read(in, (char *)&l + g, 8 - g); if (r <= 0) return -1; g += (size_t)r; }
                tcp_left = be64toh(l);
                if (!tcp_left) continue;
            }
            r = read(in, b, n < tcp_left ? n : tcp_left);
            if (r > 0) tcp_left -= (uint64_t)r;
        } else r = read(in, b, n);
        if (r < 0 && errno == EINTR) { if (late) return -1; continue; }
        return r > 0 || (!r && !tcp) ? r : -1;
    }
}
static int say(const char *kind, const char *text) {   /* one answer: 4 letters and up to 252 more */
    char b[257];
    int n = snprintf(b, sizeof b, "%s%s", kind, text);
    if (n > 256) n = 256;
    if (tcp) { uint64_t l = htobe64((uint64_t)n); if (write(out, &l, 8) != 8) return -1; }
    ssize_t w;
    limit(5);
    while ((w = write(out, b, (size_t)n)) < 0 && errno == EINTR && !late) ;
    limit(0);
    if (w != n) note("the computer went away");
    return w == n ? 0 : -1;
}

static int run(char **argv) {   /* rb-fastboot.sh; its last word is the answer */
    int p[2];
    if (pipe2(p, O_CLOEXEC)) return say("FAIL", "no pipe");
    pid_t c = fork();
    if (c < 0) return say("FAIL", "cannot start it");
    if (!c) {
        int nul = open("/dev/null", O_RDWR);
        dup2(nul, 0); dup2(p[1], 1); dup2(nul, 2);
        execv("/bin/sh", argv);
        _exit(127);
    }
    close(p[1]);
    FILE *f = fdopen(p[0], "r");
    char l[600], end[600] = "f the phone gave no answer";
    int rc = 0;
    while (f && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        if (l[0] == 'i') { if (!rc) rc = say("INFO", l + 2); }
        else if ((l[0] == 'o' || l[0] == 'f') && (l[1] == ' ' || !l[1])) snprintf(end, sizeof end, "%s", l);
    }
    if (f) fclose(f);
    waitpid(c, NULL, 0);
    const char *t = strlen(end) > 1 ? end + 2 : "";
    if (strncmp(argv[2], "getvar", 6)) note("  %s%s%s", end[0] == 'o' ? "done" : "refused", *t ? ": " : "", t);
    return rc ? rc : say(end[0] == 'o' ? "OKAY" : "FAIL", t);
}
static int download(const char *arg) {
    char *e, t[16];
    unsigned long n = strtoul(arg, &e, 16), max = 0;
    const char *m = getenv("RB_FASTBOOT_MAX");
    if (m) max = strtoul(m, NULL, 0);
    if (*e || !*arg || !n) return say("FAIL", "download: a size is missing");
    if (max && n > max) return say("FAIL", "larger than max-download-size");
    have = 0;
    unlink(FILE_);
    int fd = open(FILE_, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return say("FAIL", "no room for it");
    note("receiving %lu KiB", n / 1024);
    snprintf(t, sizeof t, "%08lx", n);
    if (say("DATA", t)) { close(fd); return -1; }
    static uint8_t b[1 << 18];
    unsigned long left = n;
    int full = 0;
    while (left) {
        size_t want = left < sizeof b ? left : sizeof b;
        if (!tcp) want = (want + 511) / 512 * 512;   /* USB: whole packets */
        limit(10);
        ssize_t r = some(b, want);
        limit(0);
        if (r < 0) { note("the computer went away"); close(fd); unlink(FILE_); return -1; }
        /* the data comes in whole packets but for its end: something odd before that is a new fastboot's first command */
        if (!tcp && r % 512 && (unsigned long)r < left && r <= CMD) {
            note("the computer went away"); close(fd); unlink(FILE_);
            memcpy(next_, b, (size_t)r); next_n = r;
            return 0;
        }
        if ((unsigned long)r > left) r = (ssize_t)left;
        for (ssize_t w = 0, k; !full && w < r; w += k) if ((k = write(fd, b + w, (size_t)(r - w))) <= 0) { full = 1; break; }
        left -= (unsigned long)r;
    }
    if (close(fd) || full) { unlink(FILE_); return say("FAIL", "the phone's memory is full"); }
    have = (uint32_t)n;
    return say("OKAY", "");
}
static int serve(void) {   /* commands until the computer is gone */
    static char c[CMD + 1];
    for (;;) {
        ssize_t n;
        if (next_n) { n = next_n; memcpy(c, next_, (size_t)n); next_n = 0; } else n = some(c, CMD);
        if (n < 0) return -1;
        if (!n) continue;
        c[n] = 0;
        for (ssize_t i = 0; i < n; i++) if ((unsigned char)c[i] < 32 || c[i] == 127) c[i] = ' ';
        int rc;
        if (!strncmp(c, "download:", 9)) rc = download(c + 9);
        else {
            char *arg = strchr(c, ':');
            if (!arg) arg = strchr(c, ' ');
            if (arg) *arg++ = 0;
            char *a[] = {"sh", (char *)sh, c, arg ? arg : "", have ? FILE_ : "", NULL};
            if (strcmp(c, "getvar")) note("%s %s", c, a[3]);
            rc = run(a);
            if (!strcmp(c, "flash") || !strcmp(c, "update-super")) { have = 0; unlink(FILE_); }
        }
        if (rc) return -1;
    }
}
int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa = {.sa_handler = on_late};   /* no SA_RESTART: it is there to interrupt */
    sigaction(SIGALRM, &sa, NULL);
    for (int i = 3; i < 64; i++) close(i);   /* what rb-ui had open */
    if (getenv("RB_FASTBOOT_SH")) sh = getenv("RB_FASTBOOT_SH");
    if (argc == 3 && !strcmp(argv[1], "usb")) {
        if (usb_open(argv[2])) return 1;
        for (;;) {   /* unplugged: the endpoints answer with an error until the cable is back */
            serve();
            usleep(300000);
        }
    }
    if (argc == 3 && !strcmp(argv[1], "tcp")) {
        tcp = 1;
        int l = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), one = 1;
        setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)atoi(argv[2])), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        if (l < 0 || bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 1)) { perror("tcp"); return 1; }
        for (;;) {
            in = out = accept4(l, NULL, NULL, SOCK_CLOEXEC);
            if (in < 0) continue;
            char h[4];
            tcp_left = 0;
            if (write(out, "FB01", 4) == 4 && recv(in, h, 4, MSG_WAITALL) == 4 && !memcmp(h, "FB", 2)) serve();
            close(in);
        }
    }
    fprintf(stderr, "usage: rb-fastbootd usb <functionfs folder> | tcp <port>\n");
    return 2;
}
