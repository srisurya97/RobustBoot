/* ui.c: RobustBoot screens (LVGL). Everything shown comes from the model (model.h) or, for adb, from the
 * live adb state (adb.h); nothing here knows a device. */
#include "ui.h"
#include "ostypes.h"
#include <signal.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <dirent.h>
#include "orient.h"
#include "settings.h"
#include "adb.h"
#include "model.h"
#include "storage.h"
#include "modules.h"
#include "disks.h"
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include "brand.h"
#include <linux/input.h>   /* KEY_* for USB keyboards in the Terminal */

/* Palette */
#define C_BG      0x0e1116
#define C_CARD    0x181c24
#define C_CARD2   0x222733
#define C_LINE    0x2c3240
#define C_TEXT    0xe6e9ef
#define C_MUTED   0x8d95a5
#define C_ACCENT  0x3b82f6
#define C_GREEN   0x22c55e
#define C_AMBER   0xf59e0b
#define C_RED     0xef4444

/* the screen as LVGL sees it: 720 x 1280 upright, 1280 x 720 turned (orient.c) */
static int W = 720, H = 1280;
#define PAD 24

static rb_model *M;
static bool live;              /* on the phone: real adb state and real adb actions. Previews: model only */
static rb_adb_state ADB;
static rb_storage STOR[RB_MAX_STORAGE];
static int nstor;

/* The screens, one file per part, in order (each uses what the files before it define) */
#include "screens/01-navigation.c"
#include "screens/02-widgets.c"
#include "screens/03-home.c"
#include "screens/04-backup.c"
#include "screens/05-restore-identity.c"
#include "screens/06-storage.c"
#include "screens/07-shared.c"
#include "screens/08-wipe.c"
#include "screens/09-install-zip.c"
#include "screens/10-from-computer.c"
#include "screens/11-unlock.c"
#include "screens/12-partition.c"
#include "screens/13-boot-menu.c"
#include "screens/14-robustboot-in-boot.c"
#include "screens/15-systems.c"
#include "screens/16-add-system.c"
#include "screens/17-install.c"
#include "screens/18-lock-screen.c"
#include "screens/19-logs.c"
#include "screens/20-terminal.c"
#include "screens/21-settings.c"
#include "screens/22-wifi.c"
#include "screens/23-about.c"
#include "screens/24-install-from.c"
#include "screens/25-modules.c"
#include "screens/26-adb.c"
#include "screens/27-reboot.c"
#include "screens/28-registry.c"
#include "screens/29-keys.c"
