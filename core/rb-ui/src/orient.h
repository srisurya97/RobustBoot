#ifndef RB_ORIENT_H
#define RB_ORIENT_H
/* Screen orientation: the angle chosen in Settings (key "orientation": 0, 1, 2, 3 quarter turns clockwise, as LVGL
 * counts them: 0, 90, 180, 270 degrees). */
void rb_tz_apply(void);       /* the clock's time zone (settings), for this program and what it starts */
void rb_orient_apply(void);   /* turn the screen to the chosen angle (at start, and when the setting changes) */
#endif
