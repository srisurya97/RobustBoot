/* term.c: see term.h. The screen understands what busybox's sh, ls, vi, top and less send with TERM=xterm: cursor
 * moves, erasing, scroll regions, insert/delete, colours (16; 256 and true colour are mapped onto them), the
 * alternate screen, and the cursor position report. UTF-8 is read; only ASCII can be drawn (the font), so box
 * lines become - | + and anything else ?. */
#define _GNU_SOURCE
#include "term.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define MAXC 160
#define MAXR 120
#define HIST 2000

static term_cell scr_main[MAXR][MAXC], scr_alt[MAXR][MAXC];
static term_cell (*S)[MAXC] = scr_main;
static term_cell hist[HIST][MAXC];
static int hstart, hcount;
static int C = 64, R = 24;
static int cx, cy, top, bot = 23;
static bool wrapnext, autowrap = true, cur_shown = true, app_cursor, alt;
static uint8_t cfg = TERM_DEFAULT, cbg = TERM_DEFAULT, cat;
static int sx, sy, alt_sx, alt_sy;
static uint8_t sfg = TERM_DEFAULT, sbg = TERM_DEFAULT, sat;
/* the parser */
enum { GROUND, ESC, CSI, OSC, OSC_ESC, SKIP1 };
static int st = GROUND;
static int par[16], npar;
static bool par_any;
static char priv;
static uint32_t ucp;
static int uleft;

static int mfd = -1;
static pid_t pid = -1;

static term_cell blank(void) { return (term_cell){' ', TERM_DEFAULT, cbg, 0}; }
static void init_once(void) {   /* the screens start empty in the default colours (static memory is zeros: colour 0) */
    static bool done;
    if (done) return;
    done = true;
    term_cell b = {' ', TERM_DEFAULT, TERM_DEFAULT, 0};
    for (int r = 0; r < MAXR; r++)
        for (int x = 0; x < MAXC; x++) scr_main[r][x] = scr_alt[r][x] = b;
}
static void clear_cells(int r, int x0, int x1) {   /* [x0, x1) */
    term_cell b = blank();
    for (int x = x0 < 0 ? 0 : x0; x < x1 && x < MAXC; x++) S[r][x] = b;
}
static void clear_rows(int r0, int r1) { for (int r = r0; r < r1; r++) clear_cells(r, 0, MAXC); }
static void push_history(int r) {
    int i = (hstart + hcount) % HIST;
    if (hcount < HIST) hcount++;
    else hstart = (hstart + 1) % HIST;
    memcpy(hist[i], S[r], sizeof hist[i]);
}
static void scroll_up(int t, int b, int n) {   /* rows t..b move up n; the top ones go to the history */
    if (n > b - t + 1) n = b - t + 1;
    if (n <= 0) return;
    if (t == 0 && !alt) for (int i = 0; i < n; i++) push_history(i);
    memmove(S[t], S[t + n], sizeof S[0] * (size_t)(b - t + 1 - n));
    clear_rows(b - n + 1, b + 1);
}
static void scroll_down(int t, int b, int n) {
    if (n > b - t + 1) n = b - t + 1;
    if (n <= 0) return;
    memmove(S[t + n], S[t], sizeof S[0] * (size_t)(b - t + 1 - n));
    clear_rows(t, t + n);
}
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void newline(void) {
    if (cy == bot) scroll_up(top, bot, 1);
    else if (cy < R - 1) cy++;
}
static void put(uint8_t ch) {
    if (wrapnext) { cx = 0; newline(); wrapnext = false; }
    S[cy][cx] = (term_cell){ch, cfg, cbg, cat};
    if (cx == C - 1) wrapnext = autowrap;
    else cx++;
}
static void reply(const char *s) { if (mfd >= 0 && write(mfd, s, strlen(s)) < 0) {} }

