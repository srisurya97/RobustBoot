/* Auto-rotate.
 * Where gravity comes from, in the order tried:
 *   --accel PATH            an IIO device folder (in_accel_{x,y}_raw) or an input device (ABS_X/ABS_Y)
 *   /sys/bus/iio/devices/... the first one with in_accel_x_raw (kernel accelerometer drivers)
 *   /dev/input/eventN      the first one marked INPUT_PROP_ACCELEROMETER
 * Phones whose accelerometer sits behind a sensor DSP (Qualcomm SSC/ADSP) have none of these in recovery: then the
 * orientation chosen in Settings is used.
 * Turning: lv_display_set_rotation (the fbdev driver rotates in software and LVGL turns touches to match), then the
 * UI is laid out again for the new width and height. A new orientation must be read twice in a row (~0.8 s) and
 * clearly (one axis 1.5x the other) before the screen turns, so holding the phone at an angle does not flip it. */
#include "orient.h"
#include "settings.h"
#include "ui.h"
#include "lvgl.h"
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static char iio[256];           /* IIO folder */
static int evfd = -1;           /* or an input device */
static char sensor[128];
static int want = -1, seen = -1, seen_n;

static bool read_iio_axis(const char *axis, long *v) {
    char p[300];
    snprintf(p, sizeof p, "%s/in_accel_%s_raw", iio, axis);
    FILE *f = fopen(p, "r");
    if (!f) return false;
    bool ok = fscanf(f, "%ld", v) == 1;
    fclose(f);
    return ok;
}

static bool read_gravity(long *x, long *y) {
    if (iio[0]) return read_iio_axis("x", x) && read_iio_axis("y", y);
    if (evfd >= 0) {
        struct input_absinfo ax, ay;
        if (ioctl(evfd, EVIOCGABS(ABS_X), &ax) || ioctl(evfd, EVIOCGABS(ABS_Y), &ay)) return false;
        *x = ax.value;
        *y = ay.value;
        return true;
    }
    return false;
}

/* quarter turns clockwise the picture must make so it is upright; -1 when the phone lies flat or at an angle */
static int orientation_of(long x, long y) {
    long ax = labs(x), ay = labs(y);
    if (ay * 2 > ax * 3) return y > 0 ? 0 : 2;
    if (ax * 2 > ay * 3) return x > 0 ? 1 : 3;
    return -1;
}

static bool open_input(const char *dev, bool need_prop) {
    int fd = open(dev, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return false;
    unsigned long props[1] = {0};
    char name[96] = "";
    ioctl(fd, EVIOCGPROP(sizeof props), props);
    ioctl(fd, EVIOCGNAME(sizeof name), name);
    if (need_prop && !(props[0] & (1ul << INPUT_PROP_ACCELEROMETER))) { close(fd); return false; }
    evfd = fd;
    snprintf(sensor, sizeof sensor, "%s (%s)", name[0] ? name : "accelerometer", dev);
    return true;
}

static bool use_iio(const char *dir) {
    char p[300], name[96] = "";
    snprintf(p, sizeof p, "%s/in_accel_x_raw", dir);
    if (access(p, R_OK)) return false;
    snprintf(iio, sizeof iio, "%s", dir);
    snprintf(p, sizeof p, "%s/name", dir);
    FILE *f = fopen(p, "r");
    if (f) { if (fgets(name, sizeof name, f)) name[strcspn(name, "\n")] = 0; fclose(f); }
    snprintf(sensor, sizeof sensor, "%s (IIO)", name[0] ? name : "accelerometer");
    return true;
}

static void find_sensor(const char *accel) {
    if (accel) {
        if (!strncmp(accel, "/dev/", 5) ? open_input(accel, false) : use_iio(accel)) return;
        fprintf(stderr, "rb-ui: no accelerometer at %s\n", accel);
    }
    char p[300];
    DIR *d = opendir("/sys/bus/iio/devices");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "/sys/bus/iio/devices/%s", e->d_name);
        if (use_iio(p)) break;
    }
    if (d) closedir(d);
    if (iio[0]) return;
    for (int i = 0; i < 32 && evfd < 0; i++) {
        snprintf(p, sizeof p, "/dev/input/event%d", i);
        open_input(p, true);
    }
}

static void turn_to(int q) {
    lv_display_t *d = lv_display_get_default();
    if (!d || (int)lv_display_get_rotation(d) == q) return;
    lv_display_set_rotation(d, (lv_display_rotation_t)q);
    rb_ui_resize(lv_display_get_horizontal_resolution(d), lv_display_get_vertical_resolution(d));
}

void rb_orient_apply(void) {
    bool autor = rb_setting_int("auto_rotate", 1) && sensor[0];
    if (autor && want >= 0) turn_to(want);
    else if (!autor) turn_to(rb_setting_int("orientation", 0));
}

static void tick(lv_timer_t *t) {
    (void)t;
    long x, y;
    if (!sensor[0] || !rb_setting_int("auto_rotate", 1) || !read_gravity(&x, &y)) return;
    int o = orientation_of(x, y);
    if (o < 0 || o == 2) { seen_n = 0; return; }   /* upside down is not used: the status bar would be at the chin */
    if (o != seen) { seen = o; seen_n = 1; return; }
    if (++seen_n < 2 || o == want) return;
    want = o;
    rb_orient_apply();
}

void rb_orient_start(const char *accel) {
    find_sensor(accel);
    if (sensor[0]) fprintf(stderr, "rb-ui: auto-rotate reads %s\n", sensor);
    else fprintf(stderr, "rb-ui: no accelerometer readable here; the orientation chosen in Settings is used\n");
    rb_orient_apply();
    lv_timer_create(tick, 400, NULL);
}

const char *rb_orient_sensor(void) { return sensor[0] ? sensor : NULL; }
