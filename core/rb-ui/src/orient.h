#ifndef RB_ORIENT_H
#define RB_ORIENT_H
#include <stdbool.h>
/* Screen orientation: from an accelerometer when Auto-rotate is on and one can be read, else the chosen orientation.
 * Settings keys: auto_rotate (1 default), orientation (0 portrait, 1 landscape, 3 landscape the other way; in
 * quarter turns clockwise, as LVGL counts them). */
void rb_orient_start(const char *accel);   /* on the phone; accel: an IIO device folder or an evdev, NULL: search */
const char *rb_orient_sensor(void);       /* what is read, or NULL when nothing can be */
void rb_orient_apply(void);               /* re-evaluate now (a setting changed) */
#endif
