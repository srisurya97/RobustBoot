/* Screen orientation: the angle chosen in Settings. lv_display_set_rotation turns the picture (the fbdev driver
 * rotates in software and LVGL turns touches to match), then the UI is laid out again for the new width and height. */
#include "orient.h"
#include "settings.h"
#include "ui.h"
#include "lvgl.h"

void rb_orient_apply(void) {
    lv_display_t *d = lv_display_get_default();
    int q = rb_setting_int("orientation", 0) & 3;
    if (!d || (int)lv_display_get_rotation(d) == q) return;
    lv_display_set_rotation(d, (lv_display_rotation_t)q);
    rb_ui_resize(lv_display_get_horizontal_resolution(d), lv_display_get_vertical_resolution(d));
}
