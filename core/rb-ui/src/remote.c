/* The screen on a computer, through adb, over the cable or wireless:
 *     adb forward tcp:8790 tcp:8790      then http://localhost:8790 in any browser
 * A small web server in rb-ui. Nothing is installed on the computer.
 *
 * Who can reach it: it listens on 127.0.0.1 only, so not the network, only who already has adb (a root shell). A web page
 * open in that computer's browser could reach the forwarded port too: requests need a header of ours, which another page
 * can only send after asking (CORS), and that is never answered; and the Host must be this computer's own name, against
 * a page that renames its server to 127.0.0.1.
 *
 * Pictures: the framebuffer is read only after LVGL drew something, compared with what the viewer has in tiles of 40x40,
 * and the changed ones go out run-length coded (flat colours: a full screen is about 100 KB, a pressed button 2 KB).
 * Nothing is read, and the thread sleeps, while nobody looks. Taps and keys are queued and given to LVGL in its own
 * thread, like the touch screen's and a USB keyboard's. */
#include "remote.h"
#include "lvgl.h"
#include "ui.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static const char PAGE[] =
#include "remote_page.h"
;
enum { TILE = 40, QN = 128 };
static int fbfd = -1, W, H, STRIDE;
static const uint8_t *fbmem;
static bool packed;                           /* 3 bytes a pixel (the bootloader's own screen, simplefb) */
static bool swap_rb;                          /* the framebuffer is R G B x (else B G R x) */
static atomic_uint drawn = 1;                 /* counts LVGL's finished pictures */
static atomic_long looked;                    /* when a viewer last asked, in seconds */
static uint32_t *have, *now_;                 /* what the viewer has, and the picture just read */
static uint32_t have_id;                      /* the number of that picture; 0: none */
static uint8_t *out;
static pthread_mutex_t frame_lock = PTHREAD_MUTEX_INITIALIZER, q_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { int kind, x, y, down; } q[QN];   /* kind 0: touch, 1: a key (x) */
static int qn;

static long secs(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long)t.tv_sec; }
bool rb_remote_seen(void) { long l = atomic_load(&looked); return l && secs() - l < 14; }

/* ---------- to LVGL ---------- */
static void push(int kind, int x, int y, int down) {
    pthread_mutex_lock(&q_lock);
    /* a drag's points may be dropped when they pile up, a press or a release never */
    if (kind == 0 && down && qn > 1 && q[qn - 1].kind == 0 && q[qn - 1].down && q[qn - 2].kind == 0 && q[qn - 2].down &&
        qn > 8) { q[qn - 1].x = x; q[qn - 1].y = y; }
    else if (qn < QN) { q[qn].kind = kind; q[qn].x = x; q[qn].y = y; q[qn].down = down; qn++; }
    pthread_mutex_unlock(&q_lock);
}
static void key(int k) {
    if (rb_ui_key_wake()) return;
    rb_ui_key_activity();
    int code = k == 8 ? KEY_BACKSPACE : k == 10 ? KEY_ENTER : k == 27 ? KEY_ESC : 0;
    if (rb_ui_term_key(code, (char)(k < 127 && k >= 32 ? k : 0), false)) return;
    if (k == 27 || (!rb_ui_type((uint32_t)k) && k == 8)) rb_ui_back();
}
static void read_cb(lv_indev_t *in, lv_indev_data_t *d) {
    static int x, y, down;
    int keys[QN], nk = 0;
    pthread_mutex_lock(&q_lock);
    while (qn && q[0].kind == 1) { keys[nk++] = q[0].x; memmove(q, q + 1, (size_t)--qn * sizeof q[0]); }
    if (qn) {
        x = q[0].x; y = q[0].y; down = q[0].down;
        memmove(q, q + 1, (size_t)--qn * sizeof q[0]);
    }
    d->continue_reading = qn > 0;
    pthread_mutex_unlock(&q_lock);
    for (int i = 0; i < nk; i++) key(keys[i]);
    d->point.x = x;
    d->point.y = y;
    d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (lv_indev_get_read_timer(in)) lv_timer_set_period(lv_indev_get_read_timer(in), down || lv_indev_get_scroll_obj(in) ? 16 : 33);   /* idle: 30 looks a second */
}
static void drawn_cb(lv_event_t *e) { (void)e; atomic_fetch_add(&drawn, 1); }

