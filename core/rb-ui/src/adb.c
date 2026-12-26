/* adb.c: see adb.h.
 *
 * Who is connected: adbd's open sockets are the symlinks in /proc/<adbd>/fd ("socket:[inode]"). The same
 * inodes appear in /proc/net/tcp and tcp6: a LISTEN entry gives the wireless port, ESTABLISHED entries are
 * the connected computers. USB adb is not a socket (it is the USB function), so it is read from sysfs.
 *
 * Disconnect: the kernel can abort one TCP connection when asked over the sock_diag netlink socket
 * (SOCK_DESTROY, needs CONFIG_INET_DIAG_DESTROY, the same thing `ss -K` uses). The computer gets a reset;
 * every other connection, and USB, stay up.
 */
#include "adb.h"
#include "model.h"
#include "settings.h"
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/sock_diag.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef SOCK_DESTROY
#define SOCK_DESTROY 21
#endif

static void getprop(const char *name, char *out, size_t len) {
    char cmd[128];
    out[0] = 0;
    snprintf(cmd, sizeof cmd, "getprop %s 2>/dev/null", name);
    FILE *p = popen(cmd, "r");
    if (!p) return;
    if (fgets(out, (int)len, p)) out[strcspn(out, "\r\n")] = 0;
    pclose(p);
}

static int setprop(const char *name, const char *value) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execlp("setprop", "setprop", name, value, (char *)NULL);
        execl("/system/bin/setprop", "setprop", name, value, (char *)NULL);
        _exit(127);
    }
    int st;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

static char blocked[RB_ADB_MAX_BLOCKED][64];
static int blocked_port[RB_ADB_MAX_BLOCKED];
static int nblocked, listen_port;

/* iptables lives in rb-tools as one program, xtables-legacy-multi (found on PATH) */
static int run(const char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int nul = open("/dev/null", O_WRONLY);
        if (nul >= 0) { dup2(nul, 1); dup2(nul, 2); }
        setenv("XTABLES_LOCKFILE", "/tmp/xtables.lock", 0);   /* default /run does not exist on Android */
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    int st;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* ipt(addr, "-L", "rb_adb", NULL): iptables, or ip6tables for an IPv6 address */
#define IPT(addr, ...) ipt(addr, (const char *[]){__VA_ARGS__, NULL})
static int ipt(const char *addr, const char **args) {
    const char *argv[24] = {"xtables-legacy-multi", addr && strchr(addr, ':') ? "ip6tables" : "iptables", "-w"};
    int n = 3;
    while (*args && n < 23) argv[n++] = *args++;
    argv[n] = NULL;
    return run(argv);
}

/* Our own chain, hooked into INPUT once; rules for one address: refuse new connections to the adb port */
static bool fw_ready(const char *addr) {
    if (IPT(addr, "-L", "rb_adb", "-n") == 0) return true;
    if (IPT(addr, "-N", "rb_adb")) return false;
    return IPT(addr, "-I", "INPUT", "-j", "rb_adb") == 0;
}

static int fw_rule(const char *op, const char *addr, int port) {
    char p[8];
    snprintf(p, sizeof p, "%d", port);
    if (!fw_ready(addr)) return -1;
    return IPT(addr, op, "rb_adb", "-s", addr, "-p", "tcp", "--dport", p, "-j", "REJECT", "--reject-with", "tcp-reset");
}

static void fw_clear(void) {
    IPT("0.0.0.0", "-F", "rb_adb");
    IPT("::", "-F", "rb_adb");
}

/* while an add-on that may use the network runs: nothing on the phone itself reaches adb, which would let it be root */
void rb_adb_guard(bool on) {
    static const char *const A[2] = {"0.0.0.0", "::"};
    char p[8];
    snprintf(p, sizeof p, "%d", listen_port ? listen_port : 5555);
    for (int i = 0; i < 2; i++) {
        if (IPT(A[i], "-F", "rb_addon") && on && (IPT(A[i], "-N", "rb_addon") || IPT(A[i], "-I", "INPUT", "-j", "rb_addon"))) { fprintf(stderr, "rb-adb: no guard\n"); continue; }
        if (on && IPT(A[i], "-A", "rb_addon", "-i", "lo", "-p", "tcp", "--dport", p, "-j", "DROP")) fprintf(stderr, "rb-adb: no guard\n");
    }
}

/* localhost has two addresses; a computer coming through `adb forward` uses either, so they are one entry */
static bool is_loop(const char *a) { return !strcmp(a, "127.0.0.1") || !strcmp(a, "::1"); }

static bool same_peer(const char *a, const char *b) { return !strcmp(a, b) || (is_loop(a) && is_loop(b)); }

static bool is_blocked(const char *addr) {
    for (int k = 0; k < nblocked; k++) if (same_peer(blocked[k], addr)) return true;
    return false;
}

void rb_adb_block(const char *addr) {
    if (is_blocked(addr) || nblocked >= RB_ADB_MAX_BLOCKED || !listen_port) return;
    if (is_loop(addr)) addr = "127.0.0.1";
    int fw = fw_rule("-A", addr, listen_port);
    if (is_loop(addr) && fw == 0) fw = fw_rule("-A", "::1", listen_port);
    blocked_port[nblocked] = listen_port;
    snprintf(blocked[nblocked++], sizeof blocked[0], "%s", addr);
    fprintf(stderr, "rb-adb: blocked %s (%s)\n", addr, fw == 0 ? "firewall rule" : "no iptables: cut on sight only");
}

void rb_adb_allow(const char *addr) {
    for (int k = 0; k < nblocked; k++)
        if (same_peer(blocked[k], addr)) {
            fw_rule("-D", blocked[k], blocked_port[k]);
            if (is_loop(blocked[k])) fw_rule("-D", "::1", blocked_port[k]);
            memmove(blocked[k], blocked[k + 1], (size_t)(nblocked - k - 1) * sizeof blocked[0]);
            memmove(&blocked_port[k], &blocked_port[k + 1], (size_t)(nblocked - k - 1) * sizeof blocked_port[0]);
            nblocked--;
            fprintf(stderr, "rb-adb: allowed %s again\n", addr);
            return;
        }
}

/* inodes of adbd's sockets */
static int adbd_inodes(unsigned long *ino, int max) {
    DIR *d = opendir("/proc");
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char path[300], comm[32] = "";
        snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (!fgets(comm, sizeof comm, f)) comm[0] = 0;
        fclose(f);
        if (strcmp(comm, "adbd\n")) continue;
        snprintf(path, sizeof path, "/proc/%s/fd", e->d_name);
        DIR *fd = opendir(path);
        if (!fd) continue;
        struct dirent *g;
        while ((g = readdir(fd)) && n < max) {
            char link[340], target[64];
            snprintf(link, sizeof link, "%s/%s", path, g->d_name);
            ssize_t k = readlink(link, target, sizeof target - 1);
            if (k <= 0) continue;
            target[k] = 0;
            unsigned long i;
            if (sscanf(target, "socket:[%lu]", &i) == 1) ino[n++] = i;
        }
        closedir(fd);
    }
    closedir(d);
    return n;
}

