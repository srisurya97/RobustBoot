/* The vibration motor, as the kernel shows it:
 *   /sys/class/leds/vibrator (duration, activate)   Android 4.19 kernels, a PMIC's motor driver or a GPIO
 *   /sys/class/timed_output/vibrator/enable         older Android kernels
 *   an input device with force feedback (rumble)    mainline
 * Settings, "Vibration": "vibrate" (0, 1) and "vibrate_strength" (light, medium, strong). A stronger buzz is longer, and
 * harder where the driver takes a voltage (vmax_mv: up to the phone's own, from its device tree) or a magnitude. */
#include "vibrate.h"
#include "lvgl.h"
#include "settings.h"
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define LEDS "/sys/class/leds/vibrator"
#define TIMED "/sys/class/timed_output/vibrator/enable"
static int ff = -1, ff_id = -1, ff_ms, ff_pct;
static int vmax, vmax_now;   /* mV: the phone's own, and what is set */
static enum { NONE, LED, TIMED_OUTPUT, RUMBLE } how;

static bool put(const char *path, int v) {
    int f = open(path, O_WRONLY | O_CLOEXEC);
    if (f < 0) return false;
    char b[16];
    int n = snprintf(b, sizeof b, "%d\n", v);
    bool ok = write(f, b, n) == n;
    close(f);
    return ok;
}
static void ff_open(void) {   /* the first input device that can rumble */
    DIR *d = opendir("/dev/input");
    if (!d) return;
    for (struct dirent *e; ff < 0 && (e = readdir(d));) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[300];
        snprintf(p, sizeof p, "/dev/input/%s", e->d_name);
        int f = open(p, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (f < 0) continue;
        unsigned char bits[FF_MAX / 8 + 1] = {0};
        if (ioctl(f, EVIOCGBIT(EV_FF, sizeof bits), bits) > 0 && (bits[FF_RUMBLE / 8] >> (FF_RUMBLE % 8) & 1)) ff = f;
        else close(f);
    }
    closedir(d);
}
void rb_buzz_open(void) {
    if (!access(LEDS "/duration", W_OK) && !access(LEDS "/activate", W_OK)) {
        how = LED;
        FILE *f = fopen(LEDS "/vmax_mv", "r");
        if (f) {
            if (fscanf(f, "%d", &vmax) != 1 || vmax < 1000 || vmax > 3600) vmax = 0;
            fclose(f);
        }
        vmax_now = vmax;
    }
    else if (!access(TIMED, W_OK)) how = TIMED_OUTPUT;
    else if (ff_open(), ff >= 0) how = RUMBLE;
}
/* The lengths are for a motor with a spinning weight (ERM), the usual one in these phones: it needs some 40 ms only to get
 * going, and longer on a lower voltage. 22 ms at 80 % ran the driver and moved nothing (2026-12-24). */
static void pulse(int ms) {
    const char *st = rb_setting_str("vibrate_strength", "medium");
    int lvl = !strcmp(st, "light") ? 0 : !strcmp(st, "strong") ? 2 : 1;
    int pct = (const int[]){85, 100, 100}[lvl];
    ms = ms * (const int[]){70, 100, 150}[lvl] / 100;
    if (how == LED && vmax && vmax_now != vmax * pct / 100 && put(LEDS "/vmax_mv", vmax * pct / 100)) vmax_now = vmax * pct / 100;
    if (how == LED) { if (put(LEDS "/duration", ms)) put(LEDS "/activate", 1); }
    else if (how == TIMED_OUTPUT) put(TIMED, ms);
    else if (how == RUMBLE) {
        if (ff_id < 0 || ff_ms != ms || ff_pct != pct) {   /* one effect in the driver, changed when needed */
            struct ff_effect e = {.type = FF_RUMBLE, .id = (short)ff_id};
            e.u.rumble.strong_magnitude = (unsigned short)(0xffff * pct / 100);
            e.replay.length = (unsigned short)ms;
            if (ioctl(ff, EVIOCSFF, &e) < 0) return;
            ff_id = e.id;
            ff_ms = ms;
            ff_pct = pct;
        }
        struct input_event ev = {.type = EV_FF, .code = (unsigned short)ff_id, .value = 1};
        if (write(ff, &ev, sizeof ev) != sizeof ev) ff_id = -1;
    }
}
static void again(lv_timer_t *t) { (void)t; pulse(120); }
bool rb_buzz_there(void) { return how != NONE; }
void rb_buzz(rb_buzz_kind k) {
    if (how == NONE || !rb_setting_int("vibrate", 1)) return;
    if (k == RB_BUZZ_TAP) { pulse(60); return; }
    pulse(k == RB_BUZZ_DONE ? 300 : 120);
    if (k == RB_BUZZ_FAIL) lv_timer_set_repeat_count(lv_timer_create(again, 330, NULL), 2);   /* three short ones */
}