static void set_alt(bool on) {
    if (on == alt) return;
    if (on) { alt_sx = cx; alt_sy = cy; S = scr_alt; alt = true; clear_rows(0, MAXR); }
    else { S = scr_main; alt = false; cx = alt_sx; cy = alt_sy; }
    top = 0; bot = R - 1; wrapnext = false;
}
static void reset(void) {
    set_alt(false);
    cfg = cbg = TERM_DEFAULT; cat = 0;
    clear_rows(0, MAXR);
    cx = cy = 0; top = 0; bot = R - 1;
    wrapnext = false; autowrap = true; cur_shown = true; app_cursor = false;
}

static uint8_t color256(int n) {   /* the nearest of the 16 */
    if (n < 16) return (uint8_t)n;
    int r, g, b;
    if (n >= 232) r = g = b = (n - 232) * 10 + 8;
    else { n -= 16; r = n / 36 * 51; g = n / 6 % 6 * 51; b = n % 6 * 51; }
    int hi = (r > 170 || g > 170 || b > 170) ? 8 : 0, m = (r + g + b) / 3;
    if (r < m + 40 && g < m + 40 && b < m + 40 && r > m - 40 && g > m - 40 && b > m - 40)   /* grey */
        return m < 60 ? 0 : m < 140 ? 8 : m < 210 ? 7 : 15;
    return (uint8_t)(hi | (r > 85 ? 1 : 0) | (g > 85 ? 2 : 0) | (b > 85 ? 4 : 0));
}
static uint8_t rgb16(int r, int g, int b) {
    int n = 16 + (r * 5 / 255) * 36 + (g * 5 / 255) * 6 + b * 5 / 255;
    return color256(n);
}
static void sgr(void) {
    if (!npar) { npar = 1; par[0] = 0; }
    for (int i = 0; i < npar; i++) {
        int p = par[i];
        if (p == 0) { cfg = cbg = TERM_DEFAULT; cat = 0; }
        else if (p == 1) cat |= TERM_BOLD;
        else if (p == 22) cat &= (uint8_t)~TERM_BOLD;
        else if (p == 4) cat |= TERM_UNDERLINE;
        else if (p == 24) cat &= (uint8_t)~TERM_UNDERLINE;
        else if (p == 7) cat |= TERM_REVERSE;
        else if (p == 27) cat &= (uint8_t)~TERM_REVERSE;
        else if (p >= 30 && p <= 37) cfg = (uint8_t)(p - 30);
        else if (p == 39) cfg = TERM_DEFAULT;
        else if (p >= 40 && p <= 47) cbg = (uint8_t)(p - 40);
        else if (p == 49) cbg = TERM_DEFAULT;
        else if (p >= 90 && p <= 97) cfg = (uint8_t)(p - 90 + 8);
        else if (p >= 100 && p <= 107) cbg = (uint8_t)(p - 100 + 8);
        else if ((p == 38 || p == 48) && i + 1 < npar) {
            uint8_t c = TERM_DEFAULT;
            if (par[i + 1] == 5 && i + 2 < npar) { c = color256(par[i + 2] & 255); i += 2; }
            else if (par[i + 1] == 2 && i + 4 < npar) { c = rgb16(par[i + 2] & 255, par[i + 3] & 255, par[i + 4] & 255); i += 4; }
            else i = npar;
            if (p == 38) cfg = c; else cbg = c;
        }
    }
}

