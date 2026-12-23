/* RobustBoot's screen on a computer, through adb (remote.c) */
#pragma once
#include <stdbool.h>
#define RB_REMOTE_PORT 8790
void rb_remote_start(const char *fb, bool rgbx);   /* after the display and the touch exist */
bool rb_remote_seen(void);                         /* a computer is looking now */
