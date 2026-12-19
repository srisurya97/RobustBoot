/* rb-ui touchscreen reader (touch.c): every press and release reaches LVGL, quick taps too */
#pragma once
#include "lvgl.h"
lv_indev_t *rb_touch_create(const char *dev);
