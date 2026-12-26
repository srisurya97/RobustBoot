/* LVGL configuration for rb-ui. Anything not set here takes LVGL's default (lv_conf_internal.h). */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_XRGB8888   /* matches RGBX_8888 framebuffers and the PNG snapshots */
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB   /* static musl malloc instead of LVGL's fixed pool */
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
/* Drawing on both cores (recovery keeps 2 online): LVGL's own draw threads; rb-ui calls LVGL from one thread only */
#define LV_USE_OS LV_OS_PTHREAD
#define LV_DRAW_SW_DRAW_UNIT_CNT 2
#define LV_USE_DRAW_SW_ASM LV_DRAW_SW_ASM_NEON   /* arm64 always has it: fills, blends and text in vector code */
#define LV_DPI_DEF 294                         /* a 5" 720p phone; layout sizes in rb-ui are in pixels anyway */
#define LV_USE_LOG 0
#define LV_DEF_REFR_PERIOD 16   /* 60 pictures a second while something moves, as the panel; the touchscreen is looked at less often when idle (touch.c) */

#define LV_FONT_MONTSERRAT_14 0   /* our own: Roboto and the line icons (tools/ui/make-assets.py) */
#define LV_FONT_CUSTOM_DECLARE LV_FONT_DECLARE(rb_font_reg_30)
#define LV_FONT_DEFAULT &rb_font_reg_30

#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 1

/* On the phone: draw to the framebuffer, read touch and keys from evdev (no libevdev needed) */
#define LV_USE_LINUX_FBDEV 1
#define LV_USE_EVDEV 1
/* Direct: one full-screen buffer, only the changed areas redrawn and copied. The panel needs a refresh request
 * after each copy (force_refresh); partial mode drew a frame in 60-line strips, each with its own request: about 22
 * per scrolled frame, which made scrolling lag. */
#define LV_LINUX_FBDEV_RENDER_MODE LV_DISPLAY_RENDER_MODE_DIRECT
#define LV_LINUX_FBDEV_BUFFER_COUNT 1

#endif
