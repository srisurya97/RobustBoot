/* LVGL configuration for rb-ui. Anything not set here takes LVGL's default (lv_conf_internal.h). */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_XRGB8888   /* matches RGBX_8888 framebuffers and the PNG snapshots */
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB   /* static musl malloc instead of LVGL's fixed pool */
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_USE_OS LV_OS_NONE
#define LV_DPI_DEF 294                         /* a 5" 720p phone; layout sizes in rb-ui are in pixels anyway */
#define LV_USE_LOG 0

#define LV_FONT_MONTSERRAT_16 1   /* live logs */
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_24 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_36 1
#define LV_FONT_MONTSERRAT_48 1
#define LV_FONT_DEFAULT &lv_font_montserrat_24

#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 1

/* On the phone: draw to the framebuffer, read touch and keys from evdev (no libevdev needed) */
#define LV_USE_LINUX_FBDEV 1
#define LV_USE_EVDEV 1

#endif
