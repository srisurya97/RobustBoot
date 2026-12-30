#ifndef RB_UI_H
#define RB_UI_H
#include "lvgl.h"
#include "model.h"
void rb_ui_init(rb_model *m, bool on_phone);   /* on_phone: live adb state and real adb actions */
int rb_ui_count(void);
bool rb_ui_dark(void);
lv_obj_t *rb_ui_build_bare(int i);   /* the benchmark: without the lock screen */
const char *rb_ui_name(int i);
lv_obj_t *rb_ui_build(int i);
void rb_ui_set_size(int w, int h);   /* before building (the PC preview) */
void rb_ui_resize(int w, int h);
int rb_ui_first(void);        /* the first screen in recovery: Home, or fastboot when that was asked for */
int rb_ui_power_up(bool vol_down, bool vol_up);   /* the first screen at power-up */     /* the display turned: rebuild the current screen */

/* Keys (on the phone): the keypad group to fill with each screen's controls; a key while the screen is off only
 * wakes it (true); any key stops the boot menu's countdown */
void rb_ui_keys(lv_group_t *g);
bool rb_ui_key_wake(void);
void rb_ui_key_activity(void);
bool rb_ui_key_first(void);
void rb_ui_nav_key(bool home);      /* Back and Home below the screen */
void rb_ui_back(void);              /* Esc on a USB keyboard: the screen's back button */
bool rb_ui_term_key(int code, char ch, bool ctrl);   /* the Terminal takes every key: true when it did */
bool rb_ui_type(uint32_t c);        /* typed into the screen's text field (8 backspace, 127 delete, 10 enter) */
int rb_ui_splash_screen(void);   /* the splash screen's index (rb-ui --splash) */   /* the first key on a screen: show the focus only (true) */
#endif
