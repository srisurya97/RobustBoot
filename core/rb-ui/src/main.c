/* rb-ui: RobustBoot's touch UI.
 *   rb-ui --model FILE --snapshot DIR [--width 720 --height 1280]   render every screen to DIR/<screen>.png
 *   rb-ui --model FILE [--fb /dev/graphics/fb0] [--fb-format RGBX_8888|BGRX_8888] [--touch /dev/input/eventN |
 *         --touch-name NAME] [--settings FILE]
 *         --settings: where settings that survive a reboot are kept (default /cache/robustboot/settings.conf)
 *         --power-up: started from the boot partition at power-up: the boot menu or the default system
 *         run on the phone (DISPLAY_* / touch values come from the device profile)
 */
#include "lvgl.h"
#include "model.h"
#include "ui.h"
#include "orient.h"
#include "settings.h"
#include "touch.h"
#include "vibrate.h"
#include "remote.h"
#include <sys/syscall.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/stat.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <linux/input.h>
#include <sys/ioctl.h>

int rb_write_png(const char *path, const uint8_t *xrgb, int w, int h);

static uint8_t *snap_buf;

/* RB_UI_DEBUG=1: print what LVGL sees from the touch device, every 50 ms while pressed */
static void debug_touch(lv_timer_t *t) {
    lv_indev_t *in = lv_timer_get_user_data(t);
    static int was;
    int st = lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (st || was) fprintf(stderr, "rb-ui: touch %s at %d,%d\n", st ? "PRESSED" : "released", (int)p.x, (int)p.y);
    was = st;
}

static void snap_flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    (void)a; (void)px;   /* FULL render mode: the draw buffer itself is the whole frame */
    lv_display_flush_ready(d);
}

/* The /dev/input/eventN whose device name is one of `names` (comma-separated: one phone model can ship with
 * different touch panels; event numbers can change between boots) */
static const char *find_input(const char *names) {
    static char path[40];
    for (int i = 0; i < 32; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        char n[128] = "";
        ioctl(fd, EVIOCGNAME(sizeof n), n);
        close(fd);
        size_t l = strlen(n);
        for (const char *p = names; l && *p; ) {
            const char *e = strchr(p, ',');
            size_t k = e ? (size_t)(e - p) : strlen(p);
            if (k == l && !strncmp(p, n, l)) return path;
            p += k + (e != NULL);
        }
    }
    /* None of the names: the first touchscreen there is (a direct multitouch device). A model can ship with a touch
     * panel the profile does not list yet; the log says which one was taken, for the profile. */
    for (int i = 0; i < 32; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        unsigned char abs[ABS_MAX / 8 + 1] = {0}, prop[INPUT_PROP_MAX / 8 + 1] = {0};
        char n[128] = "";
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
        ioctl(fd, EVIOCGPROP(sizeof prop), prop);
        ioctl(fd, EVIOCGNAME(sizeof n), n);
        close(fd);
        if ((abs[ABS_MT_POSITION_X / 8] & (1 << (ABS_MT_POSITION_X % 8))) &&
            (prop[INPUT_PROP_DIRECT / 8] & (1 << (INPUT_PROP_DIRECT % 8)))) {
            fprintf(stderr, "rb-ui: no input device named %s; using the touchscreen \"%s\" (%s): add it to "
                    "INPUT_TOUCH_NAME in device.env\n", names, n, path);
            return path;
        }
    }
    fprintf(stderr, "rb-ui: no input device named %s, and no touchscreen found\n", names);
    return NULL;
}

/* Is this key held now, on any input device? (KEY_VOLUMEUP / KEY_VOLUMEDOWN at power-up) */
static bool key_held(int code) {
    char path[40];
    for (int i = 0; i < 32; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        unsigned char keys[KEY_MAX / 8 + 1] = {0};
        bool held = ioctl(fd, EVIOCGKEY(sizeof keys), keys) >= 0 && (keys[code / 8] & (1 << (code % 8)));
        close(fd);
        if (held) return true;
    }
    return false;
}