static void csi(char f) {
    int n = par_any && npar && par[0] ? par[0] : 1;   /* the count most commands take */
    int p0 = npar ? par[0] : 0;
    char t[32];
    if (priv == '?') {
        if (f != 'h' && f != 'l') return;
        bool on = f == 'h';
        for (int i = 0; i < npar; i++)
            switch (par[i]) {
            case 1: app_cursor = on; break;
            case 7: autowrap = on; break;
            case 25: cur_shown = on; break;
            case 47: case 1047: set_alt(on); break;
            case 1049: if (on) { sx = cx; sy = cy; } set_alt(on); if (!on) { cx = sx; cy = sy; } break;
            }
        return;
    }
    if (priv) return;   /* > = and the like: nothing we answer */
    wrapnext = false;
    switch (f) {
    case 'A': cy = clamp(cy - n, cy >= top ? top : 0, R - 1); break;
    case 'B': case 'e': cy = clamp(cy + n, 0, cy <= bot ? bot : R - 1); break;
    case 'C': case 'a': cx = clamp(cx + n, 0, C - 1); break;
    case 'D': cx = clamp(cx - n, 0, C - 1); break;
    case 'E': cx = 0; cy = clamp(cy + n, 0, R - 1); break;
    case 'F': cx = 0; cy = clamp(cy - n, 0, R - 1); break;
    case 'G': case '`': cx = clamp(n - 1, 0, C - 1); break;
    case 'd': cy = clamp(n - 1, 0, R - 1); break;
    case 'H': case 'f':
        cy = clamp((npar > 0 && par[0] ? par[0] : 1) - 1, 0, R - 1);
        cx = clamp((npar > 1 && par[1] ? par[1] : 1) - 1, 0, C - 1);
        break;
    case 'J':
        if (p0 == 0) { clear_cells(cy, cx, MAXC); clear_rows(cy + 1, R); }
        else if (p0 == 1) { clear_rows(0, cy); clear_cells(cy, 0, cx + 1); }
        else { clear_rows(0, R); if (p0 == 3) hcount = hstart = 0; }
        break;
    case 'K':
        if (p0 == 0) clear_cells(cy, cx, MAXC);
        else if (p0 == 1) clear_cells(cy, 0, cx + 1);
        else clear_cells(cy, 0, MAXC);
        break;
    case 'L': if (cy >= top && cy <= bot) { bool a = alt; alt = true; scroll_down(cy, bot, n); alt = a; } break;
    case 'M': if (cy >= top && cy <= bot) { bool a = alt; alt = true; scroll_up(cy, bot, n); alt = a; } break;
    case 'P':
        n = n > C - cx ? C - cx : n;
        memmove(&S[cy][cx], &S[cy][cx + n], sizeof(term_cell) * (size_t)(C - cx - n));
        clear_cells(cy, C - n, C);
        break;
    case '@':
        n = n > C - cx ? C - cx : n;
        memmove(&S[cy][cx + n], &S[cy][cx], sizeof(term_cell) * (size_t)(C - cx - n));
        clear_cells(cy, cx, cx + n);
        break;
    case 'X': clear_cells(cy, cx, cx + n > C ? C : cx + n); break;
    case 'S': scroll_up(top, bot, n); break;
    case 'T': scroll_down(top, bot, n); break;
    case 'm': sgr(); break;
    case 'r':
        top = clamp((npar > 0 && par[0] ? par[0] : 1) - 1, 0, R - 1);
        bot = clamp((npar > 1 && par[1] ? par[1] : R) - 1, 0, R - 1);
        if (top >= bot) { top = 0; bot = R - 1; }
        cx = cy = 0;
        break;
    case 's': sx = cx; sy = cy; break;
    case 'u': cx = clamp(sx, 0, C - 1); cy = clamp(sy, 0, R - 1); break;
    case 'n':
        if (p0 == 6) { snprintf(t, sizeof t, "\033[%d;%dR", cy + 1, cx + 1); reply(t); }
        else if (p0 == 5) reply("\033[0n");
        break;
    case 'c': if (!p0) reply("\033[?1;2c"); break;
    }
}

static void esc(char c) {
    st = GROUND;
    switch (c) {
    case '[': st = CSI; npar = 0; par_any = false; priv = 0; memset(par, 0, sizeof par); break;
    case ']': st = OSC; break;
    case '(': case ')': case '*': case '+': case '#': case '%': st = SKIP1; break;
    case '7': sx = cx; sy = cy; sfg = cfg; sbg = cbg; sat = cat; break;
    case '8': cx = clamp(sx, 0, C - 1); cy = clamp(sy, 0, R - 1); cfg = sfg; cbg = sbg; cat = sat; wrapnext = false; break;
    case 'D': newline(); break;
    case 'E': cx = 0; newline(); break;
    case 'M': if (cy == top) scroll_down(top, bot, 1); else if (cy > 0) cy--; break;
    case 'c': reset(); break;
    }
}