static bool has(const unsigned long *ino, int n, unsigned long i) {
    for (int k = 0; k < n; k++) if (ino[k] == i) return true;
    return false;
}

/* /proc/net/tcp prints each 32-bit address word as the bytes sit in memory: parsing the hex back into a
 * uint32 on the same machine restores network byte order. Ports are printed in host order. */
/* 127.0.0.0/8, ::1 or ::ffff:127.x.x.x, in /proc/net/tcp's hex (the first address byte is printed last of its word) */
static bool loopback(const char *a, bool v6) {
    if (!v6) return strlen(a) == 8 && !strncasecmp(a + 6, "7F", 2);
    if (!strcasecmp(a, "00000000000000000000000001000000")) return true;
    return strlen(a) == 32 && !strncasecmp(a + 16, "FFFF0000", 8) && !strncasecmp(a + 30, "7F", 2);
}
static void scan(rb_adb_state *s, const char *file, bool v6, const unsigned long *ino, int nino) {
    FILE *f = fopen(file, "r");
    if (!f) return;
    char line[512];
    if (!fgets(line, sizeof line, f)) { fclose(f); return; }
    while (fgets(line, sizeof line, f)) {
        char la[40], ra[40];
        unsigned lp, rp, st;
        unsigned long inode;
        if (sscanf(line, " %*d: %39[0-9A-Fa-f]:%x %39[0-9A-Fa-f]:%x %x %*s %*s %*s %*s %*s %lu",
                   la, &lp, ra, &rp, &st, &inode) != 6) continue;
        if (!has(ino, nino, inode)) continue;
        if (loopback(la, v6)) continue;   /* adbd's own local socket (127.0.0.1:5037): not reachable over Wi-Fi */
        if (st == 0x0A) { s->tcp_port = (int)lp; continue; }          /* LISTEN */
        if (st != 0x01 || s->npeers >= RB_ADB_MAX_PEERS) continue;    /* ESTABLISHED only */
        rb_adb_peer *p = &s->peers[s->npeers];
        memset(p, 0, sizeof *p);
        int words = v6 ? 4 : 1;
        for (int w = 0; w < words; w++) {
            char h[9];
            memcpy(h, la + 8 * w, 8); h[8] = 0; p->local[w] = (uint32_t)strtoul(h, NULL, 16);
            memcpy(h, ra + 8 * w, 8); h[8] = 0; p->remote[w] = (uint32_t)strtoul(h, NULL, 16);
        }
        p->v6 = v6;
        p->lport = (uint16_t)lp;
        p->rport = (uint16_t)rp;
        p->port = (int)rp;
        const uint8_t *b = (const uint8_t *)p->remote;
        bool mapped = v6 && p->remote[0] == 0 && p->remote[1] == 0 && p->remote[2] == htonl(0xffff);
        if (!v6) inet_ntop(AF_INET, b, p->addr, sizeof p->addr);
        else if (mapped) inet_ntop(AF_INET, b + 12, p->addr, sizeof p->addr);
        else inet_ntop(AF_INET6, b, p->addr, sizeof p->addr);
        s->npeers++;
    }
    fclose(f);
}