/* Keys: Power, Volume Up and Volume Down, from every input device that has one, except the touch panel. Only
 * these three codes count: tap-to-wake gestures send KEY_WAKEUP, which is ignored. Presses and releases are queued
 * so a quick press is never lost between two reads. */
static int kfd[8], nkfd;
static struct { uint32_t key; bool down; } kq[32];
static int kq_n, kq_swallow;
static uint32_t k_last;
static uint32_t key_map(int code) {
    return code == KEY_VOLUMEUP ? LV_KEY_PREV : code == KEY_VOLUMEDOWN ? LV_KEY_NEXT : code == KEY_POWER ? LV_KEY_ENTER : 0;
}
static void keys_open(const char *touch) {
    char path[40];
    for (int i = 0; i < 32 && nkfd < 8; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        if (touch && !strcmp(path, touch)) continue;
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned char b[KEY_MAX / 8 + 1] = {0};
#define HAS(c) (b[(c) / 8] & (1 << ((c) % 8)))
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof b), b) >= 0 && (HAS(KEY_POWER) || HAS(KEY_VOLUMEUP) || HAS(KEY_VOLUMEDOWN)))
            kfd[nkfd++] = fd;
        else close(fd);
#undef HAS
    }
}
/* ---------- USB keyboards and mice (HID, on OTG): found when plugged in (scanned every second) ---------- */
static char touch_path[40];
static int hfd[8], htype[8], nhfd;   /* 1 = keyboard, 2 = mouse */
static char hpath[8][24];
static bool hid_shift, hid_caps, hid_ctrl;
static int m_x = 360, m_y = 640, m_dx, m_dy, m_wheel;
static bool m_left, m_seen;
static lv_obj_t *m_cursor;
static void kq_push(uint32_t k) {   /* a press and its release */
    if (kq_n < 31) { kq[kq_n].key = k; kq[kq_n].down = true; kq[kq_n + 1].key = k; kq[kq_n + 1].down = false; kq_n += 2; }
}
static bool open_already(const char *path) {
    if (!strcmp(path, touch_path)) return true;
    for (int i = 0; i < nhfd; i++) if (!strcmp(hpath[i], path)) return true;
    return false;
}
/* Looking means opening each input device, and closing one waits for the kernel's RCU grace period (about 0.15 s
 * on an Android 4.19 kernel, measured): looking every second froze the screen a third of the time. So it looks again only when a
 * device appeared or went (devtmpfs changes /dev/input's times then). */
static void hid_scan(lv_timer_t *t) {
    static struct timespec seen_m, seen_c;
    struct stat ds;
    if (t && !stat("/dev/input", &ds) && ds.st_mtim.tv_sec == seen_m.tv_sec && ds.st_mtim.tv_nsec == seen_m.tv_nsec &&
        ds.st_ctim.tv_sec == seen_c.tv_sec && ds.st_ctim.tv_nsec == seen_c.tv_nsec) return;
    if (!stat("/dev/input", &ds)) { seen_m = ds.st_mtim; seen_c = ds.st_ctim; }
    char path[24];
    for (int i = 0; i < 32 && nhfd < 8; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        if (open_already(path)) continue;
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned char k[KEY_MAX / 8 + 1] = {0}, r[REL_MAX / 8 + 1] = {0};
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof k), k);
        ioctl(fd, EVIOCGBIT(EV_REL, sizeof r), r);
#define B(a, c) ((a)[(c) / 8] & (1 << ((c) % 8)))
        int type = B(r, REL_X) && B(r, REL_Y) && B(k, BTN_LEFT) ? 2 : B(k, KEY_A) && B(k, KEY_SPACE) ? 1 : 0;