static void glyph(uint32_t cp) {   /* a character beyond ASCII */
    if (cp >= 0x2500 && cp <= 0x257f) {   /* box drawing */
        if (cp <= 0x2501 || (cp >= 0x2504 && cp <= 0x2505) || (cp >= 0x2508 && cp <= 0x2509) || cp == 0x254c || cp == 0x2550) put('-');
        else if (cp <= 0x2503 || cp == 0x2506 || cp == 0x2507 || cp == 0x250a || cp == 0x250b || cp == 0x2551) put('|');
        else put('+');
    } else if (cp == 0xa0) put(' ');
    else if (cp == 0x2018 || cp == 0x2019) put('\'');
    else if (cp == 0x201c || cp == 0x201d) put('"');
    else if (cp == 0x2013 || cp == 0x2014) put('-');
    else if (cp == 0x2026) { put('.'); put('.'); put('.'); }
    else if (cp >= 0x300 && cp < 0x370) {}   /* combining marks: nothing */
    else put('?');
}

void term_feed(const char *s, size_t len) {
    init_once();
    for (size_t i = 0; i < len; i++) {
        uint8_t c = (uint8_t)s[i];
        if (st == OSC) { if (c == 7) st = GROUND; else if (c == 27) st = OSC_ESC; continue; }
        if (st == OSC_ESC) { st = c == '\\' ? GROUND : OSC; continue; }
        if (st == SKIP1) { st = GROUND; continue; }
        if (c < 32 || c == 127) {   /* controls act in every state (VT100), ESC starts over */
            switch (c) {
            case 8: if (cx > 0) cx--; wrapnext = false; break;
            case 9: cx = clamp((cx / 8 + 1) * 8, 0, C - 1); break;
            case 10: case 11: case 12: newline(); break;
            case 13: cx = 0; wrapnext = false; break;
            case 24: case 26: st = GROUND; break;
            case 27: st = ESC; break;
            }
            uleft = 0;
            continue;
        }
        if (st == ESC) { esc((char)c); continue; }
        if (st == CSI) {
            if (c >= '0' && c <= '9') {
                if (!npar) npar = 1;
                if (par[npar - 1] < 100000) par[npar - 1] = par[npar - 1] * 10 + (c - '0');
                par_any = true;
            } else if (c == ';' || c == ':') { if (!npar) npar = 1; if (npar < 16) npar++; par_any = true; }
            else if (c >= '<' && c <= '?') priv = (char)c;
            else if (c >= 0x40 && c <= 0x7e) { st = GROUND; csi((char)c); }
            continue;
        }
        if (c < 0x80) { uleft = 0; put(c); continue; }
        if (c >= 0xc0) {   /* the start of a UTF-8 character */
            uleft = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
            ucp = c & (c >= 0xf0 ? 7 : c >= 0xe0 ? 15 : 31);
            continue;
        }
        if (uleft) { ucp = ucp << 6 | (c & 63); if (!--uleft) glyph(ucp); }
        else glyph(c);   /* a stray byte (Latin-1) */
    }
}

int term_cols(void) { return C; }
int term_rows(void) { return R; }
int term_history(void) { return alt ? 0 : hcount; }
const term_cell *term_line(int i) {
    init_once();
    int h = term_history();
    if (i < h) return hist[(hstart + i) % HIST];
    i -= h;
    return S[clamp(i, 0, R - 1)];
}
bool term_cursor(int *x, int *y) { *x = cx; *y = cy; return cur_shown; }
bool term_app_cursor(void) { return app_cursor; }
bool term_running(void) { return mfd >= 0; }

