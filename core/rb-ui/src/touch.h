/* rb-ui touchscreen reader (touch.c): every press and release reaches LVGL, quick taps too */
#pragma once
#include "lvgl.h"
#include <stdbool.h>
/* this touch stopped a list that was still moving: it is no tap */
bool rb_touch_caught(void);
/* a key of the touch panel itself (KEY_BACK, KEY_HOMEPAGE), below the screen: main.c */
void rb_touch_key(int code);
lv_indev_t *rb_touch_create(const char *dev);
