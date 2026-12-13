/* rb-ui: RobustBoot's touch UI.
 *   rb-ui --model FILE --snapshot DIR [--width 720 --height 1280]   render every screen to DIR/<screen>.png
 *   rb-ui --model FILE [--fb /dev/graphics/fb0] [--touch /dev/input/eventN]   run on the phone
 */
#include "lvgl.h"
#include "model.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int rb_write_png(const char *path, const uint8_t *xrgb, int w, int h);

static uint8_t *snap_buf;

static void snap_flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    (void)a; (void)px;   /* FULL render mode: the draw buffer itself is the whole frame */
    lv_display_flush_ready(d);
}

static uint32_t tick_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

int main(int argc, char **argv) {
    const char *model = NULL, *snap = NULL, *fb = "/dev/graphics/fb0", *touch = NULL;
    int w = 720, h = 1280;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--model") && i + 1 < argc) model = argv[++i];
        else if (!strcmp(argv[i], "--snapshot") && i + 1 < argc) snap = argv[++i];
        else if (!strcmp(argv[i], "--fb") && i + 1 < argc) fb = argv[++i];
        else if (!strcmp(argv[i], "--touch") && i + 1 < argc) touch = argv[++i];
        else if (!strcmp(argv[i], "--width") && i + 1 < argc) w = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) h = atoi(argv[++i]);
        else { fprintf(stderr, "usage: see the top of main.c\n"); return 2; }
    }
    static rb_model m;
    if (!model || rb_model_load(&m, model)) { fprintf(stderr, "rb-ui: cannot read model %s\n", model ? model : "(none)"); return 1; }

    lv_init();
    lv_tick_set_cb(tick_ms);
    rb_ui_init(&m);

    if (snap) {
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
        }
        return 0;
    }

    /* On the phone (not yet tested on hardware) */
    lv_display_t *d = lv_linux_fbdev_create();
    lv_linux_fbdev_set_file(d, fb);
    if (touch) lv_evdev_create(LV_INDEV_TYPE_POINTER, touch);
    lv_screen_load(rb_ui_build(0));
    for (;;) usleep(lv_timer_handler() * 1000);
}