#undef B
        if (!type) { close(fd); continue; }   /* (the phone's own keys were opened at start, by keys_open) */
        char n[80] = "";
        ioctl(fd, EVIOCGNAME(sizeof n), n);
        fprintf(stderr, "rb-ui: USB %s: %s (%s)\n", type == 2 ? "mouse" : "keyboard", n, path);
        hfd[nhfd] = fd; htype[nhfd] = type; snprintf(hpath[nhfd], sizeof hpath[nhfd], "%s", path); nhfd++;
    }
}
static void hid_drop(int i) {   /* unplugged */
    fprintf(stderr, "rb-ui: USB device %s gone\n", hpath[i]);
    close(hfd[i]);
    nhfd--;
    hfd[i] = hfd[nhfd]; htype[i] = htype[nhfd]; memcpy(hpath[i], hpath[nhfd], sizeof hpath[i]);
    bool mouse = false;
    for (int k = 0; k < nhfd; k++) mouse |= htype[k] == 2;
    if (!mouse && m_cursor) lv_obj_set_hidden(m_cursor, true);
}
/* US layout: the character of a key, unshifted and shifted (0 = not a character) */
static char key_char(int c, bool shift) {
    static const char *row1 = "1234567890-=", *row1s = "!@#$%^&*()_+";
    static const char *qw = "qwertyuiop[]", *qws = "QWERTYUIOP{}";
    static const char *as = "asdfghjkl;'`", *ass = "ASDFGHJKL:\"~";
    static const char *zx = "\\zxcvbnm,./", *zxs = "|ZXCVBNM<>?";
    if (c >= KEY_1 && c <= KEY_EQUAL) return (shift ? row1s : row1)[c - KEY_1];
    if (c >= KEY_Q && c <= KEY_RIGHTBRACE) return (shift ? qws : qw)[c - KEY_Q];
    if (c >= KEY_A && c <= KEY_GRAVE) return (shift ? ass : as)[c - KEY_A];
    if (c >= KEY_BACKSLASH && c <= KEY_SLASH) return (shift ? zxs : zx)[c - KEY_BACKSLASH];
    if (c == KEY_SPACE) return ' ';
    return 0;
}
static void hid_key(int code, int value) {   /* a keyboard's key: value 1 press, 2 repeat, 0 release */
    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) { hid_shift = value != 0; return; }
    if (code == KEY_CAPSLOCK && value == 1) { hid_caps = !hid_caps; return; }
    if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL) { hid_ctrl = value != 0; return; }
    if (!value) return;
    if (value == 1 && rb_ui_key_wake()) return;   /* the waking press does nothing else */
    rb_ui_key_activity();
    char ch = key_char(code, hid_shift);
    if (ch >= 'a' && ch <= 'z' && hid_caps) ch -= 32;
    else if (ch >= 'A' && ch <= 'Z' && hid_caps) ch += 32;
    if (rb_ui_term_key(code, ch, hid_ctrl)) return;   /* the Terminal: every key to its shell */
    if (ch) { rb_ui_type((uint8_t)ch); return; }
    switch (code) {
    case KEY_BACKSPACE: if (!rb_ui_type(8)) rb_ui_back(); return;
    case KEY_DELETE: rb_ui_type(127); return;
    case KEY_ESC: rb_ui_back(); return;
    case KEY_ENTER: case KEY_KPENTER: if (rb_ui_type(10)) return; break;
    }
    uint32_t k = code == KEY_TAB ? (hid_shift ? LV_KEY_PREV : LV_KEY_NEXT) : code == KEY_DOWN ? LV_KEY_NEXT :
                 code == KEY_UP ? LV_KEY_PREV : code == KEY_LEFT ? LV_KEY_LEFT : code == KEY_RIGHT ? LV_KEY_RIGHT :
                 code == KEY_ENTER || code == KEY_KPENTER ? LV_KEY_ENTER : code == KEY_HOME ? LV_KEY_HOME :
                 code == KEY_END ? LV_KEY_END : 0;
    if (!k) return;
    if (k != LV_KEY_LEFT && k != LV_KEY_RIGHT && rb_ui_key_first()) return;   /* first: only show the focus */
    kq_push(k);
}
static void hid_read(void) {
    struct input_event ev;
    for (int i = 0; i < nhfd; i++) {
        ssize_t r;
        while ((r = read(hfd[i], &ev, sizeof ev)) == (ssize_t)sizeof ev) {
            if (htype[i] == 1 && ev.type == EV_KEY) hid_key(ev.code, ev.value);
            else if (htype[i] == 2) {
                if (ev.type == EV_REL && ev.code == REL_X) m_dx += ev.value;
                else if (ev.type == EV_REL && ev.code == REL_Y) m_dy += ev.value;
                else if (ev.type == EV_REL && ev.code == REL_WHEEL) m_wheel += ev.value;
                else if (ev.type == EV_KEY && ev.code == BTN_LEFT) m_left = ev.value != 0;
                else continue;
                m_seen = true;
            }
        }
        if (r < 0 && errno == ENODEV) { hid_drop(i); i--; }
    }
}
/* A tap that did something is felt: what LVGL counts as a click on something that can be pressed (no scrolling) */
static void tap_buzz(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_param(e);
    if (o && lv_obj_is_clickable(o) && lv_obj_get_event_count(o)) rb_buzz(RB_BUZZ_TAP);
}
void rb_touch_key(int code) {
    if (rb_ui_key_wake()) return;   /* the screen was off: only woken */
    rb_ui_key_activity();
    rb_buzz(RB_BUZZ_TAP);
    rb_ui_nav_key(code == KEY_HOMEPAGE);
}
static void mouse_read(lv_indev_t *in, lv_indev_data_t *d) {
    hid_read();
    if (m_seen) {
        m_seen = false;
        if (rb_ui_key_wake()) { m_dx = m_dy = m_wheel = 0; m_left = false; }   /* the screen was off: only woken */
        rb_ui_key_activity();
        lv_display_t *disp = lv_indev_get_display(in);
        int w = lv_display_get_horizontal_resolution(disp), h = lv_display_get_vertical_resolution(disp);
        m_x += m_dx; m_y += m_dy; m_dx = m_dy = 0;
        m_x = m_x < 0 ? 0 : m_x >= w ? w - 1 : m_x;
        m_y = m_y < 0 ? 0 : m_y >= h ? h - 1 : m_y;
        if (m_cursor) lv_obj_set_hidden(m_cursor, false);
        if (m_wheel) {   /* the wheel scrolls what is under the pointer */
            lv_point_t p = {m_x, m_y};
            lv_obj_t *o = lv_indev_search_obj(lv_screen_active(), &p);
            while (o && !(lv_obj_is_scrollable(o) && lv_obj_get_scroll_bottom(o) + lv_obj_get_scroll_top(o) > 0))
                o = lv_obj_get_parent(o);
            if (o) lv_obj_scroll_by_bounded(o, 0, m_wheel * 90, LV_ANIM_ON);
            m_wheel = 0;
        }
    }
    d->point.x = m_x; d->point.y = m_y;
    d->state = m_left ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void hid_start(const char *touch) {
    snprintf(touch_path, sizeof touch_path, "%s", touch ? touch : "");
    hid_scan(NULL);
    lv_timer_create(hid_scan, 1000, NULL);
    lv_indev_t *mi = lv_indev_create();   /* the mouse pointer (whatever mice are plugged in, together) */
    lv_indev_set_type(mi, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(mi, mouse_read);
    m_cursor = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(m_cursor);
    lv_obj_set_size(m_cursor, 22, 22);
    lv_obj_set_style_radius(m_cursor, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(m_cursor, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(m_cursor, LV_OPA_80, 0);
    lv_obj_set_style_border_color(m_cursor, lv_color_black(), 0);
    lv_obj_set_style_border_width(m_cursor, 3, 0);
    lv_obj_set_hidden(m_cursor, true);   /* shown when a mouse moves */
    lv_indev_set_cursor(mi, m_cursor);
}

static void keys_read(lv_indev_t *in, lv_indev_data_t *d) {
    (void)in;
    hid_read();   /* USB keyboards queue their keys too */
    struct input_event ev;
    for (int i = 0; i < nkfd; i++)
        while (read(kfd[i], &ev, sizeof ev) == (ssize_t)sizeof ev) {
            uint32_t k = ev.type == EV_KEY && ev.value != 2 ? key_map(ev.code) : 0;
            if (!k) continue;
            if (ev.value == 1) {
                if (rb_ui_key_wake()) { kq_swallow = ev.code; continue; }   /* the waking press does nothing else */
                rb_ui_key_activity();
                if (rb_ui_key_first()) { kq_swallow = ev.code; continue; }
            } else if (kq_swallow == ev.code) { kq_swallow = 0; continue; }
            if (kq_n < 32) { kq[kq_n].key = k; kq[kq_n].down = ev.value == 1; kq_n++; }
        }
    if (kq_n) {
        k_last = kq[0].key;
        d->state = kq[0].down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        memmove(kq, kq + 1, --kq_n * sizeof kq[0]);
        d->continue_reading = kq_n > 0;
    } else d->state = LV_INDEV_STATE_RELEASED;
    d->key = k_last;
}

/* RB_UI_CONTROLS=1 with --snapshot: every control and its words, one a line, to compare two versions of the screens */
static void words(lv_obj_t *o, char *out, size_t len) {
    if (lv_obj_check_type(o, &lv_label_class)) {
        size_t n = strlen(out);
        snprintf(out + n, len - n, " %s", lv_label_get_text(o));
        for (char *c = out + n; *c; c++) if (*c == '\n') *c = ' ';
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) words(lv_obj_get_child(o, i), out, len);
}
static void controls(lv_obj_t *o, const char *screen) {
    if (lv_obj_is_clickable(o) && lv_obj_get_event_count(o)) {
        char t[600] = "";
        words(o, t, sizeof t);
        if (!t[0] && lv_obj_get_parent(o)) words(lv_obj_get_parent(o), t, sizeof t);
        printf("CTL %s|%s\n", screen, t);
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) controls(lv_obj_get_child(o, i), screen);
}
/* --audit (previews): every button, switch, slider or checkbox that nothing listens to is a control that does nothing */
static const char *first_label(lv_obj_t *o) {
    if (lv_obj_check_type(o, &lv_label_class)) return lv_label_get_text(o);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        const char *t = first_label(lv_obj_get_child(o, i));
        if (t) return t;
    }
    return NULL;
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"   /* LVGL has no lv_obj_is_user_1() */
static bool is_control(lv_obj_t *o) { return lv_obj_has_flag(o, LV_OBJ_FLAG_USER_1); }
#pragma GCC diagnostic pop
static int audit(lv_obj_t *o, const char *screen) {
    int n = 0;
    bool ctl = lv_obj_check_type(o, &lv_button_class) || lv_obj_check_type(o, &lv_switch_class) ||
               lv_obj_check_type(o, &lv_slider_class) || lv_obj_check_type(o, &lv_checkbox_class) ||
               is_control(o);
    if (ctl && lv_obj_is_clickable(o) && !lv_obj_is_disabled(o) &&
        lv_obj_get_event_count(o) == 0 && !lv_obj_is_event_bubble(o)) {
        const char *t = first_label(o);
        if (!t) { lv_obj_t *p = lv_obj_get_parent(o); t = p ? first_label(p) : NULL; }
        printf("AUDIT %s: %s \"%s\"\n", screen, lv_obj_check_type(o, &lv_switch_class) ? "switch" :
               lv_obj_check_type(o, &lv_slider_class) ? "slider" : "button", t ? t : "?");
        n++;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) n += audit(lv_obj_get_child(o, i), screen);
    return n;
}

static uint32_t tick_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

/* RB_UI_BENCH=1: how long a frame takes on this phone (tools/device/bench-ui.sh runs it with 1 to 8 cores online).
 * Each screen is scrolled as a finger does, or drawn whole when it does not scroll. */
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static double cpu_ms(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static lv_obj_t *scrolls(lv_obj_t *o) {
    if (lv_obj_get_scroll_bottom(o) > 100) return o;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) { lv_obj_t *f = scrolls(lv_obj_get_child(o, i)); if (f) return f; }
    return NULL;
}
static int bench(void) {
    static const char *const names[] = {"home", "storage", "settings", "logs", "terminal"};
    for (size_t k = 0; k < sizeof names / sizeof *names; k++) {
        int id = -1;
        for (int i = 0; i < rb_ui_count(); i++) if (!strcmp(rb_ui_name(i), names[k])) id = i;
        if (id < 0) continue;
        double b0 = now_ms();
        lv_screen_load(rb_ui_build_bare(id));
        lv_obj_update_layout(lv_screen_active());
        lv_refr_now(NULL);
        double open_ms = now_ms() - b0, sum = 0, worst = 0, c0 = cpu_ms();
        lv_obj_t *s = scrolls(lv_screen_active());
        int dir = -12, slow = 0, n = 150;
        for (int i = 0; i < n; i++) {
            if (s) {
                if (lv_obj_get_scroll_bottom(s) <= 12) dir = 12; else if (lv_obj_get_scroll_top(s) <= 12) dir = -12;
                lv_obj_scroll_by(s, 0, dir, LV_ANIM_OFF);
            } else lv_obj_invalidate(lv_screen_active());
            double t = now_ms();
            lv_refr_now(NULL);
            t = now_ms() - t;
            sum += t; if (t > worst) worst = t; if (t > 33.4) slow++;
        }
        printf("%-9s open %5.0f ms   frame %5.1f ms (worst %5.1f), drawing %5.1f ms  under 30/s: %3d of %d  %s\n", names[k], open_ms, sum / n,
               worst, (cpu_ms() - c0) / n, slow, n, s ? "scrolled" : "whole screen");
        fflush(stdout);
    }
    return 0;
}

/* What a finger waits for runs at full speed: to the scheduler a tap is light work, which it starts on the slow, cheap
 * cores (screens opened in 42 ms instead of 30). As Android does for the app in front; it costs only while we draw. The
 * threads made afterwards have it too. A kernel without it (4.19) says no, and nothing changes. */
static void run_fast(void) {
    struct { uint32_t size, policy; uint64_t flags; int32_t nice; uint32_t prio; uint64_t runtime, deadline, period;
             uint32_t util_min, util_max; } a = {0};
    a.size = sizeof a;
    a.flags = 0x08 | 0x10 | 0x20;   /* SCHED_FLAG_KEEP_POLICY, KEEP_PARAMS, UTIL_CLAMP_MIN */
    a.util_min = 1024;
    syscall(SYS_sched_setattr, 0, &a, 0);
}

int main(int argc, char **argv) {
    run_fast();
    const char *model = NULL, *snap = NULL, *fb = "/dev/graphics/fb0", *touch = NULL, *fbfmt = "BGRX_8888";
    const char *settings = NULL;   /* the phone's own file; with --snapshot only one that is named */
    bool power_up = false, splash = false;   /* started from the boot partition at power-up: the boot menu (or the default system) */
    int w = 720, h = 1280;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--model") && i + 1 < argc) model = argv[++i];
        else if (!strcmp(argv[i], "--snapshot") && i + 1 < argc) snap = argv[++i];
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) fb = argv[++i];
        else if (!strcmp(argv[i], "--touch") && i + 1 < argc) touch = argv[++i];
        else if (!strcmp(argv[i], "--touch-name") && i + 1 < argc) touch = find_input(argv[++i]);
        else if (!strcmp(argv[i], "--fb-format") && i + 1 < argc) fbfmt = argv[++i];
        else if (!strcmp(argv[i], "--settings") && i + 1 < argc) settings = argv[++i];
        else if (!strcmp(argv[i], "--power-up")) power_up = true;
        else if (!strcmp(argv[i], "--splash")) splash = true;   /* RobustBoot starting: the splash until killed */
        else if (!strcmp(argv[i], "--width") && i + 1 < argc) w = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) h = atoi(argv[++i]);
        else { fprintf(stderr, "usage: see the top of main.c\n"); return 2; }
    }
    static rb_model m;
    if (!model || rb_model_load(&m, model)) { fprintf(stderr, "rb-ui: cannot read model %s\n", model ? model : "(none)"); return 1; }

    lv_init();
    lv_tick_set_cb(tick_ms);
    rb_settings_open(settings || snap ? settings : "/cache/robustboot/settings.conf");
    rb_tz_apply();
    rb_ui_init(&m, !snap);

    if (snap) {
        rb_ui_set_size(w, h);
        lv_display_t *d = lv_display_create(w, h);
        size_t sz = (size_t)w * h * 4;
        snap_buf = aligned_alloc(64, sz);
        lv_display_set_buffers(d, snap_buf, NULL, sz, LV_DISPLAY_RENDER_MODE_FULL);
        lv_display_set_flush_cb(d, snap_flush);
        lv_display_set_theme(d, lv_theme_default_init(d, lv_color_hex(0x3b82f6), lv_color_hex(0x22c55e), true,
                                                      LV_FONT_DEFAULT));
        for (int i = 0; i < rb_ui_count(); i++) {
            lv_obj_t *old = lv_screen_active();
            lv_screen_load(rb_ui_build(i));
            if (old) lv_obj_delete(old);
            lv_obj_invalidate(lv_screen_active());
            lv_refr_now(d);
            char path[512];
            snprintf(path, sizeof path, "%s/%02d-%s.png", snap, i + 1, rb_ui_name(i));
            if (rb_write_png(path, snap_buf, w, h)) { fprintf(stderr, "rb-ui: cannot write %s\n", path); return 1; }
            printf("%s\n", path);
            audit(lv_screen_active(), rb_ui_name(i));
            if (getenv("RB_UI_CONTROLS")) controls(lv_screen_active(), rb_ui_name(i));
        }
        return 0;
    }

    /* On the phone */
    lv_display_t *d = lv_linux_fbdev_create();
    lv_linux_fbdev_set_file(d, fb);
    /* LVGL's XRGB8888 is B,G,R,X in memory; an RGBX_8888 panel (R,G,B,X) needs red and blue swapped */
    /* (a 24-bit one, the bootloader's under a mainline kernel, says its order itself: LVGL has read it) */
    if (lv_display_get_color_format(d) != LV_COLOR_FORMAT_RGB888)
        lv_linux_fbdev_set_swap_rb(d, !strcmp(fbfmt, "RGBX_8888"));
    /* msm MDSS framebuffers only show new pixels after a display update request */
    lv_linux_fbdev_set_force_refresh(d, true);
    lv_display_set_theme(d, lv_theme_default_init(d, lv_color_hex(0x3b82f6), lv_color_hex(0x22c55e), true,
                                                  LV_FONT_DEFAULT));
    if (splash) {   /* no input: it only shows /tmp/rb-start.status, and rb-ui-start.sh stops it */
        lv_screen_load(rb_ui_build_bare(rb_ui_splash_screen()));   /* never the lock: settings are readable by now */
        for (;;) usleep(lv_timer_handler() * 1000);
    }
    if (touch) {
        lv_indev_t *in = rb_touch_create(touch);   /* touch.c: quick taps are not lost */
        rb_buzz_open();
        if (in) lv_indev_add_event_cb(in, tap_buzz, LV_EVENT_CLICKED, NULL);
        if (in && getenv("RB_UI_DEBUG")) lv_timer_create(debug_touch, 50, in);
    }
    rb_orient_apply();
    /* At power-up: Volume Down held = RobustBoot itself, Volume Up held = the menu even with one system */
    int first = power_up ? rb_ui_power_up(key_held(KEY_VOLUMEDOWN), key_held(KEY_VOLUMEUP)) : rb_ui_first();
    lv_screen_load(rb_ui_build(first));
    if (getenv("RB_UI_BENCH")) return bench();
    keys_open(touch);
    hid_start(touch);
    rb_remote_start(fb, !strcmp(fbfmt, "RGBX_8888"));   /* the screen on a computer, through adb */
    {   /* (the keypad also carries USB keyboards, so it exists even without the phone's keys) */
        lv_indev_t *kin = lv_indev_create();
        lv_indev_set_type(kin, LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_read_cb(kin, keys_read);
        lv_group_t *g = lv_group_create();
        lv_indev_set_group(kin, g);
        rb_ui_keys(g);
    }
    for (;;) {
        uint32_t ms = lv_timer_handler();
        usleep((rb_ui_dark() && ms < 150 ? 150 : ms) * 1000);   /* dark: 7 looks a second at the touchscreen, not 30 */
    }
}
