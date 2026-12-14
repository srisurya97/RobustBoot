/* rb-ui: RobustBoot's touch UI.
 *   rb-ui --model FILE --snapshot DIR [--width 720 --height 1280]   render every screen to DIR/<screen>.png
 *   rb-ui --model FILE [--fb /dev/graphics/fb0] [--fb-format RGBX_8888|BGRX_8888] [--touch /dev/input/eventN |
 *         --touch-name NAME] [--accel IIO_DIR|/dev/input/eventN] [--settings FILE]
 *         --accel: where auto-rotate reads gravity (default: search, see orient.c)
 *         --settings: where settings that survive a reboot are kept (default /cache/robustboot/settings.conf)
 *         --power-up: started from the boot partition at power-up: the boot menu or the default system
 *         run on the phone (DISPLAY_* / touch values come from the device profile)
 */
#include "lvgl.h"
#include "model.h"
#include "ui.h"
#include "orient.h"
#include "settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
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

/* LVGL calibrates touch from ABS_X/ABS_Y. Phone touchscreens often report only the multitouch axes
 * (ABS_MT_POSITION_X/Y): then the ABS_X range is 0..0 and every tap lands in the wrong place.
 * Use the multitouch range whenever the single-touch one is empty. */
static void fix_touch_range(lv_indev_t *in, const char *dev) {
    int fd = open(dev, O_RDONLY);
    if (fd < 0) return;
    struct input_absinfo x = {0}, y = {0};
    ioctl(fd, EVIOCGABS(ABS_X), &x);
    ioctl(fd, EVIOCGABS(ABS_Y), &y);
    if (x.maximum <= x.minimum) ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &x);
    if (y.maximum <= y.minimum) ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &y);
    close(fd);
    if (x.maximum > x.minimum && y.maximum > y.minimum) {
        lv_evdev_set_calibration(in, x.minimum, y.minimum, x.maximum, y.maximum);
        fprintf(stderr, "rb-ui: touch %s range x %d..%d y %d..%d\n", dev, x.minimum, x.maximum, y.minimum, y.maximum);
    }
}

static void snap_flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    (void)a; (void)px;   /* FULL render mode: the draw buffer itself is the whole frame */
    lv_display_flush_ready(d);
}

/* The /dev/input/eventN whose device name is `name` (event numbers can change between boots) */
static const char *find_input(const char *name) {
    static char path[40];
    for (int i = 0; i < 32; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY);
        if (fd < 0) continue;
        char n[128] = "";
        ioctl(fd, EVIOCGNAME(sizeof n), n);
        close(fd);
        if (!strcmp(n, name)) return path;
    }
    fprintf(stderr, "rb-ui: no input device named %s\n", name);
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
static void keys_read(lv_indev_t *in, lv_indev_data_t *d) {
    (void)in;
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

int main(int argc, char **argv) {
    const char *model = NULL, *snap = NULL, *fb = "/dev/graphics/fb0", *touch = NULL, *fbfmt = "BGRX_8888";
    const char *accel = NULL, *settings = "/cache/robustboot/settings.conf";
    bool power_up = false, splash = false;   /* started from the boot partition at power-up: the boot menu (or the default system) */
    int w = 720, h = 1280;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--model") && i + 1 < argc) model = argv[++i];
        else if (!strcmp(argv[i], "--snapshot") && i + 1 < argc) snap = argv[++i];
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) fb = argv[++i];
        else if (!strcmp(argv[i], "--touch") && i + 1 < argc) touch = argv[++i];
        else if (!strcmp(argv[i], "--touch-name") && i + 1 < argc) touch = find_input(argv[++i]);
        else if (!strcmp(argv[i], "--fb-format") && i + 1 < argc) fbfmt = argv[++i];
        else if (!strcmp(argv[i], "--accel") && i + 1 < argc) accel = argv[++i];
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
    rb_settings_open(snap ? NULL : settings);
    rb_ui_init(&m, !snap);

    if (snap) {
        rb_ui_set_size(w, h);
        lv_display_t *d = lv_display_create(w, h);
        size_t sz = (size_t)w * h * 4;
        snap_buf = aligned_alloc(64, sz);
        lv_display_set_buffers(d, snap_buf, NULL, sz, LV_DISPLAY_RENDER_MODE_FULL);
        lv_display_set_flush_cb(d, snap_flush);
        lv_display_set_theme(d, lv_theme_default_init(d, lv_color_hex(0x3b82f6), lv_color_hex(0x22c55e), true,
                                                      &lv_font_montserrat_24));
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
        }
        return 0;
    }

    /* On the phone */
    lv_display_t *d = lv_linux_fbdev_create();
    lv_linux_fbdev_set_file(d, fb);
    /* LVGL's XRGB8888 is B,G,R,X in memory; an RGBX_8888 panel (R,G,B,X) needs red and blue swapped */
    lv_linux_fbdev_set_swap_rb(d, !strcmp(fbfmt, "RGBX_8888"));
    /* msm MDSS framebuffers only show new pixels after a display update request */
    lv_linux_fbdev_set_force_refresh(d, true);
    lv_display_set_theme(d, lv_theme_default_init(d, lv_color_hex(0x3b82f6), lv_color_hex(0x22c55e), true,
                                                  &lv_font_montserrat_24));
    if (splash) {   /* no input: it only shows /tmp/rb-start.status, and rb-ui-start.sh stops it */
        lv_screen_load(rb_ui_build(rb_ui_splash_screen()));
        for (;;) usleep(lv_timer_handler() * 1000);
    }
    if (touch) {
        lv_indev_t *in = lv_evdev_create(LV_INDEV_TYPE_POINTER, touch);
        if (in) fix_touch_range(in, touch);
        if (in && getenv("RB_UI_DEBUG")) lv_timer_create(debug_touch, 50, in);
    }
    rb_orient_start(accel);
    /* At power-up: Volume Down held = RobustBoot itself, Volume Up held = the menu even with one system */
    int first = power_up ? rb_ui_power_up(key_held(KEY_VOLUMEDOWN), key_held(KEY_VOLUMEUP)) : 0;
    lv_screen_load(rb_ui_build(first));
    keys_open(touch);
    if (nkfd) {
        lv_indev_t *kin = lv_indev_create();
        lv_indev_set_type(kin, LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_read_cb(kin, keys_read);
        lv_group_t *g = lv_group_create();
        lv_indev_set_group(kin, g);
        rb_ui_keys(g);
    }
    for (;;) usleep(lv_timer_handler() * 1000);
}
