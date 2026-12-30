/* rb-ui's touchscreen reader, in place of LVGL's evdev driver for the touch panel.
 *
 * LVGL's driver (lv_evdev.c, 9.6) reads every queued event on each poll and reports only the last state. A quick
 * tap (finger down and up between two polls: a poll every ~33 ms, longer while a screen is being built or redrawn)
 * then arrives as "released" only, and the tap is lost: on a phone, taps often needed two or three tries
 * (2026-12-19). This reader stops at the touch report (SYN_REPORT) where the finger goes down or up and asks LVGL
 * to read again at once (continue_reading), so every press and every release reaches LVGL in order.
 *
 * A finger that moves and lifts between two polls is a swipe, not a tap: where it got to is reported first, still down,
 * and the release on the next read. Before, the movement was dropped and a quick swipe opened what was under it.
 *
 * Multitouch protocol B (slots, tracking ids) and A / single touch (BTN_TOUCH): the first finger (slot 0) is the
 * pointer. Raw coordinates are mapped onto the panel's own resolution; LVGL turns them for the screen rotation. */
#include "lvgl.h"
#include "touch.h"
#include <fcntl.h>
#include <linux/input.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

typedef struct {
    int fd;
    int min_x, max_x, min_y, max_y;
    int x, y;          /* raw position of the first finger */
    int slot;          /* the slot the next ABS_MT_* events are for */
    bool down;         /* the state LVGL was last given */
    bool lifted;       /* the finger is up already, but its last movement is told first */
    int px, py;        /* where LVGL last saw it down */
    bool pending;      /* the state the events read so far describe */
    bool debug;
} rb_touch_t;

static bool caught;
bool rb_touch_caught(void) { return caught; }

static int32_t scale(int v, int mn, int mx, int32_t size) {
    if (mx <= mn) return v;
    long r = (long)(v - mn) * (size - 1) / (mx - mn);
    return (int32_t)(r < 0 ? 0 : r > size - 1 ? size - 1 : r);
}

static void touch_read(lv_indev_t *in, lv_indev_data_t *d) {
    rb_touch_t *t = lv_indev_get_driver_data(in);
    struct input_event ev;
    if (t->lifted) {   /* the movement was told: now the release */
        t->lifted = false;
        t->down = false;
        d->continue_reading = true;
        goto report;
    }
    while (read(t->fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
        if (ev.type == EV_ABS) {
            switch (ev.code) {
            case ABS_MT_SLOT: t->slot = ev.value; break;
            case ABS_MT_TRACKING_ID: if (t->slot == 0) t->pending = ev.value != -1; break;
            case ABS_MT_POSITION_X: if (t->slot == 0) t->x = ev.value; break;
            case ABS_MT_POSITION_Y: if (t->slot == 0) t->y = ev.value; break;
            case ABS_X: t->x = ev.value; break;
            case ABS_Y: t->y = ev.value; break;
            default: break;
            }
        } else if (ev.type == EV_KEY && ev.value == 1 && (ev.code == KEY_BACK || ev.code == KEY_HOMEPAGE)) {
            rb_touch_key(ev.code);   /* the keys below the screen, part of the touch panel on many phones */
        } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
            t->pending = ev.value != 0;
        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT && t->pending != t->down) {
            if (!t->pending && (abs(t->x - t->px) > 4 || abs(t->y - t->py) > 4)) {
                t->lifted = true;
                d->continue_reading = true;
                break;
            }
            if (t->pending) caught = lv_indev_get_scroll_obj(in) != NULL;   /* a finger on a list still moving */
            t->down = t->pending;   /* a press or a release: give it to LVGL now, the rest on the next read */
            d->continue_reading = true;
            if (t->debug) fprintf(stderr, "rb-ui: touch %s at raw %d,%d\n", t->down ? "down" : "up", t->x, t->y);
            break;
        }
    }
report:;
    lv_display_t *disp = lv_indev_get_display(in);
    d->point.x = scale(t->x, t->min_x, t->max_x, lv_display_get_original_horizontal_resolution(disp));
    d->point.y = scale(t->y, t->min_y, t->max_y, lv_display_get_original_vertical_resolution(disp));
    if (t->down) { t->px = t->x; t->py = t->y; }
    d->state = t->down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (lv_indev_get_read_timer(in)) lv_timer_set_period(lv_indev_get_read_timer(in), t->down || lv_indev_get_scroll_obj(in) ? 16 : 33);   /* idle: 30 looks a second */
}

lv_indev_t *rb_touch_create(const char *dev) {
    int fd = open(dev, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "rb-ui: cannot open touch %s\n", dev); return NULL; }
    rb_touch_t *t = calloc(1, sizeof *t);
    if (!t) { close(fd); return NULL; }
    t->fd = fd;
    t->debug = getenv("RB_UI_DEBUG") != NULL;
    /* the multitouch range first: phone panels often report only those axes (ABS_X is then 0..0) */
    struct input_absinfo x = {0}, y = {0};
    ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &x);
    ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &y);
    if (x.maximum <= x.minimum) ioctl(fd, EVIOCGABS(ABS_X), &x);
    if (y.maximum <= y.minimum) ioctl(fd, EVIOCGABS(ABS_Y), &y);
    t->min_x = x.minimum; t->max_x = x.maximum; t->min_y = y.minimum; t->max_y = y.maximum;
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_driver_data(in, t);
    lv_indev_set_read_cb(in, touch_read);
    fprintf(stderr, "rb-ui: touch %s range x %d..%d y %d..%d\n", dev, t->min_x, t->max_x, t->min_y, t->max_y);
    return in;
}