void term_size(int cols, int rows) {
    init_once();
    cols = clamp(cols, 10, MAXC); rows = clamp(rows, 4, MAXR);
    if (cols == C && rows == R) return;
    if (rows < R && cy >= rows) {   /* keep the cursor's line in view: the lines above go to the history */
        int n = cy - rows + 1;
        scroll_up(0, R - 1, n);
        cy -= n;
    }
    term_cell b = blank();
    for (int r = 0; r < MAXR; r++)   /* columns and rows that appear start empty */
        for (int x = 0; x < MAXC; x++)
            if (x >= C || r >= R) scr_main[r][x] = scr_alt[r][x] = b;
    C = cols; R = rows;
    top = 0; bot = R - 1;
    cx = clamp(cx, 0, C - 1); cy = clamp(cy, 0, R - 1); wrapnext = false;
    if (mfd >= 0) {
        struct winsize ws = {.ws_row = (unsigned short)R, .ws_col = (unsigned short)C};
        ioctl(mfd, TIOCSWINSZ, &ws);   /* the kernel tells the shell's foreground programs (SIGWINCH) */
    }
}

bool term_start(const char *dir) {
    if (mfd >= 0) return true;
    int m = posix_openpt(O_RDWR | O_NOCTTY);
    if (m < 0 || grantpt(m) || unlockpt(m)) { if (m >= 0) close(m); return false; }
    const char *name = ptsname(m);
    if (!name) { close(m); return false; }
    char sname[64];
    snprintf(sname, sizeof sname, "%s", name);
    struct winsize ws = {.ws_row = (unsigned short)R, .ws_col = (unsigned short)C};
    ioctl(m, TIOCSWINSZ, &ws);
    pid_t p = fork();
    if (p < 0) { close(m); return false; }
    if (p == 0) {   /* the shell: its own session, the pseudo-terminal as its controlling terminal */
        setsid();
        int s = open(sname, O_RDWR);
        if (s < 0) _exit(127);
        ioctl(s, TIOCSCTTY, 0);
        dup2(s, 0); dup2(s, 1); dup2(s, 2);
        for (int fd = 3; fd < 1024; fd++) close(fd);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        for (int sig = 1; sig < 32; sig++) signal(sig, SIG_DFL);
        if (!dir || !dir[0] || chdir(dir)) { if (chdir("/")) {} }
        const char *path = getenv("PATH");
        char np[1024];
        snprintf(np, sizeof np, "/rb/bin:%s", path ? path : "/system/bin:/bin");
        setenv("PATH", np, 1);
        setenv("TERM", "xterm", 1);
        setenv("HOME", "/tmp", 1);
        setenv("PS1", "\\w # ", 1);
        setenv("HISTFILE", "/tmp/.ash_history", 1);
        unsetenv("ENV");
        execl("/rb/bin/busybox", "sh", "-i", (char *)NULL);
        execl("/system/bin/sh", "sh", "-i", (char *)NULL);
        execl("/bin/sh", "sh", "-i", (char *)NULL);
        _exit(127);
    }
    fcntl(m, F_SETFL, fcntl(m, F_GETFL) | O_NONBLOCK);
    fcntl(m, F_SETFD, FD_CLOEXEC);
    mfd = m; pid = p;
    return true;
}

int term_poll(void) {
    if (mfd < 0) return 0;
    char b[8192];
    ssize_t r;
    size_t got = 0;
    while ((r = read(mfd, b, sizeof b)) > 0) {
        term_feed(b, (size_t)r);
        got += (size_t)r;
        if (got >= 256 * 1024) break;   /* a flood (cat of a big file): draw now, read the rest next time */
    }
    if (r == 0 || (r < 0 && errno != EAGAIN && errno != EINTR)) {   /* EIO: the shell and everything it ran ended */
        close(mfd); mfd = -1;
        if (pid > 0) waitpid(pid, NULL, WNOHANG);
        pid = -1;
        cfg = cbg = TERM_DEFAULT; cat = 0; set_alt(false);
        const char *m = "\r\n[the shell ended: a key starts a new one]\r\n";
        term_feed(m, strlen(m));
        return -1;
    }
    return got > 0;
}

void term_send(const char *s, size_t n) {
    if (mfd < 0) return;
    for (int tries = 0; n && tries < 50; tries++) {
        ssize_t w = write(mfd, s, n);
        if (w > 0) { s += w; n -= (size_t)w; continue; }
        if (w < 0 && errno != EAGAIN && errno != EINTR) return;
        usleep(2000);
    }
}