static bool gadget_on(void) {   /* true when it cannot be told (no configfs gadget) */
    char v[64] = "";
    FILE *f = fopen("/config/usb_gadget/g1/UDC", "r");
    if (!f) return true;
    bool on = fgets(v, sizeof v, f) && v[0] > ' ';
    fclose(f);
    return on;
}
static bool usb_power(void) {   /* a USB supply says "online"; true when none says anything */
    DIR *d = opendir("/sys/class/power_supply");
    bool any = false, on = false;
    for (struct dirent *e; d && (e = readdir(d));) {
        char p[320], v[32] = "";
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/type", e->d_name);
        FILE *f = e->d_name[0] == '.' ? NULL : fopen(p, "r");
        if (!f) continue;
        bool usb = fgets(v, sizeof v, f) && !strncmp(v, "USB", 3);
        fclose(f);
        snprintf(p, sizeof p, "/sys/class/power_supply/%s/online", e->d_name);
        if (!usb || !(f = fopen(p, "r"))) continue;
        if (fgets(v, sizeof v, f)) { any = true; on |= v[0] == '1'; }
        fclose(f);
    }
    if (d) closedir(d);
    return !any || on;
}

int rb_adb_read(rb_adb_state *s) {
    memset(s, 0, sizeof *s);
    char v[96];
    FILE *f;
    DIR *d = opendir("/sys/class/udc");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[300];
        snprintf(path, sizeof path, "/sys/class/udc/%s/state", e->d_name);
        if ((f = fopen(path, "r"))) {
            /* mainline's driver keeps "configured" after the cable is out, or with nothing attached: so also a gadget on
             * the controller, and power on the plug */
            if (fgets(v, sizeof v, f) && !strncmp(v, "configured", 10) && gadget_on() && usb_power()) s->usb_cable = true;
            fclose(f);
        }
    }
    if (d) closedir(d);
    getprop("sys.usb.config", v, sizeof v);
    s->usb_adb = strstr(v, "adb") != NULL;
    getprop("ro.adb.secure", v, sizeof v);
    s->secure = !strcmp(v, "1");

    unsigned long ino[256];
    int n = adbd_inodes(ino, 256);
    scan(s, "/proc/net/tcp", false, ino, n);
    scan(s, "/proc/net/tcp6", true, ino, n);
    /* A computer is a connection that came in on the listening port. adbd also owns outgoing connections
     * (an `adb forward` to its own port has both ends inside adbd): those are not computers. */
    /* Blocked addresses are cut here, so they never reach the list. */
    int k = 0;
    for (int j = 0; j < s->npeers; j++) {
        if (!s->tcp_port || s->peers[j].lport != s->tcp_port) continue;
        if (is_blocked(s->peers[j].addr)) { rb_adb_disconnect(&s->peers[j]); continue; }
        s->peers[k++] = s->peers[j];
    }
    s->npeers = k;
    if (!s->tcp_port && nblocked) { fw_clear(); nblocked = 0; }   /* wireless off: start clean next time */
    listen_port = s->tcp_port;
    s->nblocked = nblocked;
    memcpy(s->blocked, blocked, sizeof blocked);

    struct ifaddrs *ifs, *i;
    if (getifaddrs(&ifs) == 0) {
        for (i = ifs; i; i = i->ifa_next)
            if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && !strncmp(i->ifa_name, "wlan", 4)) {
                inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, s->wifi_ip, sizeof s->wifi_ip);
                break;
            }
        freeifaddrs(ifs);
    }
    return 0;
}