/* ---------- the picture ---------- */
static void grab(uint32_t *to) {
    struct fb_var_screeninfo v;
    int yo = ioctl(fbfd, FBIOGET_VSCREENINFO, &v) ? 0 : (int)v.yoffset;
    for (int y = 0; y < H; y++, to += W) {
        const uint8_t *l = fbmem + (size_t)(y + yo) * (size_t)STRIDE;
        if (!packed) { memcpy(to, l, (size_t)W * 4); continue; }
        /* a line at a time out of the slow, uncached screen memory, then pixel by pixel */
        static uint8_t row[4096 * 3];
        memcpy(row, l, (size_t)W * 3);
        for (int x = 0; x < W; x++) to[x] = row[x * 3] | (uint32_t)row[x * 3 + 1] << 8 | (uint32_t)row[x * 3 + 2] << 16;
    }
}
static size_t tile(uint8_t *p, int tx, int ty) {   /* its bytes, or 0 when the viewer has it */
    int w = W - tx < TILE ? W - tx : TILE, h = H - ty < TILE ? H - ty : TILE;
    bool same = have_id != 0;
    for (int y = 0; y < h && same; y++)
        same = !memcmp(now_ + (size_t)(ty + y) * (size_t)W + tx, have + (size_t)(ty + y) * (size_t)W + tx, (size_t)w * 4);
    if (same) return 0;
    uint8_t *s = p;
    const uint16_t head[4] = {(uint16_t)tx, (uint16_t)ty, (uint16_t)w, (uint16_t)h};
    memcpy(p, head, 8);
    p += 8;
    int n = 0;
    uint32_t last = 0;
    for (int i = 0; i <= w * h; i++) {
        uint32_t c = i < w * h ? now_[(size_t)(ty + i / w) * (size_t)W + tx + i % w] & 0xffffff : 0;
        if (n && (i == w * h || c != last || n == 256)) {
            p[0] = (uint8_t)(n - 1);
            p[1] = (uint8_t)(swap_rb ? last : last >> 16);
            p[2] = (uint8_t)(last >> 8);
            p[3] = (uint8_t)(swap_rb ? last >> 16 : last);
            p += 4;
            n = 0;
        }
        last = c;
        n++;
    }
    for (int y = 0; y < h; y++)
        memcpy(have + (size_t)(ty + y) * (size_t)W + tx, now_ + (size_t)(ty + y) * (size_t)W + tx, (size_t)w * 4);
    return (size_t)(p - s);
}