void rb_adb_from_model(rb_adb_state *s) {
    memset(s, 0, sizeof *s);
    s->usb_cable = !strcmp(rb_get("adb_usb", "connected"), "connected");
    s->usb_adb = true;
    s->tcp_port = rb_get_int("adb_tcp_port", 0);
    s->secure = rb_get_int("adb_secure", 0) == 1;
    snprintf(s->wifi_ip, sizeof s->wifi_ip, "%s", rb_get("wifi_ip", ""));
    const char *p;
    for (int k = 0; (p = rb_get_n("adb_peer", k)) && s->npeers < RB_ADB_MAX_PEERS; k++) {
        rb_adb_peer *q = &s->peers[s->npeers];
        if (sscanf(p, "%63[^:]:%d", q->addr, &q->port) == 2) s->npeers++;
    }
    for (int k = 0; (p = rb_get_n("adb_blocked", k)) && s->nblocked < RB_ADB_MAX_BLOCKED; k++)
        snprintf(s->blocked[s->nblocked++], sizeof s->blocked[0], "%s", p);
}

bool rb_adb_same(const rb_adb_state *a, const rb_adb_state *b) {
    if (a->usb_cable != b->usb_cable || a->usb_adb != b->usb_adb || a->tcp_port != b->tcp_port ||
        a->secure != b->secure || strcmp(a->wifi_ip, b->wifi_ip) || a->npeers != b->npeers ||
        a->nblocked != b->nblocked) return false;
    for (int k = 0; k < a->nblocked; k++)
        if (strcmp(a->blocked[k], b->blocked[k])) return false;
    for (int k = 0; k < a->npeers; k++)
        if (strcmp(a->peers[k].addr, b->peers[k].addr) || a->peers[k].port != b->peers[k].port) return false;
    return true;
}

int rb_adb_ensure_usb(void) {
    char v[96];
    getprop("sys.usb.config", v, sizeof v);
    if (strstr(v, "adb")) return 0;
    char want[128];
    snprintf(want, sizeof want, "%s%sadb", (v[0] && strcmp(v, "none")) ? v : "", (v[0] && strcmp(v, "none")) ? "," : "");
    fprintf(stderr, "rb-adb: USB adb was off (sys.usb.config=%s), setting %s\n", v, want);
    return setprop("sys.usb.config", want);
}

int rb_adb_set_wireless(int port) {
    char v[16];
    snprintf(v, sizeof v, "%d", port > 0 ? port : 0);
    fprintf(stderr, "rb-adb: wireless adb %s (service.adb.tcp.port=%s), restarting adbd\n", port > 0 ? "on" : "off", v);
    if (setprop("service.adb.tcp.port", v)) return -1;
    /* so wireless adb comes back after a reboot/power cycle (Settings > Remember, default on); rb-ui-start.sh
     * restores the port and restarts adbd at boot. adbd has no key check, so a remembered peer reconnects. */
    if (rb_setting_int("remember", 1)) rb_setting_set_int("adb_wireless_port", port > 0 ? port : 0);
    return setprop("ctl.restart", "adbd");
}

int rb_adb_disconnect(const rb_adb_peer *p) {
    int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_SOCK_DIAG);
    if (fd < 0) return -1;
    struct {
        struct nlmsghdr nh;
        struct inet_diag_req_v2 r;
    } req;
    memset(&req, 0, sizeof req);
    req.nh.nlmsg_len = sizeof req;
    req.nh.nlmsg_type = SOCK_DESTROY;
    req.nh.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
    req.r.sdiag_family = p->v6 ? AF_INET6 : AF_INET;
    req.r.sdiag_protocol = IPPROTO_TCP;
    req.r.idiag_states = 1u << 1;   /* TCP_ESTABLISHED */
    req.r.id.idiag_sport = htons(p->lport);
    req.r.id.idiag_dport = htons(p->rport);
    memcpy(req.r.id.idiag_src, p->local, sizeof p->local);
    memcpy(req.r.id.idiag_dst, p->remote, sizeof p->remote);
    req.r.id.idiag_cookie[0] = req.r.id.idiag_cookie[1] = INET_DIAG_NOCOOKIE;
    struct sockaddr_nl k = {.nl_family = AF_NETLINK};
    int rc = -1;
    if (sendto(fd, &req, sizeof req, 0, (struct sockaddr *)&k, sizeof k) == (ssize_t)sizeof req) {
        char buf[512];
        ssize_t n = recv(fd, buf, sizeof buf, 0);
        struct nlmsghdr *h = (struct nlmsghdr *)buf;
        if (n >= (ssize_t)sizeof *h && h->nlmsg_type == NLMSG_ERROR) {
            int err = ((struct nlmsgerr *)NLMSG_DATA(h))->error;
            rc = err == 0 ? 0 : -1;
            if (err) fprintf(stderr, "rb-adb: disconnect %s:%d failed: %s\n", p->addr, p->port, strerror(-err));
            else fprintf(stderr, "rb-adb: disconnected %s:%d\n", p->addr, p->port);
        }
    }
    close(fd);
    return rc;
}