/* ---------- HTTP ---------- */
static bool send_all(int s, const void *b, size_t n) {
    for (const char *p = b; n;) {
        ssize_t r = send(s, p, n, MSG_NOSIGNAL);
        if (r <= 0) return false;
        p += r;
        n -= (size_t)r;
    }
    return true;
}
static bool answer(int s, int code, const char *type, const void *body, size_t n) {
    char h[400];
    int k = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
                     "X-Frame-Options: DENY\r\nContent-Security-Policy: default-src 'self' 'unsafe-inline' data:; frame-ancestors "
                     "'none'\r\n\r\n", code, code == 200 ? "OK" : code == 204 ? "Nothing new" : "No", type, n);
    return send_all(s, h, (size_t)k) && (!n || send_all(s, body, n));
}
static bool frame(int s, uint32_t id) {
    static uint32_t count;
    static unsigned at;
    pthread_mutex_lock(&frame_lock);
    if (!id || id != have_id) have_id = 0;   /* a new viewer (or one that missed a picture): the whole screen */
    bool ok;
    for (int waited = 0;; waited += 16) {
        atomic_store(&looked, secs());
        unsigned d = atomic_load(&drawn);
        if (!have_id || d != at) {
            at = d;
            grab(now_);
            uint8_t *p = out + 8;
            for (int y = 0; y < H; y += TILE)
                for (int x = 0; x < W; x += TILE) p += tile(p, x, y);
            if (p > out + 8) {
                if (!++count) count = 1;
                have_id = count;
                const uint16_t wh[2] = {(uint16_t)W, (uint16_t)H};
                memcpy(out, &have_id, 4);
                memcpy(out + 4, wh, 4);
                ok = answer(s, 200, "application/octet-stream", out, (size_t)(p - out));
                break;
            }
        }
        if (waited >= 8000) { ok = answer(s, 204, "text/plain", NULL, 0); break; }
        struct pollfd pf = {.fd = s, .events = POLLIN};
        if (poll(&pf, 1, 16) > 0) { ok = false; break; }   /* it went away */
    }
    pthread_mutex_unlock(&frame_lock);
    return ok;
}
static const char *header(const char *req, const char *name) {
    size_t n = strlen(name);
    for (const char *l = strstr(req, "\r\n"); l && l[2] && l[2] != '\r'; l = strstr(l + 2, "\r\n"))
        if (!strncasecmp(l + 2, name, n) && l[2 + n] == ':') { l += 3 + n; while (*l == ' ') l++; return l; }
    return NULL;
}
static bool own_host(const char *h) {
    size_t n = h ? strcspn(h, ":\r\n") : 0;
    return n && ((n == 9 && (!strncasecmp(h, "localhost", 9) || !strncmp(h, "127.0.0.1", 9))));
}
static void *serve(void *arg) {
    int s = (int)(intptr_t)arg;
    char r[4096];
    size_t n = 0;
    for (;;) {
        char *end;
        r[n] = 0;
        while (!(end = strstr(r, "\r\n\r\n"))) {
            ssize_t k = n < sizeof r - 1 ? recv(s, r + n, sizeof r - 1 - n, 0) : 0;
            if (k <= 0) goto bye;
            r[n += (size_t)k] = 0;
        }
        *end = 0;   /* (the last header line keeps its own end: header() looks at line starts) */
        int a, b, c;
        unsigned id;
        bool ok, ours = header(r, "X-RobustBoot") != NULL, host = own_host(header(r, "Host"));
        if (!host) ok = answer(s, 403, "text/plain", "open it as localhost\n", 21);
        else if (!strncmp(r, "GET / ", 6)) ok = answer(s, 200, "text/html; charset=utf-8", PAGE, sizeof PAGE - 1);
        else if (!ours) ok = answer(s, 403, "text/plain", "no\n", 3);
        else if (sscanf(r, "GET /frame?%u ", &id) == 1) ok = frame(s, id);
        else if (sscanf(r, "POST /touch?%d,%d,%d ", &a, &b, &c) == 3) {
            push(0, a < 0 ? 0 : a >= W ? W - 1 : a, b < 0 ? 0 : b >= H ? H - 1 : b, c != 0);
            ok = answer(s, 204, "text/plain", NULL, 0);
        } else if (sscanf(r, "POST /key?%d ", &a) == 1 && a > 0 && a < 0x110000) {
            push(1, a, 0, 0);
            ok = answer(s, 204, "text/plain", NULL, 0);
        } else ok = answer(s, 404, "text/plain", "no\n", 3);
        if (!ok) break;
        size_t used = (size_t)(end + 4 - r);   /* no request of the page has a body */
        memmove(r, r + used, n -= used);
    }
bye:
    close(s);
    return NULL;
}
/* an add-on (its own user ids, core/rb-addon) is not to press RobustBoot's buttons: whose connection is it? */
static bool from_addon(int s) {
    struct sockaddr_in6 a;
    socklen_t n = sizeof a;
    if (getpeername(s, (struct sockaddr *)&a, &n)) return true;
    unsigned port = ntohs(a.sin6_family == AF_INET6 ? a.sin6_port : ((struct sockaddr_in *)&a)->sin_port), at, uid;
    bool found = false;
    for (int i = 0; i < 2; i++) {
        char l[300];
        FILE *f = fopen(i ? "/proc/net/tcp6" : "/proc/net/tcp", "re");
        while (f && fgets(l, sizeof l, f))
            if (sscanf(l, "%*d: %*[0-9A-Fa-f]:%x %*s %*s %*s %*s %*s %u", &at, &uid) == 2 && at == port && uid >= 0x10000000u && uid < 0x20000000u) found = true;
        if (f) fclose(f);
    }
    return found;
}
static void *listener(void *arg) {
    int l = (int)(intptr_t)arg;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 64 * 1024);
    for (;;) {
        int s = accept4(l, NULL, NULL, SOCK_CLOEXEC);
        if (s < 0) { usleep(200000); continue; }
        if (from_addon(s)) { close(s); continue; }
        int one = 1;
        struct timeval tv = {.tv_sec = 60};
        setsockopt(s, IPPROTO_TCP, 1 /* TCP_NODELAY */, &one, sizeof one);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        pthread_t t;
        if (pthread_create(&t, &at, serve, (void *)(intptr_t)s)) close(s);
    }
    return NULL;
}
void rb_remote_start(const char *fb, bool rgbx) {
    struct fb_var_screeninfo v = {0};
    struct fb_fix_screeninfo f;
    fbfd = open(fb, O_RDWR | O_CLOEXEC);
    if (fbfd < 0 || ioctl(fbfd, FBIOGET_VSCREENINFO, &v) || ioctl(fbfd, FBIOGET_FSCREENINFO, &f) ||
        (v.bits_per_pixel != 32 && (v.bits_per_pixel != 24 || v.xres > 4096))) {
        fprintf(stderr, "rb-ui: the screen remote does not know this screen (%u bits)\n", fbfd < 0 ? 0 : v.bits_per_pixel);
        return;
    }
    packed = v.bits_per_pixel == 24;
    W = (int)v.xres; H = (int)v.yres; STRIDE = (int)f.line_length;
    swap_rb = packed ? v.red.offset == 0 : rgbx;
    fbmem = mmap(NULL, f.smem_len, PROT_READ, MAP_SHARED, fbfd, 0);
    if (fbmem == MAP_FAILED) return;
    size_t px = (size_t)W * (size_t)H, tiles = (size_t)(W / TILE + 1) * (size_t)(H / TILE + 1);
    have = malloc(px * 4); now_ = malloc(px * 4); out = malloc(px * 4 + tiles * 8 + 8);   /* the worst: no run at all */
    int l = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0), one = 1;
    setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(RB_REMOTE_PORT), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    pthread_t t;
    if (!have || !now_ || !out || l < 0 || bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 8) ||
        pthread_create(&t, NULL, listener, (void *)(intptr_t)l)) {
        fprintf(stderr, "rb-ui: the screen remote cannot start\n");
        if (l >= 0) close(l);
        return;
    }
    pthread_detach(t);
    lv_display_add_event_cb(lv_display_get_default(), drawn_cb, LV_EVENT_REFR_READY, NULL);
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, read_cb);
}
