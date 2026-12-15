/* ui.c: RobustBoot screens (LVGL). Everything shown comes from the model (model.h) or, for adb, from the
 * live adb state (adb.h); nothing here knows a device. */
#include "ui.h"
#include "ostypes.h"
#include <signal.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <dirent.h>
#include "orient.h"
#include "settings.h"
#include "adb.h"
#include "model.h"
#include "storage.h"
#include "modules.h"
#include "disks.h"
#include <stdlib.h>
#include <unistd.h>
#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include "brand.h"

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

/* ---------- navigation (touch) ---------- */
/* The order here is the order of SCREENS[] at the bottom */
enum { SCR_HOME, SCR_BACKUP, SCR_RESTORE, SCR_SNAPSHOT, SCR_ADV_BACKUP, SCR_ADV_RESTORE,
       SCR_RESTORE_CONFIRM, SCR_ADV_CONFIRM, SCR_STORAGE, SCR_PARTS, SCR_FILES, SCR_FILE, SCR_FLASH, SCR_FORMAT,
       SCR_ADB, SCR_REBOOT, SCR_WIPE, SCR_WIPE_CONFIRM, SCR_INSTALL, SCR_SIDELOAD, SCR_UNLOCK, SCR_PART_SHEET,
       SCR_BOOT, SCR_LOGS, SCR_TERMINAL, SCR_SETTINGS, SCR_INSTALL_FROM, SCR_MODULES, SCR_BOOTMENU, SCR_BOOTING, SCR_RB_INSTALL, SCR_RB_UNINSTALL, SCR_ADD, SCR_BI_NAME, SCR_BI_DISK, SCR_LOCK, SCR_INST_REVIEW, SCR_BI_SLOT, SCR_OP, SCR_ABOUT, SCR_WIFI, SCR_WIFI_PASS, SCR_RB_UPDATE, SCR_BI_DELETE, SCR_ADD_DISK, SCR_ADD_ROOM, SCR_ADD_OK, SCR_PART_NEW, SCR_SPLASH };
static int current = SCR_HOME;
/* starting a system: from the power-up boot menu (or at power-up directly) it starts at once; from anywhere else
 * in RobustBoot it is asked first (a tap there was taken for a start by mistake) */
static int boot_from = SCR_BOOTMENU;
static bool boot_confirmed;

/* Switching screens deletes the old one, including the object that was just tapped. Doing that inside the
 * tap's own event leaves LVGL's input handling pointing at a deleted object (taps then stop working), so the
 * switch is scheduled to run right after the event has finished. */
static void keys_fill(lv_obj_t *scr);
static void go_now(void *p) {
    lv_obj_t *old = lv_screen_active();
    int prev = current;
    int32_t y = old ? lv_obj_get_scroll_y(old) : 0;
    current = (int)(intptr_t)p;
    if (current == SCR_BOOTING && prev != SCR_BOOTING) { boot_from = prev; boot_confirmed = false; }
    lv_obj_t *s = rb_ui_build(current);
    lv_screen_load(s);
    keys_fill(s);
    /* Redrawing the same screen (a stepper, a choice) keeps its scroll position */
    if (prev == current && y > 0) {
        lv_obj_update_layout(s);
        lv_obj_scroll_to_y(s, y, LV_ANIM_OFF);
    }
    if (old) lv_obj_delete(old);
}

static void go_cb(lv_event_t *e) {
    lv_async_call(go_now, lv_event_get_user_data(e));
}

static void on_tap(lv_obj_t *o, int target) {
    if (target < 0) return;
    lv_obj_set_clickable(o, true);
    lv_obj_add_event_cb(o, go_cb, LV_EVENT_CLICKED, (void *)(intptr_t)target);
}

/* Snapshots: one complete backup each, found on the SD card, internal storage or a computer */
typedef struct { char id[32], where[32], state[16], dir[200]; uint64_t bytes; int nparts, nadv; } snapshot;
static snapshot SNAPS[16];
static int nsnaps, sel_snap;

static void load_snapshots(void) {
    const char *v;
    nsnaps = 0;
    for (int k = 0; (v = rb_get_n("snapshot", k)) && nsnaps < 16; k++) {
        snapshot *p = &SNAPS[nsnaps];
        unsigned long long b = 0;
        memset(p, 0, sizeof *p);
        if (sscanf(v, "%31[^|]|%31[^|]|%llu|%d|%15[^|]|%d", p->id, p->where, &b, &p->nparts, p->state, &p->nadv) >= 5) {
            p->bytes = b;
            const char *d = rb_get_n("snapshot_dir", k);   /* the phone gives each one's folder */
            if (d) snprintf(p->dir, sizeof p->dir, "%s", d);
            else snprintf(p->dir, sizeof p->dir, "%s/%s", rb_get("backup_dir", "/sdcard1/RobustBoot-backup"), p->id);
            nsnaps++;
        }
    }
}

/* A tap that also records which item was tapped (which snapshot, folder, file ...): *dst = val, then go to
 * target. The pool is refilled each time a screen is built. */
typedef struct { int *dst; int val; int target; } pick;
static pick picks[320];
static int npicks;

static void pick_cb(lv_event_t *e) {
    pick *p = lv_event_get_user_data(e);
    *p->dst = p->val;
    lv_async_call(go_now, (void *)(intptr_t)p->target);
}

static void on_pick(lv_obj_t *o, int target, int *dst, int val) {
    if (npicks >= (int)(sizeof picks / sizeof picks[0])) return;
    picks[npicks] = (pick){dst, val, target};
    lv_obj_set_clickable(o, true);
    lv_obj_add_event_cb(o, pick_cb, LV_EVENT_CLICKED, &picks[npicks++]);
}

/* Run fn(arg) after the current event, on the phone only: previews never act */
static void on_action(lv_obj_t *o, lv_event_code_t ev, lv_async_cb_t fn, int arg);

/* ---------- building blocks ---------- */

static lv_obj_t *box(lv_obj_t *parent, uint32_t bg, int radius) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    /* Plain LVGL objects are clickable by default, so a decorative box would swallow taps meant for the
     * tile or button around it. Layout objects never take taps; on_tap() makes the real targets clickable. */
    lv_obj_set_clickable(o, false);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_scrollable(o, false);
    return o;
}

static lv_obj_t *column(lv_obj_t *o, int gap) {
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(o, gap, 0);
    return o;
}

static lv_obj_t *row(lv_obj_t *parent, int gap) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_size(o, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

/* A full-width coloured strip that lays its children out in a row */
static lv_obj_t *row_box(lv_obj_t *parent, uint32_t bg, int radius, int gap) {
    lv_obj_t *o = box(parent, bg, radius);
    lv_obj_set_size(o, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

static lv_obj_t *spacer(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_clickable(o, false);
    lv_obj_set_height(o, 1);
    lv_obj_set_flex_grow(o, 1);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static lv_obj_t *wrap_text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color) {
    lv_obj_t *l = text(parent, s, font, color);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

static lv_obj_t *card(lv_obj_t *parent) {
    lv_obj_t *c = column(box(parent, C_CARD, 22), 12);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c, 22, 0);
    return c;
}

static lv_obj_t *chip(lv_obj_t *parent, const char *s, uint32_t color) {
    lv_obj_t *c = box(parent, color, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(c, LV_OPA_20, 0);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(c, 14, 0);
    lv_obj_set_style_pad_ver(c, 6, 0);
    text(c, s, &lv_font_montserrat_20, color);
    return c;
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
/* A control: the preview's audit (main.c) reports any that nothing listens to */
static void mark_control(lv_obj_t *o) { lv_obj_add_flag(o, LV_OBJ_FLAG_USER_1); }
#pragma GCC diagnostic pop

static lv_obj_t *button(lv_obj_t *parent, const char *s, uint32_t bg, uint32_t fg, int h) {
    lv_obj_t *b = box(parent, bg, 18);
    lv_obj_set_size(b, LV_PCT(100), h);
    lv_obj_set_clickable(b, true);
    mark_control(b);
    lv_obj_t *l = text(b, s, &lv_font_montserrat_28, fg);
    lv_obj_center(l);
    return b;
}

/* ---- the on-screen keyboard: a phone's layout, a numbers row on every page, shell symbols on 1# ---- */
/* every key acts on release: a page key acting on press let the release type the new page's key under the finger */
#define KB_T LV_BUTTONMATRIX_CTRL_CLICK_TRIG
#define KB_K(w) (KB_T | LV_BUTTONMATRIX_CTRL_POPOVER | (w))   /* a character key, w units wide */
#define KB_F(w) (KB_T | LV_BUTTONMATRIX_CTRL_CHECKED | (w))   /* a function key (drawn darker) */
static const char *const KB_LOWER[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", LV_SYMBOL_BACKSPACE, "\n",
    "1#", "/", "-", " ", ".", LV_SYMBOL_NEW_LINE, ""};
static const char *const KB_UPPER[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, "\n",
    "1#", "/", "-", " ", ".", LV_SYMBOL_NEW_LINE, ""};
static const char *const KB_SYMBOLS[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "$", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "\"", "'", ":", ";", "!", "?", "=", "%", "\n",
    "abc", "|", "~", "`", "^", "\\", "<", ">", LV_SYMBOL_BACKSPACE, "\n",
    "[", "]", "{", "}", " ", ",", LV_SYMBOL_NEW_LINE, ""};
static const lv_buttonmatrix_ctrl_t KB_CTRL[] = {   /* the letter pages */
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_F(3), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_F(3),
    KB_F(3), KB_K(2), KB_K(2), KB_T | 8, KB_K(2), KB_F(3)};
static const lv_buttonmatrix_ctrl_t KB_CTRL_SYM[] = {
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_F(3), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_F(3),
    KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_T | 6, KB_K(2), KB_F(3)};
static void kb_shift_once(lv_event_t *e) {   /* Shift is for one letter, as on a phone */
    lv_obj_t *kb = lv_event_get_target(e);
    if (lv_keyboard_get_mode(kb) != LV_KEYBOARD_MODE_TEXT_UPPER) return;
    const char *t = lv_buttonmatrix_get_button_text(kb, lv_buttonmatrix_get_selected_button(kb));
    if (t && t[0] >= 'A' && t[0] <= 'Z' && !t[1]) lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
}
/* at the bottom of a column screen, typing into ta; Enter sends ta's READY */
static lv_obj_t *keyboard(lv_obj_t *s, lv_obj_t *ta) {
    bool grows = false;   /* something above takes the free height already (the terminal's output) */
    for (uint32_t i = 0; i < lv_obj_get_child_count(s); i++) grows |= lv_obj_get_style_flex_grow(lv_obj_get_child(s, i), 0) > 0;
    if (!grows) spacer(s);
    lv_obj_t *kb = lv_keyboard_create(s);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, KB_LOWER, KB_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, KB_UPPER, KB_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_SPECIAL, KB_SYMBOLS, KB_CTRL_SYM);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(kb, true);
    lv_obj_set_size(kb, LV_PCT(100), 540);
    lv_obj_set_style_pad_all(kb, 6, 0);
    lv_obj_set_style_pad_row(kb, 10, 0);
    lv_obj_set_style_pad_column(kb, 6, 0);
    lv_obj_set_style_radius(kb, 10, LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_28, 0);
    lv_obj_add_event_cb(kb, kb_shift_once, LV_EVENT_VALUE_CHANGED, NULL);
    lv_keyboard_set_textarea(kb, ta);
    return kb;
}

static lv_obj_t *screen_base(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);
    lv_obj_set_style_pad_all(s, PAD, 0);
    lv_obj_set_style_pad_top(s, 12, 0);
    column(s, 18);
    lv_obj_set_scrollbar_mode(s, LV_SCROLLBAR_MODE_OFF);
    return s;
}

/* Wi-Fi as rb-wifi.sh reports it (/tmp/rb-wifi.state; previews: the model's wifi_state).
 * Returns 0 off, 1 starting or on, 2 connecting, 3 connected, -1 failed; detail: the rest of the line. */
static int wifi_state(char *detail, int len) {
    char l[200] = "";
    if (live) { if (rb_read_line("/tmp/rb-wifi.state", l, sizeof l)) snprintf(l, sizeof l, "off"); }
    else snprintf(l, sizeof l, "%s", rb_get("wifi_state", "off"));
    const char *sp = strchr(l, ' ');
    if (detail) snprintf(detail, len, "%s", sp ? sp + 1 : "");
    return !strncmp(l, "connected", 9) ? 3 : !strncmp(l, "connecting", 10) ? 2 : !strncmp(l, "fail", 4) ? -1 : !strncmp(l, "nojoin", 6) ? 4
         : !strncmp(l, "off", 3) ? 0 : 1;
}

/* Status bar: title on the left; adb, battery, clock on the right */
static void status_bar(lv_obj_t *s, const char *title, int back) {
    lv_obj_t *r = row(s, 14);
    lv_obj_set_height(r, 64);
    if (back >= 0) {   /* away from the screen's top-left corner, whose touch is unreliable on some panels */
        lv_obj_set_style_pad_top(r, 26, 0);
        lv_obj_set_height(r, 90);
        lv_obj_t *b = box(r, C_CARD, 16);
        lv_obj_set_size(b, 76, 64);
        lv_obj_set_style_pad_left(r, 26, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        text(b, LV_SYMBOL_LEFT, &lv_font_montserrat_28, C_TEXT);
        lv_obj_set_ext_click_area(b, 16);
        on_tap(b, back);
    }
    text(r, title, strlen(title) > 18 ? &lv_font_montserrat_28 : &lv_font_montserrat_36, C_TEXT);
    spacer(r);
    int ws = wifi_state(NULL, 0);
    if (ws > 0) on_tap(text(r, LV_SYMBOL_WIFI, &lv_font_montserrat_24, ws == 3 ? C_GREEN : C_MUTED), SCR_WIFI);
    if (ADB.usb_cable && ADB.usb_adb) text(r, LV_SYMBOL_USB, &lv_font_montserrat_24, C_TEXT);
    int bat = rb_get_int("battery", 0);
    char cap[16];   /* on the phone the kernel's own fuel gauge, the same file the Battery add-on shows */
    if (live && !rb_read_line(rb_get("battery_file", "/sys/class/power_supply/battery/capacity"), cap, sizeof cap))
        bat = atoi(cap);
    char b[48];
    snprintf(b, sizeof b, "%s %d%%", bat > 75 ? LV_SYMBOL_BATTERY_FULL : bat > 50 ? LV_SYMBOL_BATTERY_3
                          : bat > 25 ? LV_SYMBOL_BATTERY_2 : LV_SYMBOL_BATTERY_1, bat);
    text(r, b, &lv_font_montserrat_24, C_TEXT);
    text(r, rb_get("time", ""), &lv_font_montserrat_24, C_TEXT);
}

/* ---------- Home ---------- */

static lv_obj_t *tile_base(lv_obj_t *grid, int w, int h, int target) {
    lv_obj_t *t = column(box(grid, C_CARD, 22), 6);
    lv_obj_set_size(t, w, h);
    lv_obj_set_style_pad_all(t, 20, 0);
    lv_obj_set_clickable(t, true);
    on_tap(t, target);
    return t;
}

static void tile(lv_obj_t *grid, const char *sym, const char *title, const char *sub, uint32_t sym_color, int target) {
    lv_obj_t *t = tile_base(grid, (W - 2 * PAD - 16) / 2, 172, target);
    text(t, sym, &lv_font_montserrat_36, sym_color);
    spacer(t);
    wrap_text(t, title, &lv_font_montserrat_28, C_TEXT);
    lv_obj_t *l = text(t, sub, &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
}

/* The main job gets the full width */
static void wide_tile(lv_obj_t *grid, const char *sym, const char *title, const char *sub, int target) {
    lv_obj_t *t = tile_base(grid, LV_PCT(100), LV_SIZE_CONTENT, target);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(t, 20, 0);
    lv_obj_set_style_pad_ver(t, 26, 0);
    text(t, sym, &lv_font_montserrat_48, C_ACCENT);
    lv_obj_t *c = column(box(t, C_CARD, 0), 4);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_28, C_TEXT);
    wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    text(t, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
}

/* Tools used now and then: a slim strip under the main tiles */
static void tool_button(lv_obj_t *strip, const char *sym, const char *label, uint32_t color, int target) {
    lv_obj_t *b = column(box(strip, C_CARD, 18), 6);
    lv_obj_set_size(b, 1, 112);   /* the strip's buttons share its width */
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    text(b, sym, &lv_font_montserrat_28, color);
    text(b, label, &lv_font_montserrat_20, C_TEXT);
    on_tap(b, target);
}

static void modules_summary(char *out, int len);
static int load_boots(void);
static int default_boot(void);
typedef struct { char id[24], name[48], kind[12], kernel[64], where[96], flags[32]; } boot_entry;
static const char *boot_image_of(const boot_entry *b);
static boot_entry BOOTS[8];
static int nboots;
static bool magisk_installed(void);
static lv_obj_t *small_button(lv_obj_t *parent, const char *s, uint32_t fg);

/* Critical (identity: IMEI, calibration, keys) and do-not-touch (bootloader, firmware) partitions. Outside Backup &
 * Restore > Advanced they are never listed, offered, formatted, resized or written: every list goes through this. */
static bool rb_hidden(const char *name) {
    for (int i = 0; i < M->nparts; i++)
        if (!strcmp(M->parts[i].name, name))
            return M->parts[i].cls == RB_PART_PROTECTED || M->parts[i].cls == RB_PART_IDENTITY;
    return false;
}

/* The system whose data is in userdata: the first Android entry of the boot menu. Nothing about the OS is built
 * into RobustBoot; the name comes from the entries (read from the system's own build.prop when it is added). */
static bool item_own_parts(const char *bootid);
static const char *data_os(void) {
    load_boots();
    /* with several Android items: the one in the phone's own partitions (super, userdata), not one with its own */
    for (int i = 0; i < nboots; i++)
        if (!strcmp(BOOTS[i].kind, "android") && strcmp(BOOTS[i].id, "new") && !item_own_parts(BOOTS[i].id)) return BOOTS[i].name;
    for (int i = 0; i < nboots; i++) if (!strcmp(BOOTS[i].kind, "android")) return BOOTS[i].name;
    static char held[48];
    if (sscanf(rb_get("boot_holds", ""), "os|%47[^|]", held) == 1) return held;
    return rb_get("os_name", "Android");
}

/* What the boot partition holds now, as rbd reads it from the image header and ramdisk:
 *   boot_holds=robustboot|<version>           RobustBoot is installed there
 *   boot_holds=os|<name>|<kernel>|<bytes>     a system's own boot image (RobustBoot not installed) */
static bool rb_in_boot(void) { return !strncmp(rb_get("boot_holds", "robustboot"), "robustboot", 10); }
/*   boot_holds=robustboot|<boot's label>|<same|differs|norecovery>|<recovery's label>
 * The labels are the images' header name: "<version> <yymmddHHMM>" (empty in images built before labels).
 * True when boot holds a different RobustBoot than recovery (compared by header id: kernel + ramdisk). */
static bool rb_boot_differs(char *bl, int bn, char *rl, int rn) {
    char b[24] = "", st[16] = "", r[24] = "";
    const char *v = rb_get("boot_holds", "");
    if (strncmp(v, "robustboot|", 11)) return false;
    const char *p = v + 11, *q = strchr(p, '|');
    if (!q) return false;
    snprintf(b, sizeof b, "%.*s", (int)(q - p), p);
    p = q + 1; q = strchr(p, '|');
    if (!q) return false;
    snprintf(st, sizeof st, "%.*s", (int)(q - p), p);
    snprintf(r, sizeof r, "%s", q + 1);
    if (bl) snprintf(bl, bn, "%s", b);
    if (rl) snprintf(rl, rn, "%s", r);
    return !strcmp(st, "differs");
}
/* "0.1.0 2612151030" -> "15 Dec 10:30" (short) */
static void rb_label_short(const char *l, char *out, int n) {
    static const char *mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const char *t = strrchr(l, ' ');
    int m = t && strlen(t + 1) == 10 ? (t[3] - '0') * 10 + (t[4] - '0') : 0;
    if (m < 1 || m > 12) { snprintf(out, n, "older build"); return; }
    snprintf(out, n, "%.2s %s %.2s:%.2s", t + 5, mon[m - 1], t + 7, t + 9);
}
/* "0.1.0 2612151030" -> "0.1.0, built 2026-12-15 10:30" */
static void rb_label_text(const char *l, char *out, int n) {
    char v[16] = "", t[16] = "";
    if (!l[0] || sscanf(l, "%15s %15s", v, t) != 2 || strlen(t) != 10) { snprintf(out, n, "%s", l[0] ? l : "an older build"); return; }
    snprintf(out, n, "%s, built 20%.2s-%.2s-%.2s %.2s:%.2s", v, t, t + 2, t + 4, t + 6, t + 8);
}
static void boot_os(char *name, int nl, char *kern, int kl, uint64_t *bytes) {
    char n[48] = "", k[64] = "";
    unsigned long long b = 0;
    sscanf(rb_get("boot_holds", ""), "os|%47[^|]|%63[^|]|%llu", n, k, &b);
    snprintf(name, nl, "%s", n[0] ? n : "Android");
    snprintf(kern, kl, "%s", k[0] ? k : "?");
    *bytes = b;
}
static uint64_t part_bytes(const char *name);

static void adb_summary(char *out, int len) {
    char wifi[48];
    if (!ADB.tcp_port) snprintf(wifi, sizeof wifi, "Wi-Fi off");
    else if (ADB.npeers) snprintf(wifi, sizeof wifi, "%d connected", ADB.npeers);
    else snprintf(wifi, sizeof wifi, "Wi-Fi on :%d", ADB.tcp_port);
    snprintf(out, len, "USB %s  " LV_SYMBOL_BULLET "  %s", ADB.usb_adb ? "on" : "OFF", wifi);
}

static lv_obj_t *build_home(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "RobustBoot", -1);

    lv_obj_t *c = card(s);
    text(c, rb_get("device_name", "Unknown device"), &lv_font_montserrat_36, C_TEXT);
    char line[160];
    snprintf(line, sizeof line, "%s  " LV_SYMBOL_BULLET "  kernel %s", rb_get("codename", "?"), rb_get("kernel", "?"));
    text(c, line, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *chips = row(c, 10);
    lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(chips, 10, 0);
    if (!strcmp(rb_get("guard", "on"), "on")) chip(chips, LV_SYMBOL_OK " Write guard on", C_GREEN);
    else chip(chips, LV_SYMBOL_WARNING " Write guard OFF", C_RED);
    snprintf(line, sizeof line, !strcmp(rb_get("booted_from", "boot partition"), "recovery") ? "Running in recovery mode"
             : "Running from the %s", rb_get("booted_from", "boot partition"));
    chip(chips, line, C_ACCENT);
    snprintf(line, sizeof line, LV_SYMBOL_SAVE " %s", rb_get("last_backup", "no backup yet"));
    chip(chips, line, rb_get("last_backup", NULL) ? C_GREEN : C_AMBER);

    if (!rb_in_boot()) {
        /* Started from recovery and the boot partition still holds the system's own image */
        lv_obj_t *ib = card(s);
        lv_obj_set_style_border_width(ib, 2, 0);
        lv_obj_set_style_border_color(ib, lv_color_hex(C_ACCENT), 0);
        lv_obj_t *ir = row(ib, 14);
        text(ir, LV_SYMBOL_DOWNLOAD, &lv_font_montserrat_28, C_ACCENT);
        lv_obj_t *ic = column(box(ir, C_CARD, 0), 4);
        lv_obj_set_size(ic, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(ic, 1);
        lv_obj_set_width(ic, 1);
        text(ic, "RobustBoot is not in boot yet", &lv_font_montserrat_24, C_TEXT);
        snprintf(line, sizeof line, "Needed for the boot menu.");
        wrap_text(ic, line, &lv_font_montserrat_20, C_MUTED);
        lv_obj_t *go = small_button(ir, "Install", C_ACCENT);
        on_tap(go, SCR_RB_INSTALL);
    } else {
        char bl[24], rl[24];
        if (rb_boot_differs(bl, sizeof bl, rl, sizeof rl)) {
            /* boot holds an other RobustBoot than recovery (recovery was updated, or boot was) */
            lv_obj_t *ib = card(s);
            lv_obj_set_style_border_width(ib, 2, 0);
            lv_obj_set_style_border_color(ib, lv_color_hex(C_AMBER), 0);
            lv_obj_t *ir = row(ib, 14);
            text(ir, LV_SYMBOL_REFRESH, &lv_font_montserrat_28, C_AMBER);
            lv_obj_t *ic = column(box(ir, C_CARD, 0), 4);
            lv_obj_set_size(ic, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(ic, 1);
            lv_obj_set_width(ic, 1);
            text(ic, "RobustBoot in boot differs", &lv_font_montserrat_24, C_TEXT);
            char bs[24], rs[24];
            rb_label_short(bl, bs, sizeof bs);
            rb_label_short(rl, rs, sizeof rs);
            snprintf(line, sizeof line, "Boot: %s  " LV_SYMBOL_BULLET "  recovery: %s", bs, rs);
            wrap_text(ic, line, &lv_font_montserrat_20, C_MUTED);
            lv_obj_t *go = small_button(ir, "Update", C_AMBER);
            on_tap(go, SCR_RB_UPDATE);
        }
    }

    lv_obj_t *grid = row(s, 16);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 16, 0);

    int protected_n = 0;
    for (int i = 0; i < M->nparts; i++) protected_n += M->parts[i].cls == RB_PART_PROTECTED;
    char br[128], adb[96], parts[96];
    if (nsnaps) snprintf(br, sizeof br, "%d snapshot%s  " LV_SYMBOL_BULLET "  latest %s on %s", nsnaps, nsnaps == 1 ? "" : "s",
                         SNAPS[0].id, SNAPS[0].where);
    else snprintf(br, sizeof br, "No snapshots yet");
    adb_summary(adb, sizeof adb);
    snprintf(parts, sizeof parts, "%d locked by the guard", protected_n);
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++)
        if (STOR[k].mounted && !strcmp(STOR[k].kind, "sd")) {
            char fr[32];
            rb_human_size(STOR[k].avail, fr, sizeof fr);
            snprintf(parts, sizeof parts, "Files  " LV_SYMBOL_BULLET "  SD card %s free", fr);
            break;
        }

    /* Organised by how often a job comes up: the safety net first, then the jobs a recovery is for, then
     * tools in a strip. Every TWRP main-menu entry is one tap away. */
    char mods[96];
    bool magisk = magisk_installed();
    if (magisk) modules_summary(mods, sizeof mods);
    wide_tile(grid, LV_SYMBOL_SAVE, "Backup & Restore", br, SCR_BACKUP);
    tile(grid, LV_SYMBOL_DOWNLOAD, "Install", "Zip, image, sideload", C_GREEN, SCR_INSTALL_FROM);
    tile(grid, LV_SYMBOL_TRASH, "Wipe", "Factory reset, cache, data", C_RED, SCR_WIPE);
    tile(grid, LV_SYMBOL_DRIVE, "Partitions & filesystem", parts, C_ACCENT, SCR_STORAGE);
    if (magisk) tile(grid, LV_SYMBOL_GPS, "Modules", mods, C_ACCENT, SCR_MODULES);   /* Magisk's modules, once it is installed */
    char boots[96];
    load_boots();
    if (!rb_in_boot()) snprintf(boots, sizeof boots, "%s starts directly", data_os());
    else if (nboots) snprintf(boots, sizeof boots, "%d system%s  " LV_SYMBOL_BULLET "  %s", nboots, nboots == 1 ? "" : "s",
                         BOOTS[default_boot()].name);
    else snprintf(boots, sizeof boots, "Boot menu");
    tile(grid, LV_SYMBOL_LIST, "Systems", boots, C_ACCENT, SCR_BOOT);
    tile(grid, LV_SYMBOL_USB, "ADB", adb, C_GREEN, SCR_ADB);
    if (!magisk) lv_obj_set_width(lv_obj_get_child(grid, -1), LV_PCT(100));
    lv_obj_t *strip = row(s, 12);
    tool_button(strip, LV_SYMBOL_WIFI, "Wi-Fi", C_ACCENT, SCR_WIFI);
    tool_button(strip, LV_SYMBOL_FILE, "Logs", C_ACCENT, SCR_LOGS);
    tool_button(strip, LV_SYMBOL_KEYBOARD, "Terminal", C_ACCENT, SCR_TERMINAL);
    tool_button(strip, LV_SYMBOL_SETTINGS, "Settings", C_ACCENT, SCR_SETTINGS);
    tool_button(strip, LV_SYMBOL_POWER, "Reboot", C_AMBER, SCR_REBOOT);

    spacer(s);
    lv_obj_t *hint = text(s, "Touch, or Volume keys + Power", &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(hint, LV_PCT(100));
    return s;
}

/* ---------- Backup & Restore ---------- */
/* The normal screens handle ordinary partitions only. Identity partitions (this phone's IMEI, calibration, MACs)
 * and protected ones (boot chain, firmware) are reached only through Advanced. */

/* Two-way switch at the top of the screen: the inactive half takes you to the other mode */
static void switch2(lv_obj_t *parent, const char *a, const char *b, int active, int ta, int tb) {
    lv_obj_t *seg = row_box(parent, C_CARD, 18, 6);
    lv_obj_set_style_pad_all(seg, 6, 0);
    const char *names[2] = {a, b};
    for (int k = 0; k < 2; k++) {
        bool on = k == active;
        lv_obj_t *o = button(seg, names[k], on ? C_ACCENT : C_CARD, on ? 0xffffff : C_MUTED, 68);
        lv_obj_set_flex_grow(o, 1);
        lv_obj_set_width(o, 1);
        if (!on) on_tap(o, k ? tb : ta);
        else lv_obj_set_clickable(o, false);
    }
}

static void segmented(lv_obj_t *parent, bool restore) {
    switch2(parent, LV_SYMBOL_SAVE "  Backup", LV_SYMBOL_UPLOAD "  Restore", restore, SCR_BACKUP, SCR_RESTORE);
}

/* check: -1 no box, 0 unticked, 1 ticked, 2 locked (cannot be chosen) */
static lv_obj_t *part_row(lv_obj_t *list, const rb_part *p, int check, const char *right_override,
                          uint32_t right_color) {
    lv_obj_t *r = row(list, 12), *cb = NULL;
    lv_obj_set_style_pad_ver(r, 8, 0);
    if (check >= 0) {
        cb = lv_checkbox_create(r);
        lv_checkbox_set_text(cb, "");
        if (check == 1) lv_obj_set_checked(cb, true);
        if (check == 2) lv_obj_add_state(cb, LV_STATE_DISABLED);
    }
    text(r, p->name, &lv_font_montserrat_24, check == 2 || p->cls == RB_PART_SKIP ? C_MUTED : C_TEXT);
    spacer(r);
    char sz[32];
    rb_human_size(p->bytes, sz, sizeof sz);
    text(r, right_override ? right_override : sz, &lv_font_montserrat_20, right_override ? right_color : C_MUTED);
    return cb;
}

/* Which partitions are ticked, kept while RobustBoot runs:
 *   part_off   ordinary partitions left out (Backup, and Restore of a snapshot); all ticked at first
 *   adv_off    critical and do-not-touch partitions left out of an Advanced backup; all ticked at first
 *   adv_on     critical partitions chosen for an Advanced restore; none at first */
static bool part_off[RB_MAX_PARTS], adv_off[RB_MAX_PARTS], adv_on[RB_MAX_PARTS];
static void tick_on_cb(lv_event_t *e) { *(bool *)lv_event_get_user_data(e) = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED); }
static void tick_off_cb(lv_event_t *e) { *(bool *)lv_event_get_user_data(e) = !lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED); }
static void tick_bind(lv_obj_t *cb, bool *v, bool off) {
    if (cb) lv_obj_add_event_cb(cb, off ? tick_off_cb : tick_on_cb, LV_EVENT_VALUE_CHANGED, v);
}

static uint64_t class_total(rb_part_class c, int *n) {
    uint64_t t = 0;
    *n = 0;
    for (int i = 0; i < M->nparts; i++)
        if (M->parts[i].cls == c) { t += M->parts[i].bytes; (*n)++; }
    return t;
}

static lv_obj_t *scroll_list(lv_obj_t *parent) {
    lv_obj_t *list = column(box(parent, C_CARD, 0), 0);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_scrollable(list, true);
    return list;
}

static lv_obj_t *grow_card(lv_obj_t *s) {
    lv_obj_t *c = card(s);
    lv_obj_set_flex_grow(c, 1);
    lv_obj_set_height(c, 1);
    return c;
}

/* The way into identity and protected partitions */
static void advanced_link(lv_obj_t *s, int target) {
    lv_obj_t *a = row_box(s, C_CARD, 20, 16);
    lv_obj_set_style_pad_all(a, 20, 0);
    text(a, LV_SYMBOL_WARNING, &lv_font_montserrat_28, C_AMBER);
    lv_obj_t *c = column(box(a, C_CARD, 0), 2);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, "Advanced", &lv_font_montserrat_28, C_TEXT);
    int ni, np;
    class_total(RB_PART_IDENTITY, &ni);
    class_total(RB_PART_PROTECTED, &np);
    char t[96];
    snprintf(t, sizeof t, "%d critical  " LV_SYMBOL_BULLET "  %d do-not-touch partitions", ni, np);
    text(c, t, &lv_font_montserrat_20, C_MUTED);
    text(a, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
    on_tap(a, target);
}

static const char *where_symbol(const char *w) {
    return !strncmp(w, "SD", 2) ? LV_SYMBOL_SD_CARD : !strncmp(w, "Internal", 8) ? LV_SYMBOL_DRIVE : LV_SYMBOL_USB;
}

static void op_runv(int back, int argc, const char *const *argv);
static void op_run(int back, ...);
static const char *storage_symbol(const char *kind);
/* Where a new snapshot goes: a mounted storage (SD card first, then USB, then internal), or the one chosen */
static int bk_dest = -1;
static int backup_storage(void) {
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    if (bk_dest >= 0 && bk_dest < nstor && STOR[bk_dest].mounted && strcmp(STOR[bk_dest].kind, "pc")) return bk_dest;
    static const char *const order[3] = {"sd", "usb", "internal"};
    for (int o = 0; o < 3; o++)
        for (int k = 0; k < nstor; k++) if (STOR[k].mounted && !strcmp(STOR[k].kind, order[o])) return k;
    return -1;
}
/* <storage>/RobustBoot-backup/<now>[-what] */
static const char *new_backup_dir(const char *what) {
    static char dir[300];
    char id[32];
    time_t now = time(NULL);
    strftime(id, sizeof id, "%Y-%m-%d-%H%M", localtime(&now));
    int k = backup_storage();
    snprintf(dir, sizeof dir, "%s/RobustBoot-backup/%s%s%s", k >= 0 ? STOR[k].path : "/sdcard1", id, what ? "-" : "",
             what ? what : "");
    return dir;
}
/* Back up: the ticked ordinary partitions, and always this phone's identity ones (small, irreplaceable) */
static void backup_cb(lv_event_t *e) {
    (void)e;
    static const char *argv[RB_MAX_PARTS + 2];
    if (backup_storage() < 0) return;
    int n = 0;
    argv[n++] = "backup";
    argv[n++] = new_backup_dir(NULL);
    for (int i = 0; i < M->nparts; i++)
        if (M->parts[i].cls == RB_PART_IDENTITY) argv[n++] = M->parts[i].name;
    for (int i = 0; i < M->nparts; i++)
        if (M->parts[i].cls == RB_PART_NORMAL && !part_off[i]) argv[n++] = M->parts[i].name;
    op_runv(SCR_RESTORE, n, argv);
}
/* Advanced backup: the ticked critical and do-not-touch partitions (reading them is safe) */
static void adv_backup_cb(lv_event_t *e) {
    (void)e;
    static const char *argv[RB_MAX_PARTS + 2];
    if (backup_storage() < 0) return;
    int n = 0;
    argv[n++] = "backup";
    argv[n++] = new_backup_dir("advanced");
    for (int i = 0; i < M->nparts; i++)
        if ((M->parts[i].cls == RB_PART_IDENTITY || M->parts[i].cls == RB_PART_PROTECTED) && !adv_off[i])
            argv[n++] = M->parts[i].name;
    if (n > 2) op_runv(SCR_RESTORE, n, argv);
}

static lv_obj_t *build_backup(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Backup & Restore", SCR_HOME);
    segmented(s, false);

    lv_obj_t *dest = card(s);
    text(dest, "Save the new snapshot to", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *opts = row(dest, 10);
    int dk = backup_storage();
    for (int k = 0; k < nstor; k++) {
        const rb_storage *st = &STOR[k];
        if (!strcmp(st->kind, "pc")) continue;
        char nm[48];
        snprintf(nm, sizeof nm, "%s %s", storage_symbol(st->kind), !strcmp(st->kind, "internal") ? "Internal" : st->name);
        bool on = k == dk;
        lv_obj_t *b = button(opts, nm, on ? C_ACCENT : C_CARD2, !st->mounted ? C_MUTED : on ? 0xffffff : C_TEXT, 72);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_width(b, 1);
        if (!st->mounted || on) lv_obj_set_clickable(b, false);
        else on_pick(b, SCR_BACKUP, &bk_dest, k);
    }
    char di[160], fr[32];
    if (dk >= 0) {
        rb_human_size(STOR[dk].avail, fr, sizeof fr);
        snprintf(di, sizeof di, "%s: %s free. Into RobustBoot-backup there.", STOR[dk].name, fr);
    } else snprintf(di, sizeof di, "No storage mounted.");
    wrap_text(dest, di, dk >= 0 ? &lv_font_montserrat_20 : &lv_font_montserrat_24, dk >= 0 ? C_MUTED : C_AMBER);

    int n;
    uint64_t total = class_total(RB_PART_NORMAL, &n);
    char tot[32], t[160];
    rb_human_size(total, tot, sizeof tot);
    lv_obj_t *lc = grow_card(s);
    snprintf(t, sizeof t, "New snapshot  %s", rb_get("today", ""));
    text(lc, t, &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "%d partitions  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  userdata not included", n, tot);
    text(lc, t, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *list = scroll_list(lc);
    for (int i = 0; i < M->nparts; i++)
        if (M->parts[i].cls == RB_PART_NORMAL) tick_bind(part_row(list, &M->parts[i], !part_off[i], NULL, 0), &part_off[i], true);

    advanced_link(s, SCR_ADV_BACKUP);
    if (dk >= 0)
        lv_obj_add_event_cb(button(s, LV_SYMBOL_SAVE "  Start backup", C_ACCENT, 0xffffff, 96), backup_cb,
                            LV_EVENT_CLICKED, NULL);
    return s;
}

/* Restore: first choose a snapshot */
static lv_obj_t *build_restore(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Backup & Restore", SCR_HOME);
    segmented(s, true);

    lv_obj_t *c = grow_card(s);
    char t[160];
    snprintf(t, sizeof t, "Snapshots  (%d)", nsnaps);
    text(c, t, &lv_font_montserrat_28, C_TEXT);
    lv_obj_t *list = scroll_list(c);
    lv_obj_set_style_pad_row(list, 12, 0);
    if (!nsnaps) wrap_text(list, "No snapshots yet: make one with Backup.", &lv_font_montserrat_24, C_MUTED);
    for (int k = 0; k < nsnaps; k++) {
        const snapshot *p = &SNAPS[k];
        lv_obj_t *r = row_box(list, C_CARD2, 16, 16);
        lv_obj_set_style_pad_all(r, 18, 0);
        text(r, where_symbol(p->where), &lv_font_montserrat_28, C_ACCENT);
        lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        text(col, p->id, &lv_font_montserrat_28, C_TEXT);
        char sz[32];
        rb_human_size(p->bytes, sz, sizeof sz);
        snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", p->where, sz);
        text(col, t, &lv_font_montserrat_20, C_MUTED);
        bool ok = !strcmp(p->state, "verified");
        chip(r, ok ? LV_SYMBOL_OK " verified" : p->state, ok ? C_GREEN : C_AMBER);
        text(r, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
        on_pick(r, SCR_SNAPSHOT, &sel_snap, k);
    }
    advanced_link(s, SCR_ADV_RESTORE);
    return s;
}

static void snapshot_header(lv_obj_t *parent, const snapshot *p) {
    lv_obj_t *r = row(parent, 14);
    text(r, where_symbol(p->where), &lv_font_montserrat_36, C_ACCENT);
    lv_obj_t *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    text(col, p->id, &lv_font_montserrat_36, C_TEXT);
    char t[96];
    snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  made on this phone", p->where);
    text(col, t, &lv_font_montserrat_20, C_MUTED);
}

/* One snapshot: its partitions, ready to restore */
/* Delete a snapshot: the first tap arms the button, the second deletes */
static int del_armed = -1;
static void op_run(int back, ...);
static void snap_delete_cb(lv_event_t *e) {
    (void)e;
    if (sel_snap < 0 || sel_snap >= nsnaps) return;
    if (del_armed != sel_snap) { del_armed = sel_snap; lv_async_call(go_now, (void *)(intptr_t)current); return; }
    del_armed = -1;
    op_run(SCR_RESTORE, "delete-snapshot", SNAPS[sel_snap].dir, NULL);
}

static lv_obj_t *build_snapshot(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Snapshot", SCR_RESTORE);
    if (!nsnaps) return s;
    const snapshot *p = &SNAPS[sel_snap < nsnaps ? sel_snap : 0];

    lv_obj_t *h = card(s);
    snapshot_header(h, p);
    lv_obj_t *chips = row(h, 10);
    bool ok = !strcmp(p->state, "verified");
    chip(chips, ok ? LV_SYMBOL_OK " verified" : p->state, ok ? C_GREEN : C_AMBER);
    char t[160], sz[32];
    snprintf(t, sizeof t, "%d partitions", p->nparts);
    chip(chips, t, C_ACCENT);
    rb_human_size(p->bytes, sz, sizeof sz);
    chip(chips, sz, C_ACCENT);
    if (p->nadv) {
        snprintf(t, sizeof t, "+ %d critical images (Advanced)", p->nadv);
        wrap_text(h, t, &lv_font_montserrat_20, C_MUTED);
    }

    lv_obj_t *lc = grow_card(s);
    text(lc, "Partitions in this snapshot", &lv_font_montserrat_28, C_TEXT);
    lv_obj_t *list = scroll_list(lc);
    for (int i = 0; i < M->nparts; i++)
        if (M->parts[i].cls == RB_PART_NORMAL) tick_bind(part_row(list, &M->parts[i], !part_off[i], NULL, 0), &part_off[i], true);

    lv_obj_t *dl = button(s, del_armed == sel_snap ? LV_SYMBOL_TRASH "  Tap again to delete it" : LV_SYMBOL_TRASH "  Delete",
                          del_armed == sel_snap ? C_RED : C_CARD, del_armed == sel_snap ? 0xffffff : C_RED, 72);
    lv_obj_add_event_cb(dl, snap_delete_cb, LV_EVENT_CLICKED, NULL);
    on_tap(button(s, LV_SYMBOL_UPLOAD "  Restore", C_ACCENT, 0xffffff, 96), SCR_RESTORE_CONFIRM);
    return s;
}

/* Advanced: identity (critical) and protected (do-not-touch) partitions */
static void op_run(int back, ...);
static void adv_section(lv_obj_t *list, rb_part_class cls, bool restore) {
    bool idn = cls == RB_PART_IDENTITY;
    lv_obj_t *h = row(list, 10);
    lv_obj_set_style_pad_top(h, 10, 0);
    text(h, idn ? LV_SYMBOL_WARNING : LV_SYMBOL_CLOSE, &lv_font_montserrat_24, idn ? C_AMBER : C_RED);
    text(h, idn ? "Critical" : "Do not touch", &lv_font_montserrat_28, idn ? C_AMBER : C_RED);
    wrap_text(list, idn ? (restore ? "This phone's IMEI, radio calibration, MAC addresses and keys. Written only from this "
                                     "phone's own snapshot, one at a time, after a slide to confirm."
                                   : "This phone's IMEI, radio calibration, MAC addresses and keys. Back them up once and "
                                     "keep the copy safe: they cannot be downloaded anywhere.")
                        : (restore ? "Bootloaders and firmware. The write guard never writes them: a copy is for "
                                     "unbricking with the phone maker's tools."
                                   : "Bootloaders and firmware. Reading them is safe; a copy helps with unbricking."),
              &lv_font_montserrat_20, C_MUTED);
    for (int i = 0; i < M->nparts; i++) {
        if (M->parts[i].cls != cls) continue;
        if (!idn && restore) part_row(list, &M->parts[i], 2, LV_SYMBOL_CLOSE " write guard", C_MUTED);
        else if (restore) tick_bind(part_row(list, &M->parts[i], adv_on[i], NULL, 0), &adv_on[i], false);
        else tick_bind(part_row(list, &M->parts[i], !adv_off[i], NULL, 0), &adv_off[i], true);
    }
}

static lv_obj_t *build_advanced(bool restore) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Advanced", restore ? SCR_RESTORE : SCR_BACKUP);
    lv_obj_t *w = card(s);
    lv_obj_set_style_border_width(w, 2, 0);
    lv_obj_set_style_border_color(w, lv_color_hex(C_AMBER), 0);
    lv_obj_t *wr = row(w, 12);
    text(wr, LV_SYMBOL_WARNING, &lv_font_montserrat_28, C_AMBER);
    text(wr, restore ? "Advanced restore" : "Advanced backup", &lv_font_montserrat_28, C_TEXT);
    char t[160];
    if (restore && nsnaps) {
        const snapshot *p = &SNAPS[sel_snap < nsnaps ? sel_snap : 0];
        snprintf(t, sizeof t, "From snapshot %s on %s", p->id, p->where);
    } else {
        snprintf(t, sizeof t, restore ? "No snapshot to restore from" : "A snapshot of their own (-advanced)");
    }
    text(w, t, &lv_font_montserrat_20, C_MUTED);
    wrap_text(w, "A wrong image can lose the IMEI or stop the phone starting.",
              &lv_font_montserrat_20, C_AMBER);

    lv_obj_t *lc = grow_card(s);
    lv_obj_t *list = scroll_list(lc);
    adv_section(list, RB_PART_IDENTITY, restore);
    adv_section(list, RB_PART_PROTECTED, restore);

    int chosen_n = 0;
    for (int i = 0; i < M->nparts; i++) chosen_n += M->parts[i].cls == RB_PART_IDENTITY && adv_on[i];
    if (restore && !chosen_n)   /* ticks are read when the button is built: redraw on each tick */
        wrap_text(s, "Tick what to restore.", &lv_font_montserrat_20, C_MUTED);
    if (restore) on_tap(button(s, LV_SYMBOL_UPLOAD "  Restore selected", C_AMBER, 0x000000, 96), SCR_ADV_CONFIRM);
    else lv_obj_add_event_cb(button(s, LV_SYMBOL_SAVE "  Back up selected", C_ACCENT, 0xffffff, 96), adv_backup_cb,
                             LV_EVENT_CLICKED, NULL);
    return s;
}

static lv_obj_t *build_adv_backup(void) { return build_advanced(false); }
static lv_obj_t *build_adv_restore(void) { return build_advanced(true); }

static lv_obj_t *bar(lv_obj_t *parent, int value, uint32_t color, int h) {
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_set_size(b, LV_PCT(100), h);
    lv_bar_set_range(b, 0, 100);
    lv_bar_set_value(b, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_CARD2), LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_radius(b, h / 2, LV_PART_MAIN);
    lv_obj_set_style_radius(b, h / 2, LV_PART_INDICATOR);
    return b;
}

/* ---------- Restore: confirmation for an identity partition ---------- */

static void check_row(lv_obj_t *parent, const char *what, const char *detail) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    text(r, LV_SYMBOL_OK, &lv_font_montserrat_24, C_GREEN);
    lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);   /* sits on a card or a dialog alike */
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_width(col, 1);
    text(col, what, &lv_font_montserrat_24, C_TEXT);
    wrap_text(col, detail, &lv_font_montserrat_20, C_MUTED);
}

static lv_obj_t *small_button(lv_obj_t *parent, const char *s, uint32_t fg);

/* Dangerous actions take a slide, not a tap */
static lv_obj_t *slide_to(lv_obj_t *parent, const char *label) {
    lv_obj_t *sl = lv_slider_create(parent);
    lv_obj_set_size(sl, LV_PCT(100), 76);
    lv_slider_set_range(sl, 0, 100);
    lv_slider_set_value(sl, 8, LV_ANIM_OFF);
    /* the track must differ from what is behind it: dark inside a dialog, card-coloured on a screen */
    bool on_screen = lv_obj_get_screen(parent) == parent;
    lv_obj_set_style_bg_color(sl, lv_color_hex(on_screen ? C_CARD2 : C_BG), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_AMBER), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0xffffff), LV_PART_KNOB);
    lv_obj_set_style_radius(sl, 38, LV_PART_MAIN);
    lv_obj_set_style_radius(sl, 38, LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(sl, -6, LV_PART_KNOB);   /* knob inside the track, not larger than it */
    char t[96];
    snprintf(t, sizeof t, "%s  " LV_SYMBOL_RIGHT, label);
    lv_obj_center(text(sl, t, &lv_font_montserrat_24, C_MUTED));
    return sl;
}

/* A slide pushed to the end runs fn; let go earlier and it springs back */
static void slide_released(lv_event_t *e) {
    lv_obj_t *sl = lv_event_get_target(e);
    void (*fn)(void) = (void (*)(void))lv_event_get_user_data(e);
    if (lv_slider_get_value(sl) >= 92) fn();
    else lv_slider_set_value(sl, 8, LV_ANIM_ON);
}
static void slide_do(lv_obj_t *sl, void (*fn)(void)) {
    lv_obj_add_event_cb(sl, slide_released, LV_EVENT_RELEASED, (void *)fn);
}

/* ---- A live log: the newest lines of a log file written from byte <from> on (this operation's part) ---- */
static long file_size(const char *path) { struct stat sb; return stat(path, &sb) ? 0 : (long)sb.st_size; }
static void log_tail(const char *path, long from, int lines, char *buf, size_t len) {
    buf[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return;
    long size = file_size(path), at = from > size ? 0 : from;   /* a log that was emptied starts again at 0 */
    bool cut = size - at > (long)len - 1;
    if (cut) at = size - (long)len + 1;
    fseek(f, at, SEEK_SET);
    size_t n = fread(buf, 1, len - 1, f);
    fclose(f);
    buf[n] = 0;
    while (n && buf[n - 1] == '\n') buf[--n] = 0;
    char *p = buf + n;   /* back <lines> line starts from the end */
    for (int k = 0; p > buf; p--) if (p[-1] == '\n' && ++k == lines) break;
    if (p == buf && cut) { char *nl = strchr(buf, '\n'); if (nl) p = nl + 1; }   /* no half first line */
    memmove(buf, p, strlen(p) + 1);
}
static lv_obj_t *log_card(lv_obj_t *parent, const char *path, long from, int lines, lv_event_cb_t hide) {
    static char buf[6000];
    lv_obj_t *c = card(parent);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x0b0e13), 0);
    lv_obj_t *h = row(c, 12);
    text(h, LV_SYMBOL_LIST "  Log", &lv_font_montserrat_24, C_TEXT);
    spacer(h);
    if (hide) lv_obj_add_event_cb(small_button(h, "Hide", C_MUTED), hide, LV_EVENT_CLICKED, NULL);
    log_tail(path, from, lines, buf, sizeof buf);
    wrap_text(c, buf[0] ? buf : "(nothing yet)", &lv_font_montserrat_16, C_MUTED);
    return c;
}

/* ---- Real actions: core/recovery/rb-do.sh runs one at a time; the Operation screen follows its progress ----
 * /tmp/rb-op.status: title / step / ok / fail / done lines; /tmp/rb-op.exit: its exit code once it has ended.
 * Afterwards the model is built again from the phone (rb-model.sh), so every screen shows what is there now. */
static int op_back = SCR_HOME;
/* what the progress screen offers when an install ends: the system to start now */
static bool op_was_install;
static char op_new_id[48], op_new_name[48];
static bool op_reloaded;
static long op_log_from;   /* where this operation's part of /tmp/rb-op.log starts */
static lv_timer_t *op_timer;
static char op_disk[24];
static uint64_t op_w0, op_wlast, op_bps;
static long op_tlast;
static time_t op_t0;
static void load_snapshots(void);
#define MODEL_LIVE "/tmp/rb-model.txt"
static void model_reload(void) {
    if (!live) return;
    if (system("sh /system/bin/rb-model.sh > /tmp/rb-model.new 2>/tmp/rb-model.err && mv /tmp/rb-model.new "
               MODEL_LIVE)) fprintf(stderr, "rb-ui: rb-model.sh failed\n");
    if (rb_model_load(M, MODEL_LIVE)) fprintf(stderr, "rb-ui: cannot read %s\n", MODEL_LIVE);
    load_snapshots();
}
/* one shell word, single-quoted */
static void sh_arg(char *out, size_t len, const char *a) {
    size_t n = strlen(out);
    if (n + 3 >= len) return;
    out[n++] = ' ';
    out[n++] = '\'';
    for (; *a && n + 5 < len; a++) {
        if (*a == '\'') { memcpy(out + n, "'\\''", 4); n += 4; }
        else out[n++] = *a;
    }
    out[n++] = '\'';
    out[n] = 0;
}
static void op_start(int back, const char *cmd);
/* args: the rb-do.sh command and its words, NULL-terminated */
static void op_run(int back, ...) {
    char cmd[1200] = "sh /system/bin/rb-do.sh";
    va_list ap;
    va_start(ap, back);
    for (const char *a; (a = va_arg(ap, const char *));) sh_arg(cmd, sizeof cmd, a);
    va_end(ap);
    op_start(back, cmd);
}
static void op_runv(int back, int argc, const char *const *argv) {
    static char cmd[4000];
    snprintf(cmd, sizeof cmd, "sh /system/bin/rb-do.sh");
    for (int i = 0; i < argc; i++) sh_arg(cmd, sizeof cmd, argv[i]);
    op_start(back, cmd);
}
/* an operation of rb-do.sh is running: its lock names a live process */
static bool op_busy(void) {
    char b[32];
    ssize_t n = readlink("/tmp/rb-op.lock", b, sizeof b - 1);   /* a link naming the process */
    if (n <= 0) return false;
    b[n] = 0;
    int pid = atoi(b);
    return pid > 0 && kill(pid, 0) == 0;
}
static void op_start(int back, const char *cmd) {
    op_back = back;
    op_was_install = false;   /* an install sets it after starting */
    op_reloaded = false;
    op_t0 = 0;
    op_disk[0] = 0;
    if (live && op_busy()) {   /* one operation at a time (rb-do.sh refuses a second): the running one is shown */
        fprintf(stderr, "rb-ui: an operation is running: not started: %s\n", cmd);
        lv_async_call(go_now, (void *)(intptr_t)SCR_OP);
        return;
    }
    if (live) {
        unlink("/tmp/rb-op.status");
        unlink("/tmp/rb-op.exit");
        op_log_from = file_size("/tmp/rb-op.log");
        static char full[4200];
        snprintf(full, sizeof full, "(%s; echo $? > /tmp/rb-op.exit) </dev/null >/dev/null 2>&1 &", cmd);
        fprintf(stderr, "rb-ui: %s\n", cmd);
        if (system(full)) fprintf(stderr, "rb-ui: cannot start the action\n");
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_OP);
}

/* Restore: the ticked ordinary partitions from the chosen snapshot (those it does not hold are skipped). Identity
 * ones only from Advanced, one choice at a time. */
static void restore_parts(bool adv) {
    static const char *argv[RB_MAX_PARTS + 2];
    if (!nsnaps) return;
    const snapshot *p = &SNAPS[sel_snap < nsnaps ? sel_snap : 0];
    int n = 0;
    argv[n++] = "restore";
    argv[n++] = p->dir;
    for (int i = 0; i < M->nparts; i++) {
        if (adv ? M->parts[i].cls == RB_PART_IDENTITY && adv_on[i] : M->parts[i].cls == RB_PART_NORMAL && !part_off[i])
            argv[n++] = M->parts[i].name;
    }
    if (n > 2) op_runv(SCR_RESTORE, n, argv);
}
static void restore_go(void) { restore_parts(false); }
static void adv_restore_go(void) { restore_parts(true); }

/* A dialog over the screen it came from (dimmed): checks, then a slide instead of a tap */
static lv_obj_t *confirm_dialog(lv_obj_t *s, const char *title, const char *body, const char *geometry, int cancel,
                                void (*go)(void)) {
    lv_obj_t *dim = box(s, 0x000000, 0);
    lv_obj_set_ignore_layout(dim, true);
    lv_obj_set_style_bg_opa(dim, LV_OPA_70, 0);
    lv_obj_set_size(dim, W, H);
    lv_obj_set_pos(dim, -PAD, -12);

    lv_obj_t *d = column(box(dim, C_CARD2, 26), 16);
    lv_obj_set_size(d, W - 2 * PAD, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(d, 26, 0);
    lv_obj_align(d, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *h = row(d, 14);
    text(h, LV_SYMBOL_WARNING, &lv_font_montserrat_36, C_AMBER);
    text(h, title, &lv_font_montserrat_36, C_TEXT);
    wrap_text(d, body, &lv_font_montserrat_20, C_MUTED);
    text(d, "Checked while restoring:", &lv_font_montserrat_20, C_MUTED);
    check_row(d, "Images intact", "sha256 checked before writing");
    check_row(d, "Fits", geometry);
    check_row(d, "Read-back", "Each partition read back and compared");

    if (go) slide_do(slide_to(d, "Slide to restore"), go);
    on_tap(button(d, "Cancel", C_CARD, C_TEXT, 76), cancel);
    return s;
}


static lv_obj_t *build_restore_confirm(void) {
    lv_obj_t *s = build_snapshot();
    char t[96], b[200];
    int n = 0;
    for (int i = 0; i < M->nparts; i++) n += M->parts[i].cls == RB_PART_NORMAL && !part_off[i];
    snprintf(t, sizeof t, "Restore %d partitions?", n);
    snprintf(b, sizeof b, "Replaced with snapshot %s (%s).",
             nsnaps ? SNAPS[sel_snap < nsnaps ? sel_snap : 0].id : "-", nsnaps ? SNAPS[sel_snap < nsnaps ? sel_snap : 0].where : "-");
    return confirm_dialog(s, t, b, "Each image is no bigger than its partition", SCR_SNAPSHOT, n ? restore_go : NULL);
}

static lv_obj_t *build_adv_confirm(void) {
    char names[200] = "", t[120], b[400];
    int n = 0;
    for (int i = 0; i < M->nparts; i++)
        if (M->parts[i].cls == RB_PART_IDENTITY && adv_on[i]) {
            size_t l = strlen(names);
            snprintf(names + l, sizeof names - l, "%s%s", n ? ", " : "", M->parts[i].name);
            n++;
        }
    if (n == 1) snprintf(t, sizeof t, "Restore %s?", names);
    else if (n > 1) snprintf(t, sizeof t, "Restore %d critical partitions?", n);
    else snprintf(t, sizeof t, "Nothing chosen");
    snprintf(b, sizeof b, n ? "%s: this phone's IMEI, calibration and keys. Only from its own snapshot."
                            : "Tick the critical partitions to restore first.%s", names);
    return confirm_dialog(build_adv_restore(), t, b, "Each image is no bigger than its partition", SCR_ADV_RESTORE,
                          n ? adv_restore_go : NULL);
}

/* ---------- Partitions & filesystem: storage, files, flash, format ---------- */

static int open_stor = -1, sel_stor = -1, cwd_stor = -1;   /* browse request; format target; where cwd is */
static char cwd[512];
static rb_entry ENT[RB_MAX_ENTRIES];
static int nent, open_entry = -1, sel_entry = -1, fmt_choice = -1, flash_part = -1, sel_part = -1, layout_choice = 0;

static const char *storage_symbol(const char *kind) {
    return !strcmp(kind, "sd") ? LV_SYMBOL_SD_CARD : !strcmp(kind, "usb") || !strcmp(kind, "pc") ? LV_SYMBOL_USB
                                                                                                : LV_SYMBOL_DRIVE;
}

/* Internal storage lives in userdata (mounted at /data): with that partition deleted there is nothing to unlock */
static bool no_data_part(const rb_storage *st) {
    if (strcmp(st->kind, "internal")) return false;
    if (!live) {
        for (int i = 0; i < M->nparts; i++) if (!strcmp(M->parts[i].name, "userdata")) return false;
        return true;
    }
    char p[160];
    snprintf(p, sizeof p, "%s/userdata", rb_get("byname", "/dev/block/by-name"));
    return access(p, F_OK) != 0;
}
static const char *storage_reason(const rb_storage *st) {
    if (no_data_part(st)) return "There is no userdata partition: internal storage is part of it. Make one from free "
                                 "space in Partitions, or install a system that makes its own.";
    if (!strcmp(st->kind, "internal")) return "/data is not mounted: Unlock shows why, and mounts it when it can.";
    if (!strcmp(st->kind, "sd")) return "No card, or it could not be mounted.";
    return "Nothing plugged in.";
}

static void storage_tabs(lv_obj_t *s, int active) {
    switch2(s, LV_SYMBOL_DRIVE "  Storage", LV_SYMBOL_LIST "  Partitions", active, SCR_STORAGE, SCR_PARTS);
}

static void op_run(int back, ...);
static void mount_storage_cb(lv_event_t *e) {   /* the SD card or USB drive: found and mounted again */
    op_run(SCR_STORAGE, "mount-storage", lv_event_get_user_data(e) ? "sd" : "usb", NULL);
}
static lv_obj_t *build_storage(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Partitions & filesystem", SCR_HOME);
    storage_tabs(s, 0);
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    char t[160], fr[32], tot[32];
    for (int k = 0; k < nstor; k++) {
        const rb_storage *st = &STOR[k];
        if (!strcmp(st->kind, "pc")) continue;   /* the folder a computer sends zips to (Install > From a computer) */
        lv_obj_t *c = card(s);
        lv_obj_t *r = row(c, 14);
        text(r, storage_symbol(st->kind), &lv_font_montserrat_36, st->mounted ? C_ACCENT : C_MUTED);
        lv_obj_t *col = column(box(r, C_CARD, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        text(col, st->name, &lv_font_montserrat_28, C_TEXT);
        snprintf(t, sizeof t, "%s", st->path);
        text(col, t, &lv_font_montserrat_20, C_MUTED);
        bool gone = !st->mounted && no_data_part(st), locked = !st->mounted && !gone && !strcmp(st->kind, "internal");
        chip(r, st->mounted ? LV_SYMBOL_OK " Mounted" : gone ? "No partition" : locked ? "Locked" : "Not there",
             st->mounted ? C_GREEN : locked ? C_AMBER : C_MUTED);
        if (st->mounted) {
            rb_human_size(st->avail, fr, sizeof fr);
            rb_human_size(st->total, tot, sizeof tot);
            int used = st->total ? (int)(100 - st->avail * 100 / st->total) : 0;
            bar(c, used, used > 90 ? C_RED : C_ACCENT, 14);
            snprintf(t, sizeof t, "%s free of %s  " LV_SYMBOL_BULLET "  %s", fr, tot, st->fs);
            text(c, t, &lv_font_montserrat_20, C_MUTED);
        } else {
            wrap_text(c, storage_reason(st), &lv_font_montserrat_20, C_MUTED);
            if (gone) on_tap(button(c, LV_SYMBOL_LIST "  Partitions", C_CARD2, C_TEXT, 64), SCR_PARTS);
            if (!strcmp(st->kind, "sd") || !strcmp(st->kind, "usb")) {
                lv_obj_t *mb = button(c, LV_SYMBOL_REFRESH "  Mount", C_CARD2, C_ACCENT, 64);
                lv_obj_add_event_cb(mb, mount_storage_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(st->kind[0] == 's'));
            }
        }
        if (st->mounted || locked) {
            lv_obj_t *br = row(c, 12);
            if (st->mounted) {
                lv_obj_t *b = button(br, LV_SYMBOL_DIRECTORY "  Browse", C_ACCENT, 0xffffff, 68);
                lv_obj_set_flex_grow(b, 1);
                on_pick(b, SCR_FILES, &open_stor, k);
            }
            if (locked) {
                lv_obj_t *u = button(br, LV_SYMBOL_EYE_OPEN "  Unlock", C_ACCENT, 0xffffff, 68);
                lv_obj_set_flex_grow(u, 1);
                on_tap(u, SCR_UNLOCK);
            }
            lv_obj_t *f = button(br, LV_SYMBOL_TRASH "  Format", C_CARD2, C_RED, 68);
            lv_obj_set_flex_grow(f, 1);
            on_pick(f, SCR_FORMAT, &sel_stor, k);
        }
    }
    return s;
}

static const char *class_name(rb_part_class c, uint32_t *color) {
    switch (c) {
    case RB_PART_PROTECTED: *color = C_RED;   return "do not touch";
    case RB_PART_IDENTITY:  *color = C_AMBER; return "critical";
    case RB_PART_SKIP:      *color = C_MUTED; return "not backed up";
    default:                *color = C_MUTED; return NULL;
    }
}

static lv_obj_t *build_parts(void);

/* Where the file browser is; changes requested by the last tap are applied first */
static const rb_storage *files_enter(void) {
    if (open_stor >= 0 && open_stor < nstor) {
        sel_entry = -1;
        cwd_stor = open_stor;
        snprintf(cwd, sizeof cwd, "%s", STOR[cwd_stor].path);
    }
    open_stor = -1;
    if (cwd_stor < 0 || !cwd[0]) {
        nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
        for (int k = 0; k < nstor && cwd_stor < 0; k++)
            if (STOR[k].mounted) { cwd_stor = k; snprintf(cwd, sizeof cwd, "%s", STOR[k].path); }
    }
    if (cwd_stor < 0) return NULL;
    const rb_storage *st = &STOR[cwd_stor];
    if (open_entry == -2 && strcmp(cwd, st->path)) {
        char *sl = strrchr(cwd, '/');
        if (sl) *sl = 0;
    } else if (open_entry >= 0 && open_entry < nent && ENT[open_entry].dir) {
        size_t n = strlen(cwd);
        snprintf(cwd + n, sizeof cwd - n, "/%s", ENT[open_entry].name);
    }
    if (open_entry != -1) sel_entry = -1;   /* a new folder: nothing chosen in it yet */
    open_entry = -1;
    nent = rb_dir_list(cwd, ENT, RB_MAX_ENTRIES);
    return st;
}

static void entry_style(const rb_entry *e, const char **sym, uint32_t *color) {
    const char *k = rb_file_kind(e->name);
    if (e->dir) { *sym = LV_SYMBOL_DIRECTORY; *color = C_ACCENT; }
    else if (!strcmp(k, "zip")) { *sym = LV_SYMBOL_DOWNLOAD; *color = C_GREEN; }
    else if (!strcmp(k, "img")) { *sym = LV_SYMBOL_DRIVE; *color = C_AMBER; }
    else { *sym = LV_SYMBOL_FILE; *color = C_MUTED; }
}

/* A new folder here: "New folder", or "New folder 2" ... when that name is taken */
static void new_folder_cb(lv_event_t *e) {
    (void)e;
    if (!live || !cwd[0]) return;
    char p[600];
    struct stat st;
    for (int n = 1; n < 100; n++) {
        if (n == 1) snprintf(p, sizeof p, "%s/New folder", cwd);
        else snprintf(p, sizeof p, "%s/New folder %d", cwd, n);
        if (stat(p, &st)) { if (mkdir(p, 0775)) fprintf(stderr, "rb-ui: mkdir %s failed\n", p); break; }
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_FILES);
}

static lv_obj_t *build_files(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Files", SCR_STORAGE);
    const rb_storage *st = files_enter();
    if (!st) { wrap_text(s, "No storage is mounted.", &lv_font_montserrat_24, C_MUTED); return s; }

    lv_obj_t *pb = row_box(s, C_CARD, 16, 12);
    lv_obj_set_style_pad_all(pb, 16, 0);
    text(pb, storage_symbol(st->kind), &lv_font_montserrat_28, C_ACCENT);
    char t[600];
    const char *rel = cwd + strlen(st->path);
    snprintf(t, sizeof t, "%s%s", st->name, rel[0] ? rel : "");
    lv_obj_t *pl = text(pb, t, &lv_font_montserrat_24, C_TEXT);
    lv_obj_set_flex_grow(pl, 1);
    lv_label_set_long_mode(pl, LV_LABEL_LONG_DOT);
    lv_obj_add_event_cb(small_button(pb, LV_SYMBOL_PLUS " Folder", C_TEXT), new_folder_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *c = grow_card(s);
    lv_obj_t *list = scroll_list(c);
    if (rel[0]) {
        lv_obj_t *up = row(list, 16);
        lv_obj_set_style_pad_ver(up, 12, 0);
        text(up, LV_SYMBOL_UP, &lv_font_montserrat_24, C_MUTED);
        text(up, "Up", &lv_font_montserrat_24, C_MUTED);
        on_pick(up, SCR_FILES, &open_entry, -2);
    }
    if (nent < 0) wrap_text(list, "This folder cannot be opened.", &lv_font_montserrat_24, C_MUTED);
    int nd = 0, nf = 0;
    for (int i = 0; i < nent; i++) {
        const rb_entry *e = &ENT[i];
        const char *sym;
        uint32_t color;
        entry_style(e, &sym, &color);
        lv_obj_t *r = row(list, 16);
        lv_obj_set_style_pad_ver(r, 12, 0);
        lv_obj_t *ic = text(r, sym, &lv_font_montserrat_24, color);
        lv_obj_set_width(ic, 30);
        lv_obj_t *nm = text(r, e->name, &lv_font_montserrat_24, C_TEXT);
        lv_obj_set_flex_grow(nm, 1);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
        char sz[32];
        if (e->dir) snprintf(sz, sizeof sz, LV_SYMBOL_RIGHT);
        else rb_human_size(e->size, sz, sizeof sz);
        text(r, sz, &lv_font_montserrat_20, C_MUTED);
        if (e->dir) { nd++; on_pick(r, SCR_FILES, &open_entry, i); }
        else { nf++; on_pick(r, SCR_FILE, &sel_entry, i); }
    }
    snprintf(t, sizeof t, "%d folder%s  " LV_SYMBOL_BULLET "  %d file%s%s", nd, nd == 1 ? "" : "s", nf, nf == 1 ? "" : "s",
             nent >= RB_MAX_ENTRIES ? "  (first 200 shown)" : "");
    lv_obj_t *f = text(s, t, &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_width(f, LV_PCT(100));
    lv_obj_set_style_text_align(f, LV_TEXT_ALIGN_CENTER, 0);
    return s;
}

/* The file to act on; previews pick the first .zip (or .img) so the screen has something to show */
static const rb_entry *chosen(const char *prefer) {
    if (sel_entry >= 0 && sel_entry < nent && !ENT[sel_entry].dir) return &ENT[sel_entry];
    for (int i = 0; i < nent; i++)
        if (!ENT[i].dir && !strcmp(rb_file_kind(ENT[i].name), prefer)) { sel_entry = i; return &ENT[i]; }
    return NULL;
}

/* Delete the chosen file or folder: the first tap arms the button, the second deletes */
static int file_del_armed = -1;
static void file_delete_cb(lv_event_t *e) {
    (void)e;
    static char path[700];
    if (sel_entry < 0 || sel_entry >= nent) return;
    if (file_del_armed != sel_entry) { file_del_armed = sel_entry; lv_async_call(go_now, (void *)(intptr_t)SCR_FILE); return; }
    file_del_armed = -1;
    snprintf(path, sizeof path, "%s/%s", cwd, ENT[sel_entry].name);
    sel_entry = -1;
    op_run(SCR_FILES, "delete-file", path, NULL);
}

/* Actions for one file, as a sheet over the file list */
static lv_obj_t *build_file(void) {
    lv_obj_t *s = build_files();
    const rb_entry *e = chosen("zip");
    if (!e) return s;
    const char *k = rb_file_kind(e->name);
    flash_part = -1;   /* a new file: the flash target is guessed again from its name */

    lv_obj_t *dim = box(s, 0x000000, 0);
    lv_obj_set_ignore_layout(dim, true);
    lv_obj_set_style_bg_opa(dim, LV_OPA_70, 0);
    lv_obj_set_size(dim, W, H);
    lv_obj_set_pos(dim, -PAD, -12);
    on_tap(dim, SCR_FILES);   /* tapping outside the sheet closes it */

    lv_obj_t *d = column(box(dim, C_CARD2, 26), 14);
    lv_obj_set_size(d, W, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(d, 28, 0);
    lv_obj_set_style_pad_bottom(d, 40, 0);
    lv_obj_align(d, LV_ALIGN_BOTTOM_MID, 0, 26);
    lv_obj_set_clickable(d, true);   /* taps on the sheet itself do not close it */

    const char *sym;
    uint32_t color;
    entry_style(e, &sym, &color);
    lv_obj_t *h = row(d, 14);
    text(h, sym, &lv_font_montserrat_36, color);
    lv_obj_t *nm = wrap_text(h, e->name, &lv_font_montserrat_24, C_TEXT);
    lv_obj_set_flex_grow(nm, 1);
    lv_obj_set_width(nm, 1);
    char sz[32], t[200];
    rb_human_size(e->size, sz, sizeof sz);
    snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", sz,
             !strcmp(k, "zip") ? "installer package" : !strcmp(k, "img") ? "partition image" : "file");
    text(d, t, &lv_font_montserrat_20, C_MUTED);

    if (!strcmp(k, "zip")) {
        on_tap(button(d, LV_SYMBOL_DOWNLOAD "  Install", C_ACCENT, 0xffffff, 84), SCR_INSTALL);
    } else if (!strcmp(k, "img")) {
        on_tap(button(d, LV_SYMBOL_DRIVE "  Flash to a partition", C_ACCENT, 0xffffff, 84), SCR_FLASH);
    }
    lv_obj_t *r = row(d, 12);
    lv_obj_t *tb = button(r, LV_SYMBOL_KEYBOARD " Terminal here", C_CARD, C_TEXT, 68);
    lv_obj_set_flex_grow(tb, 1);
    lv_obj_set_width(tb, 1);
    on_tap(tb, SCR_TERMINAL);
    bool armed = file_del_armed == sel_entry;
    lv_obj_t *db = button(r, armed ? LV_SYMBOL_TRASH " Tap again" : LV_SYMBOL_TRASH " Delete", armed ? C_RED : C_CARD,
                          armed ? 0xffffff : C_RED, 68);
    lv_obj_set_flex_grow(db, 1);
    lv_obj_set_width(db, 1);
    lv_obj_add_event_cb(db, file_delete_cb, LV_EVENT_CLICKED, NULL);
    on_tap(button(d, "Cancel", C_CARD, C_MUTED, 72), SCR_FILES);
    return s;
}

/* The partition an image is probably meant for: its name starts the file name (boot-hybris.img -> boot) */
static int guess_partition(const char *file) {
    char low[128];
    size_t n = 0;
    for (; file[n] && n < sizeof low - 1; n++) low[n] = (char)((file[n] >= 'A' && file[n] <= 'Z') ? file[n] + 32 : file[n]);
    low[n] = 0;
    if (strstr(low, "twrp") || strstr(low, "recovery")) {
        for (int i = 0; i < M->nparts; i++) if (!strcmp(M->parts[i].name, "recovery")) return i;
    }
    int best = -1;
    size_t bl = 0;
    for (int i = 0; i < M->nparts; i++) {
        size_t l = strlen(M->parts[i].name);
        char nx = low[l];
        if (M->parts[i].cls == RB_PART_NORMAL && !rb_hidden(M->parts[i].name) && l > bl &&
            !strncmp(low, M->parts[i].name, l) &&
            (nx == '.' || nx == '-' || nx == '_')) { best = i; bl = l; }
    }
    return best;
}

static int flash_target = -1;
static void flash_cb(lv_event_t *e) {
    (void)e;
    static char path[400];
    if (sel_entry < 0 || sel_entry >= nent || flash_target < 0) return;
    snprintf(path, sizeof path, "%s/%s", cwd, ENT[sel_entry].name);
    op_run(SCR_FILES, "flash", path, M->parts[flash_target].name, NULL);
}

static lv_obj_t *build_flash(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Flash image", SCR_FILES);
    files_enter();
    const rb_entry *e = chosen("img");
    if (!e) { wrap_text(s, "Choose an .img file in Files first.", &lv_font_montserrat_24, C_MUTED); return s; }
    char sz[32], t[200];
    rb_human_size(e->size, sz, sizeof sz);

    lv_obj_t *h = card(s);
    lv_obj_t *hr = row(h, 14);
    text(hr, LV_SYMBOL_DRIVE, &lv_font_montserrat_36, C_AMBER);
    lv_obj_t *nm = wrap_text(hr, e->name, &lv_font_montserrat_24, C_TEXT);
    lv_obj_set_flex_grow(nm, 1);
    lv_obj_set_width(nm, 1);
    snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  from %s", sz, cwd_stor >= 0 ? STOR[cwd_stor].name : "-");
    text(h, t, &lv_font_montserrat_20, C_MUTED);

    int target = flash_part >= 0 ? flash_part : guess_partition(e->name);
    lv_obj_t *c = grow_card(s);
    text(c, "Write it to", &lv_font_montserrat_28, C_TEXT);
    wrap_text(c, "Ordinary partitions only; ones too small for the image are greyed out. Critical and do-not-touch "
                 "partitions: Backup & Restore " LV_SYMBOL_RIGHT " Advanced.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *list = scroll_list(c);
    for (int i = 0; i < M->nparts; i++) {
        const rb_part *p = &M->parts[i];
        if (p->cls != RB_PART_NORMAL || rb_hidden(p->name)) continue;
        bool fits = p->bytes >= e->size;
        lv_obj_t *r = row_box(list, i == target ? C_CARD2 : C_CARD, 14, 12);
        lv_obj_set_style_pad_all(r, 12, 0);
        text(r, i == target ? LV_SYMBOL_OK : " ", &lv_font_montserrat_24, C_ACCENT);
        text(r, p->name, &lv_font_montserrat_24, fits ? C_TEXT : C_MUTED);
        spacer(r);
        rb_human_size(p->bytes, sz, sizeof sz);
        if (!fits) snprintf(t, sizeof t, "too small (%s)", sz);
        else snprintf(t, sizeof t, "%s", sz);
        text(r, t, &lv_font_montserrat_20, C_MUTED);
        if (fits) on_pick(r, SCR_FLASH, &flash_part, i);
    }
    snprintf(t, sizeof t, LV_SYMBOL_DRIVE "  Flash to %s", target >= 0 ? M->parts[target].name : "...");
    lv_obj_t *fb = button(s, t, target >= 0 ? C_ACCENT : C_CARD2, target >= 0 ? 0xffffff : C_MUTED, 96);
    if (target >= 0) {
        flash_target = target;
        lv_obj_add_event_cb(fb, flash_cb, LV_EVENT_CLICKED, NULL);
    }
    lv_obj_t *n = text(s, "Read back and compared after writing", &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_width(n, LV_PCT(100));
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    return s;
}

static bool fmt_internal;
static char fmt_dev[64], fmt_fs[16];
static void format_go(void) {
    if (fmt_internal) op_run(SCR_STORAGE, "wipe", "data", NULL);   /* /data: the factory reset (keys included) */
    else if (fmt_dev[0]) op_run(SCR_STORAGE, "format", fmt_dev, fmt_fs, NULL);
}

static lv_obj_t *build_format(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Format", SCR_STORAGE);
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    if (sel_stor < 0 || sel_stor >= nstor)
        for (int k = 0; k < nstor && sel_stor < 0; k++) if (!strcmp(STOR[k].kind, "sd")) sel_stor = k;
    if (sel_stor < 0) return s;
    const rb_storage *st = &STOR[sel_stor];
    bool internal = !strcmp(st->kind, "internal");
    char t[200], tot[32];

    lv_obj_t *h = card(s);
    lv_obj_t *hr = row(h, 14);
    text(hr, storage_symbol(st->kind), &lv_font_montserrat_36, C_ACCENT);
    lv_obj_t *col = column(box(hr, C_CARD, 0), 2);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    text(col, st->name, &lv_font_montserrat_28, C_TEXT);
    rb_human_size(st->total, tot, sizeof tot);
    if (st->mounted) snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  %s", st->dev, st->fs, tot);
    else snprintf(t, sizeof t, "%s", internal ? "userdata partition (locked)" : "not mounted");
    text(col, t, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *w = row(h, 12);
    text(w, LV_SYMBOL_WARNING, &lv_font_montserrat_24, C_RED);
    lv_obj_t *wt = wrap_text(w, internal ? "Erases apps, photos and settings. Backups elsewhere are kept."
                                         : "Erases every file on this card.", &lv_font_montserrat_20, C_RED);
    lv_obj_set_flex_grow(wt, 1);
    lv_obj_set_width(wt, 1);

    static const char *sd_fs[4][2] = {{"exFAT", "Phones and computers; files over 4 GiB"},
                                      {"FAT32", "Works everywhere; files up to 4 GiB"},
                                      {"ext4", "Linux only"},
                                      {"f2fs", "Linux only, made for flash memory"}};
    static const char *int_fs[2][2] = {{"f2fs", "What Android uses"}, {"ext4", "What Linux systems use"}};
    int nopt = internal ? 2 : 4;
    if (fmt_choice < 0 || fmt_choice >= nopt) fmt_choice = 0;
    lv_obj_t *c = card(s);
    text(c, "New filesystem", &lv_font_montserrat_28, C_TEXT);
    for (int k = 0; k < nopt; k++) {
        const char *const *o = internal ? int_fs[k] : sd_fs[k];
        bool on = k == fmt_choice;
        lv_obj_t *r = row_box(c, on ? C_CARD2 : C_CARD, 14, 14);
        lv_obj_set_style_pad_all(r, 14, 0);
        text(r, on ? LV_SYMBOL_OK : " ", &lv_font_montserrat_24, C_ACCENT);
        lv_obj_t *oc = column(box(r, on ? C_CARD2 : C_CARD, 0), 0);
        lv_obj_set_size(oc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(oc, 1);
        text(oc, o[0], &lv_font_montserrat_24, C_TEXT);
        text(oc, o[1], &lv_font_montserrat_20, C_MUTED);
        on_pick(r, SCR_FORMAT, &fmt_choice, k);
    }
    if (!internal) {
        lv_obj_t *lr = row(c, 10);
        text(lr, "Layout", &lv_font_montserrat_24, C_TEXT);
        spacer(lr);
        const char *ln[2] = {"One partition", "+ ext4 for Linux"};
        for (int k = 0; k < 2; k++) {
            lv_obj_t *b = small_button(lr, ln[k], k == layout_choice ? C_ACCENT : C_MUTED);
            if (k == layout_choice) lv_obj_set_style_bg_color(b, lv_color_hex(0x1e3a8a), 0);
            on_pick(b, SCR_FORMAT, &layout_choice, k);
        }
    }
    spacer(s);
    snprintf(t, sizeof t, "Slide to format %s", internal ? "internal storage" : st->name);
    fmt_internal = internal;
    snprintf(fmt_dev, sizeof fmt_dev, "%s", st->dev);
    snprintf(fmt_fs, sizeof fmt_fs, "%s", internal ? (fmt_choice == 0 ? "f2fs-android" : "ext4")
                                                   : (const char *[]){"exfat", "vfat", "ext4", "f2fs"}[fmt_choice]);
    slide_do(slide_to(s, t), format_go);
    return s;
}

/* ---------- shared pieces for the screens below ---------- */

static lv_obj_t *section(lv_obj_t *parent, const char *t) {
    lv_obj_t *l = text(parent, t, &lv_font_montserrat_20, C_ACCENT);
    lv_obj_set_style_pad_top(l, 6, 0);
    return l;
}

static lv_obj_t *toggle_row(lv_obj_t *parent, const char *title, const char *sub, bool on) {
    lv_obj_t *r = row(parent, 12);
    lv_obj_set_style_pad_ver(r, 6, 0);
    lv_obj_t *c = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_24, C_TEXT);
    if (sub) wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 84, 46);
    lv_obj_set_ext_click_area(sw, 10);
    if (on) lv_obj_set_checked(sw, true);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    return r;
}

static lv_obj_t *value_row(lv_obj_t *parent, const char *title, const char *value) {
    lv_obj_t *r = row(parent, 12);
    lv_obj_set_style_pad_ver(r, 8, 0);
    text(r, title, &lv_font_montserrat_24, C_TEXT);
    spacer(r);
    text(r, value, &lv_font_montserrat_20, C_ACCENT);
    text(r, LV_SYMBOL_RIGHT, &lv_font_montserrat_20, C_MUTED);
    return r;
}

/* A switch kept in the settings file (key=0|1) */
static void set_switch_cb(lv_event_t *e) {
    rb_setting_set_int(lv_event_get_user_data(e), lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
static lv_obj_t *setting_switch(lv_obj_t *p, const char *title, const char *sub, const char *key, int def) {
    lv_obj_t *r = toggle_row(p, title, sub, rb_setting_int(key, rb_get_int(key, def)));
    lv_obj_add_event_cb(lv_obj_get_child(r, -1), set_switch_cb, LV_EVENT_VALUE_CHANGED, (void *)key);
    return r;
}
/* A switch for a choice that lasts while RobustBoot runs (one install's options) */
static void flag_switch_cb(lv_event_t *e) {
    *(bool *)lv_event_get_user_data(e) = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
}
static lv_obj_t *flag_switch(lv_obj_t *p, const char *title, const char *sub, bool *v) {
    lv_obj_t *r = toggle_row(p, title, sub, *v);
    lv_obj_add_event_cb(lv_obj_get_child(r, -1), flag_switch_cb, LV_EVENT_VALUE_CHANGED, v);
    return r;
}
/* A setting with a few values: each tap steps to the next, kept in the settings file */
typedef struct { const char *key; const char *const *vals, *const *labels; int n; } cycle_def;
static const char *cfg(const char *key, const char *def) { return rb_setting_str(key, rb_get(key, def)); }
static int cycle_index(const cycle_def *c) {
    const char *cur = cfg(c->key, c->vals[0]);
    for (int i = 0; i < c->n; i++) if (!strcmp(c->vals[i], cur)) return i;
    return 0;
}
static void cycle_cb(lv_event_t *e) {
    const cycle_def *c = lv_event_get_user_data(e);
    rb_setting_set_str(c->key, c->vals[(cycle_index(c) + 1) % c->n]);
    lv_async_call(go_now, (void *)(intptr_t)current);
}
static lv_obj_t *cycle_row(lv_obj_t *p, const char *title, const cycle_def *c) {
    lv_obj_t *r = value_row(p, title, c->labels[cycle_index(c)]);
    lv_obj_set_clickable(r, true);
    mark_control(r);
    lv_obj_add_event_cb(r, cycle_cb, LV_EVENT_CLICKED, (void *)c);
    return r;
}

/* A long screen scrolls under its title bar: the bar is FLOATING (out of the layout, does not scroll), painted with
 * the background, and kept on top (rb_ui_build raises it once the screen is built), so Back is always reachable. */
static lv_obj_t *pinned_bar;
static lv_obj_t *scroll_screen(const char *title, int back) {
    lv_obj_t *s = screen_base();
    lv_obj_set_scrollable(s, true);
    lv_obj_set_scroll_dir(s, LV_DIR_VER);
    status_bar(s, title, back);
    lv_obj_t *bar = lv_obj_get_child(s, -1);
    lv_obj_set_floating(bar, true);
    /* the back button sits away from the top-left corner, whose touch is unreliable on some panels */
    int top = back >= 0 ? 34 : 12;
    lv_obj_set_style_pad_top(s, top + 64 + 18, 0);          /* room for the bar */
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(C_BG), 0);
    lv_obj_set_style_pad_top(bar, top, 0);
    lv_obj_set_style_pad_hor(bar, PAD, 0);
    if (back >= 0) lv_obj_set_style_pad_left(bar, PAD + 26, 0);
    lv_obj_set_size(bar, W, top + 64);
    lv_obj_set_pos(bar, -PAD, -(top + 64 + 18));
    pinned_bar = bar;
    return s;
}

static lv_obj_t *action_row(lv_obj_t *parent, const char *sym, uint32_t color, const char *title, const char *sub,
                            const char *btn, uint32_t btn_color, int target) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_style_pad_ver(r, 6, 0);
    text(r, sym, &lv_font_montserrat_28, color);
    lv_obj_t *c = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_24, C_TEXT);
    if (sub) wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *b = small_button(r, btn, btn_color);
    if (target >= 0) on_tap(b, target);
    return b;
}

/* A sheet rising from the bottom over a dimmed screen; tapping outside goes to close_to */
static lv_obj_t *sheet_over(lv_obj_t *s, int close_to) {
    lv_obj_t *dim = box(s, 0x000000, 0);
    lv_obj_set_ignore_layout(dim, true);
    lv_obj_set_style_bg_opa(dim, LV_OPA_70, 0);
    lv_obj_set_size(dim, W, H);
    lv_obj_set_pos(dim, -PAD, -12);
    on_tap(dim, close_to);
    lv_obj_t *d = column(box(dim, C_CARD2, 26), 14);
    lv_obj_set_size(d, W, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(d, 28, 0);
    lv_obj_set_style_pad_bottom(d, 40, 0);
    lv_obj_align(d, LV_ALIGN_BOTTOM_MID, 0, 26);
    lv_obj_set_clickable(d, true);
    return d;
}

/* ---------- Wipe (TWRP: Wipe, Advanced Wipe, Format Data, Wipe Encryption) ---------- */

static void wipe_cache_cb(lv_event_t *e) { (void)e; op_run(SCR_WIPE, "wipe", "cache", NULL); }
static void wipe_dalvik_cb(lv_event_t *e) { (void)e; op_run(SCR_WIPE, "wipe", "dalvik", NULL); }
static void wipe_data_go(void) { op_run(SCR_WIPE, "wipe", "data", NULL); }

static lv_obj_t *build_wipe(void) {
    lv_obj_t *s = scroll_screen("Wipe", SCR_HOME);
    lv_obj_t *f = card(s);
    lv_obj_set_style_border_width(f, 2, 0);
    lv_obj_set_style_border_color(f, lv_color_hex(C_RED), 0);
    text(f, "Factory reset", &lv_font_montserrat_28, C_TEXT);
    wrap_text(f, "Apps, accounts, settings and internal storage. The SD card is kept.", &lv_font_montserrat_20, C_MUTED);
    on_tap(button(f, LV_SYMBOL_TRASH "  Factory reset", C_RED, 0xffffff, 80), SCR_WIPE_CONFIRM);

    lv_obj_t *c = card(s);
    text(c, "Caches", &lv_font_montserrat_28, C_TEXT);
    lv_obj_add_event_cb(action_row(c, LV_SYMBOL_REFRESH, C_ACCENT, "Cache partition",
                                   "RobustBoot's own files are kept",
                                   "Wipe", C_RED, -1), wipe_cache_cb, LV_EVENT_CLICKED, NULL);
    bool data_on = false;
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "internal")) data_on = STOR[k].mounted;
    lv_obj_t *ab = action_row(c, LV_SYMBOL_REFRESH, data_on ? C_ACCENT : C_MUTED, "ART cache",
                              data_on ? "Rebuilt at the next start" : "Needs /data unlocked", "Wipe", data_on ? C_RED : C_MUTED, -1);
    if (data_on) lv_obj_add_event_cb(ab, wipe_dalvik_cb, LV_EVENT_CLICKED, NULL);
    else lv_obj_add_state(ab, LV_STATE_DISABLED);

    lv_obj_t *d = card(s);
    text(d, "Everything in /data", &lv_font_montserrat_28, C_TEXT);
    int internal = -1;
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "internal")) internal = k;
    action_row(d, LV_SYMBOL_WARNING, C_RED, "Format data",
               "Erases everything, internal storage too",
               "Format", C_RED, -1);
    if (internal >= 0) on_pick(lv_obj_get_child(lv_obj_get_child(d, 1), 2), SCR_FORMAT, &sel_stor, internal);

    lv_obj_t *a = card(s);
    action_row(a, LV_SYMBOL_LIST, C_ACCENT, "Choose partitions", "Wipe or repair one partition",
               "Open", C_TEXT, SCR_PARTS);
    return s;
}

static lv_obj_t *build_wipe_confirm(void) {
    lv_obj_t *s = build_wipe();
    lv_obj_t *d = sheet_over(s, SCR_WIPE);
    lv_obj_t *h = row(d, 14);
    text(h, LV_SYMBOL_WARNING, &lv_font_montserrat_36, C_RED);
    text(h, "Factory reset?", &lv_font_montserrat_36, C_TEXT);
    section(d, "Erased");
    wrap_text(d, "Apps, accounts, settings, internal storage, /cache", &lv_font_montserrat_24, C_TEXT);
    section(d, "Kept");
    wrap_text(d, "The SD card, the system, RobustBoot's settings",
              &lv_font_montserrat_24, C_TEXT);
    char t[160];
    snprintf(t, sizeof t, LV_SYMBOL_SAVE "  Latest snapshot: %s", nsnaps ? SNAPS[0].id : "none: make one first");
    text(d, t, &lv_font_montserrat_20, nsnaps ? C_GREEN : C_AMBER);
    slide_do(slide_to(d, "Slide to factory reset"), wipe_data_go);
    on_tap(button(d, "Cancel", C_CARD, C_MUTED, 72), SCR_WIPE);
    return s;
}

/* ---------- Install a zip (TWRP: flash_confirm, zip queue, options) ---------- */

/* Installing: into a boot item that exists (an update), or into a new boot item made in the boot item editor */
static int inst_target = 0;     /* index into BOOTS */
static bool role_part(const char *bootid, const char *role, char *out, size_t len);
static uint64_t zip_need(char *how, int hl, uint64_t *sysp);
static void multiboot_gate(lv_obj_t *s);
static uint32_t item_color(int b);
static void disk_map(lv_obj_t *parent, int k, bool pick);
static int plan_scr = SCR_BI_DISK;   /* the screen the plan is edited on: the hand editor, or Install's Room */
static void legend(lv_obj_t *parent);
static void legend_with(lv_obj_t *parent, bool planner);
#define C_LOCKED 0x2f3542
static char bi_name[40] = "My system";   /* the new system's name in the boot menu */
/* Install's choice: >= 0 a system in BOOTS (update or replace), INTO_PHONE the phone's own partitions, INTO_NEW a new
 * system on partitions of its own, INTO_UNSET worked out from the zip (same kind first) */
#define INTO_NEW (-1)
#define INTO_PHONE (-2)
#define INTO_UNSET (-9)
static int inst_into = INTO_UNSET;
/* TWRP's zip queue: more zips run after the chosen one, into the same partitions (rb-do.sh RB_EXTRA) */
#define QMAX 4
static char QZ[QMAX][600];
static int nq;
static bool add_queue_mode;   /* the zip picker adds to the queue */
static void queue_env(char *out, size_t len) {   /* RB_EXTRA='a|b' (paths with ' or | are never queued) */
    out[0] = 0;
    if (!nq) return;
    size_t n = snprintf(out, len, "RB_EXTRA='");
    for (int i = 0; i < nq && n < len; i++) n += snprintf(out + n, len - n, "%s%s", i ? "|" : "", QZ[i]);
    if (n < len) snprintf(out + n, len - n, "' ");
}
static void finish_info(const char *id, const char *name) {   /* after op_start: what Start it now starts */
    op_was_install = true;
    snprintf(op_new_id, sizeof op_new_id, "%s", id);
    snprintf(op_new_name, sizeof op_new_name, "%s", name);
}
static bool inst_phone;   /* Install into the phone's own partitions (Where step) */
static int add_back = SCR_BOOT;  /* where "Add a system" returns to (Boot, or Install's "New system") */
static int add_force = -2;      /* the room the plan uses: -2 the suggestion's, -1 free space only, >= 0 shrink that */

static void choice_row(lv_obj_t *parent, bool on, const char *title, const char *sub, int *dst, int val, int target) {
    lv_obj_t *r = row_box(parent, C_CARD2, 16, 14);
    lv_obj_set_style_pad_all(r, 16, 0);
    lv_obj_set_style_border_width(r, on ? 3 : 0, 0);
    lv_obj_set_style_border_color(r, lv_color_hex(C_ACCENT), 0);
    text(r, on ? LV_SYMBOL_OK : " ", &lv_font_montserrat_24, C_ACCENT);
    lv_obj_t *c = column(box(r, C_CARD2, 0), 2);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    lv_obj_set_width(c, 1);
    text(c, title, &lv_font_montserrat_24, C_TEXT);
    if (sub) wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    on_pick(r, target, dst, val);
}

static void zip_writes_card(lv_obj_t *s, bool multiboot, const boot_entry *target);
/* An install's options: set from Settings each time a zip is chosen, changeable for this one install */
static bool inst_keep_boot = true, inst_wipe, inst_reboot;
/* what a package installs: an index into the system-type catalogue (os-types.conf); ZK_OTHER: none of them */
#define ZK_OTHER (-1)
static int ZK_ANDROID = -9, ZK_HYBRIS = -9, ZK_UT = -9;
static void zk_init(void) {
    ZK_ANDROID = rb_ostype_id("android");
    ZK_HYBRIS = rb_ostype_id("hybris");
    ZK_UT = rb_ostype_id("ubuntu-touch");
}
static const char *zk_name(int zk) {
    const rb_ostype *T;
    return zk >= 0 && zk < rb_ostypes(&T) ? T[zk].name : "something RobustBoot does not know";
}
/* the item already holds this kind of system (its kind= is the catalogue id) */
static bool zk_same(int zk, const char *kind) {
    const rb_ostype *T;
    return zk >= 0 && zk < rb_ostypes(&T) && !strcmp(T[zk].id, kind);
}
typedef struct {
    int zk;                       /* what the zip installs */
    bool replace, ok, bootpart;   /* another kind than the target; it fits; the target is the one in boot */
    bool repart;                  /* its partitions lack one the zip needs: removed and made again in their space */
    char sys[40], data[40], meta[40], why[300], warn[300], disk[20], datafs[16];
    char dels[6][40];
    int ndels;
    char mfrom[16][32], mto[16][40];   /* the overlay: the zip's partition names onto the target's (@skip: unticked) */
    int nmap;
    int nunm;                     /* the zip's partitions the target has none for (unmatched) */
    char unm[8][32];
    bool own;                     /* the target has partitions of its own (it can be remade, TWRP-style) */
    uint64_t need_sys, room_sys, need_data, room_data, need_meta, room_meta, need_tot, room_tot;
    uint64_t new_sys, new_meta;   /* repartition: the sizes made (data gets the rest) */
    const char *cmd;              /* install | install-item | install-zip */
} inst_plan;
static bool inst_fmt_data;        /* format the target's data partition first (TWRP: wipe before installing) */
static bool inst_fmt_set;         /* inst_fmt_data decided for this target: from then on it is the user's switch */
static bool inst_adb;             /* Ubuntu Touch: developer mode (ADB) on from the first start */
static bool inst_remake;          /* remake the target's own partitions for this zip (all of them erased, TWRP-style) */
static inst_plan IP;
static void zip_skipped(char *out, size_t len);
static void inst_plan_make(inst_plan *P, int target);
static bool inst_plan_write(const inst_plan *P, const boot_entry *b, const char *zip);
static void install_go(void) {
    static char cmd[3500];
    char qe[2500];
    queue_env(qe, sizeof qe);
    if (sel_entry < 0 || sel_entry >= nent) return;
    char path[600];
    snprintf(path, sizeof path, "%s/%s", cwd, ENT[sel_entry].name);
    load_boots();
    if (inst_target < 0 || inst_target >= nboots) return;
    const boot_entry *b = &BOOTS[inst_target];
    inst_plan_make(&IP, inst_target);   /* checked again: what is on screen is what runs */
    if (!IP.ok) return;
    if (!strcmp(IP.cmd, "install")) {   /* the phone's own partitions: the zip's own installer, as TWRP runs it */
        char skip[300], fmt[80] = "";
        zip_skipped(skip, sizeof skip);
        if (inst_fmt_data && IP.data[0])
            snprintf(fmt, sizeof fmt, "%s:%s", IP.data, IP.datafs[0] ? IP.datafs : IP.zk == ZK_ANDROID ? "f2fs-android" : "ext4");
        snprintf(cmd, sizeof cmd, "%sRB_SKIP='%s' RB_FORMAT='%s' RB_KEEP_BOOT=%d RB_WIPE_CACHE=%d RB_REBOOT=%d "
                 "sh /system/bin/rb-do.sh install", qe, skip, fmt, inst_keep_boot, inst_wipe, inst_reboot);
        sh_arg(cmd, sizeof cmd, path);
        op_start(SCR_HOME, cmd);
        finish_info(b->id, b->name);
        return;
    }
    /* its own partitions: updated (data kept), replaced (formatted), or repartitioned for the zip */
    if (!inst_plan_write(&IP, b, path)) return;
    /* formatting its data first is in the plan (use= ... f2fs-android), from the fit card's switch */
    snprintf(cmd, sizeof cmd, "%sRB_WIPE_CACHE=%d RB_REBOOT=%d RB_REPLACE=1 sh /system/bin/rb-do.sh %s /tmp/rb-plan.txt",
             qe, inst_wipe, inst_reboot, IP.cmd);
    op_start(SCR_HOME, cmd);
    finish_info(b->id, b->name);
}


static bool zip_chosen_now(void);
static void fit_card(lv_obj_t *s);
static int plan_num(void);
static lv_obj_t *build_add(void);
static lv_obj_t *build_add_disk(void);
static void add_from_chosen(void);
static void install_phone_go(void) {
    static char cmd[3500];
    char qe[2500];
    queue_env(qe, sizeof qe);
    if (sel_entry < 0 || sel_entry >= nent) return;
    char path[600], skip[300], nm[48];
    snprintf(path, sizeof path, "%s/%s", cwd, ENT[sel_entry].name);
    zip_skipped(skip, sizeof skip);
    int j = 0;   /* the name for the shell: letters, digits, space . _ - only */
    for (const char *c = bi_name; *c && j < (int)sizeof nm - 1; c++)
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr(" ._-", *c))
            nm[j++] = *c;
    nm[j] = 0;
    snprintf(cmd, sizeof cmd, "%sRB_SKIP='%s' RB_FORMAT='%s' RB_KEEP_BOOT=1 RB_ITEM_NAME='%s' RB_WIPE_CACHE=%d "
             "RB_REBOOT=%d sh /system/bin/rb-do.sh install", qe, skip, inst_fmt_data ? "userdata:f2fs-android" : "",
             nm[0] ? nm : "Android", inst_wipe, inst_reboot);
    sh_arg(cmd, sizeof cmd, path);
    op_start(SCR_HOME, cmd);
    char id[24];   /* as rb-do.sh makes it: lower case, other characters one -, 20 at most */
    int k = 0;
    for (const char *c = nm[0] ? nm : "Android"; *c && k < 20; c++) {
        char ch = (char)tolower((unsigned char)*c);
        if (isalnum((unsigned char)ch)) id[k++] = ch;
        else if (k && id[k - 1] != '-') id[k++] = '-';
    }
    while (k && id[k - 1] == '-') k--;
    id[k] = 0;
    finish_info(id, nm[0] ? nm : "Android");
}
static lv_obj_t *build_install_one(void);
static lv_obj_t *build_install(void) {
    if (!zip_chosen_now()) return build_add();   /* no package yet: pick one */
    return build_install_one();
}

/* ---------- From a computer ----------
 * The computer sends the zip with adb push into a folder in RAM (/tmp/rb-sideload, the model's "pc" storage). This
 * screen watches the folder: once a zip has stopped growing it opens in Install, like a zip on the SD card. */

static lv_timer_t *side_timer;
static long long side_last = -1;
static int pc_storage(void) {
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "pc")) return k;
    return -1;
}
static void side_tick(lv_timer_t *t) {
    if (current != SCR_SIDELOAD) { lv_timer_delete(t); side_timer = NULL; return; }
    int k = pc_storage();
    if (k < 0) return;
    static rb_entry e[16];
    int n = rb_dir_list(STOR[k].path, e, 16);
    long long sz = -1;
    for (int i = 0; i < n; i++) if (!e[i].dir && !strcmp(rb_file_kind(e[i].name), "zip")) { sz = (long long)e[i].size; break; }
    if (sz > 0 && sz == side_last) {   /* the same size twice in a row: it has arrived */
        side_last = -1;
        open_stor = k;
        sel_entry = -1;
        lv_async_call(go_now, (void *)(intptr_t)SCR_INSTALL);
        return;
    }
    side_last = sz;
}

static lv_obj_t *build_sideload(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "From a computer", SCR_INSTALL_FROM);
    lv_obj_t *c = card(s);
    text(c, "Waiting for a zip", &lv_font_montserrat_28, C_TEXT);
    wrap_text(c, "On the computer:", &lv_font_montserrat_20,
              C_MUTED);
    lv_obj_t *code = box(c, C_BG, 12);
    lv_obj_set_size(code, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(code, 16, 0);
    int k = pc_storage();
    char t[200];
    snprintf(t, sizeof t, "adb push file.zip %s/", k >= 0 ? STOR[k].path : "/tmp/rb-sideload");
    wrap_text(code, t, &lv_font_montserrat_24, C_ACCENT);
    wrap_text(c, "It opens here when it arrives.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *sc = column(box(s, C_BG, 0), 0);
    lv_obj_set_size(sc, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_align(sc, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(sc, 40, 0);
    lv_obj_t *sp = lv_spinner_create(sc);
    lv_obj_set_size(sp, 90, 90);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_CARD2), LV_PART_MAIN);
    if (k >= 0 && live) {
        mkdir(STOR[k].path, 0777);
        if (!side_timer) side_timer = lv_timer_create(side_tick, 1000, NULL);
    }
    return s;
}

/* ---------- Unlock /data (TWRP: Decrypt Data, Decrypt Users) ---------- */

static void reboot_cb(lv_event_t *e);
static void mount_data_cb(lv_event_t *e) { (void)e; op_run(SCR_STORAGE, "mount", "userdata", NULL); }
static lv_obj_t *build_unlock(void) {
    lv_obj_t *s = scroll_screen("Unlock data", SCR_STORAGE);
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    int internal = -1;
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "internal")) internal = k;
    bool open = internal >= 0 && STOR[internal].mounted;
    lv_obj_t *c = card(s);
    lv_obj_t *r = row(c, 12);
    text(r, open ? LV_SYMBOL_OK : LV_SYMBOL_EYE_CLOSE, &lv_font_montserrat_28, open ? C_GREEN : C_AMBER);
    text(r, open ? "/data is unlocked" : "/data is locked", &lv_font_montserrat_28, C_TEXT);
    char t[400], fs[16] = "", enc[16] = "";
    sscanf(rb_get("fsinfo", ""), "userdata|%15[^|]|%15[^|]", fs, enc);
    bool plain = fs[0] && !strcmp(enc, "none");   /* not encrypted: nothing to unlock, it only needs mounting */
    if (open)
        snprintf(t, sizeof t, "Internal storage is available.");
    else if (plain)
        snprintf(t, sizeof t, "userdata is not encrypted (%s): it only needs mounting. A new system's first start "
                 "makes its own folders (and encrypts it, if it does that).", fs);
    else
        snprintf(t, sizeof t, "Unlocked by itself when %s has no screen lock. Remove the lock in %s, or format data.",
                 data_os(), data_os());
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    if (!open && plain)
        lv_obj_add_event_cb(button(s, LV_SYMBOL_DRIVE "  Mount /data", C_ACCENT, 0xffffff, 76), mount_data_cb,
                            LV_EVENT_CLICKED, NULL);
    if (!open && !plain) {
        lv_obj_t *br = row(s, 12);
        lv_obj_t *rs = button(br, LV_SYMBOL_REFRESH "  Restart RobustBoot", C_CARD, C_TEXT, 76);
        lv_obj_set_flex_grow(rs, 1);
        lv_obj_add_event_cb(rs, reboot_cb, LV_EVENT_CLICKED, (void *)"reboot");   /* boot holds RobustBoot */
        if (internal >= 0) {
            lv_obj_t *f = button(br, LV_SYMBOL_TRASH "  Format data", C_CARD, C_RED, 76);
            lv_obj_set_flex_grow(f, 1);
            on_pick(f, SCR_FORMAT, &sel_stor, internal);
        }
    }
    return s;
}

/* ---------- One partition (TWRP: Mount, Repair / Resize / Change File System) ---------- */

/* The partition sheet's actions: each is one rb-do.sh command on the chosen partition */
static int pfmt_open;
static void part_action_cb(lv_event_t *e) {
    if (sel_part < 0 || sel_part >= M->nparts) return;
    pfmt_open = 0;
    op_run(SCR_PARTS, (const char *)lv_event_get_user_data(e), M->parts[sel_part].name, NULL);
}
static void part_action(lv_obj_t *r, const char *label, uint32_t color, const char *cmd) {
    lv_obj_t *b = button(r, label, C_CARD, color, 68);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_width(b, 1);
    lv_obj_add_event_cb(b, part_action_cb, LV_EVENT_CLICKED, (void *)cmd);
}
static void part_format_cb(lv_event_t *e) {
    if (sel_part < 0 || sel_part >= M->nparts) return;
    pfmt_open = 0;
    op_run(SCR_PARTS, "format", M->parts[sel_part].name, (const char *)lv_event_get_user_data(e), NULL);
}
static void part_backup_cb(lv_event_t *e) {
    (void)e;
    if (sel_part < 0 || sel_part >= M->nparts || backup_storage() < 0) return;
    op_run(SCR_PARTS, "backup", new_backup_dir(M->parts[sel_part].name), M->parts[sel_part].name, NULL);
}

/* Why a partition cannot be deleted here (NULL: it can). The phone's own partitions on a disk that has critical ones
 * (the internal eMMC) stay: the bootloader knows them by name. rb-do.sh part-delete checks the same again. */
static bool made_by_rb(const char *name);
static int part_users(const char *name, int *first);
static rb_disks DK;
static const char *part_delete_why(const char *name) {
    rb_disks_load(&DK, live);
    load_boots();
    int first;
    if (!strcmp(name, "cache")) return "it holds RobustBoot's systems list and settings";
    if (part_users(name, &first)) return "a system uses it (delete the system instead)";
    int k = -1;
    for (int i = 0; i < DK.nparts; i++) if (!DK.part[i].gap && !strcmp(DK.part[i].name, name)) k = DK.part[i].disk;
    if (k < 0) return "not found in the partition table";
    if (!strcmp(name, "boot") || !strcmp(name, "recovery")) return "it holds RobustBoot";
    /* The disk the phone starts from (it holds critical partitions): its table must keep no holes, since the boot
     * stages stop reading it at the first empty entry. Only the last used entry may go (rb-do.sh checks it too). */
    bool boot_disk = false;
    int mine = -1, last = -1;
    for (int i = 0; i < DK.nparts; i++) {
        const rb_dpart *q = &DK.part[i];
        if (q->disk != k || q->gap) continue;
        boot_disk |= rb_hidden(q->name);
        const char *d = q->dev + strlen(q->dev);
        while (d > q->dev && d[-1] >= '0' && d[-1] <= '9') d--;
        int n = atoi(d);
        if (n > last) last = n;
        if (!strcmp(q->name, name)) mine = n;
    }
    if (boot_disk && mine >= 0 && mine < last)
        return "the phone starts from this disk, and a gap in its partition table stops it from starting. Only the "
               "last partition in the table can be deleted here (format this one instead)";
    if (rb_hidden(name)) return "it is critical";
    char w[40];
    snprintf(w, sizeof w, " %s ", name);
    char kl[400];
    snprintf(kl, sizeof kl, " %s ", rb_get("keep", ""));
    if (strstr(kl, w)) return "it holds firmware the phone needs to run (it can be formatted or flashed)";
    return NULL;
}
/* What deleting it breaks, shown before the Delete button is armed */
static const char *part_delete_warn(const char *name) {
    if (!strcmp(name, "system") || !strcmp(name, "cust"))
        return "The phone's own Android lives here (super). Installing Android over the phone's own partitions "
               "needs it: delete it only when every system has partitions of its own.";
    if (!strcmp(name, "userdata"))
        return "The phone's own Android keeps its apps and files here (/data). Everything in it is lost.";
    return "Everything in it is lost; its space becomes free (green) for a new partition or a system.";
}

/* A new partition in free space: name, size, filesystem. rb-do.sh partition makes it (table saved first). */
static int pn_gap = -1, pn_fs, pn_steps = -1;   /* pn_steps: the size in 64 MiB steps; -1 = all of the free space */
static char pn_name[24];
static lv_obj_t *pn_ta, *pn_err, *pn_lbl;
#define PN_STEP (64ull << 20)
static int pn_max(const rb_dpart *g) { return (int)(g->bytes / PN_STEP); }
static bool pn_all(const rb_dpart *g) { return pn_steps < 0 || pn_steps >= pn_max(g); }
static void pn_label(const rb_dpart *g) {
    char a[32], b[32], t[96];
    rb_human_size(pn_all(g) ? g->bytes : (uint64_t)pn_steps * PN_STEP, a, sizeof a);
    rb_human_size(pn_all(g) ? 0 : g->bytes - (uint64_t)pn_steps * PN_STEP, b, sizeof b);
    if (pn_all(g)) snprintf(t, sizeof t, "%s: all of the free space", a);
    else snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s stays free", a, b);
    if (pn_lbl) lv_label_set_text(pn_lbl, t);
}
static void pn_slide(lv_event_t *e) {
    const rb_dpart *g = &DK.part[pn_gap];
    int v = lv_slider_get_value(lv_event_get_target(e));
    pn_steps = v >= pn_max(g) ? -1 : v;
    pn_label(g);
}
static void pn_go(lv_event_t *e) {
    (void)e;
    if (pn_gap < 0 || pn_gap >= DK.nparts || !DK.part[pn_gap].gap) return;
    const char *v = pn_ta ? lv_textarea_get_text(pn_ta) : pn_name;
    snprintf(pn_name, sizeof pn_name, "%s", v);
    bool ok = pn_name[0] != 0;
    for (const char *c = pn_name; *c; c++) ok &= (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_';
    for (int i = 0; i < DK.nparts && ok; i++) ok = DK.part[i].gap || strcmp(DK.part[i].name, pn_name);
    if (!ok) {
        if (pn_err) lv_label_set_text(pn_err, "Use a new name of small letters, digits or _.");
        return;
    }
    static const char *const FS[4] = {"vfat", "exfat", "ext4", "f2fs"};
    const rb_dpart *g = &DK.part[pn_gap];
    FILE *f = fopen("/tmp/rb-part.txt", "w");
    if (!f) return;
    if (pn_all(g)) fprintf(f, "disk=%s\nnew=%s rest %s other\n", DK.disk[g->disk].dev, pn_name, FS[pn_fs]);
    else fprintf(f, "disk=%s\nnew=%s %llu %s other\n", DK.disk[g->disk].dev, pn_name,
                 (unsigned long long)pn_steps * PN_STEP, FS[pn_fs]);
    fclose(f);
    pn_ta = NULL;
    op_run(SCR_PARTS, "partition", "/tmp/rb-part.txt", NULL);
}
static lv_obj_t *build_part_new(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "New partition", SCR_PARTS);
    rb_disks_load(&DK, live);
    pn_ta = pn_err = NULL;
    if (pn_gap < 0 || pn_gap >= DK.nparts || !DK.part[pn_gap].gap) {
        for (int i = 0; i < DK.nparts && pn_gap < 0; i++) if (DK.part[i].gap) pn_gap = i;   /* previews */
        if (pn_gap < 0) { wrap_text(card(s), "No free space.", &lv_font_montserrat_24, C_MUTED); return s; }
    }
    static int last = -2;   /* another free space chosen: start from all of it again */
    if (pn_gap != last) { pn_steps = -1; last = pn_gap; }
    const rb_dpart *g = &DK.part[pn_gap];
    char t[160], a[32];
    lv_obj_t *c = card(s);
    rb_human_size(g->bytes, a, sizeof a);
    snprintf(t, sizeof t, "In %s of free space on the %s", a, DK.disk[g->disk].label);
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    pn_lbl = text(c, "", &lv_font_montserrat_28, C_TEXT);
    if (pn_max(g) >= 2) {   /* the size: 64 MiB steps, up to all of it */
        lv_obj_t *sl = lv_slider_create(c);
        lv_obj_set_width(sl, LV_PCT(94));
        lv_obj_set_height(sl, 18);
        lv_slider_set_range(sl, 1, pn_max(g));
        lv_slider_set_value(sl, pn_all(g) ? pn_max(g) : pn_steps, LV_ANIM_OFF);
        lv_obj_add_event_cb(sl, pn_slide, LV_EVENT_VALUE_CHANGED, NULL);
    } else pn_steps = -1;
    pn_label(g);
    static const char *const FSL[4] = {"FAT32", "exFAT", "ext4", "f2fs"};
    lv_obj_t *fr = row(c, 10);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = button(fr, FSL[i], i == pn_fs ? C_ACCENT : C_CARD2, i == pn_fs ? 0xffffff : C_TEXT, 56);
        lv_obj_set_flex_grow(b, 1);
        on_pick(b, SCR_PART_NEW, &pn_fs, i);
    }
    wrap_text(c, pn_fs < 2 ? "Readable by phones and computers: for files and install packages."
                           : "Linux filesystems: for a system's own partitions.", &lv_font_montserrat_16, C_MUTED);
    if (!pn_name[0]) snprintf(pn_name, sizeof pn_name, "storage");
    pn_ta = lv_textarea_create(c);
    lv_obj_set_size(pn_ta, LV_PCT(100), 64);
    lv_textarea_set_one_line(pn_ta, true);
    lv_textarea_set_max_length(pn_ta, sizeof pn_name - 1);
    lv_textarea_set_text(pn_ta, pn_name);
    lv_obj_set_style_text_font(pn_ta, &lv_font_montserrat_24, 0);
    pn_err = text(c, "Its name in the partition table", &lv_font_montserrat_16, C_MUTED);
    lv_obj_t *ok = button(s, LV_SYMBOL_PLUS "  Make it", C_ACCENT, 0xffffff, 72);
    lv_obj_add_event_cb(ok, pn_go, LV_EVENT_CLICKED, NULL);
    keyboard(s, pn_ta);
    return s;
}

static int pdel_open;
static void part_delete_go(void) {
    pdel_open = 0;
    op_run(SCR_PARTS, "part-delete", M->parts[sel_part].name, NULL);
}
static lv_obj_t *build_part_sheet(void) {
    lv_obj_t *s = build_parts();
    if (sel_part >= 0 && sel_part < M->nparts && rb_hidden(M->parts[sel_part].name)) sel_part = -1;
    if (sel_part < 0 || sel_part >= M->nparts)
        for (int i = 0; i < M->nparts && sel_part < 0; i++) if (!strcmp(M->parts[i].name, "cache")) sel_part = i;
    if (sel_part < 0) return s;
    static int last = -1;   /* another partition: Delete starts unarmed */
    if (sel_part != last) { pdel_open = 0; last = sel_part; }
    const rb_part *p = &M->parts[sel_part];
    rb_part_info pi;
    bool known = live && rb_part_probe(rb_get("byname", "/dev/block/by-name"), p->name, &pi) == 0;
    if (!live) {   /* previews: what the phone reported for this partition, if the model has it */
        memset(&pi, 0, sizeof pi);
        char k[64];
        snprintf(k, sizeof k, "fs_%s", p->name);
        const char *v = rb_get(k, NULL);
        if (v) { sscanf(v, "%63[^|]|%11[^|]|%127[^|]", pi.dev, pi.fs, pi.mnt); known = true; }
    }
    lv_obj_t *d = sheet_over(s, SCR_PARTS);
    lv_obj_t *h = row(d, 14);
    text(h, LV_SYMBOL_DRIVE, &lv_font_montserrat_36, C_ACCENT);
    text(h, p->name, &lv_font_montserrat_36, C_TEXT);
    uint32_t col;
    const char *cn = class_name(p->cls, &col);
    if (cn) chip(h, cn, col);
    char t[256], sz[32];
    rb_human_size(p->bytes, sz, sizeof sz);
    if (known)
        snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  %s", sz, pi.dev,
                 pi.fs[0] ? pi.fs : "raw data", pi.mnt[0] ? pi.mnt : "not mounted");
    else snprintf(t, sizeof t, "%s", sz);
    wrap_text(d, t, &lv_font_montserrat_20, C_MUTED);

    bool self = !strcmp(p->name, "boot") || !strcmp(p->name, "recovery");
    if (self) {
        wrap_text(d, !strcmp(p->name, "boot") ? LV_SYMBOL_EYE_CLOSE "  RobustBoot itself: never wiped, formatted or "
                  "deleted. Update it from Systems." : LV_SYMBOL_EYE_CLOSE "  The launch slot: RobustBoot copies the "
                  "system it starts here. Never wiped, formatted or deleted.", &lv_font_montserrat_20, C_AMBER);
    } else if (p->cls == RB_PART_PROTECTED) {
        wrap_text(d, "Never written (write guard).", &lv_font_montserrat_20, C_RED);
    } else if (p->cls == RB_PART_IDENTITY) {
        wrap_text(d, "This phone's identity: only in Backup " LV_SYMBOL_RIGHT " Advanced.", &lv_font_montserrat_20, C_AMBER);
    } else {
        bool fs = known && pi.fs[0];
        if (fs) {
            lv_obj_t *r1 = row(d, 12);
            part_action(r1, pi.mnt[0] ? LV_SYMBOL_EJECT " Unmount" : LV_SYMBOL_DOWNLOAD " Mount", C_TEXT,
                        pi.mnt[0] ? "unmount" : "mount");
            part_action(r1, LV_SYMBOL_REFRESH " Repair", C_TEXT, "repair");
            part_action(r1, LV_SYMBOL_SHUFFLE " Fill", C_TEXT, "grow");
        }
        lv_obj_t *r2 = row(d, 12);
        lv_obj_t *fb = button(r2, LV_SYMBOL_SETTINGS " Format as", C_CARD, C_TEXT, 68);
        lv_obj_set_flex_grow(fb, 1);
        lv_obj_set_width(fb, 1);
        on_pick(fb, SCR_PART_SHEET, &pfmt_open, !pfmt_open);
        lv_obj_t *bb = button(r2, LV_SYMBOL_SAVE " Back up", C_CARD, C_TEXT, 68);
        lv_obj_set_flex_grow(bb, 1);
        lv_obj_set_width(bb, 1);
        lv_obj_add_event_cb(bb, part_backup_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *fl = button(r2, LV_SYMBOL_DRIVE " Flash", C_CARD, C_TEXT, 68);
        lv_obj_set_flex_grow(fl, 1);
        lv_obj_set_width(fl, 1);
        on_tap(fl, SCR_FILES);
        if (pfmt_open) {   /* a quick format: only the filesystem's own structures are written */
            lv_obj_t *r3 = row(d, 10);
            static const char *const FS[4] = {"ext4", "f2fs", "vfat", "exfat"};
            for (int k = 0; k < 4; k++) {
                lv_obj_t *b = small_button(r3, FS[k], C_ACCENT);
                lv_obj_set_flex_grow(b, 1);
                lv_obj_add_event_cb(b, part_format_cb, LV_EVENT_CLICKED, (void *)FS[k]);
            }
        }
        lv_obj_t *r4 = row(d, 12);
        lv_obj_t *wb = button(r4, LV_SYMBOL_TRASH "  Wipe", C_CARD, C_RED, 68);
        lv_obj_set_flex_grow(wb, 1);
        lv_obj_set_width(wb, 1);
        lv_obj_add_event_cb(wb, part_action_cb, LV_EVENT_CLICKED, (void *)"wipe-part");
        const char *why = part_delete_why(p->name);
        if (!why) {
            lv_obj_t *db = button(r4, LV_SYMBOL_CLOSE "  Delete", C_CARD, C_RED, 68);
            lv_obj_set_flex_grow(db, 1);
            lv_obj_set_width(db, 1);
            on_pick(db, SCR_PART_SHEET, &pdel_open, !pdel_open);
            if (pdel_open) {   /* armed: what it breaks, then a slide */
                wrap_text(d, part_delete_warn(p->name), &lv_font_montserrat_20, C_AMBER);
                slide_do(slide_to(d, "Slide to delete it"), part_delete_go);
            }
        } else {
            snprintf(t, sizeof t, "Not deletable: %s", why);
            wrap_text(d, t, &lv_font_montserrat_16, C_MUTED);
        }
    }
    on_tap(button(d, "Close", C_CARD, C_MUTED, 68), SCR_PARTS);
    return s;
}

/* ---------- Boot menu (multi-boot) ----------
 * RobustBoot lives in the boot partition, so the bootloader always starts it first. At power-up it shows the
 * boot menu (when more than one system is set up), then starts the chosen system's kernel directly (kexec).
 * Each system is a boot entry: a stored boot image and its name. The model lists them:
 *   bootentry=<id>|<name>|<kind: android|linux>|<kernel version>|<where it is stored>|<flags: default>
 *   bootmenu_show=multi|always|key   bootmenu_wait=<s>   bootmenu_remember=0|1   booted_from=<where RobustBoot came from> */

static int sel_boot = -1, menu_left;
static lv_obj_t *menu_count_label, *menu_bar;
static int menu_wait;
static lv_timer_t *menu_timer;

static int load_boots(void) {
    nboots = 0;
    const char *v;
    for (int k = 0; (v = rb_get_n("bootentry", k)) && nboots < 8; k++) {
        boot_entry *b = &BOOTS[nboots];
        memset(b, 0, sizeof *b);
        if (sscanf(v, "%23[^|]|%47[^|]|%11[^|]|%63[^|]|%95[^|]|%31[^|]", b->id, b->name, b->kind, b->kernel, b->where,
                   b->flags) >= 5) nboots++;
    }
    /* Not installed yet: the system in boot is still a boot item (it starts directly, without the menu) */
    char held[48], kern[64], uid[24] = "";
    unsigned long long hb;
    const char *u = rb_get_n("bootuses", 0);
    if (!nboots && sscanf(rb_get("boot_holds", ""), "os|%47[^|]|%63[^|]|%llu", held, kern, &hb) >= 2) {
        if (u) sscanf(u, "%23[^|]", uid);
        boot_entry *b = &BOOTS[nboots++];
        memset(b, 0, sizeof *b);
        snprintf(b->id, sizeof b->id, "%s", uid[0] ? uid : "current");
        snprintf(b->name, sizeof b->name, "%s", held);
        snprintf(b->kind, sizeof b->kind, "android");
        snprintf(b->kernel, sizeof b->kernel, "%s", kern);
        snprintf(b->where, sizeof b->where, "boot partition (starts directly)");
        snprintf(b->flags, sizeof b->flags, "default");
    }
    return nboots;
}

static int default_boot(void) {
    const char *d = rb_setting_str("boot_default", NULL);   /* changed since the model was read */
    for (int i = 0; d && i < nboots; i++) if (!strcmp(BOOTS[i].id, d)) return i;
    for (int i = 0; i < nboots; i++) if (strstr(BOOTS[i].flags, "default")) return i;
    return nboots ? 0 : -1;
}

/* At power-up: when the menu shows, and how long it waits */
static const char *const BM_SHOW_V[3] = {"always", "multi", "key"};   /* the first is the default */
static const char *const BM_SHOW_L[3] = {"Every power-up", "More than one system", "Only with Volume Up"};
static const cycle_def BM_SHOW = {"bootmenu_show", BM_SHOW_V, BM_SHOW_L, 3};
static const char *const BM_WAIT_V[5] = {"5", "10", "30", "3", "1"};
static const char *const BM_WAIT_L[5] = {"5 s", "10 s", "30 s", "3 s", "1 s"};
static const cycle_def BM_WAIT = {"bootmenu_wait", BM_WAIT_V, BM_WAIT_L, 5};

static void boot_row(lv_obj_t *parent, int i, bool big, int target) {
    const boot_entry *b = &BOOTS[i];
    bool def = i == default_boot();
    lv_obj_t *r = row_box(parent, big ? C_CARD : C_CARD, 18, 16);
    lv_obj_set_style_pad_all(r, big ? 22 : 12, 0);
    if (big && i == sel_boot) {
        lv_obj_set_style_border_width(r, 3, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(C_ACCENT), 0);
    }
    text(r, !strcmp(b->kind, "android") ? LV_SYMBOL_HOME : LV_SYMBOL_PLAY, big ? &lv_font_montserrat_36 : &lv_font_montserrat_28,
         def ? C_GREEN : C_ACCENT);
    lv_obj_t *c = column(box(r, C_CARD, 0), 4);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    lv_obj_set_width(c, 1);
    text(c, b->name, big ? &lv_font_montserrat_28 : &lv_font_montserrat_24, C_TEXT);
    char t[200];
    snprintf(t, sizeof t, LV_SYMBOL_DRIVE "  %s", b->where);
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    if (b->kernel[0]) snprintf(t, sizeof t, "kernel %s", b->kernel);
    else snprintf(t, sizeof t, "Nothing installed yet");
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    if (def) chip(r, "default", C_GREEN);
    if (target >= 0) on_pick(r, target, &sel_boot, i);
}

/* Running from recovery means RobustBoot is what recovery holds */
static void op_run(int back, ...);
static void rb_install_rec_cb(lv_event_t *e) { (void)e; op_run(SCR_BOOT, "rb-install-recovery", NULL); }
static void recovery_card(lv_obj_t *s) {
    lv_obj_t *rc = card(s);
    text(rc, "Recovery partition", &lv_font_montserrat_28, C_TEXT);
    const char *mine = rb_get("rb_label", ""), *rec = rb_get("recovery_label", "");
    if (strstr(rb_get("booted_from", ""), "recovery") && (!mine[0] || !strcmp(mine, rec))) {
        text(rc, "Now: RobustBoot (running from it)", &lv_font_montserrat_20, C_MUTED);
        return;
    }
    if (rb_get("recovery_label", NULL)) {   /* RobustBoot, another build: this one was started from RAM */
        char t2[200];
        snprintf(t2, sizeof t2, "Now: RobustBoot %s. Running now: %s, started from a computer (RAM only).",
                 rec[0] ? rec : "(older build, no label)", mine[0] ? mine : "another build");
        wrap_text(rc, t2, &lv_font_montserrat_20, C_MUTED);
        return;
    }
    char t[96];
    snprintf(t, sizeof t, "Now: %s", rb_get("recovery_name", "?"));
    text(rc, t, &lv_font_montserrat_20, C_MUTED);
    lv_obj_add_event_cb(button(rc, LV_SYMBOL_DOWNLOAD "  Install RobustBoot as recovery", C_CARD2, C_TEXT, 72),
                        rb_install_rec_cb, LV_EVENT_CLICKED, NULL);
}

static lv_obj_t *build_boot(void) {
    lv_obj_t *s = scroll_screen("Systems", SCR_HOME);
    load_boots();
    /* What is running right now, and where it came from */
    lv_obj_t *c = card(s);
    text(c, "Running now", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *nr = row(c, 12);
    text(nr, LV_SYMBOL_SETTINGS, &lv_font_montserrat_28, C_ACCENT);
    text(nr, "RobustBoot", &lv_font_montserrat_28, C_TEXT);
    char t[200];
    const char *bf = rb_get("booted_from", "boot partition");
    snprintf(t, sizeof t, LV_SYMBOL_DRIVE "  %s%s  " LV_SYMBOL_BULLET "  kernel %s",
             strcmp(bf, "recovery") ? "started from the " : "", strcmp(bf, "recovery") ? bf : "in recovery mode",
             rb_get("kernel", "?"));
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);

    if (!rb_in_boot()) {
        char n[48], k[64];
        uint64_t b;
        boot_os(n, sizeof n, k, sizeof k, &b);
        lv_obj_t *bp = card(s);
        text(bp, "Boot partition", &lv_font_montserrat_28, C_TEXT);
        lv_obj_t *r = row(bp, 12);
        text(r, LV_SYMBOL_PLAY, &lv_font_montserrat_24, C_GREEN);
        lv_obj_t *nm = wrap_text(r, n, &lv_font_montserrat_24, C_TEXT);
        lv_obj_set_flex_grow(nm, 1);
        lv_obj_set_width(nm, 1);
        snprintf(t, sizeof t, "Kernel %s. Starts directly, no menu.", k);
        wrap_text(bp, t, &lv_font_montserrat_20, C_MUTED);
        /* start it now, from here: the boot menu's kexec, with its boot image read from the boot partition */
        load_boots();
        if (nboots && boot_image_of(&BOOTS[0])) {
            lv_obj_t *go = button(bp, LV_SYMBOL_PLAY "  Start it now", C_CARD2, C_GREEN, 64);
            on_pick(go, SCR_BOOTING, &sel_boot, 0);
            wrap_text(bp, "Starts it now, without a reboot. Nothing is written.", &lv_font_montserrat_20, C_MUTED);
        }
        multiboot_gate(s);
        recovery_card(s);
        return s;
    }

    lv_obj_t *m = card(s);
    lv_obj_t *mh = row(m, 12);
    text(mh, "In the boot menu", &lv_font_montserrat_28, C_TEXT);
    wrap_text(m, "Tap one to start it. Green = default.", &lv_font_montserrat_20, C_MUTED);
    for (int i = 0; i < nboots; i++) {   /* each with its delete button */
        boot_row(m, i, false, SCR_BOOTING);
        on_pick(small_button(lv_obj_get_child(m, -1), LV_SYMBOL_TRASH, C_RED), SCR_BI_DELETE, &sel_boot, i);
    }
    if (!nboots) wrap_text(m, "None yet: add one.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *ar = row(m, 12);
    lv_obj_t *add = button(ar, LV_SYMBOL_PLUS "  Add a system", C_CARD2, C_TEXT, 68);
    lv_obj_set_flex_grow(add, 1);
    on_pick(add, SCR_ADD, &add_back, SCR_BOOT);
    lv_obj_t *show = button(ar, LV_SYMBOL_LIST "  Show the menu", C_CARD2, C_TEXT, 68);
    lv_obj_set_flex_grow(show, 1);
    on_tap(show, SCR_BOOTMENU);

    lv_obj_t *p = card(s);
    text(p, "At power-up", &lv_font_montserrat_28, C_TEXT);
    cycle_row(p, "Show the menu", &BM_SHOW);
    cycle_row(p, "Then start the default after", &BM_WAIT);
    setting_switch(p, "Remember the last choice", NULL, "bootmenu_remember", 1);
    setting_switch(p, "Start with kexec (experimental)", "Faster, RAM only; fails on some kernels. Off: the system is "
                   "copied to the recovery partition (the launch slot) and the phone restarts into it", "boot_kexec", 0);
    wrap_text(p, "Just after power-up, hold Volume Up for this menu or Volume Down for RobustBoot. The recovery "
              "partition is the launch slot: it holds the system started last.", &lv_font_montserrat_20, C_MUTED);

    lv_obj_t *uc = card(s);
    text(uc, "RobustBoot in the boot partition", &lv_font_montserrat_28, C_TEXT);
    char bl[24], rl[24];
    if (rb_boot_differs(bl, sizeof bl, rl, sizeof rl))
        on_tap(button(uc, LV_SYMBOL_REFRESH "  Update it (this build is different)", C_CARD2, C_AMBER, 72), SCR_RB_UPDATE);
    on_tap(button(uc, LV_SYMBOL_TRASH "  Uninstall from boot", C_CARD2, C_RED, 72), SCR_RB_UNINSTALL);
    return s;
}

/* ---------- Installing RobustBoot into the boot partition, and taking it out again ----------
 * The system's boot image is never changed: it is copied, byte for byte, into the boot menu before boot is written,
 * and it is what goes back on uninstall. Every write is read back and compared. docs/BOOT-MENU.md has the details. */
static uint64_t part_bytes(const char *name) {
    for (int i = 0; i < M->nparts; i++) if (!strcmp(M->parts[i].name, name)) return M->parts[i].bytes;
    return 0;
}

static void step_row(lv_obj_t *parent, int n, const char *what, const char *detail) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    char k[8];
    snprintf(k, sizeof k, "%d", n);
    lv_obj_t *num = box(r, C_CARD2, 18);
    lv_obj_set_size(num, 36, 36);
    lv_obj_center(text(num, k, &lv_font_montserrat_20, C_ACCENT));
    lv_obj_t *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_width(col, 1);
    text(col, what, &lv_font_montserrat_24, C_TEXT);
    wrap_text(col, detail, &lv_font_montserrat_20, C_MUTED);
}

static lv_obj_t *safe_card(lv_obj_t *s, const char *title, const char *body) {
    lv_obj_t *g = card(s);
    lv_obj_set_style_border_width(g, 2, 0);
    lv_obj_set_style_border_color(g, lv_color_hex(C_GREEN), 0);
    lv_obj_t *r = row(g, 12);
    text(r, LV_SYMBOL_OK, &lv_font_montserrat_28, C_GREEN);
    lv_obj_t *tt = wrap_text(r, title, &lv_font_montserrat_24, C_TEXT);
    lv_obj_set_flex_grow(tt, 1);
    lv_obj_set_width(tt, 1);
    wrap_text(g, body, &lv_font_montserrat_20, C_MUTED);
    return g;
}

static void rb_install_go(void) { op_run(SCR_BOOT, "rb-install-boot", NULL); }
static bool un_keep_items = true;
static void rb_uninstall_go(void) {
    op_start(SCR_BOOT, un_keep_items ? "sh /system/bin/rb-do.sh rb-uninstall-boot"
                                     : "RB_DROP_ITEMS=1 sh /system/bin/rb-do.sh rb-uninstall-boot");
}

static void rb_update_go(void) { op_run(SCR_HOME, "rb-update-boot", NULL); }
static lv_obj_t *build_rb_update(void) {
    lv_obj_t *s = scroll_screen("Update RobustBoot", SCR_HOME);
    char bl[24] = "", rl[24] = "", b[64], r[64], t[200];
    rb_boot_differs(bl, sizeof bl, rl, sizeof rl);
    rb_label_text(bl, b, sizeof b);
    rb_label_text(rl, r, sizeof r);

    lv_obj_t *c = card(s);
    text(c, "Two different RobustBoots", &lv_font_montserrat_28, C_TEXT);
    check_row(c, "In boot (starts at power-up)", b);
    check_row(c, "In recovery (Volume Up + Power)", r);
    /* labels end in yymmddHHMM: the later build sorts last */
    const char *bt = strrchr(bl, ' '), *rt = strrchr(rl, ' ');
    if (bt && rt && strcmp(bt, rt) > 0)
        wrap_text(c, "The one in boot is newer: this puts the older one back.", &lv_font_montserrat_20, C_AMBER);

    snprintf(t, sizeof t, "%s and every system stay as they are.", data_os());
    lv_obj_t *g = safe_card(s, "The boot menu is not changed", "");
    lv_label_set_text(lv_obj_get_child(g, -1), t);

    lv_obj_t *w = card(s);
    text(w, "What happens", &lv_font_montserrat_28, C_TEXT);
    step_row(w, 1, "Copy RobustBoot from recovery", "Marked to start from boot");
    step_row(w, 2, "Write boot", "Read back and compared");
    slide_do(slide_to(s, "Slide to update"), rb_update_go);
    return s;
}

static lv_obj_t *build_rb_install(void) {
    lv_obj_t *s = scroll_screen("Install to boot", SCR_HOME);
    char n[48], k[64], t[320], a[32], b2[32];
    uint64_t img;
    boot_os(n, sizeof n, k, sizeof k, &img);
    rb_human_size(part_bytes("boot"), a, sizeof a);
    rb_human_size(img, b2, sizeof b2);

    /* What installing into boot gives */
    lv_obj_t *f = card(s);
    text(f, "What you get", &lv_font_montserrat_28, C_TEXT);
    struct { const char *sym, *what, *detail; } feat[] = {
        {LV_SYMBOL_LIST, "A boot menu at power-up", "With a countdown to the default"},
        {LV_SYMBOL_PLUS, "Multi-boot", "Each system on its own partitions"},
        {LV_SYMBOL_HOME, "Your system stays", "The first system, and the default"},
        {LV_SYMBOL_REFRESH, "Volume Down at power-up", "Opens RobustBoot"},
        {LV_SYMBOL_DOWNLOAD, "Updates keep it", "RobustBoot stays in boot"},
    };
    for (unsigned i = 0; i < sizeof feat / sizeof feat[0]; i++) {
        lv_obj_t *r = row(f, 14);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_t *ic = text(r, feat[i].sym, &lv_font_montserrat_24, C_ACCENT);
        lv_obj_set_width(ic, 32);
        lv_obj_t *col = column(box(r, C_CARD, 0), 2);
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        text(col, feat[i].what, &lv_font_montserrat_24, C_TEXT);
        wrap_text(col, feat[i].detail, &lv_font_montserrat_20, C_MUTED);
    }

    snprintf(t, sizeof t, "%s will not stop booting", n);
    lv_obj_t *g = safe_card(s, t, "");
    snprintf(t, sizeof t, "Its boot image is kept unchanged. Its partitions and data are not touched.");
    lv_label_set_text(lv_obj_get_child(g, -1), t);

    lv_obj_t *c = card(s);
    text(c, "What happens", &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "%s (%s, kernel %s) is saved to /cache, sha256 checked, and made the default.",
             n, b2, k);
    step_row(c, 1, "Save the current boot image", t);
    snprintf(t, sizeof t, "From recovery into boot (%s), read back and compared.", a);
    step_row(c, 2, "Write RobustBoot to boot", t);
    snprintf(t, sizeof t, "%s starts at once. Hold Volume Up for the menu.", n);
    step_row(c, 3, "Next power-up", t);

    lv_obj_t *ck = card(s);
    text(ck, "Checked before anything is written", &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "Android boot image, %s, kernel %s", b2, k);
    check_row(ck, "Boot holds a system's own image", t);
    snprintf(t, sizeof t, "Boot partition %s", a);
    check_row(ck, "RobustBoot fits in boot", t);
    rb_human_size(part_bytes("cache"), a, sizeof a);
    snprintf(t, sizeof t, "/cache, %s", a);
    check_row(ck, "Room for the saved copy", t);

    lv_obj_t *u = card(s);
    text(u, "Updates later", &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "Install %s's updates from RobustBoot: its new boot image goes into the menu and RobustBoot "
             "stays in boot. If an update from inside %s replaces RobustBoot, %s simply starts on its own; "
             "RobustBoot in recovery then offers this install again, with the new image.", n, n, n);
    wrap_text(u, t, &lv_font_montserrat_20, C_MUTED);
    slide_do(slide_to(s, "Slide to install RobustBoot"), rb_install_go);
    return s;
}

static int un_pick = -1;
static lv_obj_t *build_rb_uninstall(void) {
    lv_obj_t *s = scroll_screen("Uninstall from boot", SCR_BOOT);
    load_boots();
    if (un_pick < 0 || un_pick >= nboots) un_pick = default_boot() >= 0 ? default_boot() : 0;
    char t[320];
    if (!nboots) {
        wrap_text(card(s), "No saved boot image to put back.",
                  &lv_font_montserrat_24, C_RED);
        return s;
    }
    const boot_entry *e = &BOOTS[un_pick];
    snprintf(t, sizeof t, "%s will start normally", e->name);
    lv_obj_t *g = safe_card(s, t, "");
    snprintf(t, sizeof t, "Its saved boot image goes back into boot. %s starts directly again.", e->name);
    lv_label_set_text(lv_obj_get_child(g, -1), t);

    lv_obj_t *c = card(s);
    text(c, "Put back into boot", &lv_font_montserrat_28, C_TEXT);
    for (int i = 0; i < nboots; i++) {
        snprintf(t, sizeof t, "Kernel %s  " LV_SYMBOL_BULLET "  %s", BOOTS[i].kernel, BOOTS[i].where);
        choice_row(c, i == un_pick, BOOTS[i].name, t, &un_pick, i, SCR_RB_UNINSTALL);
    }
    if (nboots > 1) {
        wrap_text(c, "The others stay saved but cannot start until RobustBoot is back.", &lv_font_montserrat_20, C_AMBER);
    }

    lv_obj_t *st = card(s);
    text(st, "What happens", &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "sha256 checked.");
    step_row(st, 1, "Check the copy", t);
    step_row(st, 2, "Write it to boot", "Read back and compared.");
    snprintf(t, sizeof t, "%s starts directly.", e->name);
    step_row(st, 3, "Next power-up", t);

    lv_obj_t *o = card(s);
    flag_switch(o, "Keep the saved boot images", NULL, &un_keep_items);
    slide_do(slide_to(s, "Slide to uninstall"), rb_uninstall_go);
    return s;
}


/* ---------- Boot items: name, kind, and a partition plan ----------
 * Generic: no OS or partition is assumed. A boot item is a name, a kind (Android or Linux) and a plan: any number
 * of partitions, each linked to a role the OS uses (system, userdata, cache, metadata / root, home, swap, other).
 * A role is a new partition (made in free space, or in room freed by shrinking one partition) or an existing one,
 * formatted or used as it is. What the plan does not use stays free. What each boot item uses comes from the model:
 *   bootuses=<id>|<partition>:<role>,...   role: sys (the system itself), data, cache, fw (hardware firmware),
 *                                          meta (encryption metadata)
 */
static int bi_kind = 0;                 /* 0 Android, 1 Linux */
static int bi_disk = 0, bi_part = -1, bi_all = 0;
static bool bi_default;

enum { R_SYSTEM, R_DATA, R_CACHE, R_META, R_ROOT, R_HOME, R_SWAP, R_OTHER, R_N };
static const char *ROLE[R_N] = {"system", "userdata", "cache", "metadata", "root", "home", "swap", "other"};
static const char *ROLE_HINT[R_N] = {"The OS itself (an Android super image)", "Apps, settings and files",
                                     "Temporary files", "Encryption metadata", "The OS itself (/)",
                                     "Your files (/home)", "Memory overflow", "Anything else"};
static const int KIND_ROLES[2][5] = {{R_SYSTEM, R_DATA, R_CACHE, R_META, R_OTHER}, {R_ROOT, R_HOME, R_SWAP, R_OTHER, -1}};
static const char *FSN[3] = {"ext4", "f2fs", "swap"};

typedef struct { int role, disk, src, act, fs, gib; } bi_slot;   /* src: DK index, -1 new; act 0 format, 1 as is */
static bi_slot SL[8];
static int nsl;
static int shrink_part = -1, shrink_gib = 4;   /* one partition shrunk to make room: frees shrink_gib */
static int shrink_keep = 1;                    /* 1: shrink its filesystem and keep the files; 0: erase it */

/* What is known about a partition's filesystem. Model: fsinfo=<partition>|<fs>|<encryption>|<used bytes, 0 unknown>
 * (encryption: none, or metadata = Android metadata encryption, dm-default-key over the whole partition). Without a
 * line: the superblock read from the disk, unencrypted, used unknown. */
static void fsinfo(const rb_dpart *p, char *fs, int fl, bool *meta, uint64_t *used) {
    const char *v;
    snprintf(fs, fl, "%s", p->fs);
    *meta = false;
    *used = 0;
    for (int k = 0; (v = rb_get_n("fsinfo", k)); k++) {
        char n[40], f[16], c[16];
        unsigned long long u = 0;
        if (sscanf(v, "%39[^|]|%15[^|]|%15[^|]|%llu", n, f, c, &u) >= 3 && !strcmp(n, p->name)) {
            snprintf(fs, fl, "%s", f);
            *meta = !strcmp(c, "metadata");
            *used = u;
        }
    }
}

/* Can the partition be shrunk with its files kept? why: how, or why not.
 * f2fs, unencrypted: the kernel's own shrink (F2FS_IOC_RESIZE_FS, mounted; rb-lp f2fs-shrink). Under metadata
 *   encryption it does not mount here (its key is the system's): erase only.
 * ext4, unencrypted: resize2fs, unmounted. ext4 under metadata encryption: no; a tool outside the kernel would read
 *   per-file-encrypted blocks through dm-default-key and write them back changed. */
static bool keep_ok(const rb_dpart *p, char *why, int wl) {
    char fs[16];
    bool meta;
    uint64_t used;
    fsinfo(p, fs, sizeof fs, &meta, &used);
    if (!strcmp(fs, "f2fs")) {   /* rb-lp f2fs-shrink: the kernel's resize, mounted; an encrypted one does not mount */
        if (meta) { snprintf(why, wl, "Encrypted f2fs: only erasing works."); return false; }
        snprintf(why, wl, "f2fs: files kept, moved by the kernel.");
        return true;
    }
    if (!strcmp(fs, "ext4") && !meta) {
        snprintf(why, wl, "ext4: files kept (resize2fs).");
        return true;
    }
    if (!strcmp(fs, "ext4"))
        snprintf(why, wl, "Encrypted ext4: only erasing works.");
    else if (!fs[0] || !strcmp(fs, "-") || !strcmp(fs, "raw data") || !strcmp(fs, "unknown"))   /* no filesystem RobustBoot can see */
        snprintf(why, wl, "Its files cannot be kept: it is encrypted by the system using it (or empty), so "
                 "RobustBoot cannot read them. Only erasing works.");
    else snprintf(why, wl, "%s: only erasing works.", fs);
    return false;
}

/* The size a kept partition cannot go below: what is used, +10% to grow, +1 GiB; 1 GiB when erased */
static uint64_t keep_min(const rb_dpart *p, bool keep) {
    char fs[16];
    bool meta;
    uint64_t used;
    fsinfo(p, fs, sizeof fs, &meta, &used);
    if (!keep) return 1ull << 30;
    return used + used / 10 + (1ull << 30);
}
static bool shrink_keeps(void) {
    char w[160];
    return shrink_part >= 0 && shrink_part < DK.nparts && shrink_keep && keep_ok(&DK.part[shrink_part], w, sizeof w);
}
static int sl_edit = -1;                       /* slot being edited (nsl: a new one) */
static bi_slot ST;                             /* the slot editor's copy */

static const char *pname(const rb_dpart *p) { return p->name[0] ? p->name : p->dev; }

static const char *uses_role(const char *bootid, const char *part) {
    static char r[8];
    const char *v;
    for (int k = 0; (v = rb_get_n("bootuses", k)); k++) {
        size_t l = strlen(bootid);
        if (strncmp(v, bootid, l) || v[l] != '|') continue;
        const char *q = v + l + 1;
        while (*q) {
            const char *c = strchr(q, ':');
            if (!c) break;
            if ((size_t)(c - q) == strlen(part) && !strncmp(q, part, c - q)) {
                sscanf(c + 1, "%7[^,]", r);
                return r;
            }
            q = strchr(c, ',');
            if (!q) break;
            q++;
        }
    }
    return NULL;
}

/* The partition a boot item uses for a role ("sys", "data", "meta"); false if none */
static bool role_part(const char *bootid, const char *role, char *out, size_t len) {
    const char *v;
    size_t l = strlen(bootid);
    for (int k = 0; (v = rb_get_n("bootuses", k)); k++) {
        if (strncmp(v, bootid, l) || v[l] != '|') continue;
        char buf[400];
        snprintf(buf, sizeof buf, "%s", v + l + 1);
        for (char *sv, *t = strtok_r(buf, ",", &sv); t; t = strtok_r(NULL, ",", &sv)) {
            char *c = strchr(t, ':');
            if (c && !strcmp(c + 1, role)) { *c = 0; snprintf(out, len, "%s", t); return true; }
        }
    }
    return false;
}
/* An item in partitions of its own (its system is not the phone's super): installed and updated by install-item */
static bool item_own_parts(const char *bootid) {
    char sp[40];
    const char *ph = rb_get("super_name", "");
    return ph[0] && role_part(bootid, "sys", sp, sizeof sp) && strcmp(sp, ph);
}


/* Why a partition cannot be used for a boot item, or NULL */
static const char *locked_why(const rb_dpart *p) {
    if (p->gap) return NULL;
    for (int i = 0; i < M->nparts; i++)
        if (!strcmp(M->parts[i].name, p->name)) {
            if (M->parts[i].cls == RB_PART_PROTECTED) return "Bootloader and firmware: locked by the guard";
            if (M->parts[i].cls == RB_PART_IDENTITY) return "Identity (IMEI, calibration, keys): locked";
        }
    if (!strcmp(p->name, "boot") || !strcmp(p->name, "recovery")) return "RobustBoot starts from here";
    for (int i = 0; i < nboots; i++) {
        const char *r = uses_role(BOOTS[i].id, p->name);
        if (r && !strcmp(r, "fw")) return "Hardware firmware every system needs";
        if (r && !strcmp(r, "meta")) return "Encryption metadata of a system";
    }
    return NULL;
}


static bool bi_disk_present(int k) { return k >= 0 && k < DK.ndisks; }

/* Free space on a disk for new partitions: its gaps plus what the planned shrink frees; minus planned new ones */
static uint64_t disk_free(int k) {
    uint64_t f = 0;
    for (int i = 0; i < DK.nparts; i++) if (DK.part[i].disk == k && DK.part[i].gap) f += DK.part[i].bytes;
    if (shrink_part >= 0 && shrink_part < DK.nparts && DK.part[shrink_part].disk == k) f += (uint64_t)shrink_gib << 30;
    return f;
}
static uint64_t disk_planned(int k, int skip) {
    uint64_t u = 0;
    for (int i = 0; i < nsl; i++) if (i != skip && SL[i].src < 0 && SL[i].disk == k) u += (uint64_t)SL[i].gib << 30;
    return u;
}
static uint64_t disk_left(int k, int skip) {
    uint64_t f = disk_free(k), u = disk_planned(k, skip);
    return f > u ? f - u : 0;
}
static uint64_t meta_bytes(void);
static uint64_t slot_bytes(const bi_slot *s) {
    if (s->src < 0 && s->role == R_META && s->gib == 0) return meta_bytes();   /* metadata: MiB, not GiB */
    if (s->src < 0) return (uint64_t)s->gib << 30;
    return s->src < DK.nparts ? DK.part[s->src].bytes : 0;
}
static int slot_of_part(int idx) {
    for (int i = 0; i < nsl; i++) if (SL[i].src == idx) return i;
    return -1;
}
static bool has_role(int r) {
    for (int i = 0; i < nsl; i++) if (SL[i].role == r) return true;
    return false;
}

/* An Android boot item's system partition holds the zip's system partitions (like super): no filesystem of its own */
/* An Android zip from before dynamic partitions (Android 9 and older): its system is one block image
 * (block_image_update("/dev/block/.../system", ...)); its size, from system.transfer.list (zip_need). 0: not one. */
static uint64_t zip_legacy_sys;
static bool slot_super(const bi_slot *s) { return bi_kind == 0 && s->role == R_SYSTEM && !zip_legacy_sys; }

static void slot_text(const bi_slot *s, char *out, int len) {
    char a[32];
    rb_human_size(slot_bytes(s), a, sizeof a);
    if (s->src < 0) snprintf(out, len, "new %s %s on the %s", a, slot_super(s) ? "(super)" : FSN[s->fs],
                             DK.disk[s->disk].label);
    else if (s->act == 1) snprintf(out, len, "%s (%s) as it is", pname(&DK.part[s->src]), a);
    else if (slot_super(s)) snprintf(out, len, "%s (%s), erased for super", pname(&DK.part[s->src]), a);
    else snprintf(out, len, "%s (%s), formatted %s", pname(&DK.part[s->src]), a, FSN[s->fs]);
}

static void bi_where(char *out, int len) {
    if (!nsl) { snprintf(out, len, "No partitions planned yet"); return; }
    out[0] = 0;
    char a[32];
    for (int i = 0; i < nsl; i++) {
        rb_human_size(slot_bytes(&SL[i]), a, sizeof a);
        size_t l = strlen(out);
        snprintf(out + l, len - l, "%s%s %s", i ? ", " : "", ROLE[SL[i].role], a);
    }
}



static lv_obj_t *bi_name_ta;
static void bi_name_ok(lv_event_t *e) {
    (void)e;
    const char *v = bi_name_ta ? lv_textarea_get_text(bi_name_ta) : "";
    if (v && v[0]) snprintf(bi_name, sizeof bi_name, "%s", v);
    bi_name_ta = NULL;
    lv_async_call(go_now, (void *)(intptr_t)SCR_INSTALL);
}

static lv_obj_t *build_bi_name(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Name", SCR_INSTALL);
    lv_obj_t *c = card(s);
    text(c, "Name in the boot menu", &lv_font_montserrat_24, C_TEXT);
    bi_name_ta = lv_textarea_create(c);
    lv_obj_set_size(bi_name_ta, LV_PCT(100), 70);
    lv_textarea_set_one_line(bi_name_ta, true);
    lv_textarea_set_max_length(bi_name_ta, sizeof bi_name - 1);
    lv_textarea_set_text(bi_name_ta, bi_name);
    lv_obj_set_style_text_font(bi_name_ta, &lv_font_montserrat_24, 0);
    wrap_text(c, "Any name: it is only what the menu shows.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *ok = button(s, LV_SYMBOL_OK "  Done", C_ACCENT, 0xffffff, 76);
    lv_obj_add_event_cb(ok, bi_name_ok, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(bi_name_ta, bi_name_ok, LV_EVENT_READY, NULL);
    keyboard(s, bi_name_ta);
    return s;
}


static void plan_from_zip(void);
static void slot_open(lv_event_t *e);

/* ---- the disk map: existing partitions to scale, with the plan drawn in ----
 * The shrunk partition at its new size, then the new partitions (amber) in the freed room and the gaps, then what is
 * left free (green). Runs of tiny partitions are one grey piece. */
/* One colour per boot item (in boot menu order); partitions two or more items use (firmware, cache) are "shared" */
static const uint32_t ITEM_COL[] = {0x3b82f6, 0x06b6d4, 0xec4899, 0x84cc16, 0x6366f1, 0xf97316, 0x14b8a6, 0xe879f9};
#define C_SHARED 0x94a3b8
#define C_OTHER  0x475569
static uint32_t item_color(int b) { return ITEM_COL[b % (int)(sizeof ITEM_COL / sizeof ITEM_COL[0])]; }
static int part_users(const char *name, int *first) {
    int n = 0;
    *first = -1;
    for (int i = 0; i < nboots; i++)
        if (strcmp(BOOTS[i].id, "new") && uses_role(BOOTS[i].id, name)) { if (*first < 0) *first = i; n++; }
    return n;
}
/* The Partitions tab: each partition its own colour, the same in the map and on its block (green stays free space,
 * amber planned, dark locked: none of these is in the list). Counted along the disk, so neighbours differ. */
static bool color_each;
static const uint32_t PART_COL[] = {0x3b82f6, 0x8b5cf6, 0xdb2777, 0x0891b2, 0xea580c, 0x4f46e5,
                                    0x0d9488, 0xc026d3, 0xb45309, 0xbe123c, 0x0369a1, 0x7c3aed,
                                    0xe11d48, 0x0e7490, 0xa16207, 0x9333ea, 0x1d4ed8, 0x9d174d,
                                    0x115e59, 0x86198f};
static uint32_t part_own_color(const rb_dpart *p) {
    int n = 0;
    for (int i = 0; i < DK.nparts && &DK.part[i] != p; i++)
        if (DK.part[i].disk == p->disk && !DK.part[i].gap && !rb_hidden(DK.part[i].name)) n++;
    return PART_COL[n % (int)(sizeof PART_COL / sizeof PART_COL[0])];
}
static uint32_t part_color(const rb_dpart *p, int idx) {
    if (!p->gap && rb_hidden(p->name)) return C_LOCKED;
    if (color_each) return p->gap ? C_GREEN : part_own_color(p);
    if (idx == bi_part) return 0xa78bfa;
    if (slot_of_part(idx) >= 0) return C_AMBER;
    if (p->gap) return C_GREEN;
    if (locked_why(p)) return C_LOCKED;
    int first, n = part_users(p->name, &first);
    if (n > 1) return C_SHARED;
    if (n == 1) return item_color(first);
    return C_OTHER;
}

/* Partitions: read live from the partition tables each time the screen opens; per disk, the proportional map and
 * each partition as a block (name, size, filesystem; coloured by the system that uses it). Tap a block for its
 * actions. The critical ones (bootloader, firmware) are counted, not shown: Backup > Advanced has them. */
/* Where a partition is mounted now ("" if not): /data is the userdata partition, /sdcard1 the SD card's storage */
static const char *part_mnt(const char *name) {
    static char m[64];
    m[0] = 0;
    char by[128], real[128] = "", l[400], dev[128], mp[64];
    snprintf(by, sizeof by, "%s/%s", rb_get("byname", "/dev/block/by-name"), name);
    if (!live) {   /* previews: what the phone reported */
        snprintf(by, sizeof by, "fs_%s", name);
        const char *v = rb_get(by, NULL);
        if (v && sscanf(v, "%*[^|]|%*[^|]|%63[^|]", m) != 1) m[0] = 0;
        return m;
    }
    if (!realpath(by, real)) return m;
    FILE *f = fopen("/proc/mounts", "r");
    while (f && fgets(l, sizeof l, f))
        if (sscanf(l, "%127s %63s", dev, mp) == 2 && !strcmp(dev, real)) { snprintf(m, sizeof m, "%s", mp); break; }
    if (f) fclose(f);
    return m;
}
static uint32_t block_color(const rb_dpart *p) {
    if (p->gap) return C_GREEN;
    if (color_each && !rb_hidden(p->name)) return part_own_color(p);
    if (rb_hidden(p->name) || locked_why(p)) return C_LOCKED;
    int first, n = part_users(p->name, &first);
    return n > 1 ? C_SHARED : n == 1 ? item_color(first) : C_OTHER;
}
static int model_part(const char *name) {   /* the partition sheet works on the model's list */
    for (int i = 0; i < M->nparts; i++) if (!strcmp(M->parts[i].name, name)) return i;
    return -1;
}
static lv_obj_t *build_parts(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Partitions & filesystem", SCR_HOME);
    storage_tabs(s, 1);
    lv_obj_t *c = grow_card(s);
    char t[200], a[32];
    rb_disks_load(&DK, live);
    load_boots();
    int hidden = 0;
    for (int i = 0; i < DK.nparts; i++) if (!DK.part[i].gap && rb_hidden(DK.part[i].name)) hidden++;
    snprintf(t, sizeof t, LV_SYMBOL_EYE_CLOSE "  %d critical partitions are locked: the phone needs them to start. "
             "See and back them up in Backup " LV_SYMBOL_RIGHT " Advanced. Tap a partition for what it can do, or "
             "free (green) space to make a new one.", hidden);
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *list = scroll_list(c);
    lv_obj_set_style_pad_row(list, 14, 0);
    /* the map shows the disks as they are: no planned partitions, nothing picked */
    int keep_bi = bi_part, keep_nsl = nsl;
    bi_part = -1; nsl = 0;
    const int tw = (W - 4 * PAD - 8 - 2 * 10) / 3;
    color_each = true;   /* until the end of this screen: its map, blocks and legend */
    for (int k = 0; k < DK.ndisks; k++) {
        rb_human_size(DK.disk[k].bytes, a, sizeof a);
        snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  %s", DK.disk[k].label, a, DK.disk[k].dev);
        text(list, t, &lv_font_montserrat_24, C_TEXT);
        disk_map(list, k, false);
        lv_obj_t *g = row(list, 10);
        lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(g, 10, 0);
        for (int i = 0; i < DK.nparts; i++) {
            const rb_dpart *p = &DK.part[i];
            if (p->disk != k || (!p->gap && rb_hidden(p->name))) continue;
            uint32_t col = block_color(p);
            lv_obj_t *b = column(box(g, C_CARD2, 10), 2);
            lv_obj_set_size(b, tw, LV_SIZE_CONTENT);
            lv_obj_set_style_pad_all(b, 10, 0);
            lv_obj_set_style_border_side(b, LV_BORDER_SIDE_LEFT, 0);
            lv_obj_set_style_border_width(b, 12, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(col), 0);
            rb_human_size(p->bytes, a, sizeof a);
            lv_obj_t *n = text(b, p->gap ? "unallocated" : pname(p), &lv_font_montserrat_20, p->gap ? C_GREEN : C_TEXT);
            lv_label_set_long_mode(n, LV_LABEL_LONG_DOT);
            lv_obj_set_width(n, tw - 26);
            text(b, a, &lv_font_montserrat_20, C_MUTED);
            int first;
            const char *who = p->gap ? "free" : part_users(p->name, &first) == 1 ? BOOTS[first].name :
                              p->fs[0] ? p->fs : "no filesystem";
            lv_obj_t *w = text(b, who, &lv_font_montserrat_16, C_MUTED);
            lv_label_set_long_mode(w, LV_LABEL_LONG_DOT);
            lv_obj_set_width(w, tw - 26);
            const char *mp = p->gap ? "" : part_mnt(p->name);
            if (mp[0]) {
                char ml[80];
                snprintf(ml, sizeof ml, "on %s", mp);
                lv_obj_t *mw = text(b, ml, &lv_font_montserrat_16, C_ACCENT);
                lv_label_set_long_mode(mw, LV_LABEL_LONG_DOT);
                lv_obj_set_width(mw, tw - 26);
            }
            int mi = p->gap ? -1 : model_part(p->name);
            if (mi >= 0) on_pick(b, SCR_PART_SHEET, &sel_part, mi);
            if (p->gap) on_pick(b, SCR_PART_NEW, &pn_gap, i);
        }
    }
    bi_part = keep_bi; nsl = keep_nsl;
    legend_with(list, false);
    color_each = false;
    return s;
}

/* The disk map's info line (Partitions and systems): what the tapped piece is */
static lv_obj_t *map_info[4];
static char map_info_txt[4][32][120];
static void map_info_cb(lv_event_t *e) {
    int v = (int)(intptr_t)lv_event_get_user_data(e), k = v >> 8, j = v & 255;
    if (k < 4 && map_info[k]) lv_label_set_text(map_info[k], map_info_txt[k][j]);
}
static int map_nseg;
/* a piece of the bar, to scale; its name inside when it fits. pick_idx >= 0: tapping picks the partition (plan
 * screens); info: tapping shows what it is (k = disk) */
static void seg(lv_obj_t *m, uint64_t bytes, uint64_t tot, int w, uint32_t col, int pick_idx, const char *label,
                int k, const char *info) {
    if (!bytes) return;
    lv_obj_t *g = box(m, col, 0);
    int gw = LV_MAX(3, (int)(bytes * w / tot));
    lv_obj_set_size(g, gw, LV_PCT(100));
    {   /* its name, and its size under it, as far as they fit */
        uint32_t tc = col == C_GREEN || col == C_SHARED || col == C_AMBER || col == 0x84cc16 ? 0x0e1116 : 0xffffff;
        char sz_[32], both[96];
        rb_human_size(bytes, sz_, sizeof sz_);
        lv_point_t a, b;
        bool hasl = label && label[0];
        lv_text_get_size(&a, hasl ? label : "", &lv_font_montserrat_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_text_get_size(&b, sz_, &lv_font_montserrat_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        bool fl = hasl && a.x + 8 <= gw, fs = b.x + 8 <= gw;
        if (fl && fs) snprintf(both, sizeof both, "%s\n%s", label, sz_);
        else if (fl) snprintf(both, sizeof both, "%s", label);
        else if (fs) snprintf(both, sizeof both, "%s", sz_);
        else both[0] = 0;
        if (both[0]) {
            lv_obj_t *l = text(g, both, &lv_font_montserrat_16, tc);
            lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_line_space(l, -2, 0);
            lv_obj_center(l);
        }
    }
    if (pick_idx >= 0) on_pick(g, plan_scr, &bi_part, pick_idx);
    else if (info && k >= 0 && k < 4 && map_nseg < 32) {
        snprintf(map_info_txt[k][map_nseg], sizeof map_info_txt[0][0], "%s", info);
        lv_obj_set_clickable(g, true);
        lv_obj_add_event_cb(g, map_info_cb, LV_EVENT_CLICKED, (void *)(intptr_t)((k << 8) | map_nseg));
        map_nseg++;
    }
}

/* ---- Room from more than one partition ----
 * don_manual: the user chose where the room comes from (Room step): shrink_part first, then xdon[] in the order tapped.
 * The new partitions go first-fit, in plan order, into the free spaces (largest first), then into the room after each
 * chosen partition (what it can give, plus the free space right after it). Each chosen one is shrunk by what its share
 * needs, in whole GiB. The plan names where each goes (new=... after=<partition>): rb-do.sh makes it there. */
#define MAX_XDON 3
static int xdon[MAX_XDON], xdon_gib[MAX_XDON], nxd;
static bool don_manual;
static int slot_after[16];                /* per slot: the partition (DK index) it goes right after; -1: no room */
static uint64_t fill_at[RB_MAX_DPARTS];   /* per partition / gap: how much of it the new partitions take */
static bool is_don(int i) {
    if (i < 0) return false;
    if (i == shrink_part) return true;
    for (int j = 0; j < nxd; j++) if (xdon[j] == i) return true;
    return false;
}
static bool don_keep(int i) {   /* its files kept when shrunk (the first one: as chosen; more: whenever they can be) */
    char w[160];
    return keep_ok(&DK.part[i], w, sizeof w) && (i != shrink_part || shrink_keep);
}
static int don_max_gib(int i) {   /* the most partition i can give, whole GiB */
    const rb_dpart *p = &DK.part[i];
    uint64_t mn = keep_min(p, don_keep(i));
    return p->bytes > mn ? (int)((p->bytes - mn) >> 30) : 0;
}
static int don_gib_of(int i) {   /* what chosen partition i gives (0: not chosen, or not needed) */
    if (i < 0) return 0;
    if (i == shrink_part) return shrink_gib;
    for (int j = 0; j < nxd; j++) if (xdon[j] == i) return xdon_gib[j];
    return 0;
}
/* A chosen partition taken whole (xwhole): removed, its space joins the free space around it. Only one no system
 * uses, that may be deleted at all, and, on the disk the phone starts from, only when every entry after it in the
 * table goes too (no gap: the boot stages stop at the first one). */
static bool xwhole[RB_MAX_DPARTS];
static int part_entry(const rb_dpart *q) {
    const char *d = q->dev + strlen(q->dev);
    while (d > q->dev && d[-1] >= '0' && d[-1] <= '9') d--;
    return atoi(d);
}
static bool whole_ok(int i) {   /* it may be taken whole, on its own terms (the gap rule: whole_set) */
    const rb_dpart *p = &DK.part[i];
    int first;
    if (p->gap || !p->name[0] || rb_hidden(p->name) || part_users(p->name, &first) || slot_of_part(i) >= 0) return false;
    if (!strcmp(p->name, "cache") || !strcmp(p->name, "boot") || !strcmp(p->name, "recovery")) return false;
    char w[40], kl[400];
    snprintf(w, sizeof w, " %s ", p->name);
    snprintf(kl, sizeof kl, " %s ", rb_get("keep", ""));
    return !strstr(kl, w);
}
static bool whole_set(int i) {   /* taken whole now: asked for, allowed, and no used entry after it stays */
    if (!xwhole[i] || !is_don(i) || !whole_ok(i)) return false;
    int k = DK.part[i].disk, me = part_entry(&DK.part[i]);
    bool boot_disk = false;
    for (int j = 0; j < DK.nparts; j++) if (DK.part[j].disk == k && !DK.part[j].gap) boot_disk |= rb_hidden(DK.part[j].name);
    if (!boot_disk) return true;
    for (int j = 0; j < DK.nparts; j++) {
        const rb_dpart *q = &DK.part[j];
        if (q->disk != k || q->gap || j == i || part_entry(q) < me) continue;
        if (!(xwhole[j] && is_don(j) && whole_ok(j))) return false;
    }
    return true;
}
/* Places the new partitions on disk k; true when every one has a place. The disk is walked in order: a room starts
 * after a partition that stays (what it gives when shrunk, then the free space and the partitions taken whole that
 * follow it, together). Rooms are filled largest first, each new partition whole into one room. */
static bool don_layout(int k) {
    const uint64_t G = 1ull << 30, M = 1ull << 20;
    enum { NR = RB_MAX_DPARTS };
    int anc[NR], nrm = 0;
    uint64_t cap[NR], shr[NR], used[NR];
    memset(fill_at, 0, sizeof fill_at);
    int cur = -1;
    for (int i = 0; i < DK.nparts; i++) {
        const rb_dpart *p = &DK.part[i];
        if (p->disk != k) continue;
        bool freed = p->gap || whole_set(i);
        if (!freed) {   /* a partition that stays: a room may start after it */
            cur = nrm < NR ? nrm++ : -1;
            if (cur < 0) break;
            anc[cur] = i;
            shr[cur] = is_don(i) ? (uint64_t)don_max_gib(i) << 30 : 0;
            cap[cur] = shr[cur];
            continue;
        }
        if (cur < 0) continue;   /* before the first partition: no partition to name it after */
        cap[cur] += p->bytes;
    }
    int ord[NR];
    for (int r = 0; r < nrm; r++) {   /* largest first; a gap's alignment: 1 MiB less */
        if (cap[r] > shr[r]) cap[r] = cap[r] - shr[r] > M ? cap[r] - M : shr[r];
        int at = r;
        while (at > 0 && cap[ord[at - 1]] < cap[r]) { ord[at] = ord[at - 1]; at--; }
        ord[at] = r;
        used[r] = 0;
    }
    bool all = true;
    for (int s = 0; s < nsl && s < 16; s++) {
        slot_after[s] = -1;
        if (SL[s].src >= 0 || SL[s].disk != k) continue;
        uint64_t b = slot_bytes(&SL[s]);
        int q = 0;
        while (q < nrm && cap[ord[q]] - used[ord[q]] < b) q++;
        if (q == nrm) { all = false; continue; }
        used[ord[q]] += b;
        slot_after[s] = anc[ord[q]];
    }
    for (int r = 0; r < nrm; r++) {   /* what each shrunk one gives (whole GiB), and how full each piece is */
        int i = anc[r];
        uint64_t free_ = cap[r] > shr[r] ? cap[r] - shr[r] : 0;   /* the free / removed part of the room */
        int gib = used[r] > free_ ? (int)((used[r] - free_ + G - 1) / G) : 0;
        if (i == shrink_part) shrink_gib = gib;
        for (int j = 0; j < nxd; j++) if (xdon[j] == i) xdon_gib[j] = gib;
        uint64_t left = used[r], fr = (uint64_t)gib << 30;
        fill_at[i] = left < fr ? left : fr;
        left -= fill_at[i];
        for (int j = i + 1; j < DK.nparts && left; j++) {
            if (DK.part[j].disk != k) continue;
            if (!(DK.part[j].gap || whole_set(j))) break;
            fill_at[j] = left < DK.part[j].bytes ? left : DK.part[j].bytes;
            left -= fill_at[j];
        }
    }
    return all;
}
static void don_reset(void) { nxd = 0; don_manual = false; memset(xwhole, 0, sizeof xwhole); }

/* Where rb-do.sh puts a plan's new partitions (part_apply): with a partition shrunk, all into the room after it (what
 * it frees, plus the free space right after it); otherwise all into the disk's largest free space. room_fill(i): how
 * much of partition/gap i is that room. (Room chosen by the user: don_layout.) */
static uint64_t room_fill(int i) {
    const rb_dpart *p = &DK.part[i];
    int k = p->disk;
    if (don_manual) { don_layout(k); return fill_at[i]; }
    if (shrink_part >= 0 && shrink_part < DK.nparts && DK.part[shrink_part].disk == k) {
        if (i == shrink_part) return (uint64_t)shrink_gib << 30;
        if (p->gap) {   /* the free space right after the shrunk one */
            int prev = -1;
            for (int j = i - 1; j >= 0; j--) if (DK.part[j].disk == k) { prev = j; break; }
            return prev == shrink_part ? p->bytes : 0;
        }
        return 0;
    }
    if (!p->gap) return 0;
    for (int j = 0; j < DK.nparts; j++)
        if (DK.part[j].disk == k && DK.part[j].gap && (DK.part[j].bytes > p->bytes || (DK.part[j].bytes == p->bytes && j < i)))
            return 0;
    return p->bytes;
}
static void disk_map(lv_obj_t *parent, int k, bool pick) {
    lv_obj_t *m = box(parent, C_BG, 8);
    lv_obj_set_size(m, LV_PCT(100), 56);
    lv_obj_set_flex_flow(m, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_all(m, 0, 0);
    lv_obj_set_style_pad_column(m, 2, 0);
    lv_obj_set_style_clip_corner(m, true, 0);
    const int w = W - 4 * PAD - 8;
    uint64_t tot = DK.disk[k].bytes ? DK.disk[k].bytes : 1, run = 0;
    int nrun = 0;
    /* the new partitions, in plan order, fill the room in disk order (freed room and gaps): each its own block */
    uint64_t rem[16];
    int nr = 0, si = 0;
    for (int j = 0; j < nsl && nr < 16; j++)
        if (SL[j].src < 0 && SL[j].disk == k) rem[nr++] = slot_bytes(&SL[j]);
    char lab[48], inf[120], a[32];
    map_nseg = 0;
    for (int i = 0; i <= DK.nparts; i++) {
        bool mine = i < DK.nparts && DK.part[i].disk == k;
        if (i < DK.nparts && !mine) continue;
        bool tiny = mine && DK.part[i].bytes * w / tot < 6;
        if (tiny) { run += DK.part[i].bytes; nrun++; continue; }
        if (run) {
            rb_human_size(run, a, sizeof a);
            snprintf(lab, sizeof lab, "%d", nrun);
            snprintf(inf, sizeof inf, "%d small partitions together, %s (firmware, settings, locked ones)", nrun, a);
            seg(m, run, tot, w, C_LOCKED, -1, lab, pick ? -1 : k, inf);
            run = 0; nrun = 0;
        }
        if (!mine) break;
        const rb_dpart *p = &DK.part[i];
        bool can = pick && !p->gap && !locked_why(p) && !rb_hidden(p->name);
        uint64_t room = p->gap ? p->bytes : 0, keep = p->bytes;
        if (i == shrink_part || (don_manual && is_don(i))) {
            if (don_manual) don_layout(k);
            room = don_manual && whole_set(i) ? p->bytes : (uint64_t)don_gib_of(i) << 30;
            keep = p->bytes - room;
        }
        if (!p->gap) {
            rb_human_size(keep, a, sizeof a);
            int first, n = part_users(p->name, &first);
            if (rb_hidden(p->name)) snprintf(inf, sizeof inf, "%s, %s: locked (never written here)", pname(p), a);
            else if (n > 1) snprintf(inf, sizeof inf, "%s, %s: shared by %d systems", pname(p), a, n);
            else if (n == 1) snprintf(inf, sizeof inf, "%s, %s: %s's %s", pname(p), a, BOOTS[first].name,
                                      uses_role(BOOTS[first].id, p->name));
            else snprintf(inf, sizeof inf, "%s, %s%s%s", pname(p), a, p->fs[0] ? ", " : "", p->fs);
            seg(m, keep, tot, w, part_color(p, i), can ? i : -1, pname(p), pick ? -1 : k, inf);
        }
        if (room) {
            uint64_t fill = room_fill(i);   /* the part of it the new partitions go into */
            uint64_t sum = 0;   /* the new system: one block, named (what goes into it: on the Install screen) */
            while (fill && si < nr) {
                uint64_t use = rem[si] < fill ? rem[si] : fill;
                fill -= use;
                sum += use;
                room -= use;
                rem[si] -= use;
                if (!rem[si]) si++;
            }
            if (sum) {
                rb_human_size(sum, a, sizeof a);
                snprintf(inf, sizeof inf, "New: %s, %s", bi_name, a);
                seg(m, sum, tot, w, C_AMBER, -1, bi_name, pick ? -1 : k, inf);
            }
            if (room) {
                rb_human_size(room, a, sizeof a);
                snprintf(inf, sizeof inf, "Unallocated, %s", a);
                seg(m, room, tot, w, C_GREEN, -1, "unallocated", pick ? -1 : k, inf);
            }
        }
    }
}

static void legend_item(lv_obj_t *r, uint32_t c, const char *t) {
    lv_obj_t *it = row(r, 6);
    lv_obj_set_width(it, LV_SIZE_CONTENT);
    lv_obj_t *d = box(it, c, 4);
    lv_obj_set_size(d, 16, 16);
    text(it, t, &lv_font_montserrat_20, C_MUTED);
}
static void legend_with(lv_obj_t *parent, bool planner) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(r, 6, 0);
    if (!color_each) {   /* coloured by the system using it (the Partitions tab: each its own, named on its block) */
        for (int b = 0; b < nboots; b++) if (strcmp(BOOTS[b].id, "new")) legend_item(r, item_color(b), BOOTS[b].name);
        legend_item(r, C_SHARED, "Shared");
        legend_item(r, C_OTHER, "Other");
    }
    legend_item(r, C_GREEN, "Unallocated");
    legend_item(r, C_LOCKED, "Locked");
    if (!planner) return;
    legend_item(r, C_AMBER, "Planned");
    legend_item(r, 0xa78bfa, "Tapped");
}
static void legend(lv_obj_t *parent) { legend_with(parent, true); }


/* ---- plan partitions on a disk ---- */
static void slot_open(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    sl_edit = i;
    if (i < nsl) ST = SL[i];
    lv_async_call(go_now, (void *)(intptr_t)SCR_BI_SLOT);
}
/* a new slot: in free space on the current disk (src -1), or on the chosen existing partition */
static void slot_new(lv_event_t *e) {
    int src = (int)(intptr_t)lv_event_get_user_data(e);
    sl_edit = nsl;
    int r = KIND_ROLES[bi_kind][0];
    for (int k = 0; k < 5 && KIND_ROLES[bi_kind][k] >= 0; k++)
        if (!has_role(KIND_ROLES[bi_kind][k])) { r = KIND_ROLES[bi_kind][k]; break; }
    uint64_t left = disk_left(bi_disk, -1) >> 30;
    ST = (bi_slot){r, bi_disk, src, 0, r == R_SWAP ? 2 : 0, (int)(left < 4 ? left : 4)};
    lv_async_call(go_now, (void *)(intptr_t)SCR_BI_SLOT);
}

/* ---- a plan suggested by the zip queued in Install ----
 * Android zip: system = the op list's total + 10% (whole GiB), userdata 4 GiB. Other zips: root = 1.5 x the
 * unpacked size, home 2 GiB. When the disk has too little free room, the largest partition that may be shrunk gives
 * the difference (it keeps at least 1 GiB). */
typedef struct { int kind, n, role[3], gib[3], shrink, shrink_gib; } suggestion;
static uint64_t zip_need(char *how, int hl, uint64_t *sysp);

/* Android's metadata partition (the /data encryption key): its size from the catalogue (os-types.conf), else 16 MiB */
static int zip_kind(uint64_t sys);
static uint64_t meta_bytes(void) {
    const rb_ostype *T;
    int n = rb_ostypes(&T);
    uint32_t m = ZK_ANDROID >= 0 && ZK_ANDROID < n ? T[ZK_ANDROID].meta_mib : 0;
    return (uint64_t)(m ? m : 16) << 20;
}
static bool suggest_any;   /* Room: the new partitions planned even when no one partition gives the room */
static bool suggest_with(suggestion *g, int data_gib) {
    char how[200];
    uint64_t sys = 0, need = zip_need(how, sizeof how, &sys);
    if (!need) return false;
    memset(g, 0, sizeof *g);
    g->shrink = -1;
    const uint64_t G = 1ull << 30;
    if (sys) {
        g->kind = 0;
        g->role[0] = R_SYSTEM; g->gib[0] = (int)((sys + sys / 10 + G - 1) / G);
        g->role[1] = R_DATA;   g->gib[1] = data_gib;
        g->n = 2;
        if (zip_kind(sys) == ZK_ANDROID) { g->role[2] = R_META; g->gib[2] = 0; g->n = 3; }   /* meta_bytes() */
    } else if (zip_legacy_sys) {   /* an older Android zip: its system image, and userdata */
        g->kind = 0;
        g->role[0] = R_SYSTEM; g->gib[0] = (int)((zip_legacy_sys + G - 1) / G);   /* a fixed size: exactly that */
        g->role[1] = R_DATA;   g->gib[1] = data_gib ? data_gib : 2;
        g->n = 2;
    } else {
        g->kind = 1;
        g->role[0] = R_ROOT; g->gib[0] = (int)((need + need / 2 + G - 1) / G);
        if (g->gib[0] < 2) g->gib[0] = 2;
        g->role[1] = R_HOME; g->gib[1] = 2;
        g->n = 2;
    }
    int total = 0;
    for (int i = 0; i < g->n; i++) total += g->gib[i];
    uint64_t gaps = 0;
    for (int i = 0; i < DK.nparts; i++) if (DK.part[i].disk == bi_disk && DK.part[i].gap) gaps += DK.part[i].bytes;
    uint64_t want = (uint64_t)total * G;
    for (int i = 0; i < g->n; i++) if (g->role[i] == R_META && !g->gib[i]) want += meta_bytes() + (1u << 20);
    int deficit = (int)(want > gaps ? (want - gaps + G - 1) / G : 0);
    if (deficit && add_force == -1) return false;   /* free space only, and it is not enough */
    if (deficit) {
        int best = -1;
        for (int i = 0; i < DK.nparts; i++) {
            const rb_dpart *p = &DK.part[i];
            if (add_force >= 0 && i != add_force) continue;
            if (p->disk != bi_disk || p->gap || rb_hidden(p->name) || locked_why(p)) continue;
            bool sys_of_other = false;
            for (int k = 0; k < nboots; k++) {
                const char *r = uses_role(BOOTS[k].id, p->name);
                sys_of_other |= r && !strcmp(r, "sys");
            }
            char w[200];
            uint64_t mn = keep_min(p, keep_ok(p, w, sizeof w));
            if (sys_of_other || p->bytes < mn || (int)((p->bytes - mn) >> 30) < deficit) continue;
            if (best < 0 || p->bytes > DK.part[best].bytes) best = i;
        }
        if (best < 0) { if (suggest_any) { g->shrink = -1; return true; } return false; }
        g->shrink = best;
        g->shrink_gib = deficit;
    }
    return true;
}

/* userdata 4 GiB if it fits, else the 2 GiB minimum; how much was needed is kept for the "does not fit" message */
static int suggest_need_gib;
static int add_data_gib;   /* the userdata (home) size the user chose in Install's Room step; 0: the planner's */
static bool suggest(suggestion *g) {
    if (add_data_gib > 0) return suggest_with(g, add_data_gib);
    if (suggest_with(g, 4)) return true;
    if (suggest_with(g, 2)) return true;
    char how[200];
    uint64_t sys = 0, need = zip_need(how, sizeof how, &sys);
    suggest_need_gib = sys ? (int)((sys + sys / 10 + (1ull << 30) - 1) >> 30) + 2 : (int)((need + need / 2 + (1ull << 30) - 1) >> 30) + 2;
    return false;
}

/* The plan starts from the zip queued in Install: its partitions, sized from the zip, each with Edit. Filled once;
 * after that the plan is the user's (removing everything does not bring it back). */
static bool plan_from_zip_done;
static char plan_zip[120];
/* A partition on the chosen disk that the new system can have as it is named for the role (the zip's own names:
 * system or super, userdata, metadata), when no system uses it, it is not critical or firmware, and it is big enough.
 * Its slot then uses it (formatted) instead of a new one. Returns how many were found. */
static const char *part_delete_why(const char *name);
static int plan_use_existing(void) {
    static const char *const SYSN[] = {"super", "system", NULL}, *const DATAN[] = {"userdata", NULL},
                             *const METAN[] = {"metadata", NULL};
    int found = 0;
    for (int i = 0; i < nsl; i++) {
        bi_slot *sl = &SL[i];
        if (sl->src >= 0) continue;
        const char *const *names = sl->role == R_SYSTEM ? SYSN : sl->role == R_DATA ? DATAN : sl->role == R_META ? METAN :
                                   NULL;
        if (!names) continue;
        uint64_t need = sl->role == R_DATA ? 2ull << 30 : slot_bytes(sl);
        for (int n = 0; names[n] && sl->src < 0; n++)
            for (int j = 0; j < DK.nparts; j++) {
                const rb_dpart *p = &DK.part[j];
                if (p->gap || p->disk != bi_disk || strcmp(p->name, names[n]) || p->bytes < need) continue;
                if (part_delete_why(p->name) || slot_of_part(j) >= 0) continue;   /* in use, critical or firmware */
                sl->src = j;
                sl->act = 0;   /* formatted for it */
                found++;
                break;
            }
    }
    return found;
}
static void plan_from_zip(void) {
    if (plan_from_zip_done || nsl || shrink_part >= 0) return;
    suggestion g;
    if (!suggest(&g)) return;
    plan_from_zip_done = true;
    files_enter();
    const rb_entry *e = chosen("zip");
    snprintf(plan_zip, sizeof plan_zip, "%s", e ? e->name : "the zip");
    bi_kind = g.kind;
    for (int i = 0; i < g.n; i++) SL[nsl++] = (bi_slot){g.role[i], bi_disk, -1, 0, g.role[i] == R_DATA ? 1 : 0, g.gib[i]};
    shrink_part = g.shrink;
    if (plan_use_existing()) {   /* partitions there already: used, and the new ones may fit in free space now */
        uint64_t want = 0, gaps = 0;
        for (int i = 0; i < nsl; i++) if (SL[i].src < 0) want += slot_bytes(&SL[i]) + (1u << 20);
        for (int i = 0; i < DK.nparts; i++) if (DK.part[i].disk == bi_disk && DK.part[i].gap) gaps += DK.part[i].bytes;
        if (want <= gaps) g.shrink = shrink_part = -1;
    }
    if (g.shrink >= 0) {
        char w[200];
        shrink_gib = g.shrink_gib;
        shrink_keep = keep_ok(&DK.part[g.shrink], w, sizeof w);
    }
}

/* the tapped partition's options, under its row: use it for a role, shrink it (keeping its files or not) */
static void part_actions(lv_obj_t *parent) {
    char t[260], a[32], b[32];
    {
        const rb_dpart *p = &DK.part[bi_part];
        lv_obj_t *ac = column(box(parent, C_CARD2, 12), 10);   /* right under its row */
        lv_obj_set_size(ac, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(ac, 14, 0);
        lv_obj_set_style_border_width(ac, 2, 0);
        lv_obj_set_style_border_color(ac, lv_color_hex(0xa78bfa), 0);
        rb_human_size(p->bytes, a, sizeof a);
        snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", pname(p), a);
        text(ac, t, &lv_font_montserrat_28, C_TEXT);
        int sl = slot_of_part(bi_part);
        if (sl >= 0) {
            snprintf(t, sizeof t, "Planned as %s", ROLE[SL[sl].role]);
            lv_obj_t *eb = button(ac, t, C_CARD2, C_TEXT, 64);
            lv_obj_add_event_cb(eb, slot_open, LV_EVENT_CLICKED, (void *)(intptr_t)sl);
        } else if (bi_part != shrink_part) {
            lv_obj_t *ub = button(ac, LV_SYMBOL_OK "  Use it for a role", C_CARD2, C_TEXT, 64);
            lv_obj_add_event_cb(ub, slot_new, LV_EVENT_CLICKED, (void *)(intptr_t)bi_part);
        }
        char kwhy[200];
        bool kok = keep_ok(p, kwhy, sizeof kwhy);
        bool keep = kok && shrink_keep;
        uint64_t kmin = keep_min(p, keep);
        int maxg = p->bytes > kmin ? (int)((p->bytes - kmin) >> 30) : 0;
        if (sl < 0 && (maxg >= 1 || shrink_part == bi_part) && (shrink_part < 0 || shrink_part == bi_part)) {
            bool on = shrink_part == bi_part;
            if (on) {
                char hd[160];
                snprintf(hd, sizeof hd, "Shrinking keeps %s's files", pname(p));
                if (kok) choice_row(ac, keep, "Keep its files", kwhy, &shrink_keep, 1, plan_scr);
                else wrap_text(ac, kwhy, &lv_font_montserrat_20, C_MUTED);
                snprintf(hd, sizeof hd, "Everything in %s is erased; quicker", pname(p));
                choice_row(ac, !keep, "Erase it", hd, &shrink_keep, 0, plan_scr);
                if (maxg < 1) maxg = 1;
            }
            if (shrink_gib > maxg) shrink_gib = maxg;
            /* how much to shrink: what the new partitions still need beyond the free space, and the most it gives */
            uint64_t gaps = 0, newb = 0;
            for (int j = 0; j < DK.nparts; j++) if (DK.part[j].disk == p->disk && DK.part[j].gap) gaps += DK.part[j].bytes;
            for (int j = 0; j < nsl; j++)
                if (SL[j].src < 0 && SL[j].disk == p->disk) newb += slot_bytes(&SL[j]) + (1ull << 20);   /* + alignment */
            int need_gib = newb > gaps ? (int)((newb - gaps + (1ull << 30) - 1) >> 30) : 0;
            char nb_[32], gb_[32], km_[32];
            rb_human_size(newb, nb_, sizeof nb_);
            rb_human_size(gaps, gb_, sizeof gb_);
            rb_human_size(kmin, km_, sizeof km_);
            if (need_gib > 0)
                snprintf(t, sizeof t, "Needed: at least %d GiB. The new partitions take %s and the disk has %s free.",
                         need_gib, nb_, gb_);
            else if (newb)
                snprintf(t, sizeof t, "Needed: nothing. The %s free already holds the new partitions (%s).", gb_, nb_);
            else t[0] = 0;
            if (t[0]) wrap_text(ac, t, &lv_font_montserrat_20, need_gib > maxg ? C_RED : need_gib ? C_AMBER : C_GREEN);
            snprintf(t, sizeof t, "Most it can give: %d GiB (it keeps at least %s%s).", maxg, km_,
                     keep ? ": what it holds + 10% + 1 GiB" : "");
            wrap_text(ac, t, &lv_font_montserrat_20, C_MUTED);
            if (need_gib > maxg)
                wrap_text(ac, LV_SYMBOL_CLOSE "  Not enough here alone: make the new partitions smaller, or choose "
                          "another partition or disk.", &lv_font_montserrat_20, C_RED);
            else if (on && shrink_gib < need_gib)
                wrap_text(ac, LV_SYMBOL_WARNING "  Not enough yet: shrink it more.", &lv_font_montserrat_20, C_RED);
            lv_obj_t *zr = row(ac, 12);
            text(zr, on ? "Shrink by" : "Or shrink it to make room", &lv_font_montserrat_24, C_TEXT);
            spacer(zr);
            if (on) {
                int step = maxg > 16 ? 2 : 1;
                lv_obj_t *mi = small_button(zr, LV_SYMBOL_MINUS, shrink_gib - step >= 1 ? C_TEXT : C_MUTED);
                if (shrink_gib - step >= 1) on_pick(mi, plan_scr, &shrink_gib, shrink_gib - step);
                snprintf(t, sizeof t, "%d GiB", shrink_gib);
                text(zr, t, &lv_font_montserrat_28, C_ACCENT);
                lv_obj_t *pl = small_button(zr, LV_SYMBOL_PLUS, shrink_gib + step <= maxg ? C_TEXT : C_MUTED);
                if (shrink_gib + step <= maxg) on_pick(pl, plan_scr, &shrink_gib, shrink_gib + step);
                rb_human_size(p->bytes - ((uint64_t)shrink_gib << 30), b, sizeof b);
                snprintf(t, sizeof t, "%s %s " LV_SYMBOL_RIGHT " %s. The room goes to the plan; what you do not use "
                         "stays unallocated.", pname(p), a, b);
                wrap_text(ac, t, &lv_font_montserrat_20, C_MUTED);
                if (keep) {
                    char fs[16], u[32], m[32];
                    bool meta;
                    uint64_t used;
                    fsinfo(p, fs, sizeof fs, &meta, &used);
                    rb_human_size(kmin, m, sizeof m);
                    if (used) {
                        rb_human_size(used, u, sizeof u);
                        snprintf(t, sizeof t, "%s holds %s, so it keeps at least %s (room to grow included).",
                                 pname(p), u, m);
                    } else {
                        snprintf(t, sizeof t, "How full %s is is read after unlocking it. It keeps what it holds + 10%% "
                                 "+ 1 GiB; if the size chosen is below that, nothing is changed.", pname(p));
                    }
                    wrap_text(ac, t, &lv_font_montserrat_20, C_MUTED);
                }
                on_pick(button(ac, "Do not shrink it", C_CARD2, C_MUTED, 60), plan_scr, &shrink_part, -1);
            } else {
                on_pick(small_button(zr, "Shrink", C_ACCENT), plan_scr, &shrink_part, bi_part);
            }
        }
        if (shrink_part == bi_part && keep) {
            /* kept: how it is done, and what still matters */
            lv_obj_t *wc = box(ac, C_CARD, 0);
            lv_obj_set_size(wc, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(wc, LV_FLEX_FLOW_COLUMN);
            snprintf(t, sizeof t, LV_SYMBOL_OK "  %s's files are kept", pname(p));
            text(wc, t, &lv_font_montserrat_24, C_GREEN);
            for (int k = 0; k < nboots; k++) {
                const char *r = uses_role(BOOTS[k].id, p->name);
                if (r && !strcmp(r, "data")) {
                    snprintf(t, sizeof t, "%s keeps its apps and files, with less free space.", BOOTS[k].name);
                    wrap_text(wc, t, &lv_font_montserrat_20, C_TEXT);
                }
            }
            wrap_text(wc, LV_SYMBOL_WARNING "  Files are moved: keep the charger in and back them up first.",
                      &lv_font_montserrat_20, C_AMBER);
        }
        if ((shrink_part == bi_part && !keep) || sl >= 0) {
            /* what is lost */
            lv_obj_t *wc = box(ac, C_CARD, 0);
            lv_obj_set_size(wc, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(wc, LV_FLEX_FLOW_COLUMN);
            if (sl < 0 || SL[sl].act == 0) {
                snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Everything in %s is erased", pname(p));
                text(wc, t, &lv_font_montserrat_24, C_RED);
                for (int k = 0; k < nboots; k++) {
                    const char *r = uses_role(BOOTS[k].id, p->name);
                    if (!r) continue;
                    if (!strcmp(r, "sys")) snprintf(t, sizeof t, "%s is installed here: it will no longer start.",
                                                    BOOTS[k].name);
                    else if (sl >= 0) snprintf(t, sizeof t, "%s uses it too. Shrink it instead.", BOOTS[k].name);
                    else if (!strcmp(r, "data")) snprintf(t, sizeof t, "%s's apps and files here are erased.", BOOTS[k].name);
                    else snprintf(t, sizeof t, "%s uses it; it rebuilds what it needs.", BOOTS[k].name);
                    wrap_text(wc, t, &lv_font_montserrat_20, C_TEXT);
                }
            }
        }
    }
}
static void parts_pick_cards(lv_obj_t *lc, const char *title) {
    char t[260], a[32];
    /* existing partitions */
    text(lc, title, &lv_font_montserrat_24, C_TEXT);
    int small = 0;
    for (int i = 0; i < DK.nparts; i++) {
        const rb_dpart *p = &DK.part[i];
        if (p->disk != bi_disk || p->gap) continue;
        if (rb_hidden(p->name)) continue;   /* critical / do-not-touch: not even listed */
        const char *lk = locked_why(p);
        if (!bi_all && (p->bytes < (64ull << 20) || (lk && p->bytes < (256ull << 20)))) { small++; continue; }
        bool on = i == bi_part;
        lv_obj_t *r = row_box(lc, on ? C_CARD2 : C_CARD, 12, 12);
        lv_obj_set_style_pad_all(r, 10, 0);
        lv_obj_set_style_border_width(r, on ? 3 : 0, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(0xa78bfa), 0);
        lv_obj_t *dot = box(r, part_color(p, i), 4);
        lv_obj_set_size(dot, 14, 40);
        lv_obj_t *col = column(box(r, C_CARD, 0), 2);
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        rb_human_size(p->bytes, a, sizeof a);
        lv_obj_t *nr = row(col, 8);
        text(nr, pname(p), &lv_font_montserrat_24, lk ? C_MUTED : C_TEXT);
        spacer(nr);
        text(nr, a, &lv_font_montserrat_20, C_MUTED);
        const char *user = NULL;
        for (int k = 0; k < nboots && !user; k++) if (uses_role(BOOTS[k].id, p->name)) user = BOOTS[k].name;
        char fsd[32], fs[16];
        bool meta;
        uint64_t used;
        fsinfo(p, fs, sizeof fs, &meta, &used);
        snprintf(fsd, sizeof fsd, "%s%s", fs, meta ? ", encrypted" : "");
        int sl = slot_of_part(i);
        if (lk) snprintf(t, sizeof t, LV_SYMBOL_CLOSE " %s", lk);
        else if (sl >= 0) snprintf(t, sizeof t, "Planned: %s", ROLE[SL[sl].role]);
        else if (user) snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  used by %s", fsd, user);
        else snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", fsd, p->dev);
        wrap_text(col, t, &lv_font_montserrat_20, lk ? C_MUTED : sl >= 0 ? C_AMBER : user ? C_ACCENT : C_MUTED);
        if (!lk) on_pick(r, plan_scr, &bi_part, i);
        if (on) part_actions(lc);
    }
    if (small || bi_all) {
        snprintf(t, sizeof t, bi_all ? "Hide the small and locked ones" : "Show all (%d more: small or locked)", small);
        on_pick(button(lc, t, C_CARD2, C_MUTED, 60), plan_scr, &bi_all, !bi_all);
    }
}

static lv_obj_t *build_bi_disk(void) {
    lv_obj_t *s = scroll_screen("Edit partitions by hand", SCR_ADD_ROOM);
    plan_scr = SCR_BI_DISK;
    load_boots();
    rb_disks_load(&DK, live);
    if (!bi_disk_present(bi_disk)) bi_disk = 0;
    char t[260], a[32], b[32];

    lv_obj_t *dc = row(s, 10);
    const char *kinds[3] = {"Internal eMMC", "SD card", "USB drive"};
    for (int kind = 0; kind < 3; kind++) {
        int k = -1;
        for (int i = 0; i < DK.ndisks; i++) if (!strcmp(DK.disk[i].label, kinds[kind])) k = i;
        bool on = k == bi_disk;
        lv_obj_t *c = button(dc, kinds[kind], on ? C_ACCENT : C_CARD, k < 0 ? C_MUTED : on ? 0xffffff : C_TEXT, 60);
        lv_obj_set_flex_grow(c, 1);
        if (k >= 0 && !on) on_pick(c, SCR_BI_DISK, &bi_disk, k);
        else lv_obj_set_clickable(c, false);
    }
    if (!DK.ndisks) { wrap_text(card(s), "No disks found", &lv_font_montserrat_24, C_MUTED); return s; }
    if (bi_part >= 0 && (bi_part >= DK.nparts || DK.part[bi_part].disk != bi_disk)) bi_part = -1;

    /* the map */
    lv_obj_t *mc = card(s);
    rb_human_size(DK.disk[bi_disk].bytes, a, sizeof a);
    snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  /dev/block/%s", DK.disk[bi_disk].label, a,
             DK.disk[bi_disk].dev);
    text(mc, t, &lv_font_montserrat_24, C_TEXT);
    plan_from_zip();
    disk_map(mc, bi_disk, true);
    legend(mc);

    /* the plan on this disk */
    lv_obj_t *pc = card(s);
    snprintf(t, sizeof t, "Plan for \"%s\"", bi_name);
    text(pc, t, &lv_font_montserrat_28, C_TEXT);

    if (shrink_part >= 0 && shrink_part < DK.nparts && DK.part[shrink_part].disk == bi_disk) {
        const rb_dpart *p = &DK.part[shrink_part];
        rb_human_size(p->bytes, a, sizeof a);
        rb_human_size(p->bytes - ((uint64_t)shrink_gib << 30), b, sizeof b);
        snprintf(t, sizeof t, "Shrink %s %s " LV_SYMBOL_RIGHT " %s: %d GiB of room (%s)", pname(p), a, b,
                 shrink_gib, shrink_keeps() ? "its files are kept" : "it is erased");
        lv_obj_t *r = row_box(pc, C_CARD2, 12, 12);
        lv_obj_set_style_pad_all(r, 12, 0);
        lv_obj_t *w = wrap_text(r, t, &lv_font_montserrat_20, C_AMBER);
        lv_obj_set_flex_grow(w, 1);
        lv_obj_set_width(w, 1);
        on_pick(small_button(r, LV_SYMBOL_EDIT " Edit", C_ACCENT), plan_scr, &bi_part, shrink_part);
    }
    int here = 0;
    for (int i = 0; i < nsl; i++) {
        if (SL[i].disk != bi_disk) continue;
        here++;
        lv_obj_t *r = row_box(pc, C_CARD2, 12, 12);
        lv_obj_set_style_pad_all(r, 12, 0);
        lv_obj_t *rl = box(r, C_AMBER, 8);
        lv_obj_set_size(rl, 130, 36);
        lv_obj_center(text(rl, ROLE[SL[i].role], &lv_font_montserrat_20, 0x101010));
        slot_text(&SL[i], t, sizeof t);
        lv_obj_t *w = wrap_text(r, t, &lv_font_montserrat_20, C_TEXT);
        lv_obj_set_flex_grow(w, 1);
        lv_obj_set_width(w, 1);
        lv_obj_t *eb = small_button(r, LV_SYMBOL_EDIT " Edit", C_ACCENT);
        lv_obj_add_event_cb(eb, slot_open, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    uint64_t left = disk_left(bi_disk, -1);
    rb_human_size(left, a, sizeof a);
    snprintf(t, sizeof t, "Unallocated: %s", left ? a : "none");
    text(pc, t, &lv_font_montserrat_24, left ? C_GREEN : C_MUTED);
    if (left >= (1ull << 30)) {
        lv_obj_t *nb = button(pc, LV_SYMBOL_PLUS "  New partition in unallocated space", C_CARD2, C_TEXT, 68);
        lv_obj_add_event_cb(nb, slot_new, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    } else if (!here) {
        wrap_text(pc, "No unallocated space: tap a partition to shrink or use it.",
                  &lv_font_montserrat_20, C_MUTED);
    }

    parts_pick_cards(card(s), "Partitions on this disk");
    on_tap(button(s, LV_SYMBOL_OK "  Done", C_ACCENT, 0xffffff, 84), SCR_ADD_ROOM);
    return s;
}

/* ---- one partition of the plan: its role, size and filesystem ---- */
static void slot_keep(lv_event_t *e) {
    (void)e;
    if (ST.role == R_SWAP) ST.fs = 2;
    else if (ST.fs == 2) ST.fs = 0;
    if (sl_edit >= 0 && sl_edit < nsl) SL[sl_edit] = ST;
    else if (nsl < 8) SL[nsl++] = ST;
    bi_part = -1;
    lv_async_call(go_now, (void *)(intptr_t)plan_scr);
}
static void slot_remove(lv_event_t *e) {
    (void)e;
    if (sl_edit >= 0 && sl_edit < nsl) {
        for (int i = sl_edit; i < nsl - 1; i++) SL[i] = SL[i + 1];
        nsl--;
    }
    bi_part = -1;
    lv_async_call(go_now, (void *)(intptr_t)plan_scr);
}

static lv_obj_t *build_bi_slot(void) {
    lv_obj_t *s = scroll_screen("Partition for a role", plan_scr);
    rb_disks_load(&DK, live);
    char t[240], a[32];
    lv_obj_t *rc = card(s);
    snprintf(t, sizeof t, "What \"%s\" uses it for", bi_name);
    text(rc, t, &lv_font_montserrat_24, C_TEXT);
    for (int k = 0; k < 5 && KIND_ROLES[bi_kind][k] >= 0; k++) {
        int r = KIND_ROLES[bi_kind][k];
        bool taken = false;
        for (int i = 0; i < nsl; i++) if (i != sl_edit && SL[i].role == r && r != R_OTHER) taken = true;
        if (taken) continue;
        choice_row(rc, ST.role == r, ROLE[r], ROLE_HINT[r], &ST.role, r, SCR_BI_SLOT);
    }

    lv_obj_t *wc = card(s);
    text(wc, "Where", &lv_font_montserrat_24, C_TEXT);
    if (ST.src < 0) {
        uint64_t left = disk_left(ST.disk, sl_edit) >> 30;
        if (ST.gib > (int)left) ST.gib = (int)left;
        if (ST.gib < 1) ST.gib = 1;
        snprintf(t, sizeof t, "A new partition on the %s", DK.disk[ST.disk].label);
        text(wc, t, &lv_font_montserrat_20, C_MUTED);
        lv_obj_t *zr = row(wc, 12);
        text(zr, "Size", &lv_font_montserrat_24, C_TEXT);
        spacer(zr);
        lv_obj_t *mi = small_button(zr, LV_SYMBOL_MINUS, ST.gib > 1 ? C_TEXT : C_MUTED);
        if (ST.gib > 1) on_pick(mi, SCR_BI_SLOT, &ST.gib, ST.gib - 1);
        snprintf(t, sizeof t, "%d GiB", ST.gib);
        text(zr, t, &lv_font_montserrat_28, C_ACCENT);
        lv_obj_t *pl = small_button(zr, LV_SYMBOL_PLUS, ST.gib < (int)left ? C_TEXT : C_MUTED);
        if (ST.gib < (int)left) on_pick(pl, SCR_BI_SLOT, &ST.gib, ST.gib + 1);
        if (ST.gib < (int)left) {
            lv_obj_t *all = small_button(zr, "All", C_ACCENT);
            on_pick(all, SCR_BI_SLOT, &ST.gib, (int)left);
        }
        snprintf(t, sizeof t, "%d GiB stays unallocated", (int)left - ST.gib);
        text(wc, t, &lv_font_montserrat_20, C_GREEN);
    } else {
        const rb_dpart *p = &DK.part[ST.src];
        rb_human_size(p->bytes, a, sizeof a);
        snprintf(t, sizeof t, "%s on the %s  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  now %s", pname(p),
                 DK.disk[p->disk].label, a, p->fs);
        wrap_text(wc, t, &lv_font_montserrat_20, C_MUTED);
        bool usable = !strcmp(p->fs, "ext4") || !strcmp(p->fs, "f2fs") || !strcmp(p->fs, "empty") ||
                      (ST.role == R_SWAP && !strcmp(p->fs, "swap"));
        bool used = false;
        for (int k = 0; k < nboots; k++) used |= strcmp(BOOTS[k].id, "new") && uses_role(BOOTS[k].id, p->name);
        if (used) {   /* another system's partition (its system, data, firmware or cache): never formatted here */
            for (int k = 0; k < nboots; k++) {
                const char *r = uses_role(BOOTS[k].id, p->name);
                if (!r || !strcmp(BOOTS[k].id, "new")) continue;
                snprintf(t, sizeof t, LV_SYMBOL_CLOSE "  %s uses it (%s). Not formatted: choose another partition or "
                         "a new one.", BOOTS[k].name, !strcmp(r, "sys") ? "its system" : !strcmp(r, "data") ?
                         "its files; shrink it instead" : !strcmp(r, "fw") ? "firmware" : r);
                wrap_text(wc, t, &lv_font_montserrat_20, C_RED);
            }
        } else {
            if (ST.act == 1 && !usable) ST.act = 0;
            snprintf(t, sizeof t, "Everything in %s is erased", pname(p));
            choice_row(wc, ST.act == 0, "Format it", t, &ST.act, 0, SCR_BI_SLOT);
            if (usable) choice_row(wc, ST.act == 1, "Use it as it is", "Nothing is erased", &ST.act, 1, SCR_BI_SLOT);
        }
    }
    if (slot_super(&ST))
        wrap_text(wc, "Holds the zip's system partitions, like super.", &lv_font_montserrat_20, C_MUTED);
    else if (ST.role != R_SWAP && !(ST.src >= 0 && ST.act == 1)) {
        lv_obj_t *fr = row(wc, 10);
        text(fr, "Filesystem", &lv_font_montserrat_24, C_TEXT);
        spacer(fr);
        if (ST.fs > 1) ST.fs = 0;
        for (int k = 0; k < 2; k++) {
            lv_obj_t *fb = button(fr, FSN[k], k == ST.fs ? C_ACCENT : C_CARD2, k == ST.fs ? 0xffffff : C_TEXT, 56);
            lv_obj_set_width(fb, 110);
            on_pick(fb, SCR_BI_SLOT, &ST.fs, k);
        }
    }
    bool taken = false;
    for (int k = 0; ST.src >= 0 && ST.src < DK.nparts && k < nboots; k++)
        taken |= strcmp(BOOTS[k].id, "new") && uses_role(BOOTS[k].id, DK.part[ST.src].name);
    if (ST.src >= 0)   /* renaming would break any system that finds it by name */
        snprintf(t, sizeof t, "Keeps its name, %s.", pname(&DK.part[ST.src]));
    else {
        int n = plan_num();
        switch (ST.role) {   /* as plan_write names it */
        case R_SYSTEM: snprintf(t, sizeof t, "Named super%d on the disk.", n); break;
        case R_DATA: snprintf(t, sizeof t, "Named data%d on the disk.", n); break;
        case R_META: snprintf(t, sizeof t, "Named md%d on the disk.", n); break;
        case R_CACHE: snprintf(t, sizeof t, "Named cache%d on the disk.", n); break;
        default: snprintf(t, sizeof t, "Named part%d_<number> on the disk.", n); break;
        }
    }
    wrap_text(wc, t, &lv_font_montserrat_20, C_MUTED);

    lv_obj_t *br = row(s, 12);
    lv_obj_t *kb = button(br, LV_SYMBOL_OK "  Keep", taken ? C_CARD2 : C_ACCENT, taken ? C_MUTED : 0xffffff, 80);
    lv_obj_set_flex_grow(kb, 1);
    if (!taken) lv_obj_add_event_cb(kb, slot_keep, LV_EVENT_CLICKED, NULL);
    if (sl_edit >= 0 && sl_edit < nsl) {
        lv_obj_t *rb = button(br, LV_SYMBOL_TRASH "  Remove", C_CARD, C_RED, 80);
        lv_obj_set_flex_grow(rb, 1);
        lv_obj_add_event_cb(rb, slot_remove, LV_EVENT_CLICKED, NULL);
    }
    return s;
}

/* What the zip queued in Install needs, read from the zip itself (read-only, on the phone): an Android zip's
 * dynamic_partitions_op_list sizes every system partition it creates (the zip decides those sizes); *sys gets that
 * total. Any other zip: its unpacked size. 0 when it cannot be read (previews). */
static uint64_t zip_need(char *how, int hl, uint64_t *sysp) {
    how[0] = 0;
    if (sysp) *sysp = 0;
    if (!live) {   /* the preview reads no package: an Android one with a 3.1 GiB system stands in (as in Install) */
        snprintf(how, hl, "Its system: 3.1 GiB, plus room for your apps and files");
        if (sysp) *sysp = 3100ull << 20;
        return 3100ull << 20;
    }
    files_enter();
    const rb_entry *e = chosen("zip");
    if (!e || strchr(cwd, '\'') || strchr(e->name, '\'')) return 0;
    static char last[300];
    static uint64_t last_need, last_sys;
    static char last_how[200];
    char path[300], cmd[800], line[160];
    snprintf(path, sizeof path, "%s/%s", cwd, e->name);
    static uint64_t last_legacy;
    if (!strcmp(path, last)) {
        snprintf(how, hl, "%s", last_how);
        if (sysp) *sysp = last_sys;
        zip_legacy_sys = last_legacy;
        return last_need;
    }
    uint64_t sys = 0;
    zip_legacy_sys = 0;
    int parts = 0;
    if (rb_ostype_of_name(e->name) >= 0) {   /* a set of .tar.xz archives in this folder: their unpacked size */
        snprintf(cmd, sizeof cmd, "cd '%s' && for f in ubports-*.tar.xz '%s'; do [ -f \"$f\" ] && /rb/bin/xz --robot -l \"$f\"; done "
                 "2>/dev/null | awk '$1==\"file\" {s+=$5} END {print s+0}'", cwd, e->name);
        FILE *x = popen(cmd, "r");
        unsigned long long tot = 0;
        if (x && fgets(line, sizeof line, x)) sscanf(line, "%llu", &tot);
        if (x) pclose(x);
        char sb[32];
        rb_human_size(tot, sb, sizeof sb);
        snprintf(how, hl, "Unpacked: %s (the system and its Android image)", sb);
        snprintf(last, sizeof last, "%s", path);
        snprintf(last_how, sizeof last_how, "%s", how);
        last_need = tot; last_sys = 0;
        return tot;
    }
    snprintf(cmd, sizeof cmd, "unzip -p '%s' dynamic_partitions_op_list 2>/dev/null", path);
    FILE *f = popen(cmd, "r");
    while (f && fgets(line, sizeof line, f)) {
        char nm[40];
        unsigned long long b;
        if (sscanf(line, "resize %39s %llu", nm, &b) == 2) { sys += b; parts++; }
    }
    if (f) pclose(f);
    uint64_t need = 0;
    char sb[32];
    if (sys) {
        need = sys + (2ull << 30);
        rb_human_size(sys, sb, sizeof sb);
        snprintf(how, hl, "%d system partitions, %s (sizes set by the zip); its userdata needs at least 2 GiB", parts, sb);
    } else {
        snprintf(cmd, sizeof cmd, "unzip -l '%s' 2>/dev/null | tail -1", path);
        f = popen(cmd, "r");
        unsigned long long tot = 0;
        if (f && fgets(line, sizeof line, f)) sscanf(line, "%llu", &tot);
        if (f) pclose(f);
        need = tot;
        rb_human_size(tot, sb, sizeof sb);
        if (tot) snprintf(how, hl, "Unpacked size of the zip: %s", sb);
        /* an older Android zip: system as a block image. The partition it expects reaches the highest block any
         * command of its transfer list touches (erase, new, zero, move...: ranges "n,a,b,c,d", ends b, d...);
         * line 2 counts only the blocks written, less than that */
        snprintf(cmd, sizeof cmd, "unzip -p '%s' system.transfer.list 2>/dev/null | awk 'NR>4 {for (f = 2; f <= NF; "
                 "f++) if ($f ~ /^[0-9]+,[0-9,]+$/) {n = split($f, a, \",\"); for (i = 3; i <= n; i += 2) if (a[i] + 0 > m)"
                 " m = a[i] + 0}} END {print m + 0}'", path);
        f = popen(cmd, "r");
        unsigned long long blk = 0;
        if (f && fgets(line, sizeof line, f)) sscanf(line, "%llu", &blk);
        if (f) pclose(f);
        if (blk) {
            zip_legacy_sys = blk * 4096;
            need = zip_legacy_sys + (2ull << 30);
            rb_human_size(zip_legacy_sys, sb, sizeof sb);
            snprintf(how, hl, "An Android system of %s (one image); its userdata needs at least 2 GiB", sb);
        }
    }
    last_legacy = zip_legacy_sys;
    snprintf(last, sizeof last, "%s", path);
    snprintf(last_how, sizeof last_how, "%s", how);
    last_need = need;
    last_sys = sys;
    if (sysp) *sysp = sys;
    return need;
}

/* ---- What the zip writes, read from its own install script (updater-script), on the phone, read-only ----
 *   block_image_update(map_partition("X"), ...)        X: a partition inside super; size from the op list
 *   package_extract_file("F.img", "/dev/block/.../P")  F.img written to partition P; size from the zip's listing
 * Each one has a checkbox, ticked by default. Where it goes depends on the target: an update writes the system's own
 * partitions; a new boot item gets them in its own planned partitions, and its boot image is kept for the menu. */
typedef struct { char name[32], file[48], part[32], fs[12]; bool logical, files, never; uint64_t bytes; } zip_write;
static zip_write ZW[16];
static int nzw;
static bool zw_off[16];
static char zw_zip[300];

static void zip_writes_load(void) {
    files_enter();
    const rb_entry *e = chosen("zip");
    char path[300], cmd[400], line[400];
    if (!live || !e || strchr(cwd, '\'') || strchr(e->name, '\'')) { nzw = 0; zw_zip[0] = 0; return; }
    snprintf(path, sizeof path, "%s/%s", cwd, e->name);
    if (!strcmp(path, zw_zip)) return;
    snprintf(zw_zip, sizeof zw_zip, "%s", path);
    nzw = 0;
    memset(zw_off, 0, sizeof zw_off);
    if (rb_ostype_of_name(e->name) >= 0) {   /* a system image set: its layout is fixed (system/, data/, partitions/) */
        char how[200];
        uint64_t need = zip_need(how, sizeof how, NULL);
        zip_write t[4] = {{.name = "system", .part = "system", .fs = "ext4", .files = true, .bytes = need},
                          {.name = "userdata", .part = "userdata", .fs = "ext4", .files = true},
                          {.name = "boot", .file = "partitions/boot.img", .part = "boot"},
                          {.name = "recovery", .file = "partitions/recovery.img", .part = "recovery", .never = true}};
        memcpy(ZW, t, sizeof t);
        nzw = 4;
        zw_off[3] = true;
        return;
    }
    snprintf(cmd, sizeof cmd, "unzip -p '%s' META-INF/com/google/android/updater-script 2>/dev/null", path);
    FILE *f = popen(cmd, "r");
    while (f && fgets(line, sizeof line, f) && nzw < 16) {
        char *p;
        zip_write w;
        memset(&w, 0, sizeof w);
        static const char BIU[] = "block_image_update(map_partition(\"", PEF[] = "package_extract_file(\"",
                          BIO[] = "block_image_update(\"/dev/block/";
        if ((p = strstr(line, BIU)) && sscanf(p + strlen(BIU), "%31[^\"]", w.name) == 1) {
            w.logical = true;
            snprintf(w.part, sizeof w.part, "%s", w.name);
        } else if ((p = strstr(line, BIO))) {   /* an older zip: one partition as a block image */
            char dev[96];
            if (sscanf(p + strlen("block_image_update(\""), "%95[^\"]", dev) != 1) continue;
            snprintf(w.part, sizeof w.part, "%s", strrchr(dev, '/') + 1);
            snprintf(w.name, sizeof w.name, "%s", w.part);
            w.bytes = !strcmp(w.part, "system") ? zip_legacy_sys : 0;
        } else if ((p = strstr(line, PEF)) && strstr(p, "/dev/block/") &&
                   sscanf(p + strlen(PEF), "%47[^\"]", w.file) == 1) {
            char dev[96];
            if (sscanf(strstr(p, "/dev/block/"), "%95[^\"]", dev) != 1) continue;
            snprintf(w.part, sizeof w.part, "%s", strrchr(dev, '/') + 1);
            snprintf(w.name, sizeof w.name, "%s", w.part);
        } else if ((p = strstr(line, "mount(\"")) && strstr(p, "/dev/block/") && strstr(p, "by-name/")) {
            char dev[96];   /* mount("ext4", "EMMC", "/dev/block/.../userdata", "/data"): files are written into it */
            if (sscanf(strstr(p, "/dev/block/"), "%95[^\"]", dev) != 1) continue;
            snprintf(w.part, sizeof w.part, "%s", strrchr(dev, '/') + 1);
            snprintf(w.name, sizeof w.name, "%s", w.part);
            sscanf(p + 7, "%11[^\"]", w.fs);   /* the filesystem the script expects there */
            w.files = true;
            if (!strcmp(w.part, "system")) continue;   /* mounted to read, by most installers */
        } else continue;
        bool dup = false;
        for (int i = 0; i < nzw; i++) dup |= !strcmp(ZW[i].name, w.name);
        if (!dup) ZW[nzw++] = w;
    }
    if (f) pclose(f);
    /* sizes: the op list for partitions inside super, the zip's listing for image files */
    snprintf(cmd, sizeof cmd, "unzip -p '%s' dynamic_partitions_op_list 2>/dev/null; unzip -l '%s' 2>/dev/null", path,
             path);
    f = popen(cmd, "r");
    while (f && fgets(line, sizeof line, f)) {
        char nm[64];
        unsigned long long b;
        if (sscanf(line, "resize %63s %llu", nm, &b) == 2) {
            for (int i = 0; i < nzw; i++) if (ZW[i].logical && !strcmp(ZW[i].name, nm)) ZW[i].bytes = b;
        } else if (sscanf(line, " %llu %*s %*s %63s", &b, nm) == 2) {
            for (int i = 0; i < nzw; i++) if (!ZW[i].logical && !strcmp(ZW[i].file, nm)) ZW[i].bytes = b;
        }
    }
    if (f) pclose(f);
}

/* the unticked partitions (not inside super), space separated */
static void zip_skipped(char *out, size_t len) {
    size_t l = 0;
    out[0] = 0;
    for (int i = 0; i < nzw && l < len; i++)
        if (zw_off[i] && !ZW[i].logical) l += snprintf(out + l, len - l, "%s%s", l ? " " : "", ZW[i].part);
}
static void zw_toggle_redraw(lv_event_t *e) { (void)e; lv_async_call(go_now, (void *)(intptr_t)current); }
static void zw_toggle(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    zw_off[i] = !lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    lv_async_call(go_now, (void *)(intptr_t)current);
}
/* a new disk for the new boot item: its plan starts again from the zip */
static void zw_disk(lv_event_t *e) {
    bi_disk = (int)(intptr_t)lv_event_get_user_data(e);
    nsl = 0;
    shrink_part = -1;
    don_reset();
    plan_from_zip_done = false;
    lv_async_call(go_now, (void *)(intptr_t)current);
}

static bool zw_no_where;   /* Install's Room step: the disk is drawn there already */
static void zip_writes_card(lv_obj_t *s, bool multiboot, const boot_entry *target) {
    char t[300], a[32];
    rb_disks_load(&DK, live);
    if (multiboot && !zw_no_where) {
        lv_obj_t *mc = card(s);
        text(mc, "Where the new system goes", &lv_font_montserrat_24, C_TEXT);
        if (!rb_in_boot()) {
            wrap_text(mc, LV_SYMBOL_WARNING "  Multi-boot needs RobustBoot in boot first; installing it breaks "
                          "nothing.", &lv_font_montserrat_20, C_AMBER);
            on_tap(button(mc, LV_SYMBOL_DOWNLOAD "  Install RobustBoot to boot", C_CARD2, C_ACCENT, 64), SCR_RB_INSTALL);
        }
        if (!bi_disk_present(bi_disk)) bi_disk = 0;
        lv_obj_t *dr = row(mc, 10);
        const char *kinds[3] = {"Internal eMMC", "SD card", "USB drive"}, *shown[3] = {"eMMC", "SD card", "USB"};
        const char *icons[3] = {LV_SYMBOL_DRIVE, LV_SYMBOL_SD_CARD, LV_SYMBOL_USB};
        for (int kd = 0; kd < 3; kd++) {   /* a picture per disk: what it is, its size, its unallocated room */
            int k = -1;
            for (int i = 0; i < DK.ndisks; i++) if (!strcmp(DK.disk[i].label, kinds[kd])) k = i;
            bool on = k == bi_disk;
            lv_obj_t *c = box(dr, C_CARD2, 14);
            lv_obj_set_size(c, 1, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(c, 1);
            lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_all(c, 10, 0);
            lv_obj_set_style_pad_row(c, 4, 0);
            lv_obj_set_style_border_width(c, on ? 3 : 0, 0);
            lv_obj_set_style_border_color(c, lv_color_hex(C_ACCENT), 0);
            text(c, icons[kd], &lv_font_montserrat_36, k < 0 ? C_LOCKED : on ? C_ACCENT : C_TEXT);
            text(c, shown[kd], &lv_font_montserrat_20, k < 0 ? C_MUTED : C_TEXT);
            if (k >= 0) {
                rb_human_size(DK.disk[k].bytes, a, sizeof a);
                text(c, a, &lv_font_montserrat_16, C_MUTED);
            } else text(c, "not there", &lv_font_montserrat_16, C_MUTED);
            if (k >= 0 && !on) {
                lv_obj_set_clickable(c, true);
                lv_obj_add_event_cb(c, zw_disk, LV_EVENT_CLICKED, (void *)(intptr_t)k);
            }
        }
        plan_from_zip();
        disk_map(mc, bi_disk, false);   /* the disk as it is, with the new system's partitions in amber */
        legend(mc);
        snprintf(t, sizeof t, "\"%s\": ", bi_name);
        bi_where(t + strlen(t), sizeof t - strlen(t));
        wrap_text(mc, t, &lv_font_montserrat_20, C_MUTED);
        if (!nsl && suggest_need_gib) {
            rb_human_size(DK.disk[bi_disk].bytes, a, sizeof a);
            snprintf(t, sizeof t, LV_SYMBOL_WARNING "  The zip needs at least %d GiB (its system + 2 GiB of userdata); "
                     "the %s is %s and none of it can be freed. Choose another disk.", suggest_need_gib,
                     DK.disk[bi_disk].label, a);
            wrap_text(mc, t, &lv_font_montserrat_20, C_AMBER);
        } else if (shrink_part >= 0 && shrink_part < DK.nparts && DK.part[shrink_part].disk == bi_disk) {
            char w[200];
            bool kp = shrink_keep && keep_ok(&DK.part[shrink_part], w, sizeof w);
            snprintf(t, sizeof t, "%s  Room made by shrinking %s by %d GiB: %s", kp ? LV_SYMBOL_OK : LV_SYMBOL_WARNING,
                     pname(&DK.part[shrink_part]), shrink_gib, kp ? "its files are kept" :
                     "its contents are erased");
            wrap_text(mc, t, &lv_font_montserrat_20, kp ? C_GREEN : C_RED);
        }
        on_pick(button(mc, LV_SYMBOL_EDIT "  Choose the disk and make room", C_CARD2, C_TEXT, 60), SCR_ADD_DISK,
                &add_back, SCR_INSTALL);
    }

    lv_obj_t *c = card(s);
    text(c, "What the zip writes", &lv_font_montserrat_28, C_TEXT);
    zip_writes_load();
    if (!nzw) {
        if (live) wrap_text(c, "Choose a zip first.", &lv_font_montserrat_20, C_MUTED);
        return;
    }
    int sys_slot = -1;
    for (int i = 0; i < nsl; i++) if (SL[i].role == R_SYSTEM || SL[i].role == R_ROOT) sys_slot = i;
    char lab[40], *q = lab;
    for (const char *ch = bi_name; *ch && q < lab + 20; ch++)
        *q++ = (*ch >= 'a' && *ch <= 'z') || (*ch >= '0' && *ch <= '9') ? *ch : (*ch >= 'A' && *ch <= 'Z') ? (char)(*ch + 32) : '-';
    *q = 0;
    for (int i = 0; i < nzw; i++) {
        const zip_write *w = &ZW[i];
        lv_obj_t *r = row_box(c, C_CARD2, 12, 12);
        lv_obj_set_style_pad_all(r, 12, 0);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_t *cb = lv_checkbox_create(r);
        lv_checkbox_set_text(cb, "");
        if (w->logical) zw_off[i] = false;   /* inside super: the zip writes them together, none can be left out */
        if (w->never) zw_off[i] = true;      /* before RobustBoot in the chain (its recovery): never written */
        if (!zw_off[i]) lv_obj_add_state(cb, LV_STATE_CHECKED);
        if (w->logical || w->never) lv_obj_add_state(cb, LV_STATE_DISABLED);
        else lv_obj_add_event_cb(cb, zw_toggle, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
        lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        lv_obj_t *hr = row(col, 8);
        text(hr, w->name, &lv_font_montserrat_24, zw_off[i] ? C_MUTED : C_TEXT);
        spacer(hr);
        rb_human_size(w->bytes, a, sizeof a);
        text(hr, w->bytes ? a : "", &lv_font_montserrat_20, C_MUTED);
        bool is_boot = !w->logical && !strcmp(w->part, "boot");
        if (w->never) snprintf(t, sizeof t, "Never written: RobustBoot stays the recovery");
        else if (zw_off[i]) snprintf(t, sizeof t, "Skipped");
        else if (multiboot && w->logical)
            snprintf(t, sizeof t, sys_slot >= 0 ? "Inside rb-%s-system, its own super (%s)" :
                     "No system partition planned yet", lab, sys_slot >= 0 ? DK.disk[SL[sys_slot].disk].label : "");
        else if (multiboot && is_boot) snprintf(t, sizeof t, "Kept as a file for the boot menu (the boot partition is "
                                                "not touched)");
        else if (multiboot) snprintf(t, sizeof t, "Not written: %s belongs to the system in boot", w->part);
        else if (w->logical) snprintf(t, sizeof t, "Inside super, replacing %s's %s", target ? target->name : "its",
                                      w->name);
        else if (is_boot && rb_in_boot()) snprintf(t, sizeof t, "Into the boot menu as %s's boot image; RobustBoot "
                                                   "stays in boot", target ? target->name : "its");
        else {
            const char *to = w->part;   /* the overlay onto the target's own partitions (fit card) */
            for (int m = 0; m < IP.nmap; m++) if (!strcmp(IP.mfrom[m], w->part)) to = IP.mto[m];
            if (IP.zk == ZK_UT && w->files) to = !strcmp(w->part, "system") ? IP.sys : IP.data;
            if (!to[0]) to = "a new";
            bool um = false;
            for (int m = 0; m < IP.nunm; m++) um |= !strcmp(IP.unm[m], w->part);
            if (IP.repart && !is_boot) snprintf(t, sizeof t, "Into %s's remade partitions", target ? target->name : "its");
            else if (um) snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Unmatched: %s has no %s partition",
                                  target ? target->name : "it", w->part);
            else if (is_boot && target && item_own_parts(target->id))
                snprintf(t, sizeof t, "Kept as %s's boot image for the boot menu", target->name);
            else snprintf(t, sizeof t, "Written to the %s partition", to);
        }
        wrap_text(col, t, &lv_font_montserrat_20, zw_off[i] ? C_MUTED : multiboot ? C_ACCENT :
                  strstr(t, "Unmatched") ? C_AMBER : C_TEXT);
    }
    if (multiboot && !zw_no_where) {
        for (int i = 0; i < nsl; i++) if (SL[i].role == R_DATA || SL[i].role == R_HOME) {
            rb_human_size(slot_bytes(&SL[i]), a, sizeof a);
            snprintf(t, sizeof t, "Also made: its %s, %s, empty", ROLE[SL[i].role], a);
            wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
        }
    }
    /* what unticking costs */
    for (int i = 0; i < nzw; i++) {
        if (!zw_off[i]) continue;
        const zip_write *w = &ZW[i];
        if (!strcmp(w->part, "boot"))
            snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Without boot: the old kernel stays%s; a new system may not "
                     "start with it.", multiboot ? " (none, for a new system: it cannot start)" : "");
        else if (multiboot)
            snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Without %s: the new system has none and may not start.", w->name);
        else
            snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Without %s: the old %s stays; mixing versions can stop the "
                     "system from starting.", w->name, w->name);
        wrap_text(c, t, &lv_font_montserrat_20, C_AMBER);
    }
}

/* ---- Install: where to, as pictures, and how the zip fits there ---- */
static bool zip_chosen_now(void) { files_enter(); return chosen("zip") != NULL; }
static uint64_t item_role_bytes(const char *id, const char *role) {   /* its partitions with that role, together */
    uint64_t t = 0;
    for (int i = 0; i < DK.nparts; i++) {
        const char *r = DK.part[i].gap ? NULL : uses_role(id, DK.part[i].name);
        if (r && !strcmp(r, role)) t += DK.part[i].bytes;
    }
    return t;
}
/* one bar: what the zip needs against the room it gets */
static void fit_bar(lv_obj_t *c, const char *what, uint64_t need, uint64_t room, uint32_t col) {
    char a[32], b[32], t[200];
    lv_obj_t *hr = row(c, 8);
    text(hr, what, &lv_font_montserrat_20, C_TEXT);
    spacer(hr);
    rb_human_size(need, a, sizeof a);
    rb_human_size(room, b, sizeof b);
    bool fits = need <= room;
    snprintf(t, sizeof t, room ? "%s of %s" : "%s", a, b);
    text(hr, t, &lv_font_montserrat_20, fits ? C_MUTED : C_RED);
    lv_obj_t *bg = box(c, C_BG, 6);
    lv_obj_set_size(bg, LV_PCT(100), 22);
    lv_obj_set_style_pad_all(bg, 0, 0);
    lv_obj_set_style_clip_corner(bg, true, 0);
    int pct = room ? (int)(need * 100 / room) : 100;
    lv_obj_t *f = box(bg, fits ? col : C_RED, 0);
    lv_obj_set_size(f, LV_PCT(pct > 100 ? 100 : pct < 2 ? 2 : pct), LV_PCT(100));
}
/* ---- Installing into a system that exists: an update (same kind) or a replacement (another OS) ----
 * Only the partitions that system alone uses are written (its system, data, metadata); shared ones (firmware, a
 * cache two systems use) and the critical ones never. The zip's needs are checked against those partitions first. */
static int zip_kind(uint64_t sys) {
    zk_init();
    if (sys) return ZK_ANDROID;   /* it states its system partitions' sizes */
    if (!live) return ZK_HYBRIS;
    files_enter();
    const rb_entry *e = chosen("zip");
    if (!e || strchr(cwd, '\'') || strchr(e->name, '\'')) return ZK_OTHER;
    int k = rb_ostype_of_name(e->name);
    if (k >= 0) return k;
    static char last[300];
    static int lastk;
    char path[300], cmd[400];
    snprintf(path, sizeof path, "%s/%s", cwd, e->name);
    if (!strcmp(path, last)) return lastk;
    const rb_ostype *T;
    lastk = ZK_OTHER;
    for (int i = 0; i < rb_ostypes(&T) && lastk == ZK_OTHER; i++) {   /* zip:<member> */
        if (T[i].by_file) continue;
        snprintf(cmd, sizeof cmd, "unzip -l '%s' 2>/dev/null | grep -q ' %s$'", path, T[i].match);
        if (system(cmd) == 0) lastk = i;
    }
    snprintf(last, sizeof last, "%s", path);
    return lastk;
}
/* the partition only this item uses for a role (the largest, for a system in two partitions); its size */
static uint64_t own_part(const char *id, const char *role, char *out, size_t len) {
    uint64_t best = 0;
    out[0] = 0;
    for (int i = 0; i < DK.nparts; i++) {
        const rb_dpart *p = &DK.part[i];
        const char *r = p->gap ? NULL : uses_role(id, p->name);
        int first;
        if (!r || strcmp(r, role) || rb_hidden(p->name) || part_users(p->name, &first) != 1) continue;
        if (p->bytes > best) { best = p->bytes; snprintf(out, len, "%s", p->name); }
    }
    return best;
}
static const char *part_fs_of(const char *name) {
    for (int i = 0; i < DK.nparts; i++) if (!strcmp(DK.part[i].name, name)) return DK.part[i].fs;
    return "";
}
/* the target's partition for one the zip names: the same name if the target uses it, else the same role */
static bool overlay_to(const char *id, const char *zp, char *out, size_t len) {
    for (int i = 0; i < DK.nparts; i++)
        if (!DK.part[i].gap && !strcmp(DK.part[i].name, zp) && uses_role(id, zp)) { snprintf(out, len, "%s", zp); return true; }
    const char *role = !strcmp(zp, "userdata") || !strcmp(zp, "data") ? "data" : !strcmp(zp, "system") ? "sys" :
                       !strcmp(zp, "metadata") || !strcmp(zp, "oem") ? "meta" : !strcmp(zp, "cache") ? "cache" : NULL;
    if (!role) return false;
    return own_part(id, role, out, len) > 0 || role_part(id, role, out, len);
}
static uint64_t part_bytes_of(const char *name) {
    for (int i = 0; i < DK.nparts; i++) if (!strcmp(DK.part[i].name, name)) return DK.part[i].bytes;
    return 0;
}
static void inst_plan_make(inst_plan *P, int target) {
    char how[200];
    const uint64_t G = 1ull << 30, MB = 1ull << 20;
    memset(P, 0, sizeof *P);
    rb_disks_load(&DK, live);
    zip_writes_load();
    uint64_t sys = 0, need = zip_need(how, sizeof how, &sys);
    if (!live) { sys = 3100ull << 20; need = sys + (2ull << 30); }
    P->zk = zip_kind(sys);
    const boot_entry *b = &BOOTS[target];
    P->replace = !zk_same(P->zk, b->kind);
    bool own = item_own_parts(b->id);
    P->own = own;
    const rb_ostype *T;
    rb_ostypes(&T);
    P->bootpart = !rb_in_boot() && !own;
    P->ok = true;
    /* the data partition the zip mounts, and the filesystem it expects there (for "Format data first") */
    for (int i = 0; i < nzw; i++)
        if (ZW[i].files && (!strcmp(ZW[i].part, "userdata") || !strcmp(ZW[i].part, "data")))
            snprintf(P->datafs, sizeof P->datafs, "%s", ZW[i].fs);
    if (P->zk == ZK_UT) {
        /* a system image: one ext4 system partition (made fresh, unpacked into) and an ext4 data partition */
        P->cmd = T[P->zk].installer;
        snprintf(P->datafs, sizeof P->datafs, "%s", T[P->zk].data_fs);
        P->need_sys = need + need / 10 > T[P->zk].sys_mib * MB ? need + need / 10 : T[P->zk].sys_mib * MB;
        P->need_data = T[P->zk].data_mib * MB;
        if (own) {
            P->room_sys = own_part(b->id, "sys", P->sys, sizeof P->sys);
            P->room_data = own_part(b->id, "data", P->data, sizeof P->data);
        } else {   /* the phone's own system and userdata */
            role_part(b->id, "sys", P->sys, sizeof P->sys);
            role_part(b->id, "data", P->data, sizeof P->data);
            P->room_sys = part_bytes_of(P->sys);
            P->room_data = part_bytes_of(P->data);
        }
        if (P->sys[0] && P->data[0] && P->room_sys >= P->need_sys && P->room_data >= P->need_data) return;
        if (!own) {
            P->ok = false;
            snprintf(P->why, sizeof P->why, "It needs %llu MiB of system and %llu MiB of data; %s has %s %llu MiB and "
                     "%s %llu MiB.", (unsigned long long)(P->need_sys / MB), (unsigned long long)(P->need_data / MB),
                     b->name, P->sys, (unsigned long long)(P->room_sys / MB), P->data,
                     (unsigned long long)(P->room_data / MB));
            return;
        }
        P->sys[0] = P->data[0] = 0;
    } else if (!own) {
        /* the phone's own partitions (the system the phone starts): the zip runs as TWRP runs it, on the real ones */
        P->cmd = "install";
        P->room_sys = item_role_bytes(b->id, "sys");
        snprintf(P->sys, sizeof P->sys, "super");
        role_part(b->id, "data", P->data, sizeof P->data);
        P->room_data = part_bytes_of(P->data);
        P->need_sys = sys;
        if (sys > P->room_sys) { P->ok = false; snprintf(P->why, sizeof P->why, "Its system partitions need %llu MiB; "
                                 "%s's super holds %llu MiB.", (unsigned long long)(sys / MB), b->name,
                                 (unsigned long long)(P->room_sys / MB)); }
        if (P->zk == ZK_HYBRIS) { P->need_data = need * 4; P->need_sys = 0; }
        if (P->need_data && P->need_data > P->room_data) { P->ok = false; snprintf(P->why, sizeof P->why, "It needs about "
                "%llu MiB in %s, which holds %llu MiB.", (unsigned long long)(P->need_data / MB), P->data,
                (unsigned long long)(P->room_data / MB)); }
        for (int i = 0; i < nzw; i++) {   /* each image it writes must fit its partition */
            if (zw_off[i] || ZW[i].logical || ZW[i].files || !ZW[i].bytes) continue;
            uint64_t pb = part_bytes_of(ZW[i].part);
            if (pb && ZW[i].bytes > pb) { P->ok = false; snprintf(P->why, sizeof P->why, "%s's image is %llu MiB; the "
                                          "partition holds %llu MiB.", ZW[i].name, (unsigned long long)(ZW[i].bytes / MB),
                                          (unsigned long long)(pb / MB)); }
        }
        if (P->zk == ZK_HYBRIS && strcmp(part_fs_of("system"), "ext4"))
            snprintf(P->warn, sizeof P->warn, "It runs on an Android base system in the system partition (an ext4 "
                     "image the zip does not carry): without it, it installs but does not start.");
        return;
    }
    /* a system in partitions of its own */
    if (P->zk == ZK_UT) goto repartition;
    P->cmd = P->zk == ZK_ANDROID ? "install-item" : "install-zip";
    P->need_sys = P->zk == ZK_ANDROID ? sys : 0;
    P->need_data = P->zk == ZK_ANDROID ? 2 * G : P->zk == ZK_HYBRIS ? need * 4 : 0;
    P->need_meta = P->zk == ZK_ANDROID ? 16 * MB : 0;
    P->room_sys = own_part(b->id, "sys", P->sys, sizeof P->sys);
    P->room_data = own_part(b->id, "data", P->data, sizeof P->data);
    P->room_meta = own_part(b->id, "meta", P->meta, sizeof P->meta);
    bool same = P->sys[0] && P->data[0] && (!P->need_meta || P->meta[0]) && P->room_sys >= P->need_sys &&
                P->room_data >= P->need_data && P->room_meta >= P->need_meta;
    if (P->zk != ZK_ANDROID) {   /* the overlay: each partition the zip names onto the target's */
        for (int i = 0; i < nzw && P->nmap < 16; i++) {
            if (ZW[i].logical || !strcmp(ZW[i].part, "boot")) continue;
            char to[40];
            if (zw_off[i]) snprintf(to, sizeof to, "@skip");
            else if (!overlay_to(b->id, ZW[i].part, to, sizeof to)) {   /* unmatched */
                if (P->nunm < 8) snprintf(P->unm[P->nunm++], sizeof P->unm[0], "%s", ZW[i].part);
                P->ok = false;
                snprintf(P->why, sizeof P->why, "%s has no partition for the zip's %s: untick it, or remake %s's "
                         "partitions for this zip.", b->name, ZW[i].part, b->name);
                continue;
            } else if (!ZW[i].files && ZW[i].bytes > part_bytes_of(to)) {
                P->ok = false;
                snprintf(P->why, sizeof P->why, "%s's image is %llu MiB; %s holds %llu MiB.", ZW[i].name,
                         (unsigned long long)(ZW[i].bytes / MB), to, (unsigned long long)(part_bytes_of(to) / MB));
            }
            snprintf(P->mfrom[P->nmap], sizeof P->mfrom[0], "%s", ZW[i].part);
            snprintf(P->mto[P->nmap++], sizeof P->mto[0], "%s", to);
        }
        if (P->sys[0] && P->nmap < 16) {   /* the system it mounts at start (not written by the zip) */
            bool have = false;
            for (int i = 0; i < P->nmap; i++) have |= !strcmp(P->mfrom[i], "system");
            if (!have) { snprintf(P->mfrom[P->nmap], sizeof P->mfrom[0], "system");
                         snprintf(P->mto[P->nmap++], sizeof P->mto[0], "%s", P->sys); }
        }
        if (P->zk == ZK_OTHER) { P->ok = false; snprintf(P->why, sizeof P->why, "RobustBoot cannot tell what this zip "
                                 "installs, so it cannot make it start from %s's partitions.", b->name); }
        if (P->zk == ZK_HYBRIS && P->sys[0] && strcmp(part_fs_of(P->sys), "ext4"))
            snprintf(P->warn, sizeof P->warn, "It runs on an Android base system (an ext4 image the zip does not carry) "
                     "in %s: flash it there too (Install > image), or it installs but does not start.", P->sys);
        if (!inst_remake && (same || !P->ok)) return;
    } else if (same && !inst_remake) return;
    else if (!inst_remake) {   /* too small: remade only when asked (all of its partitions erased) */
        P->ok = false;
        snprintf(P->why, sizeof P->why, "%s's partitions are too small for this zip: remake them for it, or install "
                 "as a new system.", b->name);
        return;
    }
    /* the zip needs a partition the target lacks, or a bigger one: its own partitions go, the zip's are made there */
repartition:
    P->repart = true;
    P->ok = true;
    P->nmap = 0;
    P->warn[0] = 0;
    int disk = -1;
    for (int i = 0; i < DK.nparts; i++) {
        const rb_dpart *p = &DK.part[i];
        int first;
        if (p->gap || rb_hidden(p->name) || !uses_role(b->id, p->name) || part_users(p->name, &first) != 1) continue;
        const char *r = uses_role(b->id, p->name);
        if (strcmp(r, "sys") && strcmp(r, "data") && strcmp(r, "meta")) continue;
        if (disk >= 0 && p->disk != disk) { P->ok = false; snprintf(P->why, sizeof P->why, "%s's partitions are on two "
                                            "disks: install it as a new system instead.", b->name); return; }
        disk = p->disk;
        if (P->ndels < 6) snprintf(P->dels[P->ndels++], sizeof P->dels[0], "%s", p->name);
        P->room_tot += p->bytes;
    }
    if (disk < 0) { P->ok = false; snprintf(P->why, sizeof P->why, "%s has no partitions of its own to replace: "
                    "install it as a new system.", b->name); return; }
    snprintf(P->disk, sizeof P->disk, "%s", DK.disk[disk].dev);
    P->room_tot += disk_left(disk, -1);
    P->new_sys = P->zk == ZK_ANDROID ? (sys + sys / 10 + G - 1) / G * G : P->zk == ZK_UT ? (P->need_sys + G - 1) / G * G :
                 (uint64_t)T[P->zk >= 0 ? P->zk : 0].sys_mib * MB;
    P->new_meta = P->need_meta ? 64 * MB : 0;
    P->need_tot = P->new_sys + P->new_meta + (P->need_data ? P->need_data : G);
    if (P->need_tot > P->room_tot) {
        P->ok = false;
        snprintf(P->why, sizeof P->why, "It needs %llu MiB in all; %s's own partitions and the unallocated space hold "
                 "%llu MiB.", (unsigned long long)(P->need_tot / MB), b->name, (unsigned long long)(P->room_tot / MB));
    }
    if (P->zk == ZK_HYBRIS) snprintf(P->warn, sizeof P->warn, "Then flash its Android base system image to the new "
                                     "system partition, or it installs but does not start.");
}
/* the plan file for rb-do.sh, from the plan on screen */
static bool inst_plan_write(const inst_plan *P, const boot_entry *b, const char *zip) {
    FILE *f = fopen("/tmp/rb-plan.txt", "w");
    if (!f) return false;
    fprintf(f, "zip=%s\nitem=%s\nname=%s\n", zip, b->id, b->name);
    if (P->bootpart) fprintf(f, "bootpart=1\n");
    if (P->zk == ZK_UT) {   /* install-sysimg: system made fresh (ext4); data kept only when it is ext4 already */
        fprintf(f, "pkg=%s\n", zip);
        if (inst_adb) fprintf(f, "adb=1\n");
        if (P->repart) {
            int n = plan_num();
            fprintf(f, "disk=%s\n", P->disk);
            for (int i = 0; i < P->ndels; i++) fprintf(f, "delete=%s\n", P->dels[i]);
            fprintf(f, "new=sys%d %llu ext4 sys\nnew=data%d rest ext4 data\n", n, (unsigned long long)P->new_sys, n);
        } else {
            bool keep = !inst_fmt_data && !strcmp(part_fs_of(P->data), "ext4");
            fprintf(f, "use=%s sys ext4\nuse=%s data %s\n", P->sys, P->data, keep ? "keep" : "ext4");
        }
        fclose(f);
        return true;
    }
    const char *dfs = P->datafs[0] ? P->datafs : P->zk == ZK_ANDROID ? "f2fs-android" : "ext4";
    if (P->repart) {
        int n = plan_num();
        fprintf(f, "disk=%s\n", P->disk);
        for (int i = 0; i < P->ndels; i++) fprintf(f, "delete=%s\n", P->dels[i]);
        if (P->zk == ZK_ANDROID) {
            fprintf(f, "new=super%d %llu none sys\n", n, (unsigned long long)P->new_sys);
            fprintf(f, "new=md%d %llu ext4 meta\n", n, (unsigned long long)P->new_meta);
            fprintf(f, "new=data%d rest f2fs-android data\n", n);
        } else {
            fprintf(f, "new=sys%d %llu none sys\n", n, (unsigned long long)P->new_sys);
            fprintf(f, "new=data%d rest %s data\nmap=userdata data%d\nmap=system sys%d\n", n, dfs, n, n);
        }
    } else if (P->zk == ZK_ANDROID) {
        fprintf(f, "use=%s sys keep\n", P->sys);
        fprintf(f, "use=%s data %s\n", P->data, inst_fmt_data ? "f2fs-android" : "keep");
        fprintf(f, "use=%s meta %s\n", P->meta, inst_fmt_data ? "ext4" : "keep");
    } else {
        if (inst_fmt_data && P->data[0]) fprintf(f, "use=%s data %s\n", P->data, dfs);
        for (int i = 0; i < P->nmap; i++) fprintf(f, "map=%s %s\n", P->mfrom[i], P->mto[i]);
    }
    fclose(f);
    return true;
}

static void fit_card(lv_obj_t *s) {
    lv_obj_t *c = card(s);
    char t[400];
    bool isnew = inst_target >= nboots || !strcmp(BOOTS[inst_target].id, "new");
    if (isnew) {
        text(c, "How it fits", &lv_font_montserrat_28, C_TEXT);
        wrap_text(c, "The new system gets its own partitions, planned below; nothing of the others is written.",
                  &lv_font_montserrat_20, C_MUTED);
        return;
    }
    const boot_entry *b = &BOOTS[inst_target];
    inst_plan_make(&IP, inst_target);
    snprintf(t, sizeof t, IP.replace ? "Replace %s" : "Install over %s", b->name);
    text(c, t, &lv_font_montserrat_28, IP.replace ? C_AMBER : C_TEXT);
    uint32_t col = item_color(inst_target);
    if (!IP.repart) {
        if (IP.need_sys) { snprintf(t, sizeof t, "System into %s", IP.sys[0] ? IP.sys : "-");
                           fit_bar(c, t, IP.need_sys, IP.room_sys, col); }
        if (IP.need_data) { snprintf(t, sizeof t, "%s into %s", IP.zk == ZK_HYBRIS ? "Its files" : "Data",
                                     IP.data[0] ? IP.data : "-");
                            fit_bar(c, t, IP.need_data, IP.room_data, col); }
        if (IP.need_meta) { snprintf(t, sizeof t, "Metadata into %s", IP.meta[0] ? IP.meta : "-");
                            fit_bar(c, t, IP.need_meta, IP.room_meta, col); }
    } else {
        snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Repartitioning: %s's partitions do not fit the zip. Removed:", b->name);
        size_t l = strlen(t);
        for (int i = 0; i < IP.ndels; i++) l += snprintf(t + l, sizeof t - l, " %s", IP.dels[i]);
        snprintf(t + l, sizeof t - l, ". Made in their space: system %llu MiB%s, data the rest.",
                 (unsigned long long)(IP.new_sys >> 20), IP.new_meta ? ", metadata 64 MiB" : "");
        wrap_text(c, t, &lv_font_montserrat_20, C_AMBER);
        fit_bar(c, "All of it", IP.need_tot, IP.room_tot, col);
    }
    if (IP.zk == ZK_UT) {
        if (!IP.repart) {
            snprintf(t, sizeof t, "%s is made fresh (ext4) and Ubuntu Touch unpacked into it. Its recovery image is "
                     "never written: RobustBoot stays the recovery.", IP.sys);
            wrap_text(c, t, &lv_font_montserrat_16, C_MUTED);
        }
        flag_switch(c, "ADB (developer mode)", "On from the first start, also when locked: for a computer to reach it",
                    &inst_adb);
    }
    if (IP.data[0] && !IP.repart) {   /* TWRP's wipe before installing, offered here */
        snprintf(t, sizeof t, "Format %s first", IP.data);
        char sub[160];
        const char *now = part_fs_of(IP.data);
        if (IP.zk == ZK_UT && strcmp(now, "ext4"))
            snprintf(sub, sizeof sub, "It is %s now: formatted to ext4 in any case (Ubuntu Touch needs ext4).",
                     now[0] ? now : "empty");
        else if (IP.datafs[0] && strcmp(IP.datafs, now))
            snprintf(sub, sizeof sub, "The zip expects %s there; it is %s now: format it, or the zip may stop.",
                     IP.datafs, now[0] ? now : "empty");
        else sub[0] = 0;
        /* on at first when the zip needs it (another filesystem there than the zip expects); the user may turn it off */
        if (!inst_fmt_set) { if (sub[0]) inst_fmt_data = true; inst_fmt_set = true; }
        flag_switch(c, t, sub[0] ? sub : NULL, &inst_fmt_data);
    }
    if (IP.own) {   /* TWRP's way, for this system alone: its partitions removed and made again for the zip */
        snprintf(t, sizeof t, "Remake %s's partitions for this zip", b->name);
        lv_obj_t *r = flag_switch(c, t, "All of its partitions are erased; the other systems are not touched",
                                  &inst_remake);
        lv_obj_add_event_cb(lv_obj_get_child(r, -1), zw_toggle_redraw, LV_EVENT_VALUE_CHANGED, NULL);
    }
    if (IP.replace && IP.ok)
        wrap_text(c, "Kept: firmware, shared partitions and this phone's identity.", &lv_font_montserrat_20, C_GREEN);
    if (IP.warn[0]) wrap_text(c, IP.warn, &lv_font_montserrat_20, C_AMBER);
    if (!IP.ok) wrap_text(c, IP.why, &lv_font_montserrat_20, C_RED);
}

/* Multi-boot needs RobustBoot to start first: say so, and that installing it breaks nothing */
static void multiboot_gate(lv_obj_t *s) {
    lv_obj_t *g = card(s);
    lv_obj_set_style_border_width(g, 2, 0);
    lv_obj_set_style_border_color(g, lv_color_hex(C_ACCENT), 0);
    text(g, "Multi-boot needs RobustBoot in boot", &lv_font_montserrat_28, C_TEXT);
    char t[400];
    snprintf(t, sizeof t, "Needed for the boot menu. Now %s starts directly.", data_os());
    wrap_text(g, t, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *r = row(g, 12);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    text(r, LV_SYMBOL_OK, &lv_font_montserrat_24, C_GREEN);
    snprintf(t, sizeof t, "%s's boot image is kept and starts from the menu. Uninstall any time.", data_os());
    lv_obj_t *w = wrap_text(r, t, &lv_font_montserrat_20, C_TEXT);
    lv_obj_set_flex_grow(w, 1);
    lv_obj_set_width(w, 1);
    on_tap(button(g, LV_SYMBOL_DOWNLOAD "  Install RobustBoot to boot", C_ACCENT, 0xffffff, 76), SCR_RB_INSTALL);
}


/* Partitions and systems: every disk, what each boot item uses, RobustBoot's own, what is free */

/* Checkpoints before installing into a new boot item: sizes per role, every partition touched, the shrink, the
 * snapshot, and an acknowledgement */
/* ---- The plan, as rb-do.sh install-item reads it (see there) ----
 * New partitions are named for the item's number n (2, 3 ...): super<n>, data<n>, md<n>, cache<n>, part<n>_<i>.
 * Short on purpose: the data and metadata names replace the zip's (userdata, oem / metadata) in its fstab in place. */
static bool part_exists(const char *name) {
    for (int i = 0; i < DK.nparts; i++) if (!strcmp(DK.part[i].name, name)) return true;
    return false;
}
static int plan_num(void) {
    char a[16], b[16], c[16];
    for (int n = 2; n < 100; n++) {
        snprintf(a, sizeof a, "super%d", n); snprintf(b, sizeof b, "data%d", n); snprintf(c, sizeof c, "md%d", n);
        if (!part_exists(a) && !part_exists(b) && !part_exists(c)) return n;
    }
    return 99;
}
static void plan_item_id(char *id, size_t len) {
    char base[24];
    size_t k = 0;
    for (const char *p = bi_name; *p && k < 16; p++) {
        char ch = (char)tolower((unsigned char)*p);
        if (isalnum((unsigned char)ch)) base[k++] = ch;
        else if (k && base[k - 1] != '-') base[k++] = '-';
    }
    while (k && base[k - 1] == '-') k--;
    base[k] = 0;
    if (!k) snprintf(base, sizeof base, "system");
    snprintf(id, len, "%s", base);
    for (int n = 2; n < 100; n++) {
        bool taken = false;
        for (int i = 0; i < nboots; i++) taken |= !strcmp(BOOTS[i].id, id);
        if (!taken) return;
        snprintf(id, len, "%.20s-%d", base, n);
    }
}
static const char *plan_fs(const bi_slot *sl) {
    switch (sl->role) {
    case R_SYSTEM: return "none";                               /* super: the installer writes its own layout */
    case R_DATA: return sl->fs == 1 ? "f2fs-android" : "ext4";   /* Android's data: encryption and quotas on */
    case R_META: return "ext4";
    case R_SWAP: return "none";
    default: return sl->fs == 1 ? "f2fs" : "ext4";
    }
}
static const char *plan_role_name(int r) {
    return r == R_SYSTEM ? "sys" : r == R_DATA ? "data" : r == R_META ? "meta" : r == R_CACHE ? "cache" : "other";
}
/* Write /tmp/rb-plan.txt from the plan on screen; false with the reason if the backend cannot do it */
#define RB_MAX_SLOTS_PW 16
static bool plan_write(const char *zip, char *err, size_t el) {
    int d = -1;
    for (int i = 0; i < nsl; i++)
        if (SL[i].src < 0) {
            if (d >= 0 && SL[i].disk != d) { snprintf(err, el, "New partitions on two disks: put them on one."); return false; }
            d = SL[i].disk;
        }
    if (shrink_part >= 0 && shrink_part < DK.nparts) {
        if (d >= 0 && DK.part[shrink_part].disk != d) { snprintf(err, el, "The shrunk partition is on another disk."); return false; }
        d = DK.part[shrink_part].disk;
    }
    load_boots();
    char id[32];
    plan_item_id(id, sizeof id);
    int n = plan_num();
    FILE *f = fopen("/tmp/rb-plan.txt", "w");
    if (!f) { snprintf(err, el, "Cannot write the plan file."); return false; }
    fprintf(f, "zip=%s\nitem=%s\nname=%s\n", zip, id, bi_name);
    if (d >= 0) fprintf(f, "disk=%s\n", DK.disk[d].dev);
    if (don_manual && d >= 0 && !don_layout(d)) {
        fclose(f);
        snprintf(err, el, "Not enough room: take room from another partition, or make it smaller.");
        return false;
    }
    for (int j = -1; j < (don_manual ? nxd : 0); j++) {   /* each one taken whole: removed first */
        int pi = j < 0 ? shrink_part : xdon[j];
        if (pi >= 0 && pi < DK.nparts && don_manual && whole_set(pi)) fprintf(f, "delete=%s\n", DK.part[pi].name);
    }
    for (int j = -1; j < (don_manual ? nxd : 0); j++) {   /* each partition shrunk (a chosen one not needed: left) */
        int pi = j < 0 ? shrink_part : xdon[j], gib = j < 0 ? shrink_gib : xdon_gib[j];
        if (pi < 0 || pi >= DK.nparts || gib <= 0 || (don_manual && whole_set(pi))) continue;
        const rb_dpart *p = &DK.part[pi];
        const char *after = "none";
        for (int k = 0; k < nboots; k++) {
            const char *r = uses_role(BOOTS[k].id, p->name);
            if (r && !strcmp(r, "data") && !strcmp(BOOTS[k].kind, "android")) after = "f2fs-android";
        }
        if (!strcmp(after, "none") && (!strcmp(p->fs, "ext4") || !strcmp(p->fs, "f2fs") || !strcmp(p->fs, "vfat") ||
                                       !strcmp(p->fs, "exfat")))
            after = p->fs;
        bool kp = j < 0 && !don_manual ? shrink_keeps() : don_keep(pi);
        fprintf(f, "shrink=%s %llu %s\n", p->name, (unsigned long long)(p->bytes - ((uint64_t)gib << 30)),
                kp ? "keep" : after);
    }
    int other = 0;
    static char snm[RB_MAX_SLOTS_PW][40];
    char how0[200];
    uint64_t sys0 = 0;
    zip_need(how0, sizeof how0, &sys0);
    bool ut = zip_kind(sys0) == ZK_UT;   /* install-sysimg: root is its system, home its data */
    for (int i = 0; i < nsl; i++) {
        const bi_slot *sl = &SL[i];
        if (i < RB_MAX_SLOTS_PW) snm[i][0] = 0;
        if (sl->src < 0) {
            char nm[24];
            switch (sl->role) {
            case R_SYSTEM: snprintf(nm, sizeof nm, "super%d", n); break;
            case R_DATA: snprintf(nm, sizeof nm, "data%d", n); break;
            case R_META: snprintf(nm, sizeof nm, "md%d", n); break;
            case R_CACHE: snprintf(nm, sizeof nm, "cache%d", n); break;
            case R_ROOT: if (ut) { snprintf(nm, sizeof nm, "sys%d", n); break; } /* fall through */
            case R_HOME: if (ut && sl->role == R_HOME) { snprintf(nm, sizeof nm, "data%d", n); break; } /* fall through */
            default: snprintf(nm, sizeof nm, "part%d_%d", n, ++other); break;
            }
            fprintf(f, "new=%s %llu %s %s", nm, (unsigned long long)slot_bytes(sl), plan_fs(sl),
                    ut && sl->role == R_ROOT ? "sys" : ut && sl->role == R_HOME ? "data" : plan_role_name(sl->role));
            if (don_manual && i < 16 && slot_after[i] >= 0 && DK.part[slot_after[i]].name[0])
                fprintf(f, " after=%s", DK.part[slot_after[i]].name);   /* where the Room step put it */
            fprintf(f, "\n");
            if (i < RB_MAX_SLOTS_PW) snprintf(snm[i], sizeof snm[i], "%s", nm);
        } else if (sl->src < DK.nparts) {
            fprintf(f, "use=%s %s %s\n", DK.part[sl->src].name,
                    ut && sl->role == R_ROOT ? "sys" : ut && sl->role == R_HOME ? "data" : plan_role_name(sl->role),
                    ut && sl->role == R_ROOT ? "ext4" : sl->act == 1 ? "keep" : plan_fs(sl));
            if (i < RB_MAX_SLOTS_PW) snprintf(snm[i], sizeof snm[i], "%s", DK.part[sl->src].name);
        }
    }
    /* A zip without dynamic partitions (install-zip): each partition its script writes, and system (which such
     * systems mount), go to the planned partition with the matching role: data-like names to data / home, the rest
     * to system / root */
    if (ut) {
        fprintf(f, "pkg=%s\n", zip);
        if (inst_adb) fprintf(f, "adb=1\n");
        fclose(f);
        return true;
    }
    if (!sys0) {
        zip_writes_load();
        int sysl = -1, datl = -1;
        for (int i = 0; i < nsl && i < RB_MAX_SLOTS_PW; i++) {
            if ((SL[i].role == R_SYSTEM || SL[i].role == R_ROOT) && sysl < 0) sysl = i;
            if ((SL[i].role == R_DATA || SL[i].role == R_HOME) && datl < 0) datl = i;
        }
        bool sys_mapped = false;
        for (int i = 0; i < nzw; i++) {
            if (zw_off[i] || ZW[i].logical || !strcmp(ZW[i].part, "boot")) continue;
            bool data = !strcmp(ZW[i].part, "userdata") || !strcmp(ZW[i].part, "data");
            int sl = data ? datl : sysl;
            if (sl < 0) { fclose(f); snprintf(err, el, "The zip writes %s: plan a %s partition for it.", ZW[i].part,
                                              data ? "data" : "system"); return false; }
            fprintf(f, "map=%s %s\n", ZW[i].part, snm[sl]);
            sys_mapped |= !strcmp(ZW[i].part, "system");
        }
        if (!sys_mapped && sysl >= 0) fprintf(f, "map=system %s\n", snm[sysl]);
        fprintf(f, "mode=zip\n");
    }
    fclose(f);
    return true;
}
static lv_obj_t *rev_err;
static void rev_go(void) {
    static char cmd[3200];
    char qe[2500], nid[32];
    queue_env(qe, sizeof qe);
    plan_item_id(nid, sizeof nid);
    char err[160], zip[700];
    files_enter();
    const rb_entry *e = chosen("zip");
    if (!e) return;
    snprintf(zip, sizeof zip, "%s/%s", cwd, e->name);
    if (!plan_write(zip, err, sizeof err)) {
        if (rev_err) lv_label_set_text(rev_err, err);
        return;
    }
    if (bi_default) {   /* "Start it by default": the item the plan makes */
        char id[32];
        plan_item_id(id, sizeof id);
        rb_setting_set_str("boot_default", id);
    }
    /* the plan is used up: the next new item starts again from its zip */
    nsl = 0;
    shrink_part = -1;
    don_reset();
    plan_from_zip_done = false;
    char how[200];
    uint64_t sys = 0;
    zip_need(how, sizeof how, &sys);
    snprintf(cmd, sizeof cmd, "%sRB_REBOOT=%d sh /system/bin/rb-do.sh %s /tmp/rb-plan.txt", qe, inst_reboot,
             sys ? "install-item" : zip_kind(0) == ZK_UT ? "install-sysimg" : "install-zip");
    op_start(SCR_BOOT, cmd);
    finish_info(nid, bi_name);
}

/* ---------- Add a system: four steps ----------
 * 1 System: the package (a zip, or an Ubuntu Touch set). 2 Disk: internal, SD card or USB, each drawn with a verdict.
 * 3 Room: where its partitions go (free space, space taken from one partition, or replacing a system), the disk
 *   drawn with the plan in it; hand editing behind a link. 4 Confirm: name, default, what will happen, slide. */
/* the plan again from the package, with the room chosen (add_force) */
static void add_replan(void) {
    nsl = 0;
    shrink_part = -1;
    don_reset();
    plan_from_zip_done = false;
    plan_from_zip();
}

/* 1: packages found on the storages (their top folder and the folders in it) */
typedef struct { int stor; char dir[300], name[128]; uint64_t size; } add_pkg;
static add_pkg PK[24];
static int npk;
static void add_scan(void) {
    npk = 0;
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    static rb_entry L[RB_MAX_ENTRIES], L2[RB_MAX_ENTRIES];
    for (int k = 0; k < nstor; k++) {
        if (!STOR[k].mounted) continue;
        int n = rb_dir_list(STOR[k].path, L, RB_MAX_ENTRIES);
        for (int i = 0; i < n && npk < 24; i++) {
            if (!L[i].dir) {
                if (strcmp(rb_file_kind(L[i].name), "zip")) continue;
                PK[npk] = (add_pkg){k, "", "", L[i].size};
                snprintf(PK[npk].dir, sizeof PK[npk].dir, "%s", STOR[k].path);
                snprintf(PK[npk++].name, sizeof PK[0].name, "%s", L[i].name);
                continue;
            }
            if (L[i].name[0] == '.' || !strcmp(L[i].name, "Android") || !strcmp(L[i].name, "RobustBoot-backup")) continue;
            char d[300];
            snprintf(d, sizeof d, "%s/%s", STOR[k].path, L[i].name);
            int m = rb_dir_list(d, L2, RB_MAX_ENTRIES);
            for (int j = 0; j < m && npk < 24; j++) {
                if (L2[j].dir || strcmp(rb_file_kind(L2[j].name), "zip")) continue;
                PK[npk] = (add_pkg){k, "", "", L2[j].size};
                snprintf(PK[npk].dir, sizeof PK[npk].dir, "%s", d);
                snprintf(PK[npk++].name, sizeof PK[0].name, "%s", L2[j].name);
            }
        }
    }
}
/* The boot menu name from the package's file name: lineage-22.2-20261201-nightly-<codename>-signed.zip is
 * "LineageOS 22.2". Dates, build words and the phone's codename go; a few project names are spelled as their
 * makers do. Nothing left that says more than the kind: the kind's name (Android, Sailfish OS). */
static void name_from_file(const char *file, int zk, char *out, size_t len) {
    static const char *const DROP[] = {"nightly", "signed", "unsigned", "release", "official", "unofficial", "ota",
                                       "update", "full", "user", "userdebug", "eng", "vanilla", "gapps", "arm64",
                                       "arm", "zip", "img", "rom", NULL};
    static const char *const ALIAS[][2] = {{"lineage", "LineageOS"}, {"sfos", "Sailfish OS"}, {"sailfish", "Sailfish OS"},
                                           {"ubports", "Ubuntu Touch"}, {"crdroid", "crDroid"}, {"crdroidandroid", "crDroid"}, {"evolution", "Evolution X"},
                                           {"pixelexperience", "PixelExperience"}, {"aospa", "Paranoid Android"},
                                           {NULL, NULL}};
    char buf[160], *save = NULL;
    snprintf(buf, sizeof buf, "%s", file);
    char *dot = strrchr(buf, '.');
    if (dot) *dot = 0;
    const char *code = rb_get("codename", "");
    out[0] = 0;
    size_t n = 0;
    int words = 0;
    for (char *t = strtok_r(buf, "-_ ", &save); t && words < 3; t = strtok_r(NULL, "-_ ", &save)) {
        char lo[64];
        size_t k = 0;
        for (; t[k] && k < sizeof lo - 1; k++) lo[k] = (char)tolower((unsigned char)t[k]);
        lo[k] = 0;
        bool digits = k >= 6, drop = false;
        for (size_t i = 0; i < k; i++) if (!isdigit((unsigned char)lo[i])) digits = false;
        for (int i = 0; DROP[i]; i++) if (!strcmp(lo, DROP[i])) drop = true;
        if (digits || drop || (code[0] && !strcmp(lo, code))) continue;
        if (lo[0] == 'v' && isdigit((unsigned char)lo[1])) { t++; }   /* v11.0 -> 11.0 */
        const char *w = t;
        char cap[64];
        for (int i = 0; ALIAS[i][0]; i++) if (!strcmp(lo, ALIAS[i][0])) w = ALIAS[i][1];
        bool upper = false;   /* a word with capitals of its own keeps them */
        for (const char *c = t; *c; c++) upper |= isupper((unsigned char)*c);
        if (w == t && isalpha((unsigned char)t[0]) && !upper) {   /* a plain word: capital first */
            snprintf(cap, sizeof cap, "%s", t);
            cap[0] = (char)toupper((unsigned char)cap[0]);
            w = cap;
        }
        n += snprintf(out + n, n < len ? len - n : 0, "%s%s", n ? " " : "", w);
        words++;
        if (isdigit((unsigned char)w[0]) && n > strlen(w)) break;   /* name and version: enough */
    }
    /* nothing, or only a version: the kind's name (with the version) */
    if (!out[0] || isdigit((unsigned char)out[0])) {
        char v[40];
        snprintf(v, sizeof v, "%s", out);
        snprintf(out, len, "%s%s%s", zk_name(zk), v[0] ? " " : "", v);
    }
}
static void add_select(int i) {
    if (i < 0 || i >= npk) return;
    cwd_stor = PK[i].stor;
    snprintf(cwd, sizeof cwd, "%s", PK[i].dir);
    open_stor = open_entry = -1;
    nent = rb_dir_list(cwd, ENT, RB_MAX_ENTRIES);
    sel_entry = -1;
    for (int k = 0; k < nent; k++) if (!strcmp(ENT[k].name, PK[i].name)) sel_entry = k;
    char how[200];
    uint64_t sys = 0;
    zip_need(how, sizeof how, &sys);
    name_from_file(ENT[sel_entry].name, zip_kind(sys), bi_name, sizeof bi_name);
    add_force = -2;
    add_data_gib = 0;
    add_replan();
}
/* A zip chosen elsewhere (Files, From a computer): the name and plan from it, once per zip */
static void add_from_chosen(void) {
    static char last[700];
    char now[700];
    files_enter();
    if (sel_entry < 0 || sel_entry >= nent) return;
    snprintf(now, sizeof now, "%s/%s", cwd, ENT[sel_entry].name);
    if (!strcmp(now, last)) return;
    snprintf(last, sizeof last, "%s", now);
    inst_into = INTO_UNSET;   /* where it goes is worked out again, and the queue starts empty */
    nq = 0;
    char how[200];
    uint64_t sys = 0;
    zip_need(how, sizeof how, &sys);
    name_from_file(ENT[sel_entry].name, zip_kind(sys), bi_name, sizeof bi_name);
    add_force = -2;
    add_data_gib = 0;
    add_replan();
}
static void add_pick(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (add_queue_mode) {   /* one more zip for the queue */
        add_queue_mode = false;
        if (i >= 0 && i < npk && nq < QMAX) {
            snprintf(QZ[nq], sizeof QZ[0], "%s/%s", PK[i].dir, PK[i].name);
            if (!strpbrk(QZ[nq], "'|")) nq++;
        }
    } else add_select(i);
    lv_async_call(go_now, (void *)(intptr_t)SCR_INSTALL);
}
/* the preview draws each step on its own: there, the first package found stands for the one picked */
static void add_preview_pick(void) {
    static bool done;
    if (live || done) return;
    done = true;
    add_scan();
    add_select(0);
}
static void add_cancel_cb(lv_event_t *e) {
    (void)e;
    add_queue_mode = false;
    lv_async_call(go_now, (void *)(intptr_t)SCR_INSTALL);
}
static lv_obj_t *build_add(void) {
    bool q = add_queue_mode && zip_chosen_now();
    lv_obj_t *s = scroll_screen(q ? "Add a zip" : "Install", q ? SCR_INSTALL : add_back);
    if (!rb_in_boot()) { multiboot_gate(s); return s; }
    lv_obj_t *c = card(s);
    text(c, q ? "Which zip after it?" : "Which system?", &lv_font_montserrat_28, C_TEXT);
    wrap_text(c, q ? "It runs after the system's zip, into the same partitions: GApps, Magisk, add-ons."
                   : "Its install package: an Android or Sailfish OS zip, or Ubuntu Touch's files (all in one folder).",
              &lv_font_montserrat_20, C_MUTED);
    add_scan();
    char t[200], a[32];
    for (int i = 0; i < npk; i++) {
        lv_obj_t *r = row_box(c, C_CARD2, 12, 12);
        lv_obj_set_style_pad_all(r, 12, 0);
        text(r, LV_SYMBOL_DOWNLOAD, &lv_font_montserrat_24, C_GREEN);
        lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        lv_obj_t *n = text(col, PK[i].name, &lv_font_montserrat_20, C_TEXT);
        lv_label_set_long_mode(n, LV_LABEL_LONG_DOT);
        lv_obj_set_width(n, LV_PCT(100));
        rb_human_size(PK[i].size, a, sizeof a);
        snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", a, PK[i].dir);
        text(col, t, &lv_font_montserrat_16, C_MUTED);
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, add_pick, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    if (!npk) wrap_text(c, live ? "None found on the storages. Copy one there, or send it from a computer."
                                : "The packages on internal storage, SD card and USB are listed here.",
                        &lv_font_montserrat_20, C_MUTED);
    if (q) {
        lv_obj_t *cb = button(s, "Cancel", C_CARD, C_MUTED, 72);
        lv_obj_add_event_cb(cb, add_cancel_cb, LV_EVENT_CLICKED, NULL);
        return s;
    }
    lv_obj_t *br = row(s, 12);
    lv_obj_t *fb = button(br, LV_SYMBOL_DIRECTORY "  Browse files", C_CARD, C_TEXT, 72);
    lv_obj_set_flex_grow(fb, 1);
    on_tap(fb, SCR_FILES);
    lv_obj_t *pb = button(br, LV_SYMBOL_USB "  From a computer", C_CARD, C_TEXT, 72);
    lv_obj_set_flex_grow(pb, 1);
    on_tap(pb, SCR_SIDELOAD);
    return s;
}

/* 2: the disks, each drawn as it is, with whether the system fits */
static void add_disk_cb(lv_event_t *e) {
    inst_phone = false;
    inst_into = INTO_NEW;
    bi_disk = (int)(intptr_t)lv_event_get_user_data(e);
    add_force = -2;
    add_replan();
    lv_async_call(go_now, (void *)(intptr_t)SCR_ADD_ROOM);
}
/* The phone's own partitions (device.env OS_PARTS, the model's os_parts): the zip installed into them as TWRP would,
 * its kernel kept as a new system in the boot menu. Offered for an Android zip when no system uses them. */
static bool phone_parts_free(uint64_t *sys_bytes, uint64_t *data_bytes) {
    const char *op = rb_get("os_parts", "");
    char buf[300], *save = NULL;
    snprintf(buf, sizeof buf, "%s", op);
    *sys_bytes = *data_bytes = 0;
    bool any = false;
    for (char *t = strtok_r(buf, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
        char *c = strchr(t, ':');
        if (!c) continue;
        *c = 0;
        const char *role = c + 1;
        if (strcmp(role, "sys") && strcmp(role, "data")) continue;
        int first;
        if (part_users(t, &first)) return false;   /* a system has it already: offered as that system */
        for (int i = 0; i < DK.nparts; i++)
            if (!DK.part[i].gap && !strcmp(DK.part[i].name, t)) {
                *(strcmp(role, "sys") ? data_bytes : sys_bytes) += DK.part[i].bytes;
                any = true;
            }
    }
    return any && *sys_bytes && *data_bytes;
}
static lv_obj_t *build_add_disk(void) {
    add_preview_pick();
    add_from_chosen();
    lv_obj_t *s = scroll_screen("New system", SCR_INSTALL);
    load_boots();
    rb_disks_load(&DK, live);
    char t[260], how[200], a[32];
    uint64_t need = zip_need(how, sizeof how, NULL);
    if (!need) return s;
    lv_obj_t *nh = card(s);
    snprintf(t, sizeof t, "Which disk for %s?", bi_name);
    text(nh, t, &lv_font_montserrat_28, C_TEXT);
    wrap_text(nh, how, &lv_font_montserrat_20, C_MUTED);
    if (!rb_in_boot()) { multiboot_gate(s); return s; }
    int keep_disk = bi_disk, keep_nsl = nsl, keep_shrink = shrink_part, keep_nxd = nxd;
    bool keep_man = don_manual;
    nxd = 0; don_manual = false;
    for (int k = 0; k < DK.ndisks && need; k++) {
        bi_disk = k;
        suggestion g;
        add_force = -2;
        bool ok = suggest(&g);
        lv_obj_t *c = card(s);
        rb_human_size(DK.disk[k].bytes, a, sizeof a);
        snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", DK.disk[k].label, a);
        text(c, t, &lv_font_montserrat_24, C_TEXT);
        nsl = 0; shrink_part = -1;   /* drawn as it is */
        disk_map(c, k, false);
        if (!ok) snprintf(t, sizeof t, LV_SYMBOL_WARNING "  No one partition gives enough: take room from several "
                                     "(next step)");
        else if (g.shrink < 0) snprintf(t, sizeof t, LV_SYMBOL_OK "  Fits in its free space");
        else snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Fits if %d GiB is taken from %s (next step)", g.shrink_gib,
                      pname(&DK.part[g.shrink]));
        wrap_text(c, t, &lv_font_montserrat_20, !ok ? C_AMBER : g.shrink < 0 ? C_GREEN : C_AMBER);
        {
            lv_obj_t *b = button(c, k == keep_disk ? "Use this disk  " LV_SYMBOL_RIGHT : "Use this disk", k == keep_disk ?
                                 C_ACCENT : C_CARD2, k == keep_disk ? 0xffffff : C_TEXT, 64);
            lv_obj_add_event_cb(b, add_disk_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        }
    }
    bi_disk = keep_disk; nsl = keep_nsl; shrink_part = keep_shrink; nxd = keep_nxd; don_manual = keep_man;
    if (bi_disk >= DK.ndisks) bi_disk = 0;
    return s;
}

static lv_obj_t *room_size_lbl;   /* Room: the size the slider shows while it moves */
static int room_data_max(void) {   /* the largest userdata the disk can give with the chosen room (binary search) */
    int keep = add_data_gib, lo = 2, hi = (int)(DK.disk[bi_disk].bytes >> 30), best = 0;
    suggestion g;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        add_data_gib = mid;
        if (suggest(&g)) { best = mid; lo = mid + 1; } else hi = mid - 1;
    }
    add_data_gib = keep;
    return best;
}
static void room_untake_cb(lv_event_t *e) {   /* room no longer taken from this partition */
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    don_manual = true;
    if (i >= 0 && i < RB_MAX_DPARTS) xwhole[i] = false;
    if (i == shrink_part) {
        shrink_part = nxd ? xdon[0] : -1;
        shrink_keep = 1;
        if (nxd) { for (int j = 0; j < nxd - 1; j++) xdon[j] = xdon[j + 1]; nxd--; }
    } else {
        for (int j = 0; j < nxd; j++)
            if (xdon[j] == i) { for (int q = j; q < nxd - 1; q++) xdon[q] = xdon[q + 1]; nxd--; break; }
    }
    lv_async_call(go_now, (void *)(intptr_t)plan_scr);
}
static void room_whole_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= 0 && i < RB_MAX_DPARTS) xwhole[i] = !xwhole[i];
    lv_async_call(go_now, (void *)(intptr_t)plan_scr);
}
static int room_data_max_manual(int data_slot) {   /* the largest userdata the chosen room holds */
    int keep = SL[data_slot].gib, lo = 2, hi = (int)(DK.disk[bi_disk].bytes >> 30), best = 2;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        SL[data_slot].gib = mid;
        if (don_layout(bi_disk)) { best = mid; lo = mid + 1; } else hi = mid - 1;
    }
    SL[data_slot].gib = keep;
    don_layout(bi_disk);
    return best;
}

/* 3: the room for the new system, kept simple: the disk now (tap a partition to take room from it) and after; one
 * slider for the whole system's size (available / total); where the space comes from. What goes into it (system,
 * userdata...) is shown on the Install screen, from the size chosen here. */
static int room_sys_gib;   /* the fixed part (system, metadata): the slider moves the rest (userdata) */
static void room_total_cb(lv_event_t *e) {
    int v = lv_slider_get_value(lv_event_get_target(e));
    char t[64];
    snprintf(t, sizeof t, "%d GiB", v);
    if (room_size_lbl) lv_label_set_text(room_size_lbl, t);
    if (lv_event_get_code(e) != LV_EVENT_RELEASED) return;
    add_data_gib = v - room_sys_gib;
    if (don_manual) {   /* the chosen partitions stay: only the size changes */
        for (int i = 0; i < nsl; i++)
            if (SL[i].src < 0 && (SL[i].role == R_DATA || SL[i].role == R_HOME)) { SL[i].gib = add_data_gib; break; }
    } else add_replan();
    lv_async_call(go_now, (void *)(intptr_t)SCR_ADD_ROOM);
}
static lv_obj_t *build_add_room(void) {
    add_preview_pick();
    lv_obj_t *s = scroll_screen("Install", SCR_INSTALL);
    if (!rb_in_boot()) { multiboot_gate(s); return s; }
    load_boots();
    rb_disks_load(&DK, live);
    if (!bi_disk_present(bi_disk)) bi_disk = 0;
    char t[300], a[32], b[32];
    plan_scr = SCR_ADD_ROOM;
    if (!nsl && !plan_from_zip_done) {
        add_replan();
        if (!nsl) {   /* no one partition gives enough: planned anyway, the room is chosen from several */
            suggest_any = true;
            add_replan();
            suggest_any = false;
            don_manual = true;
        }
    }
    /* a partition tapped in the bar: room is taken from it too (the first tap replaces the suggestion) */
    static char msg[200];
    if (bi_part >= 0 && bi_part < DK.nparts && DK.part[bi_part].disk == bi_disk && !(don_manual && is_don(bi_part))) {
        const rb_dpart *p = &DK.part[bi_part];
        int sys_of = -1;
        for (int k = 0; k < nboots; k++) {
            const char *r = uses_role(BOOTS[k].id, p->name);
            if (r && !strcmp(r, "sys")) sys_of = k;
        }
        const char *why = rb_hidden(p->name) ? "it is critical" : locked_why(p);
        msg[0] = 0;
        if (p->gap) msg[0] = 0;   /* free space: used anyway */
        else if (why) snprintf(msg, sizeof msg, "%s cannot give room: %s", pname(p), why);
        else if (sys_of >= 0) snprintf(msg, sizeof msg, "%s cannot give room: it is %s's system", pname(p),
                                       BOOTS[sys_of].name);
        else if (slot_of_part(bi_part) >= 0) snprintf(msg, sizeof msg, "%s is one of the new system's partitions",
                                                      pname(p));
        else {
            if (!don_manual) { shrink_part = -1; nxd = 0; don_manual = true; }
            shrink_keep = 1;
            if (don_max_gib(bi_part) < 1) snprintf(msg, sizeof msg, "%s has less than 1 GiB to give", pname(p));
            else if (shrink_part < 0) shrink_part = bi_part;
            else if (nxd < MAX_XDON) xdon[nxd++] = bi_part;
            else snprintf(msg, sizeof msg, "At most %d partitions", MAX_XDON + 1);
        }
    }
    bi_part = -1;
    if (don_manual) don_layout(bi_disk);

    lv_obj_t *mc = card(s);
    snprintf(t, sizeof t, "Room for %s on the %s", bi_name, DK.disk[bi_disk].label);
    wrap_text(mc, t, &lv_font_montserrat_28, C_TEXT);
    lv_obj_t *hint = row_box(mc, C_CARD2, 10, 10);
    lv_obj_set_style_pad_all(hint, 10, 0);
    text(hint, LV_SYMBOL_DOWN, &lv_font_montserrat_24, C_ACCENT);
    lv_obj_t *ht = wrap_text(hint, "Tap a partition below to take room from it", &lv_font_montserrat_20, C_ACCENT);
    lv_obj_set_flex_grow(ht, 1);
    lv_obj_set_width(ht, 1);
    {
        int ks = nsl, kp = shrink_part, kx = nxd;
        bool km = don_manual;
        text(mc, "Now", &lv_font_montserrat_20, C_MUTED);
        nsl = 0; shrink_part = -1; nxd = 0; don_manual = false;
        disk_map(mc, bi_disk, true);
        nsl = ks; shrink_part = kp; nxd = kx; don_manual = km;
        text(mc, "After the install", &lv_font_montserrat_20, C_MUTED);
        disk_map(mc, bi_disk, false);
    }
    if (msg[0]) wrap_text(mc, msg, &lv_font_montserrat_20, C_RED);
    msg[0] = 0;

    /* the size: available / total, one slider (its fixed part: the system; the slider moves userdata) */
    uint64_t total = 0, have = 0, fixed = 0;
    int data_slot = -1;
    for (int i = 0; i < nsl; i++) {
        if (SL[i].src >= 0 || SL[i].disk != bi_disk) continue;
        total += slot_bytes(&SL[i]);
        if ((SL[i].role == R_DATA || SL[i].role == R_HOME) && data_slot < 0) data_slot = i;
        else fixed += slot_bytes(&SL[i]);
    }
    for (int i = 0; i < DK.nparts; i++) if (DK.part[i].disk == bi_disk) have += room_fill(i);
    lv_obj_t *zc = card(s);
    lv_obj_t *zr = row(zc, 8);
    snprintf(t, sizeof t, "Size of %s", bi_name);
    text(zr, t, &lv_font_montserrat_24, C_TEXT);
    spacer(zr);
    rb_human_size(total, a, sizeof a);
    room_size_lbl = text(zr, a, &lv_font_montserrat_24, C_ACCENT);
    room_sys_gib = (int)((fixed + (1ull << 30) - 1) >> 30);
    if (data_slot >= 0) {
        int keep_force = add_force, keep_nsl = nsl, keep_shrink = shrink_part, keep_gib = shrink_gib;
        bi_slot keep_sl[sizeof SL / sizeof SL[0]];
        memcpy(keep_sl, SL, sizeof keep_sl);
        int dmax = don_manual ? room_data_max_manual(data_slot) : room_data_max();
        add_force = keep_force; nsl = keep_nsl; shrink_part = keep_shrink; shrink_gib = keep_gib;
        memcpy(SL, keep_sl, sizeof keep_sl);
        if (don_manual) don_layout(bi_disk);
        int lo = room_sys_gib + 2, hi = room_sys_gib + (dmax > 2 ? dmax : 2), now = room_sys_gib + SL[data_slot].gib;
        if (hi > lo) {
            lv_obj_t *sl_ = lv_slider_create(zc);
            lv_obj_set_width(sl_, LV_PCT(94));
            lv_obj_set_height(sl_, 22);
            lv_slider_set_range(sl_, lo, hi);
            lv_slider_set_value(sl_, now < lo ? lo : now > hi ? hi : now, LV_ANIM_OFF);
            lv_obj_add_event_cb(sl_, room_total_cb, LV_EVENT_VALUE_CHANGED, NULL);
            lv_obj_add_event_cb(sl_, room_total_cb, LV_EVENT_RELEASED, NULL);
        }
    }
    /* needed: what the zip itself needs (its system, and the least data it starts with), whatever the slider says;
     * available: what the new system gets on the disk now */
    uint64_t needed = data_slot >= 0 ? fixed + (2ull << 30) : total;
    bool ok = don_manual ? don_layout(bi_disk) : have >= total;
    rb_human_size(have < total ? have : total, a, sizeof a);
    rb_human_size(needed, b, sizeof b);
    snprintf(t, sizeof t, "Available %s / needed by the zip %s", a, b);
    text(zc, t, &lv_font_montserrat_20, ok ? C_GREEN : C_AMBER);
    /* where it comes from */
    uint64_t freeb = 0;
    for (int i = 0; i < DK.nparts; i++) if (DK.part[i].disk == bi_disk && DK.part[i].gap) freeb += room_fill(i);
    if (freeb) {
        rb_human_size(freeb, a, sizeof a);
        snprintf(t, sizeof t, LV_SYMBOL_OK "  %s of free space", a);
        wrap_text(zc, t, &lv_font_montserrat_20, C_TEXT);
    }
    for (int j = -1; j < (don_manual ? nxd : 0); j++) {   /* each partition room is taken from, with its ✕ */
        int pi = j < 0 ? shrink_part : xdon[j];
        if (pi < 0 || pi >= DK.nparts || DK.part[pi].disk != bi_disk) continue;
        const rb_dpart *p = &DK.part[pi];
        int gib = don_gib_of(pi);
        bool kp = don_manual ? don_keep(pi) : shrink_keeps();
        bool all = don_manual && whole_set(pi);
        lv_obj_t *r = row(zc, 10);
        rb_human_size(p->bytes, a, sizeof a);
        rb_human_size(p->bytes - ((uint64_t)gib << 30), b, sizeof b);
        if (all)
            snprintf(t, sizeof t, LV_SYMBOL_OK "  All %s of %s: the partition is removed, everything in it erased", a,
                     pname(p));
        else if (gib > 0)
            snprintf(t, sizeof t, LV_SYMBOL_OK "  %d GiB from %s (%s " LV_SYMBOL_RIGHT " %s), %s", gib, pname(p), a, b,
                     kp ? "its files kept" : "erased");
        else snprintf(t, sizeof t, "%s: not needed (up to %d GiB)", pname(p), don_max_gib(pi));
        lv_obj_t *l = wrap_text(r, t, &lv_font_montserrat_20, all ? C_RED : gib <= 0 ? C_MUTED : kp ? C_TEXT : C_RED);
        lv_obj_set_flex_grow(l, 1);
        lv_obj_set_width(l, 1);
        lv_obj_t *x = small_button(r, LV_SYMBOL_CLOSE, C_MUTED);
        lv_obj_add_event_cb(x, room_untake_cb, LV_EVENT_CLICKED, (void *)(intptr_t)pi);
        if (don_manual && whole_ok(pi)) {   /* no system uses it: it can go entirely */
            lv_obj_t *wb = small_button(zc, xwhole[pi] ? "Keep it, smaller" : "Take all of it (remove it)",
                                        xwhole[pi] ? C_MUTED : C_ACCENT);
            lv_obj_add_event_cb(wb, room_whole_cb, LV_EVENT_CLICKED, (void *)(intptr_t)pi);
            if (xwhole[pi] && !all)
                wrap_text(zc, "Only with every partition after it in the table taken whole too: the phone stops "
                              "reading its table at a gap.", &lv_font_montserrat_16, C_AMBER);
        }
    }
    if (!ok) wrap_text(zc, "Not enough: tap more partitions above to take room from them, or make it smaller.",
                       &lv_font_montserrat_20, C_AMBER);
    else if (don_manual) wrap_text(zc, "Tap another partition to take room from it too.", &lv_font_montserrat_16,
                                   C_MUTED);
    if (nsl && ok) on_tap(button(s, LV_SYMBOL_OK "  Done", C_ACCENT, 0xffffff, 84), SCR_INSTALL);
    return s;
}

/* ---------- Install: one screen (TWRP's flash screen, plus where it goes) ----------
 * The zip, then Into: update or replace a system, the phone's own partitions, or a new system (its disk and room
 * worked out, changed behind "Change"). What the zip writes, the name, the queue, the options, and the slide. */
static void into_cb(lv_event_t *e) {
    inst_into = (int)(intptr_t)lv_event_get_user_data(e);
    inst_phone = inst_into == INTO_PHONE;
    if (inst_into >= 0) inst_target = inst_into;
    inst_fmt_data = inst_into == INTO_PHONE;   /* another system's data would not start there */
    inst_fmt_set = false;
    inst_remake = false;
    lv_async_call(go_now, (void *)(intptr_t)SCR_INSTALL);
}
static void queue_del_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= nq) return;
    for (int j = i; j < nq - 1; j++) memcpy(QZ[j], QZ[j + 1], sizeof QZ[0]);
    nq--;
    lv_async_call(go_now, (void *)(intptr_t)SCR_INSTALL);
}
static void queue_add_cb(lv_event_t *e) {
    (void)e;
    add_queue_mode = true;
    lv_async_call(go_now, (void *)(intptr_t)SCR_ADD);
}
/* one choice in Into: ticked when chosen; tapping chooses it */
static lv_obj_t *into_row(lv_obj_t *c, int val, uint32_t strip, const char *title, const char *sub, uint32_t subc,
                          bool usable) {
    bool on = inst_into == val;
    lv_obj_t *r = row_box(c, C_CARD2, 12, 12);
    lv_obj_set_style_pad_all(r, 14, 0);
    lv_obj_set_style_border_width(r, on ? 3 : 0, 0);
    lv_obj_set_style_border_color(r, lv_color_hex(C_ACCENT), 0);
    text(r, on ? LV_SYMBOL_OK : LV_SYMBOL_DUMMY, &lv_font_montserrat_24, usable ? C_ACCENT : C_MUTED);
    if (strip) {
        lv_obj_t *st = box(r, strip, 3);
        lv_obj_set_size(st, 8, 44);
    }
    lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_width(col, 1);
    text(col, title, &lv_font_montserrat_24, usable ? C_TEXT : C_MUTED);
    if (sub) wrap_text(col, sub, &lv_font_montserrat_16, subc);
    if (usable && !on) {
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, into_cb, LV_EVENT_CLICKED, (void *)(intptr_t)val);
    }
    return col;
}
/* a new system: the first disk where the zip fits, when the chosen one has no plan */
static void new_plan_anywhere(void) {
    if (nsl) return;
    int keep = bi_disk;
    for (int k = 0; k < DK.ndisks && !nsl; k++) { bi_disk = k; add_force = -2; add_replan(); }
    if (!nsl) { bi_disk = keep; add_replan(); }
}
static lv_obj_t *build_install_one(void) {
    add_from_chosen();
    lv_obj_t *s = scroll_screen("Install", add_back);
    if (!rb_in_boot()) { multiboot_gate(s); return s; }
    load_boots();
    rb_disks_load(&DK, live);
    files_enter();
    const rb_entry *ze = chosen("zip");
    char t[400], how[200], a[32], b[32];
    uint64_t sys = 0, need = zip_need(how, sizeof how, &sys);
    int zk = zip_kind(sys);
    uint64_t psys = 0, pdata = 0;
    bool phone = zk == ZK_ANDROID && phone_parts_free(&psys, &pdata), phone_fits = phone && psys >= sys;
    int nold = 0;
    for (int i = 0; i < nboots; i++) if (strcmp(BOOTS[i].id, "new")) nold++;
    /* where it goes, worked out once per zip: a system of the same kind (an update), else the phone's own
     * partitions when free, else a new system */
    if (inst_into == INTO_UNSET || (inst_into >= 0 && inst_into >= nboots)) {
        inst_into = INTO_NEW;
        if (phone_fits) inst_into = INTO_PHONE;
        for (int i = 0; i < nboots; i++)
            if (strcmp(BOOTS[i].id, "new") && zk_same(zk, BOOTS[i].kind)) { inst_into = i; break; }
        inst_phone = inst_into == INTO_PHONE;
        if (inst_into >= 0) inst_target = inst_into;
        inst_fmt_data = inst_into == INTO_PHONE;
        inst_fmt_set = false;
        inst_wipe = rb_setting_int("install_wipe_cache", 0);
        inst_reboot = rb_setting_int("install_reboot", 0);
    }
    if (inst_into == INTO_NEW) new_plan_anywhere();

    /* the zip */
    lv_obj_t *h = card(s);
    lv_obj_t *zr = row(h, 10);
    text(zr, LV_SYMBOL_FILE, &lv_font_montserrat_28, C_GREEN);
    lv_obj_t *zn = text(zr, ze ? ze->name : "?", &lv_font_montserrat_24, C_TEXT);
    lv_label_set_long_mode(zn, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(zn, 1);
    lv_obj_set_width(zn, 1);
    on_tap(small_button(zr, "Change", C_ACCENT), SCR_ADD);
    wrap_text(h, need ? how : "RobustBoot cannot tell what this zip installs.", &lv_font_montserrat_20, C_MUTED);

    /* Into */
    lv_obj_t *ic = card(s);
    text(ic, "Install into", &lv_font_montserrat_28, C_TEXT);
    for (int i = 0; i < nboots; i++) {
        if (!strcmp(BOOTS[i].id, "new")) continue;
        bool same = zk_same(zk, BOOTS[i].kind);
        inst_plan_make(&IP, i);
        snprintf(t, sizeof t, "%s %s", same ? "Update" : "Replace", BOOTS[i].name);
        snprintf(how, sizeof how, "%.70s  " LV_SYMBOL_BULLET "  %s", BOOTS[i].where,
                 !IP.ok ? "does not fit" : same ? "apps and files kept" : "it is erased");
        into_row(ic, i, item_color(i), t, how, !IP.ok ? C_MUTED : same ? C_MUTED : C_RED, IP.ok);
    }
    if (phone) {
        rb_human_size(psys, a, sizeof a);
        rb_human_size(pdata, b, sizeof b);
        snprintf(how, sizeof how, phone_fits ? "system + cust (%s), userdata (%s)"
                                             : "system + cust (%s) is too small for this zip", a, b);
        into_row(ic, INTO_PHONE, 0, "The phone's own partitions", how, phone_fits ? C_MUTED : C_RED, phone_fits);
    }
    {
        bool on = inst_into == INTO_NEW;
        if (on && nsl) {
            char w[200];
            bi_where(w, sizeof w);
            snprintf(how, sizeof how, "On the %s: %s%s", DK.disk[bi_disk].label, w,
                     shrink_part >= 0 ? " (space taken from a partition)" : "");
        } else snprintf(how, sizeof how, on ? "No disk has room for it" : "On partitions of its own");
        lv_obj_t *col = into_row(ic, INTO_NEW, 0, "A new system", how, on && !nsl ? C_RED : C_MUTED, need > 0);
        (void)col;
        if (on) on_tap(button(ic, LV_SYMBOL_EDIT "  Set partitions for the system", C_ACCENT, 0xffffff, 72), SCR_ADD_DISK);
    }
    (void)nold;

    /* what it writes, and where */
    bool ok;
    if (inst_into >= 0) {
        inst_plan_make(&IP, inst_into);
        ok = IP.ok;
        fit_card(s);   /* how it fits: the sizes, what is kept */
        zip_writes_card(s, false, &BOOTS[inst_into]);
    } else if (inst_into == INTO_PHONE) {
        ok = phone_fits;
        zip_writes_card(s, false, NULL);
    } else {
        ok = nsl > 0;
        zw_no_where = true;
        zip_writes_card(s, true, NULL);
        zw_no_where = false;
    }

    /* the name, for a system that is made now */
    if (inst_into < 0) {
        lv_obj_t *nc = card(s);
        lv_obj_t *nr = row(nc, 12);
        lv_obj_t *col = column(box(nr, C_CARD, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        text(col, "Name in the boot menu", &lv_font_montserrat_20, C_MUTED);
        wrap_text(col, bi_name, &lv_font_montserrat_28, C_TEXT);
        on_tap(small_button(nr, LV_SYMBOL_EDIT " Rename", C_ACCENT), SCR_BI_NAME);
        if (inst_into == INTO_NEW)
            flag_switch(nc, "Start it by default", NULL, &bi_default);
    }

    /* the queue (not for Ubuntu Touch: its files are not zips) */
    if (zk != ZK_UT) {
        lv_obj_t *qc = card(s);
        text(qc, "Zips, in order", &lv_font_montserrat_24, C_TEXT);
        snprintf(t, sizeof t, "1  %s", ze ? ze->name : "?");
        lv_obj_t *l1 = text(qc, t, &lv_font_montserrat_20, C_TEXT);
        lv_label_set_long_mode(l1, LV_LABEL_LONG_DOT);
        lv_obj_set_width(l1, LV_PCT(100));
        for (int i = 0; i < nq; i++) {
            lv_obj_t *r = row(qc, 10);
            const char *bn = strrchr(QZ[i], '/');
            snprintf(t, sizeof t, "%d  %s", i + 2, bn ? bn + 1 : QZ[i]);
            lv_obj_t *l = text(r, t, &lv_font_montserrat_20, C_TEXT);
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
            lv_obj_set_flex_grow(l, 1);
            lv_obj_set_width(l, 1);
            lv_obj_t *x = small_button(r, LV_SYMBOL_CLOSE, C_RED);
            lv_obj_add_event_cb(x, queue_del_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        }
        if (nq < QMAX) {
            lv_obj_t *ab = small_button(qc, LV_SYMBOL_PLUS " Add a zip (GApps, Magisk...)", C_ACCENT);
            lv_obj_add_event_cb(ab, queue_add_cb, LV_EVENT_CLICKED, NULL);
        }
    }

    /* options, as TWRP's */
    lv_obj_t *o = card(s);
    text(o, "Options", &lv_font_montserrat_24, C_TEXT);
    if (inst_into == INTO_PHONE)
        flag_switch(o, "Erase userdata first", NULL, &inst_fmt_data);
    flag_switch(o, "Wipe caches afterwards", NULL, &inst_wipe);
    flag_switch(o, "Restart when done", NULL, &inst_reboot);

    if (inst_into == INTO_NEW) rev_err = wrap_text(s, "", &lv_font_montserrat_20, C_RED);
    if (!ok) {
        lv_obj_t *nb = button(s, LV_SYMBOL_CLOSE "  It does not fit there", C_CARD, C_MUTED, 84);
        lv_obj_add_state(nb, LV_STATE_DISABLED);
    } else
        slide_do(slide_to(s, inst_into >= 0 && IP.replace ? "Slide to replace" : "Slide to install"),
                 inst_into >= 0 ? install_go : inst_into == INTO_PHONE ? install_phone_go : rev_go);
    return s;
}


static lv_obj_t *rev_slide;
static void rev_ack(lv_event_t *e) {
    lv_obj_t *cb = lv_event_get_target(e);
    if (!rev_slide) return;
    if (lv_obj_has_state(cb, LV_STATE_CHECKED)) lv_obj_remove_state(rev_slide, LV_STATE_DISABLED);
    else lv_obj_add_state(rev_slide, LV_STATE_DISABLED);
    lv_obj_set_style_opa(rev_slide, lv_obj_has_state(cb, LV_STATE_CHECKED) ? LV_OPA_COVER : LV_OPA_40, 0);
}

static void checkpoint(lv_obj_t *parent, int state, const char *what, const char *detail) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    text(r, state > 0 ? LV_SYMBOL_OK : state < 0 ? LV_SYMBOL_CLOSE : LV_SYMBOL_WARNING, &lv_font_montserrat_24,
         state > 0 ? C_GREEN : state < 0 ? C_RED : C_AMBER);
    lv_obj_t *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_width(col, 1);
    text(col, what, &lv_font_montserrat_24, C_TEXT);
    wrap_text(col, detail, &lv_font_montserrat_20, C_MUTED);
}


static int role_slot(int r) {
    for (int i = 0; i < nsl; i++) if (SL[i].role == r) return i;
    return -1;
}

static lv_obj_t *build_inst_review(void) {
    lv_obj_t *s = scroll_screen("Check before installing", SCR_INSTALL);
    rev_slide = NULL;
    if (!rb_in_boot()) { multiboot_gate(s); return s; }
    load_boots();
    rb_disks_load(&DK, live);
    files_enter();
    const rb_entry *e = chosen("zip");
    char t[400], how[200], a[32], b[32];
    if (!nsl || !e) {
        wrap_text(card(s), "Choose a zip and plan the partitions first.", &lv_font_montserrat_24,
                  C_MUTED);
        if (e) on_tap(button(s, LV_SYMBOL_DRIVE "  Partitions (sized from the zip)", C_CARD2, C_TEXT, 76),
                      SCR_BI_DISK);
        return s;
    }
    if (bi_kind != 0) {
        wrap_text(card(s), "A zip installs an Android system. A Linux system (root, home) is installed from its "
                  "image in Boot > Add a system.", &lv_font_montserrat_24, C_MUTED);
        return s;
    }
    uint64_t sys = 0, need = zip_need(how, sizeof how, &sys);
    lv_obj_t *c = card(s);
    snprintf(t, sizeof t, "Into \"%s\"", bi_name);
    text(c, t, &lv_font_montserrat_28, C_TEXT);
    wrap_text(c, e->name, &lv_font_montserrat_20, C_MUTED);

    /* 1. sizes, per role */
    bool ok = true;
    if (need) {
        int main = role_slot(sys ? R_SYSTEM : R_ROOT);
        uint64_t mb = main >= 0 ? slot_bytes(&SL[main]) : 0, want = sys ? sys : need;
        rb_human_size(want, a, sizeof a);
        rb_human_size(mb, b, sizeof b);
        snprintf(t, sizeof t, "%s. Its %s partition: %s.", how, sys ? "system" : "root", main >= 0 ? b : "none");
        bool fit = main >= 0 && mb >= want;
        checkpoint(c, fit ? 1 : -1, fit ? "Size: it fits" : "Size: too small", t);
        ok &= fit;
        if (sys) {
            int d = role_slot(R_DATA);
            uint64_t db = d >= 0 ? slot_bytes(&SL[d]) : 0;
            rb_human_size(db, b, sizeof b);
            snprintf(t, sizeof t, "userdata: %s (at least 2 GiB)", d >= 0 ? b : "none");
            checkpoint(c, db >= (2ull << 30) ? 1 : -1, "Data partition", t);
            ok &= db >= (2ull << 30);
        }
    } else {
        checkpoint(c, 0, "Size: checked first", "Read from the zip on the phone before anything is written.");
    }
    /* 2. every partition touched */
    for (int i = 0; i < nsl; i++) {
        slot_text(&SL[i], t, sizeof t);
        size_t l = strlen(t);
        snprintf(t + l, sizeof t - l, ". Not a critical or do-not-touch partition.");
        char w[64];
        snprintf(w, sizeof w, "Partition: %s", ROLE[SL[i].role]);
        checkpoint(c, SL[i].src >= 0 && SL[i].act == 0 ? 0 : 1, w, t);
    }
    /* 3. the shrink */
    if (shrink_part >= 0 && shrink_part < DK.nparts) {
        const rb_dpart *p = &DK.part[shrink_part];
        rb_human_size(p->bytes, a, sizeof a);
        rb_human_size(p->bytes - ((uint64_t)shrink_gib << 30), b, sizeof b);
        bool kp = shrink_keeps();
        if (kp) {
            char w[200];
            keep_ok(p, w, sizeof w);
            snprintf(t, sizeof t, "%s %s " LV_SYMBOL_RIGHT " %s, files kept. %s Checked before and after; charger in.",
                     pname(p), a, b, w);
        } else {
            snprintf(t, sizeof t, "%s %s " LV_SYMBOL_RIGHT " %s, then formatted: everything in it is erased.", pname(p),
                     a, b);
        }
        for (int k = 0; k < nboots; k++) {
            const char *r = uses_role(BOOTS[k].id, p->name);
            if (r && !strcmp(r, "data")) {
                size_t l = strlen(t);
                snprintf(t + l, sizeof t - l, kp ? " %s keeps its files." : " %s starts like new.", BOOTS[k].name);
            }
        }
        checkpoint(c, 0, kp ? "Shrink, files kept" : "Shrink", t);
    }
    uint64_t left = 0;
    for (int k = 0; k < DK.ndisks; k++) left += disk_left(k, -1);
    rb_human_size(left, a, sizeof a);
    snprintf(t, sizeof t, "%s stays unallocated for later.", left ? a : "Nothing");
    checkpoint(c, 1, "Left unallocated", t);
    checkpoint(c, 1, "Snapshot first", "The partition table and the systems are saved before any change, so the "
                                       "layout can be put back.");
    if (!ok) {
        on_tap(button(s, LV_SYMBOL_DRIVE "  Change the plan", C_CARD2, C_TEXT, 76), SCR_BI_DISK);
        return s;
    }
    /* the acknowledgement names every partition that loses data */
    char lose[160] = "";
    for (int i = 0; i < nsl; i++)
        if (SL[i].src >= 0 && SL[i].act == 0) {
            size_t l = strlen(lose);
            snprintf(lose + l, sizeof lose - l, "%s%s", l ? ", " : "", pname(&DK.part[SL[i].src]));
        }
    if (shrink_part >= 0 && shrink_part < DK.nparts && !shrink_keeps()) {
        size_t l = strlen(lose);
        snprintf(lose + l, sizeof lose - l, "%s%s", l ? ", " : "", pname(&DK.part[shrink_part]));
    }
    for (int j = -1; don_manual && j < nxd; j++) {
        int pi = j < 0 ? shrink_part : xdon[j];
        if (pi < 0 || (j < 0 && !whole_set(pi))) continue;
        if (!whole_set(pi) && (xdon_gib[j] <= 0 || don_keep(pi))) continue;
        size_t l = strlen(lose);
        snprintf(lose + l, sizeof lose - l, "%s%s", l ? ", " : "", pname(&DK.part[pi]));
    }
    /* a checkbox label does not wrap: the details go in a line above it, the box gets a short label */
    lv_obj_t *ack = card(s);
    const char *label = "I checked the plan";
    if (lose[0]) {
        snprintf(t, sizeof t, "Everything in %s is erased.", lose);
        wrap_text(ack, t, &lv_font_montserrat_20, C_TEXT);
        label = "I copied off what I need";
    } else if (shrink_keeps()) {
        snprintf(t, sizeof t, "Files in %s are moved: keep the charger in.",
                 pname(&DK.part[shrink_part]));
        wrap_text(ack, t, &lv_font_montserrat_20, C_TEXT);
        label = "Charger in, copy made";
    }
    lv_obj_t *cb = lv_checkbox_create(ack);
    snprintf(t, sizeof t, "%s", label);
    lv_checkbox_set_text(cb, t);
    lv_obj_set_style_text_font(cb, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(cb, lv_color_hex(C_TEXT), 0);
    lv_obj_add_event_cb(cb, rev_ack, LV_EVENT_VALUE_CHANGED, NULL);
    rev_slide = slide_to(s, "Slide to install");
    slide_do(rev_slide, rev_go);
    rev_err = wrap_text(s, "", &lv_font_montserrat_20, C_RED);
    lv_obj_add_state(rev_slide, LV_STATE_DISABLED);
    lv_obj_set_style_opa(rev_slide, LV_OPA_40, 0);
    return s;
}

/* ---------- Lock screen ----------
 * A PIN keeps people at the phone out of RobustBoot. The boot menu stays usable (each system has its own lock).
 * Settings: lock=0|1, lock_timeout=<s>, lock_salt, lock_hash (the PIN is never stored, only a salted hash).
 * Previews: the model's lock_pin_demo=<digits>. */
static int lock_on, lock_secs = 60, lock_mode;   /* lock_mode 0: unlock, 1: set a new PIN */
static bool locked;
static int lock_return = SCR_HOME, lock_fails;
static char lock_pin[9], lock_entry[9];
static lv_obj_t *lock_dots, *lock_msg;
static const int lock_choices[4] = {15, 60, 300, 900};

static void lock_show(void) {
    char d[40] = "";
    size_t n = strlen(lock_entry);
    for (size_t i = 0; i < n; i++) strcat(d, LV_SYMBOL_BULLET " ");
    if (lock_dots) lv_label_set_text(lock_dots, n ? d : (lock_mode ? "New PIN" : "Enter PIN"));
}

/* FNV-1a 64 over salt+PIN, 200000 rounds: not stored in clear, and slow to try every PIN */
static void pin_hash(const char *salt, const char *pin, char out[17]) {
    uint64_t h = 1469598103934665603ULL;
    for (int r = 0; r < 200000; r++) {
        for (const char *p = salt; *p; p++) { h ^= (uint8_t)*p; h *= 1099511628211ULL; }
        for (const char *p = pin; *p; p++) { h ^= (uint8_t)*p; h *= 1099511628211ULL; }
        h ^= (uint64_t)r;
    }
    snprintf(out, 17, "%016llx", (unsigned long long)h);
}
static bool lock_demo;   /* previews: lock_pin holds the demo PIN itself */
static void lock_save(void) {
    if (!live) return;
    rb_setting_set_int("lock", lock_on);
    rb_setting_set_int("lock_timeout", lock_secs);
}
static void lock_toggle_cb(lv_event_t *e) {
    (void)e;
    if (!lock_on && !lock_pin[0]) { lock_mode = 1; lv_async_call(go_now, (void *)(intptr_t)SCR_LOCK); return; }
    lock_on = !lock_on;
    lock_save();
    lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
}
static void lock_after_cb(lv_event_t *e) {
    (void)e;
    int next = lock_choices[0];
    for (int i = 0; i < 4; i++) if (lock_choices[i] == lock_secs) next = lock_choices[(i + 1) % 4];
    lock_secs = next;
    lock_save();
    lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
}
static uint32_t lock_wait_until;   /* after 5 wrong PINs: no tries for 30 s */

static void lock_key(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    size_t n = strlen(lock_entry);
    if (k <= 9 && n < 8) { lock_entry[n] = (char)('0' + k); lock_entry[n + 1] = 0; }
    else if (k == 10 && n) lock_entry[n - 1] = 0;
    else if (k == 11) {
        if (lock_mode == 1) {
            if (n < 4) { lv_label_set_text(lock_msg, "At least 4 digits"); return; }
            if (live) {
                char salt[24], hx[17];
                snprintf(salt, sizeof salt, "%lx%x", (unsigned long)time(NULL), (unsigned)getpid());
                pin_hash(salt, lock_entry, hx);
                rb_setting_set_str("lock_salt", salt);
                rb_setting_set_str("lock_hash", hx);
                snprintf(lock_pin, sizeof lock_pin, "set");
            } else snprintf(lock_pin, sizeof lock_pin, "%s", lock_entry);
            lock_entry[0] = 0;
            lock_mode = 0;
            lock_on = 1;
            lock_save();
            lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
            return;
        }
        if (lv_tick_get() < lock_wait_until) { lock_entry[0] = 0; lv_label_set_text(lock_msg, "Wait 30 s"); return; }
        char hx[17] = "";
        if (!lock_demo) pin_hash(rb_setting_str("lock_salt", ""), lock_entry, hx);
        if (lock_demo ? !strcmp(lock_entry, lock_pin) : !strcmp(hx, rb_setting_str("lock_hash", "-"))) {
            locked = false;
            lock_fails = 0;
            lock_entry[0] = 0;
            lv_display_trigger_activity(NULL);
            lv_async_call(go_now, (void *)(intptr_t)lock_return);
            return;
        }
        lock_fails++;
        lock_entry[0] = 0;
        if (lock_fails >= 5) lock_wait_until = lv_tick_get() + 30000;
        char m[64];
        snprintf(m, sizeof m, "Wrong PIN (%d)%s", lock_fails, lock_fails >= 5 ? ": wait 30 s" : "");
        lv_label_set_text(lock_msg, m);
    }
    lock_show();
}

static lv_obj_t *build_lock(void) {
    lv_obj_t *s = screen_base();
    lock_entry[0] = 0;
    if (lock_mode == 1) status_bar(s, "New PIN", SCR_SETTINGS);
    else status_bar(s, "RobustBoot", -1);
    lv_obj_t *c = card(s);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    text(c, lock_mode ? LV_SYMBOL_EDIT : LV_SYMBOL_EYE_CLOSE, &lv_font_montserrat_36, C_ACCENT);
    text(c, lock_mode ? "Choose a PIN for RobustBoot" : "RobustBoot is locked", &lv_font_montserrat_28, C_TEXT);
    lock_dots = text(c, "", &lv_font_montserrat_36, C_TEXT);
    lock_msg = text(c, lock_mode ? "4 to 8 digits" : "", &lv_font_montserrat_20, C_RED);
    if (!lock_mode && rb_get("lock_pin_demo", NULL)) {
        char d[64];
        snprintf(d, sizeof d, "Demo build: the PIN is %s", rb_get("lock_pin_demo", ""));
        text(c, d, &lv_font_montserrat_20, C_MUTED);
    }
    lock_show();
    lv_obj_t *pad = box(s, C_BG, 0);
    lv_obj_set_size(pad, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pad, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_all(pad, 0, 0);
    lv_obj_set_style_pad_column(pad, 16, 0);
    lv_obj_set_style_pad_row(pad, 16, 0);
    const int order[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11};
    for (int i = 0; i < 12; i++) {
        int k = order[i];
        char l[8];
        snprintf(l, sizeof l, "%s", k == 10 ? LV_SYMBOL_BACKSPACE : k == 11 ? LV_SYMBOL_OK : "");
        if (k <= 9) snprintf(l, sizeof l, "%d", k);
        lv_obj_t *b = button(pad, l, k == 11 ? C_ACCENT : C_CARD, k == 11 ? 0xffffff : C_TEXT, 110);
        lv_obj_set_width(b, (W - 2 * PAD - 32) / 3);
        lv_obj_add_event_cb(b, lock_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    }
    if (!lock_mode) {
        wrap_text(s, "The boot menu works without the PIN.", &lv_font_montserrat_20, C_MUTED);
    }
    return s;
}

static void lock_settings(lv_obj_t *s) {
    lv_obj_t *c = card(s);
    section(c, "LOCK SCREEN");
    lv_obj_t *r = toggle_row(c, "Lock RobustBoot", "A PIN to use RobustBoot; the boot menu works without it",
                             lock_on);
    lv_obj_set_clickable(lv_obj_get_child(r, -1), false);   /* the whole row toggles */
    lv_obj_set_clickable(r, true);
    mark_control(r);
    lv_obj_add_event_cb(r, lock_toggle_cb, LV_EVENT_CLICKED, NULL);   /* no PIN yet: choose one first */
    char t[32];
    if (lock_secs < 60) snprintf(t, sizeof t, "%d s", lock_secs);
    else snprintf(t, sizeof t, "%d min", lock_secs / 60);
    lv_obj_t *v = value_row(c, "Lock after", t);
    lv_obj_set_clickable(v, true);
    mark_control(v);
    lv_obj_add_event_cb(v, lock_after_cb, LV_EVENT_CLICKED, NULL);
    if (!lock_on) lv_obj_set_style_opa(v, LV_OPA_50, 0);
    lv_obj_t *cp = value_row(c, "Change PIN", lock_pin[0] ? "set" : "not set");
    on_pick(cp, SCR_LOCK, &lock_mode, 1);
    wrap_text(c, "Keeps people at the phone out. It cannot stop a computer with fastboot.",
              &lv_font_montserrat_20, C_MUTED);
}

/* On the phone: lock after the chosen time without a touch */
static void lock_tick(lv_timer_t *timer) {
    (void)timer;
    if (!lock_on || locked || !lock_pin[0] || current == SCR_LOCK || current == SCR_BOOTMENU) return;
    if (lv_display_get_inactive_time(NULL) < (uint32_t)lock_secs * 1000) return;
    locked = true;
    lock_mode = 0;
    lock_return = current;
    lv_async_call(go_now, (void *)(intptr_t)SCR_LOCK);
}

/* The menu at power-up. The countdown starts the default; any touch stops it. */
static void menu_stop(lv_event_t *e) {
    (void)e;
    if (menu_timer) { lv_timer_delete(menu_timer); menu_timer = NULL; }
    if (menu_count_label) lv_label_set_text(menu_count_label, "Waiting for your choice");
}

void rb_ui_key_activity(void) { if (menu_timer) menu_stop(NULL); }

static void reboot_cb(lv_event_t *e);
static void menu_gone(lv_event_t *e) {
    (void)e;
    if (menu_timer) { lv_timer_delete(menu_timer); menu_timer = NULL; }
    menu_count_label = NULL;
    menu_bar = NULL;
}

static void menu_tick(lv_timer_t *timer) {
    (void)timer;
    if (!menu_count_label) return;
    if (--menu_left <= 0) {
        lv_timer_delete(menu_timer);
        menu_timer = NULL;
        sel_boot = default_boot();
        lv_async_call(go_now, (void *)(intptr_t)SCR_BOOTING);
        return;
    }
    char t[96];
    snprintf(t, sizeof t, "Starting %s in %d s  " LV_SYMBOL_BULLET "  touch to wait", BOOTS[default_boot()].name, menu_left);
    lv_label_set_text(menu_count_label, t);
    if (menu_bar && menu_wait > 0) lv_bar_set_value(menu_bar, menu_left * 100 / menu_wait, LV_ANIM_ON);
}

static lv_obj_t *build_bootmenu(void) {
    lv_obj_t *s = screen_base();
    load_boots();
    if (sel_boot < 0 || sel_boot >= nboots) sel_boot = default_boot();
    lv_obj_t *h = row(s, 12);
    lv_obj_set_style_pad_top(h, 10, 0);
    text(h, "Multiboot Menu", &lv_font_montserrat_36, C_TEXT);
    spacer(h);
    text(h, rb_get("time", ""), &lv_font_montserrat_24, C_MUTED);

    for (int i = 0; i < nboots; i++) boot_row(s, i, true, SCR_BOOTING);

    lv_obj_t *cd = card(s);
    menu_left = atoi(cfg("bootmenu_wait", "5"));
    if (menu_left < 1) menu_left = 5;
    char t[96];
    int d = default_boot();
    if (d < 0) {   /* nothing installed: nothing counts down */
        menu_count_label = NULL;
        menu_bar = NULL;
        text(cd, "No OS to boot", &lv_font_montserrat_28, C_TEXT);
        wrap_text(cd, "Install one from RobustBoot " LV_SYMBOL_RIGHT " Install.", &lv_font_montserrat_20, C_MUTED);
    } else {
        snprintf(t, sizeof t, "Starting %s in %d s  " LV_SYMBOL_BULLET "  touch to wait", BOOTS[d].name, menu_left);
        menu_count_label = text(cd, t, &lv_font_montserrat_24, C_TEXT);
        menu_wait = menu_left;
        menu_bar = bar(cd, 100, C_GREEN, 10);
        setting_switch(cd, "Remember this choice", NULL, "bootmenu_remember", 1);
    }

    spacer(s);
    lv_obj_t *br = row(s, 12);
    lv_obj_t *rb = button(br, LV_SYMBOL_SETTINGS "  RobustBoot", C_CARD, C_TEXT, 84);
    lv_obj_set_flex_grow(rb, 1);
    on_tap(rb, SCR_HOME);
    lv_obj_t *po = button(br, LV_SYMBOL_POWER "  Power off", C_CARD, C_AMBER, 84);
    lv_obj_set_flex_grow(po, 1);
    lv_obj_add_event_cb(po, reboot_cb, LV_EVENT_CLICKED, (void *)"shutdown,");
    lv_obj_t *hint = text(s, "Volume keys move, Power starts", &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_width(hint, LV_PCT(100));
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);

    /* previews stay still; the phone counts down only at power-up (opened from recovery, it waits for a tap) */
    if (live && d >= 0 && strstr(rb_get("booted_from", ""), "boot partition")) {
        menu_timer = lv_timer_create(menu_tick, 1000, NULL);
        lv_obj_add_event_cb(s, menu_stop, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(s, menu_gone, LV_EVENT_DELETE, NULL);
    }
    return s;
}

/* Handing over to the chosen system. On the phone: rb-launch.sh (the launch slot: copied to recovery, restart) or,
 * with boot_kexec, rb-kexec-boot.sh (RAM only); each reports its steps in /tmp/rb-boot.status, which this screen
 * polls. Where a boot item's image is: bootimg=<id>|<file or partition> */
static const char *boot_image_of(const boot_entry *b) {
    static char path[160];
    const char *v;
    for (int k = 0; (v = rb_get_n("bootimg", k)); k++) {
        char id[24];
        if (sscanf(v, "%23[^|]|%159s", id, path) == 2 && !strcmp(id, b->id)) return path;
    }
    return NULL;
}
static int boot_run = -1;              /* the entry being started, -1 none */
static lv_timer_t *boot_poll;
/* redraws the booting screen while it is shown; it outlives each redraw and stops itself once the screen is left */
static void boot_poll_cb(lv_timer_t *t) {
    if (current != SCR_BOOTING) {
        lv_timer_delete(t);
        boot_poll = NULL;
        return;
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_BOOTING);
}
static void boot_leave(lv_event_t *e) {
    (void)e;
    boot_run = -1;
    lv_async_call(go_now, (void *)(intptr_t)SCR_BOOT);
}

static void boot_yes_cb(lv_event_t *e) {
    (void)e;
    boot_confirmed = true;
    lv_async_call(go_now, (void *)(intptr_t)SCR_BOOTING);
}
static void boot_no_cb(lv_event_t *e) {
    (void)e;
    boot_run = -1;
    lv_async_call(go_now, (void *)(intptr_t)(boot_from == SCR_BOOTING ? SCR_BOOT : boot_from));
}
static lv_obj_t *build_booting(void) {
    lv_obj_t *s = screen_base();
    load_boots();
    if (sel_boot < 0 || sel_boot >= nboots) sel_boot = default_boot();
    if (sel_boot < 0) return build_boot();
    const boot_entry *b = &BOOTS[sel_boot];
    if (boot_from != SCR_BOOTMENU && !boot_confirmed && boot_run != sel_boot) {   /* asked first */
        spacer(s);
        char t[220];
        snprintf(t, sizeof t, "Start %s?", b->name);
        wrap_text(s, t, &lv_font_montserrat_36, C_TEXT);
        snprintf(t, sizeof t, "from %s", b->where);
        wrap_text(s, t, &lv_font_montserrat_20, C_MUTED);
        lv_obj_t *c = card(s);
        wrap_text(c, "RobustBoot closes and the phone starts this system. To come back to RobustBoot, restart the phone.",
                  &lv_font_montserrat_20, C_MUTED);
        snprintf(t, sizeof t, LV_SYMBOL_PLAY "  Start %s", b->name);
        lv_obj_t *y = button(s, t, C_CARD2, C_GREEN, 76);
        lv_obj_add_event_cb(y, boot_yes_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *n = button(s, LV_SYMBOL_CLOSE "  Cancel", C_CARD, C_TEXT, 64);
        lv_obj_add_event_cb(n, boot_no_cb, LV_EVENT_CLICKED, NULL);
        return s;
    }
    spacer(s);
    lv_obj_t *col = column(box(s, C_BG, 0), 6);
    lv_obj_set_size(col, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *sp = lv_spinner_create(col);
    lv_obj_set_size(sp, 120, 120);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(sp, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(sp, 10, LV_PART_MAIN);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_CARD2), LV_PART_MAIN);
    lv_obj_set_style_margin_bottom(sp, 24, 0);
    char t[200];
    snprintf(t, sizeof t, "Starting %s", b->name);
    text(col, t, &lv_font_montserrat_36, C_TEXT);
    snprintf(t, sizeof t, "from %s", b->where);
    text(col, t, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *c = card(s);
    const char *img = boot_image_of(b);
    bool kx = rb_setting_int("boot_kexec", 0);
    if (live && img) {
        if (boot_run != sel_boot) {   /* start it once; redraws only read the progress */
            boot_run = sel_boot;
            if (rb_setting_int("bootmenu_remember", rb_get_int("bootmenu_remember", 1)))
                rb_setting_set_str("boot_default", b->id);   /* the one picked starts by itself next time */
            unlink("/tmp/rb-boot.status");
            char cmd[300];
            snprintf(cmd, sizeof cmd, "/system/bin/sh /system/bin/%s '%s' >/dev/null 2>&1 &",
                     kx ? "rb-kexec-boot.sh" : "rb-launch.sh", img);
            if (system(cmd)) fprintf(stderr, "rb-ui: cannot start %s\n", cmd);
        }
        static const char *kx_names[][2] = {{"read", "Boot image read"}, {"unpack", "Kernel unpacked"},
                                            {"cmdline", "Command line built"}, {"loaded", "Loaded into memory (kexec)"},
                                            {"go", "Handing over"}};
        static const char *slot_names[][2] = {{"read", "Boot image read"}, {"check", "Launch slot checked"},
                                              {"write", "Put in the launch slot (recovery)"},
                                              {"restart", "Restarting into it"}, {"-", ""}};
        const char *(*names)[2] = kx ? kx_names : slot_names;
        int nn = kx ? 5 : 4;
        char line[300], st[5][160] = {{0}}, why[240] = "";
        FILE *f = fopen("/tmp/rb-boot.status", "r");
        while (f && fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0;
            if (!strncmp(line, "fail ", 5)) snprintf(why, sizeof why, "%s", line + 5);
            for (int i = 0; i < nn; i++) {
                size_t l = strlen(names[i][0]);
                if (!strncmp(line, "ok ", 3) && !strncmp(line + 3, names[i][0], l))
                    snprintf(st[i], sizeof st[i], "%s", line[3 + l] ? line + 4 + l : "done");
            }
        }
        if (f) fclose(f);
        bool pending = true;
        for (int i = 0; i < nn; i++) {
            lv_obj_t *r = row(c, 12);
            lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
            bool ok = st[i][0], now = !ok && pending;
            if (!ok) pending = false;
            text(r, ok ? LV_SYMBOL_OK : now ? (why[0] ? LV_SYMBOL_CLOSE : LV_SYMBOL_RIGHT) : LV_SYMBOL_DUMMY " ",
                 &lv_font_montserrat_24, ok ? C_GREEN : now ? (why[0] ? C_RED : C_ACCENT) : C_MUTED);
            lv_obj_t *col2 = column(box(r, C_CARD, 0), 2);
            lv_obj_set_style_bg_opa(col2, LV_OPA_TRANSP, 0);
            lv_obj_set_size(col2, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(col2, 1);
            lv_obj_set_width(col2, 1);
            text(col2, names[i][1], &lv_font_montserrat_24, ok || now ? C_TEXT : C_MUTED);
            if (ok && strcmp(st[i], "done")) wrap_text(col2, st[i], &lv_font_montserrat_20, C_MUTED);
            if (now && why[0]) wrap_text(col2, why, &lv_font_montserrat_20, C_RED);
        }
        spacer(s);
        if (why[0]) {
            lv_obj_t *bk = button(s, "Back", C_CARD, C_TEXT, 72);
            lv_obj_add_event_cb(bk, boot_leave, LV_EVENT_CLICKED, NULL);
        } else {
            lv_obj_t *n = text(s, kx ? "The screen goes dark for a moment" : "The phone restarts into it (about 10 s); "
                               "when it restarts, RobustBoot comes back", &lv_font_montserrat_20, C_MUTED);
            lv_obj_set_width(n, LV_PCT(100));
            lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
            if (!boot_poll) boot_poll = lv_timer_create(boot_poll_cb, 400, NULL);
        }
        return s;
    }
    const char *steps[4] = {"Boot image read", "Launch slot checked", "Put in the launch slot (recovery)",
                            "Restarting into it"};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *r = row(c, 12);
        text(r, i < 3 ? LV_SYMBOL_OK : LV_SYMBOL_RIGHT, &lv_font_montserrat_24, i < 3 ? C_GREEN : C_ACCENT);
        text(r, steps[i], &lv_font_montserrat_24, C_TEXT);
    }
    if (strstr(b->flags, "default") == NULL && rb_setting_int("bootmenu_remember", rb_get_int("bootmenu_remember", 1)))
        text(c, LV_SYMBOL_SAVE "  Saved as the default", &lv_font_montserrat_20, C_GREEN);
    spacer(s);
    lv_obj_t *n = text(s, live ? "Not installed yet: there is nothing to start" : "Preview: nothing is started",
                       &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_width(n, LV_PCT(100));
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    on_tap(button(s, "Back", C_CARD, C_MUTED, 72), SCR_BOOT);
    return s;
}

/* ---------- Logs (TWRP: Copy Log, with kernel log and logcat) ---------- */

/* The last lines of a text file (the last boot's console, kept by pstore) */
static int tail_file(const char *path, char *out, int len, int lines) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    static char buf[65536];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    int k = 0;
    char *p = buf + n;
    while (p > buf && k <= lines) if (*--p == '\n') k++;
    snprintf(out, len, "%s", p == buf ? p : p + 1);
    return (int)strlen(out);
}
static const char *pstore_file(void) {
    static const char *const P[3] = {"/sys/fs/pstore/console-ramoops-0", "/sys/fs/pstore/console-ramoops",
                                     "/proc/last_kmsg"};
    for (int i = 0; i < 3; i++) if (access(P[i], R_OK) == 0) return P[i];
    return NULL;
}
static int log_pstore_i;
static bool lg_rb = true, lg_kernel = true, lg_logcat = true, lg_pstore = true;
static void logs_save_cb(lv_event_t *e) {
    (void)e;
    const char *argv[8];
    int n = 0, k = backup_storage();
    if (k < 0) return;
    static char dir[300];
    char id[32];
    time_t now = time(NULL);
    strftime(id, sizeof id, "%Y-%m-%d-%H%M%S", localtime(&now));
    snprintf(dir, sizeof dir, "%s/RobustBoot-logs/%s", STOR[k].path, id);
    argv[n++] = "save-logs";
    argv[n++] = dir;
    if (lg_rb) argv[n++] = "rb";
    if (lg_kernel) argv[n++] = "kernel";
    if (lg_logcat) argv[n++] = "logcat";
    if (lg_pstore) argv[n++] = "pstore";
    op_runv(SCR_LOGS, n, argv);
}

static lv_obj_t *build_logs(void) {
    lv_obj_t *s = scroll_screen("Logs", SCR_HOME);
    lv_obj_t *p = card(s);
    lv_obj_t *pr = row(p, 12);
    const char *ps = live ? pstore_file() : "demo";
    text(pr, LV_SYMBOL_WARNING, &lv_font_montserrat_28, ps ? C_AMBER : C_MUTED);
    lv_obj_t *pc = column(box(pr, C_CARD, 0), 2);
    lv_obj_set_size(pc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(pc, 1);
    text(pc, "Last boot", &lv_font_montserrat_28, C_TEXT);
    text(pc, ps ? (live ? "Its console was saved (pstore)" : rb_get("pstore", "Nothing saved")) : "Nothing saved",
         &lv_font_montserrat_20, C_MUTED);
    if (ps) on_pick(small_button(pr, log_pstore_i ? "Kernel log" : "View", C_ACCENT), SCR_LOGS, &log_pstore_i,
                    !log_pstore_i);

    lv_obj_t *k = card(s);
    lv_obj_t *kr = row(k, 12);
    text(kr, log_pstore_i ? "Last boot's console" : "Kernel log", &lv_font_montserrat_28, C_TEXT);
    spacer(kr);
    if (live && !log_pstore_i) chip(kr, LV_SYMBOL_REFRESH " live", C_GREEN);
    lv_obj_t *code = box(k, C_BG, 12);
    lv_obj_set_size(code, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(code, 14, 0);
    static char klog[2400];
    int got = !live ? 0 : log_pstore_i ? (ps ? tail_file(ps, klog, sizeof klog, 22) : -1)
                                       : rb_kernel_log_tail(klog, sizeof klog, 22);
    if (got <= 0)
        snprintf(klog, sizeof klog, "%s", live ? "(it cannot be read)" : rb_get("demo_klog", "(on the phone: the newest kernel messages)"));
    lv_obj_t *kl = wrap_text(code, klog, &lv_font_montserrat_20, C_TEXT);
    lv_label_set_long_mode(kl, LV_LABEL_LONG_WRAP);

    lv_obj_t *c = card(s);
    int dk = backup_storage();
    char t[96];
    snprintf(t, sizeof t, "Save to the %s", dk >= 0 ? STOR[dk].name : "SD card");
    text(c, t, &lv_font_montserrat_28, C_TEXT);
    flag_switch(c, "RobustBoot log", NULL, &lg_rb);
    flag_switch(c, "Kernel log", NULL, &lg_kernel);
    flag_switch(c, "Android log (logcat)", NULL, &lg_logcat);
    flag_switch(c, "Last boot (pstore)", NULL, &lg_pstore);
    if (dk >= 0) {
        lv_obj_add_event_cb(button(c, LV_SYMBOL_SAVE "  Save logs", C_ACCENT, 0xffffff, 76), logs_save_cb,
                            LV_EVENT_CLICKED, NULL);
    } else wrap_text(c, "No storage mounted.", &lv_font_montserrat_20, C_AMBER);
    return s;
}

/* ---------- Terminal (TWRP: Terminal, "Open Terminal Here") ---------- */

/* Each command runs with sh in the folder that was open in Files (or /), rb-tools first on PATH, for at most 30 s.
 * The output stays while RobustBoot runs (the newest 6 KiB). */
static char term_buf[6144];
static void term_add(const char *t) {
    size_t n = strlen(term_buf), l = strlen(t);
    if (l >= sizeof term_buf) { t += l - (sizeof term_buf - 1); l = sizeof term_buf - 1; }
    if (n + l >= sizeof term_buf) {   /* drop the oldest */
        size_t cut = n + l - (sizeof term_buf - 1);
        memmove(term_buf, term_buf + cut, n - cut + 1);
        n -= cut;
    }
    memcpy(term_buf + n, t, l + 1);
}
static void term_run_cb(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    const char *c = lv_textarea_get_text(ta);
    if (!c || !c[0]) return;
    char line[600];
    snprintf(line, sizeof line, "%s # %s\n", cwd[0] ? cwd : "/", c);
    term_add(line);
    if (live) {
        char cmd[1400];
        snprintf(cmd, sizeof cmd, "cd ");
        sh_arg(cmd, sizeof cmd, cwd[0] ? cwd : "/");
        size_t n = strlen(cmd);
        snprintf(cmd + n, sizeof cmd - n, " && PATH=/rb/bin:$PATH timeout 30 sh -c ");
        sh_arg(cmd, sizeof cmd, c);
        n = strlen(cmd);
        snprintf(cmd + n, sizeof cmd - n, " 2>&1 </dev/null");
        FILE *f = popen(cmd, "r");
        char out[1024];
        size_t r;
        while (f && (r = fread(out, 1, sizeof out - 1, f)) > 0) { out[r] = 0; term_add(out); }
        if (f) {
            int st = pclose(f);
            if (st) { snprintf(out, sizeof out, "(exit %d)\n", WIFEXITED(st) ? WEXITSTATUS(st) : -1); term_add(out); }
        }
    } else term_add("(preview: nothing runs)\n");
    lv_textarea_set_text(ta, "");
    lv_async_call(go_now, (void *)(intptr_t)SCR_TERMINAL);
}

static lv_obj_t *build_terminal(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Terminal", SCR_HOME);
    lv_obj_t *out = box(s, C_BG, 12);
    lv_obj_set_width(out, LV_PCT(100));
    lv_obj_set_flex_grow(out, 1);
    lv_obj_set_style_pad_all(out, 14, 0);
    lv_obj_set_style_border_width(out, 1, 0);
    lv_obj_set_style_border_color(out, lv_color_hex(C_LINE), 0);
    lv_obj_set_scrollable(out, true);
    if (!term_buf[0]) term_add("RobustBoot shell (root). rb-tools are on PATH: sgdisk, blkid, mkfs.*, fsck.*, "
                               "bsdtar, zstd ... Each command may run 30 s.\n");
    lv_obj_t *l = wrap_text(out, term_buf, &lv_font_montserrat_20, C_GREEN);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_update_layout(out);
    lv_obj_scroll_to_y(out, LV_COORD_MAX, LV_ANIM_OFF);
    lv_obj_t *ta = lv_textarea_create(s);
    lv_obj_set_size(ta, LV_PCT(100), 70);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_placeholder_text(ta, "command, then Enter");
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_24, 0);
    lv_obj_add_event_cb(ta, term_run_cb, LV_EVENT_READY, NULL);
    keyboard(s, ta);
    return s;
}

/* ---------- Settings (TWRP: Settings, Screen, Vibration, Time zone, Language, backup options) ---------- */

/* The panel's backlight: /sys/class/backlight/<first>/brightness, else the lcd-backlight LED */
static char bl_path[128];
static int bl_max = 255;
static bool bl_find(void) {
    if (bl_path[0]) return true;
    if (!live) return false;
    static const char *const LED = "/sys/class/leds/lcd-backlight";
    char base[96] = "", mx[140], v[16];
    DIR *d = opendir("/sys/class/backlight");
    struct dirent *de;
    while (d && (de = readdir(d))) if (de->d_name[0] != '.') { snprintf(base, sizeof base, "/sys/class/backlight/%s", de->d_name); break; }
    if (d) closedir(d);
    if (!base[0] && access(LED, F_OK) == 0) snprintf(base, sizeof base, "%s", LED);
    if (!base[0]) return false;
    snprintf(bl_path, sizeof bl_path, "%s/brightness", base);
    snprintf(mx, sizeof mx, "%s/max_brightness", base);
    if (rb_read_line(mx, v, sizeof v) == 0 && atoi(v) > 0) bl_max = atoi(v);
    return true;
}
static void bl_set(int pct) {   /* 0 = off */
    /* The LED that really lights the panel (device.env DISPLAY_BACKLIGHT_LED). It follows lcd-backlight through a
     * trigger that the panel driver can break ("Panel has gone bad after setting LiveDisplay mode"): the broken link
     * then copies a 0 over it after every lcd-backlight write, and the screen goes black. So the link is cut first,
     * and this LED is set directly, on its own scale; lcd-backlight is left alone. */
    const char *led = rb_get("backlight_led", NULL);
    if (led && *led) {
        char tp[160], mx[16];
        static bool unlinked;
        if (!unlinked) {
            snprintf(tp, sizeof tp, "%s/trigger", led);
            FILE *tf = fopen(tp, "w");
            if (tf) { fputs("none", tf); fclose(tf); unlinked = true; }
        }
        snprintf(tp, sizeof tp, "%s/max_brightness", led);
        int m = rb_read_line(tp, mx, sizeof mx) == 0 && atoi(mx) > 0 ? atoi(mx) : 255;
        snprintf(tp, sizeof tp, "%s/brightness", led);
        FILE *w = fopen(tp, "w");
        if (w) { fprintf(w, "%d", pct <= 0 ? 0 : pct * m / 100 > 0 ? pct * m / 100 : 1); fclose(w); }
        if (unlinked) return;
    }
    if (!bl_find()) return;
    FILE *f = fopen(bl_path, "w");
    if (f) { fprintf(f, "%d", pct <= 0 ? 0 : pct * bl_max / 100 > 0 ? pct * bl_max / 100 : 1); fclose(f); }
}
static void brightness_cb(lv_event_t *e) {
    int v = lv_slider_get_value(lv_event_get_target(e));
    bl_set(v);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) rb_setting_set_int("brightness", v);
}
/* Screen off after a while without a touch: the backlight goes off and a touch anywhere only wakes it */
static const char *const SO_V[5] = {"120", "300", "0", "30", "60"};
static const char *const SO_L[5] = {"2 min", "5 min", "Never", "30 s", "1 min"};
static const cycle_def SCREEN_OFF = {"screen_off", SO_V, SO_L, 5};
static lv_obj_t *wake_layer;
static void wake_cb(lv_event_t *e) {
    (void)e;
    if (wake_layer) { lv_obj_delete_async(wake_layer); wake_layer = NULL; }
    bl_set(rb_setting_int("brightness", 70));
}
bool rb_ui_key_wake(void) {
    if (!wake_layer) return false;
    wake_cb(NULL);
    lv_display_trigger_activity(NULL);   /* the swallowed key is activity too, or the screen goes off again */
    return true;
}
static void screen_off_tick(lv_timer_t *t) {
    (void)t;
    int secs = atoi(cfg("screen_off", "120"));
    if (wake_layer || secs <= 0 || current == SCR_BOOTMENU || current == SCR_BOOTING) return;
    if (lv_display_get_inactive_time(NULL) < (uint32_t)secs * 1000) return;
    wake_layer = lv_obj_create(lv_layer_top());   /* catches the waking touch so it presses nothing */
    lv_obj_remove_style_all(wake_layer);
    lv_obj_set_size(wake_layer, LV_PCT(100), LV_PCT(100));
    lv_obj_set_clickable(wake_layer, true);
    lv_obj_add_event_cb(wake_layer, wake_cb, LV_EVENT_PRESSED, NULL);
    bl_set(0);
}
static const char *const REVERT_KEYS[] = {"orientation", "brightness", "screen_off",
                                           "install_wipe_cache", "install_reboot", "bootmenu_show", "bootmenu_wait",
                                           "bootmenu_remember", "boot_kexec"};
static const char *const REVERT_VALS[] = {"0", "70", "120", "0", "0", "multi", "5", "1", "0"};
static void defaults_cb(lv_event_t *e) {
    (void)e;
    for (size_t i = 0; i < sizeof REVERT_KEYS / sizeof REVERT_KEYS[0]; i++) rb_setting_set_str(REVERT_KEYS[i], REVERT_VALS[i]);
    bl_set(70);
    rb_orient_apply();
    lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
}

static void lock_settings(lv_obj_t *s);
static void orientation_cb(lv_event_t *e) {
    rb_setting_set_int("orientation", (int)(intptr_t)lv_event_get_user_data(e));
    rb_orient_apply();
    lv_async_call(go_now, (void *)(intptr_t)current);
}

static lv_obj_t *build_settings(void) {
    lv_obj_t *s = scroll_screen("Settings", SCR_HOME);
    lv_obj_t *ab = row_box(s, C_CARD, 20, 16);
    lv_obj_set_style_pad_all(ab, 20, 0);
    lv_obj_t *lg = box(ab, C_ACCENT, 14);
    lv_obj_set_size(lg, 60, 60);
    lv_obj_center(text(lg, "RB", &lv_font_montserrat_24, 0xffffff));
    lv_obj_t *ac = column(box(ab, C_CARD, 0), 2);
    lv_obj_set_size(ac, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(ac, 1);
    text(ac, "About RobustBoot", &lv_font_montserrat_28, C_TEXT);
    text(ac, "Version " RB_VERSION, &lv_font_montserrat_20, C_MUTED);
    text(ab, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
    on_tap(ab, SCR_ABOUT);
    mark_control(ab);
    lock_settings(s);
    lv_obj_t *c = card(s);
    section(c, "INSTALL");
    setting_switch(c, "Wipe caches after an install", NULL, "install_wipe_cache", 0);
    setting_switch(c, "Restart after an install", NULL, "install_reboot", 0);
    section(c, "DISPLAY");
    wrap_text(c, "Orientation", &lv_font_montserrat_24, C_TEXT);
    lv_obj_t *orr = row(c, 10);
    static const char *const ON[4] = {"0\xc2\xb0", "90\xc2\xb0", "180\xc2\xb0", "270\xc2\xb0"};
    for (int i = 0; i < 4; i++) {
        bool on = (rb_setting_int("orientation", 0) & 3) == i;
        lv_obj_t *b = button(orr, ON[i], on ? C_ACCENT : C_CARD2, on ? 0xffffff : C_TEXT, 60);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_add_event_cb(b, orientation_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_t *br = row(c, 12);
    text(br, LV_SYMBOL_IMAGE, &lv_font_montserrat_24, C_MUTED);
    lv_obj_t *sl = lv_slider_create(br);
    lv_obj_set_flex_grow(sl, 1);
    lv_slider_set_range(sl, 5, 100);
    lv_slider_set_value(sl, rb_setting_int("brightness", 70), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_add_event_cb(sl, brightness_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sl, brightness_cb, LV_EVENT_RELEASED, NULL);
    cycle_row(c, "Screen off after", &SCREEN_OFF);
    lv_obj_add_event_cb(button(s, LV_SYMBOL_REFRESH "  Restore defaults", C_CARD, C_TEXT, 76), defaults_cb,
                        LV_EVENT_CLICKED, NULL);
    return s;
}

/* ---------- Wi-Fi ----------
 * rb-wifi.sh does the work in the background; this screen shows its state and the networks it found, and redraws
 * when either file changes. Saved networks: the ssid="..." lines of /cache/robustboot/wifi/wpa.conf. */
#define WIFI_MAX 24
typedef struct { int dbm; bool lock, saved; char ssid[64]; } wifi_net;
static wifi_net NETS[WIFI_MAX];
static int nnets, wifi_pick = -1;
static lv_timer_t *wifi_timer;
static char wifi_seen[400];

static long wifi_log_from;   /* where the last join attempt's part of wpa_supplicant's log starts */
static void wifi_run(const char *cmd, const char *a, const char *b) {
    if (!live) return;
    if (!strcmp(cmd, "connect")) wifi_log_from = file_size("/tmp/rb-wpa.log");
    char c[400] = "sh /system/bin/rb-wifi.sh ";
    size_t n = strlen(c);
    snprintf(c + n, sizeof c - n, "%s", cmd);
    if (a) sh_arg(c, sizeof c, a);
    if (b) sh_arg(c, sizeof c, b);
    n = strlen(c);
    snprintf(c + n, sizeof c - n, " </dev/null >/dev/null 2>&1 &");
    if (system(c)) fprintf(stderr, "rb-ui: %s failed\n", c);
}
static bool wifi_saved(const char *ssid) {
    FILE *f = fopen(live ? "/cache/robustboot/wifi/wpa.conf" : "/dev/null", "r");
    char l[200], q[80];
    snprintf(q, sizeof q, "ssid=\"%s\"", ssid);
    bool found = !live && !strcmp(ssid, rb_get("wifi_saved_demo", ""));
    while (f && fgets(l, sizeof l, f)) {
        char *t = l;
        while (*t == ' ' || *t == '\t') t++;
        t[strcspn(t, "\n")] = 0;
        if (!strcmp(t, q)) found = true;
    }
    if (f) fclose(f);
    return found;
}
static void wifi_load(void) {
    nnets = 0;
    char l[200];
    FILE *f = live ? fopen("/tmp/rb-wifi.scan", "r") : NULL;
    for (int k = 0; nnets < WIFI_MAX; k++) {
        const char *v;
        if (f) { if (!fgets(l, sizeof l, f)) break; l[strcspn(l, "\n")] = 0; v = l; }
        else if (live || !(v = rb_get_n("wifi_net", k))) break;
        wifi_net *w = &NETS[nnets];
        int lk = 0;
        if (sscanf(v, "%d|%d|%63[^\n]", &w->dbm, &lk, w->ssid) == 3) {
            w->lock = lk;
            w->saved = wifi_saved(w->ssid);
            nnets++;
        }
    }
    if (f) fclose(f);
}
static time_t wifi_scan_at;   /* Scan tapped: "Scanning" until new results, 8 s at most */
static bool wifi_scanning(void) {
    struct stat sb;
    return wifi_scan_at && time(NULL) - wifi_scan_at < 8 &&
           (stat("/tmp/rb-wifi.scan", &sb) || sb.st_mtime < wifi_scan_at);
}
/* what the screen shows changed: the state line or the scan file */
static void wifi_tick(lv_timer_t *t) {
    if (current != SCR_WIFI) { lv_timer_delete(t); wifi_timer = NULL; return; }
    char now[400] = "", st[200] = "";
    struct stat sb;
    rb_read_line("/tmp/rb-wifi.state", st, sizeof st);
    snprintf(now, sizeof now, "%s|%ld|%d", st, stat("/tmp/rb-wifi.scan", &sb) ? 0L : (long)sb.st_mtime, wifi_scanning());
    if (strcmp(now, wifi_seen)) { snprintf(wifi_seen, sizeof wifi_seen, "%s", now); lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI); }
}
static void wifi_switch_cb(lv_event_t *e) {
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    if (live) {   /* show the change at once; the script writes the real state */
        FILE *f = fopen("/tmp/rb-wifi.state", "w");
        if (f) { fputs(on ? "starting\n" : "off\n", f); fclose(f); }
    }
    wifi_run(on ? "on" : "off", NULL, NULL);
    lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI);
}
static void wifi_scan_cb(lv_event_t *e) {
    (void)e;
    wifi_run("scan", NULL, NULL);
    wifi_scan_at = time(NULL);
    lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI);
}
static void wifi_forget_cb(lv_event_t *e) {
    wifi_run("forget", (const char *)lv_event_get_user_data(e), NULL);
}
static void wifi_net_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= nnets) return;
    wifi_pick = i;
    if (!NETS[i].lock || NETS[i].saved) {   /* open, or saved: join now */
        wifi_run("connect", NETS[i].ssid, NULL);
        return;
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI_PASS);
}
static const char *signal_word(int dbm) { return dbm >= -55 ? "Strong" : dbm >= -70 ? "Good" : dbm >= -80 ? "Weak" : "Poor"; }

static lv_obj_t *build_wifi(void) {
    lv_obj_t *s = scroll_screen("Wi-Fi", SCR_HOME);
    char d[200], t[240];
    int ws = wifi_state(d, sizeof d);
    lv_obj_t *c = card(s);
    lv_obj_t *r = row(c, 12);
    text(r, LV_SYMBOL_WIFI, &lv_font_montserrat_28, ws == 3 ? C_GREEN : ws > 0 ? C_ACCENT : C_MUTED);
    text(r, "Wi-Fi", &lv_font_montserrat_28, C_TEXT);
    spacer(r);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 96, 52);
    lv_obj_set_ext_click_area(sw, 12);
    if (ws != 0 && ws != -1) lv_obj_set_checked(sw, true);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_GREEN), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, wifi_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);
    char cur[64] = "", ip[40] = "";
    if (ws == 3) sscanf(d, "%63[^|]|%39s", cur, ip);
    if (ws == 3) snprintf(t, sizeof t, "Connected to %s  " LV_SYMBOL_BULLET "  %s", cur, ip);
    else if (ws == 2) snprintf(t, sizeof t, "Connecting to %s ...", d);
    else if (ws == -1 || ws == 4) snprintf(t, sizeof t, "%s", d);
    else if (ws == 0) snprintf(t, sizeof t, "Off");
    else { wifi_load(); snprintf(t, sizeof t, "%s", nnets ? "Not connected" : "Starting ..."); }
    wrap_text(c, t, &lv_font_montserrat_20, ws == -1 || ws == 4 ? C_RED : ws == 3 ? C_GREEN : C_MUTED);
    if (ws == 3) {
        static char forget[64];
        snprintf(forget, sizeof forget, "%s", cur);
        lv_obj_t *fb = small_button(c, LV_SYMBOL_CLOSE " Forget", C_RED);
        lv_obj_add_event_cb(fb, wifi_forget_cb, LV_EVENT_CLICKED, forget);
    }

    if (live && (ws == 2 || ws == 4)) log_card(s, "/tmp/rb-wpa.log", wifi_log_from, 8, NULL);
    if (ws > 0) {
        wifi_load();
        lv_obj_t *n = card(s);
        lv_obj_t *nh = row(n, 12);
        text(nh, "Networks", &lv_font_montserrat_28, C_TEXT);
        spacer(nh);
        lv_obj_add_event_cb(small_button(nh, wifi_scanning() ? "Scanning ..." : LV_SYMBOL_REFRESH " Scan", C_ACCENT),
                            wifi_scan_cb, LV_EVENT_CLICKED, NULL);
        if (!nnets) wrap_text(n, "Scanning ...", &lv_font_montserrat_20, C_MUTED);
        for (int i = 0; i < nnets; i++) {
            const wifi_net *w = &NETS[i];
            bool here = ws == 3 && !strcmp(w->ssid, cur);
            lv_obj_t *nr = row(n, 14);
            lv_obj_set_style_pad_ver(nr, 10, 0);
            text(nr, LV_SYMBOL_WIFI, &lv_font_montserrat_24, w->dbm >= -70 ? C_GREEN : w->dbm >= -80 ? C_AMBER : C_RED);
            lv_obj_t *col = column(box(nr, C_CARD, 0), 2);
            lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(col, 1);
            lv_obj_set_width(col, 1);
            lv_obj_t *nl = text(col, w->ssid, &lv_font_montserrat_24, here ? C_GREEN : C_TEXT);
            lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
            lv_obj_set_width(nl, LV_PCT(100));
            snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", here ? "Connected" : w->saved ? "Saved" : signal_word(w->dbm),
                     w->lock ? "secured" : "open");
            text(col, t, &lv_font_montserrat_20, C_MUTED);
            if (!here && ws != 2) {
                lv_obj_set_clickable(nr, true);
                mark_control(nr);
                lv_obj_add_event_cb(nr, wifi_net_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            }
        }
    }
    if (live && !wifi_timer) { wifi_seen[0] = 0; wifi_timer = lv_timer_create(wifi_tick, 1000, NULL); }
    return s;
}

static lv_obj_t *wifi_ta, *wifi_msg;
static void wifi_show_cb(lv_event_t *e) {
    if (wifi_ta) lv_textarea_set_password_mode(wifi_ta, !lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
static void wifi_join_cb(lv_event_t *e) {
    (void)e;
    if (wifi_pick < 0 || wifi_pick >= nnets || !wifi_ta) return;
    const char *pw = lv_textarea_get_text(wifi_ta);
    if (strlen(pw) < 8) { if (wifi_msg) lv_label_set_text(wifi_msg, "At least 8 characters"); return; }
    wifi_run("connect", NETS[wifi_pick].ssid, pw);
    wifi_ta = NULL;
    lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI);
}
static lv_obj_t *build_wifi_pass(void) {
    lv_obj_t *s = screen_base();
    if (wifi_pick < 0 || wifi_pick >= nnets) { wifi_load(); wifi_pick = nnets ? 0 : -1; }
    status_bar(s, wifi_pick >= 0 ? NETS[wifi_pick].ssid : "Wi-Fi", SCR_WIFI);
    lv_obj_t *c = card(s);
    text(c, "Password", &lv_font_montserrat_24, C_TEXT);
    wifi_ta = lv_textarea_create(c);
    lv_obj_set_size(wifi_ta, LV_PCT(100), 70);
    lv_textarea_set_one_line(wifi_ta, true);
    lv_textarea_set_password_mode(wifi_ta, true);
    lv_textarea_set_max_length(wifi_ta, 63);
    lv_obj_set_style_text_font(wifi_ta, &lv_font_montserrat_24, 0);
    lv_obj_add_event_cb(wifi_ta, wifi_join_cb, LV_EVENT_READY, NULL);
    lv_obj_t *sr = row(c, 12);
    lv_obj_t *cb = lv_checkbox_create(sr);
    lv_checkbox_set_text(cb, "Show");
    lv_obj_set_style_text_font(cb, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(cb, lv_color_hex(C_MUTED), 0);
    lv_obj_add_event_cb(cb, wifi_show_cb, LV_EVENT_VALUE_CHANGED, NULL);
    spacer(sr);
    wifi_msg = text(sr, "", &lv_font_montserrat_20, C_RED);
    lv_obj_add_event_cb(button(s, LV_SYMBOL_OK "  Connect", C_ACCENT, 0xffffff, 80), wifi_join_cb, LV_EVENT_CLICKED, NULL);
    keyboard(s, wifi_ta);
    return s;
}

/* ---------- About ---------- */
#ifndef RB_VERSION
#define RB_VERSION "dev"
#endif
#ifndef RB_BUILD
#define RB_BUILD "local build"
#endif
/* RobustBoot's brand: the app's plain dark background, thin steel-blue name, Roboto and Roboto Mono
 * (tools/ui/make-assets.py). About and the splash share it. */
#define B_NAME  0x3d6a8c   /* the name, the markers */
#define B_LABEL 0x7a8590
#define B_MONO  0xaab3bb
#define B_FAINT 0x3a434b
static lv_obj_t *brand_base(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);   /* plain: no picture behind */
    lv_obj_set_scrollable(s, false);
    return s;
}
static lv_obj_t *btext(lv_obj_t *p, const char *t, const lv_font_t *f, uint32_t color, bool right) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    if (right) { lv_obj_set_width(l, LV_PCT(100)); lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0); }
    return l;
}
static lv_obj_t *bcol(lv_obj_t *p, int gap) {
    lv_obj_t *c = lv_obj_create(p);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, gap, 0);
    return c;
}

static lv_obj_t *build_about(void) {
    lv_obj_t *s = brand_base();
    lv_obj_t *c = bcol(s, 0);
    lv_obj_set_size(c, W, H);
    lv_obj_set_style_pad_hor(c, 26, 0);
    lv_obj_set_style_pad_ver(c, 18, 0);
    lv_obj_set_scrollable(c, true);
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *top = lv_obj_create(c);   /* "about", tap to go back */
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top, 14, 0);
    btext(top, LV_SYMBOL_LEFT, &lv_font_montserrat_28, B_LABEL, false);
    btext(top, "about", &rb_font_reg_80, 0xf0f4f8, false);
    lv_obj_set_ext_click_area(top, 16);
    on_tap(top, SCR_SETTINGS);

    lv_obj_t *g = lv_obj_create(c); lv_obj_remove_style_all(g); lv_obj_set_size(g, 1, H > W ? H / 5 : 40);
    btext(c, "RobustBoot", &rb_font_light_88, B_NAME, true);

    g = lv_obj_create(c); lv_obj_remove_style_all(g); lv_obj_set_size(g, 1, 70);
    lv_obj_t *vb = lv_obj_create(c);   /* version | built by */
    lv_obj_remove_style_all(vb);
    lv_obj_set_size(vb, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(vb, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vb, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_t *l = bcol(vb, 6), *r = bcol(vb, 6);
    lv_obj_set_width(l, LV_SIZE_CONTENT);
    lv_obj_set_width(r, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    btext(l, "version", &rb_font_reg_28, B_LABEL, false);
    btext(l, RB_VERSION, &rb_font_light_56, 0xf0f4f8, false);
    btext(r, "built by", &rb_font_reg_28, B_LABEL, false);
    btext(r, "srisurya", &rb_font_light_56, 0xf0f4f8, false);

    g = lv_obj_create(c); lv_obj_remove_style_all(g); lv_obj_set_size(g, 1, 90);
    btext(c, "\xc2\xa9 2026 srisurya. all rights reserved.", &rb_font_mono_18, B_FAINT, true);
    char t[160];
    snprintf(t, sizeof t, "build %s  lvgl %d.%d.%d", RB_BUILD, LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
    lv_obj_t *bl = btext(c, t, &rb_font_mono_18, 0x2a3138, true);
    lv_obj_set_style_pad_top(bl, 10, 0);
    return s;
}

/* The splash: RobustBoot starting (rb-ui --splash, until the model is built), and as a picture in TWRP's own splash
 * (made from this screen's preview), so the first thing on the screen is RobustBoot. Status: /tmp/rb-start.status */
static lv_obj_t *splash_status, *splash_bar, *splash_pct, *splash_log;
static char splash_seen[160];
static void splash_tick(lv_timer_t *t) {
    (void)t;
    char l[160];
    /* "<percent> <what>" (rb-ui-start.sh, rb-model.sh at start) */
    if (splash_status && !rb_read_line("/tmp/rb-start.status", l, sizeof l) && l[0] && strcmp(l, splash_seen)) {
        snprintf(splash_seen, sizeof splash_seen, "%s", l);
        char *sp = strchr(l, ' ');
        int pct = atoi(l);
        if (sp && pct > 0) {
            lv_label_set_text(splash_status, sp + 1);
            lv_bar_set_value(splash_bar, pct, LV_ANIM_ON);
            lv_label_set_text_fmt(splash_pct, "%d%%", pct);
        } else lv_label_set_text(splash_status, l);
    }
    if (splash_log) {
        static char buf[1200];
        log_tail("/tmp/rb-start.log", 0, 6, buf, sizeof buf);
        if (strcmp(buf, lv_label_get_text(splash_log))) lv_label_set_text(splash_log, buf);
    }
}
static lv_obj_t *build_splash(void) {
    lv_obj_t *s = brand_base();
    lv_obj_t *mid = bcol(s, 26);
    lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(mid, LV_ALIGN_CENTER, 0, -H / 14);
    btext(mid, "RobustBoot", &rb_font_light_88, B_NAME, false);
    lv_obj_t *st = lv_obj_create(mid);
    lv_obj_remove_style_all(st);
    lv_obj_set_size(st, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(st, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(st, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(st, 16, 0);
    lv_obj_t *sq = lv_obj_create(st);
    lv_obj_remove_style_all(sq);
    lv_obj_set_size(sq, 10, 10);
    lv_obj_set_style_bg_color(sq, lv_color_hex(B_NAME), 0);
    lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
    splash_status = btext(st, "starting", &rb_font_mono_24, B_MONO, false);
    lv_obj_t *br = lv_obj_create(mid);   /* the progress: a thin bar and the percent */
    lv_obj_remove_style_all(br);
    lv_obj_set_size(br, W * 3 / 5, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(br, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(br, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(br, 16, 0);
    splash_bar = lv_bar_create(br);
    lv_obj_set_height(splash_bar, 4);
    lv_obj_set_flex_grow(splash_bar, 1);
    lv_obj_set_style_bg_color(splash_bar, lv_color_hex(0x1a2630), 0);
    lv_obj_set_style_bg_opa(splash_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(splash_bar, lv_color_hex(B_NAME), LV_PART_INDICATOR);
    lv_obj_set_style_radius(splash_bar, 2, 0);
    lv_obj_set_style_radius(splash_bar, 2, LV_PART_INDICATOR);
    lv_obj_set_style_anim_duration(splash_bar, 600, 0);
    lv_bar_set_value(splash_bar, 5, LV_ANIM_OFF);
    splash_pct = btext(br, "5%", &rb_font_mono_18, B_LABEL, false);
    lv_obj_set_width(splash_pct, 56);
    lv_obj_set_style_text_align(splash_pct, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_t *foot = bcol(s, 8);
    lv_obj_set_style_pad_hor(foot, 26, 0);
    lv_obj_align(foot, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_t *vb = lv_obj_create(foot);
    lv_obj_remove_style_all(vb);
    lv_obj_set_size(vb, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(vb, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vb, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    btext(vb, "version " RB_VERSION, &rb_font_reg_28, B_LABEL, false);
    btext(vb, "built by srisurya", &rb_font_reg_28, B_LABEL, false);
    /* the start log: what is being done, the newest lines (above the footer) */
    /* empty in the preview: its picture is TWRP's splash, shown before anything has been logged */
    splash_log = btext(foot, "", &rb_font_mono_18, 0x4a5560, false);
    lv_obj_set_width(splash_log, LV_PCT(100));
    lv_obj_move_to_index(splash_log, 0);
    lv_obj_set_style_pad_bottom(splash_log, 22, 0);
    if (live) lv_timer_create(splash_tick, 200, NULL);
    return s;
}

/* ---------- Install: where from (TWRP: Install, Select Storage, ADB Sideload) ---------- */

static lv_obj_t *build_install_from(void) {
    lv_obj_t *s = scroll_screen("Install", SCR_HOME);
    lv_obj_t *c = card(s);
    text(c, "From storage", &lv_font_montserrat_28, C_TEXT);
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    char t[160], fr[32];
    for (int k = 0; k < nstor; k++) {
        const rb_storage *st = &STOR[k];
        if (!strcmp(st->kind, "pc")) continue;   /* below: From a computer */
        lv_obj_t *r = row(c, 14);
        lv_obj_set_style_pad_ver(r, 8, 0);
        text(r, storage_symbol(st->kind), &lv_font_montserrat_28, st->mounted ? C_ACCENT : C_MUTED);
        lv_obj_t *col = column(box(r, C_CARD, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        text(col, st->name, &lv_font_montserrat_24, st->mounted ? C_TEXT : C_MUTED);
        if (st->mounted) {
            rb_human_size(st->avail, fr, sizeof fr);
            snprintf(t, sizeof t, "%s free", fr);
            text(col, t, &lv_font_montserrat_20, C_MUTED);
            text(r, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
            on_pick(r, SCR_FILES, &open_stor, k);
        } else {
            bool gone = no_data_part(st), locked = !gone && !strcmp(st->kind, "internal");
            text(col, gone ? "No userdata partition" : locked ? "Locked until /data is unlocked" : "Not there",
                 &lv_font_montserrat_20, C_MUTED);
            if (locked) on_tap(small_button(r, "Unlock", C_ACCENT), SCR_UNLOCK);
        }
    }
    lv_obj_t *sd = card(s);
    action_row(sd, LV_SYMBOL_USB, C_GREEN, "From a computer", "adb push the zip: it opens here when it arrives", "Open",
               C_ACCENT, SCR_SIDELOAD);
    lv_obj_t *k = card(s);
    text(k, "What can be installed", &lv_font_montserrat_28, C_TEXT);
    const char *kinds[][2] = {
        {LV_SYMBOL_DOWNLOAD, "ROMs, GApps and other installer zips"},
        {LV_SYMBOL_GPS, "Magisk, and Magisk modules (recognised inside the zip)"},
        {LV_SYMBOL_DRIVE, ".img files, flashed to a partition you choose"},
    };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *r = row(k, 14);
        text(r, kinds[i][0], &lv_font_montserrat_24, C_ACCENT);
        lv_obj_t *l = wrap_text(r, kinds[i][1], &lv_font_montserrat_20, C_MUTED);
        lv_obj_set_flex_grow(l, 1);
        lv_obj_set_width(l, 1);
    }
    return s;
}

/* ---------- Modules: shown once Magisk is installed ---------- */

static rb_module MODS[RB_MAX_MODULES];
static int nmods;   /* -1: the modules folder cannot be read */
static void load_modules(void) {
    nmods = rb_magisk_list(rb_get("magisk_modules", "/data/adb/modules"), MODS, RB_MAX_MODULES);
}

static bool magisk_installed(void) { return !strncmp(rb_get("magisk", "none"), "installed", 9); }

static void modules_summary(char *out, int len) {
    load_modules();
    if (nmods < 0) snprintf(out, len, "Magisk  " LV_SYMBOL_BULLET "  unlock /data to list");
    else snprintf(out, len, "Magisk  " LV_SYMBOL_BULLET "  %d module%s", nmods, nmods == 1 ? "" : "s");
}

static void module_sw_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= nmods) return;
    op_run(SCR_MODULES, "module", MODS[i].dir, lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? "on" : "off",
           NULL);
}
static void module_rm_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= 0 && i < nmods) op_run(SCR_MODULES, "module", MODS[i].dir, "remove", NULL);
}
static void modules_off_cb(lv_event_t *e) {
    (void)e;
    op_run(SCR_MODULES, "modules-off", rb_get("magisk_modules", "/data/adb/modules"), NULL);
}
static lv_obj_t *build_modules(void) {
    lv_obj_t *s = scroll_screen("Modules", SCR_HOME);
    load_modules();
    /* Magisk itself lives in the boot image (magiskinit in its ramdisk) */
    lv_obj_t *c = card(s);
    char state[16] = "none", detail[160] = "";
    sscanf(rb_get("magisk", "none|"), "%15[^|]|%159[^\n]", state, detail);
    lv_obj_t *r = row(c, 14);
    text(r, LV_SYMBOL_GPS, &lv_font_montserrat_36, magisk_installed() ? C_GREEN : C_MUTED);
    lv_obj_t *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    text(col, magisk_installed() ? "Magisk installed" : "Magisk not installed", &lv_font_montserrat_28, C_TEXT);
    if (detail[0]) wrap_text(col, detail, &lv_font_montserrat_20, C_MUTED);
    if (magisk_installed()) {
        lv_obj_t *br = row(c, 12);
        lv_obj_t *u = button(br, LV_SYMBOL_DOWNLOAD "  Update", C_CARD2, C_TEXT, 68);
        lv_obj_set_flex_grow(u, 1);
        on_tap(u, SCR_INSTALL_FROM);
        lv_obj_t *x = button(br, LV_SYMBOL_TRASH "  Uninstall", C_CARD2, C_RED, 68);
        lv_obj_set_flex_grow(x, 1);
        on_tap(x, SCR_INSTALL_FROM);   /* Magisk is removed by its own uninstall zip */
    } else {
        wrap_text(c, "Install the Magisk zip from Install.", &lv_font_montserrat_20, C_MUTED);
        on_tap(button(c, LV_SYMBOL_DOWNLOAD "  Install Magisk", C_ACCENT, 0xffffff, 72), SCR_INSTALL_FROM);
    }

    lv_obj_t *m = card(s);
    lv_obj_t *mh = row(m, 12);
    text(mh, "Modules", &lv_font_montserrat_28, C_TEXT);
    spacer(mh);
    if (rb_get("magisk_demo", NULL)) chip(mh, "demo modules", C_AMBER);
    if (nmods < 0) {
        wrap_text(m, "Unlock /data to see them.", &lv_font_montserrat_20, C_MUTED);
        on_tap(button(m, LV_SYMBOL_EYE_OPEN "  Unlock data", C_ACCENT, 0xffffff, 68), SCR_UNLOCK);
        return s;
    }
    if (!nmods) wrap_text(m, "No modules installed.", &lv_font_montserrat_20, C_MUTED);
    for (int i = 0; i < nmods; i++) {
        const rb_module *x = &MODS[i];
        lv_obj_t *mr = row(m, 12);
        lv_obj_set_style_pad_top(mr, 10, 0);
        lv_obj_t *mc = column(box(mr, C_CARD, 0), 2);
        lv_obj_set_size(mc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(mc, 1);
        lv_obj_set_width(mc, 1);
        text(mc, x->name, &lv_font_montserrat_24, x->disabled || x->removing ? C_MUTED : C_TEXT);
        char t[200];
        snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", x->version, x->author);
        text(mc, t, &lv_font_montserrat_20, C_MUTED);
        if (x->desc[0]) {
            lv_obj_t *d = wrap_text(mc, x->desc, &lv_font_montserrat_20, C_MUTED);
            lv_label_set_long_mode(d, LV_LABEL_LONG_DOT);
            lv_obj_set_height(d, 52);
        }
        if (x->removing) chip(mc, "removed at the next boot", C_RED);
        else if (x->updating) chip(mc, "update waiting for the next boot", C_ACCENT);
        lv_obj_t *sw = lv_switch_create(mr);
        lv_obj_set_size(sw, 84, 46);
        if (!x->disabled && !x->removing) lv_obj_set_checked(sw, true);
        lv_obj_set_style_bg_color(sw, lv_color_hex(C_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_add_event_cb(sw, module_sw_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(small_button(mr, LV_SYMBOL_TRASH, C_RED), module_rm_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_t *br = row(m, 12);
    lv_obj_t *a = button(br, LV_SYMBOL_PLUS "  Install module", C_CARD2, C_TEXT, 68);
    lv_obj_set_flex_grow(a, 1);
    on_tap(a, SCR_INSTALL_FROM);
    lv_obj_t *off = button(br, LV_SYMBOL_POWER "  Disable all", C_CARD2, C_AMBER, 68);
    lv_obj_set_flex_grow(off, 1);
    lv_obj_add_event_cb(off, modules_off_cb, LV_EVENT_CLICKED, NULL);
    wrap_text(m, "Stuck at the logo? Disable all, then enable one by one.",
              &lv_font_montserrat_20, C_MUTED);
    return s;
}

/* ---------- ADB ---------- */
/* USB adb is always on: it is how a computer reaches a phone that does not boot, so it is the default and
 * this screen offers no switch for it. Wireless adb is off until switched on here. */

static void act_wireless(void *p) { rb_adb_set_wireless((int)(intptr_t)p); }

static void adb_tick(lv_timer_t *t);

/* Disconnect = block the address and cut it (see adb.h for why a plain disconnect does not last) */
static void act_disconnect(void *p) {
    int i = (int)(intptr_t)p;
    for (int k = 0; k < ADB.npeers; k++)
        if (i < 0 || i == k) rb_adb_block(ADB.peers[k].addr);
    adb_tick(NULL);   /* cuts them now and redraws */
}

static void act_allow(void *p) {
    int i = (int)(intptr_t)p;
    if (i >= 0 && i < ADB.nblocked) rb_adb_allow(ADB.blocked[i]);
    adb_tick(NULL);
}

typedef struct { lv_async_cb_t fn; int arg; } action;
static action actions[2 + RB_ADB_MAX_PEERS + RB_ADB_MAX_BLOCKED];
static int nactions;

static void action_cb(lv_event_t *e) {
    action *a = lv_event_get_user_data(e);
    if (a->fn == act_wireless) {   /* the switch: on or off is the switch's new state */
        lv_obj_t *sw = lv_event_get_target(e);
        a->arg = lv_obj_has_state(sw, LV_STATE_CHECKED) ? rb_get_int("adb_port", 5555) : 0;
    }
    lv_async_call(a->fn, (void *)(intptr_t)a->arg);
}

static void on_action(lv_obj_t *o, lv_event_code_t ev, lv_async_cb_t fn, int arg) {
    if (!live || nactions >= (int)(sizeof actions / sizeof actions[0])) return;
    actions[nactions] = (action){fn, arg};
    lv_obj_add_event_cb(o, action_cb, ev, &actions[nactions++]);
}

static lv_obj_t *small_button(lv_obj_t *parent, const char *s, uint32_t fg) {
    lv_obj_t *b = box(parent, C_CARD2, 14);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 60);
    lv_obj_set_style_pad_hor(b, 20, 0);
    lv_obj_set_clickable(b, true);
    mark_control(b);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_center(text(b, s, &lv_font_montserrat_20, fg));
    return b;
}

static lv_obj_t *build_adb(void) {
    nactions = 0;
    lv_obj_t *s = screen_base();
    status_bar(s, "ADB", SCR_HOME);
    char t[160];

    /* USB: one line of state, one line of why */
    lv_obj_t *u = card(s);
    lv_obj_t *ur = row(u, 12);
    text(ur, LV_SYMBOL_USB, &lv_font_montserrat_28, ADB.usb_adb ? C_GREEN : C_RED);
    text(ur, "USB", &lv_font_montserrat_28, C_TEXT);
    spacer(ur);
    if (!ADB.usb_adb) chip(ur, LV_SYMBOL_WARNING " Off, switching back on", C_RED);
    else chip(ur, ADB.usb_cable ? LV_SYMBOL_OK " Computer connected" : "No cable", ADB.usb_cable ? C_GREEN : C_MUTED);
    wrap_text(u, "Always on",
              &lv_font_montserrat_20, C_MUTED);

    /* Wireless */
    lv_obj_t *w = card(s);
    lv_obj_t *wr = row(w, 12);
    text(wr, LV_SYMBOL_WIFI, &lv_font_montserrat_28, ADB.tcp_port ? C_GREEN : C_MUTED);
    text(wr, "Wireless", &lv_font_montserrat_28, C_TEXT);
    spacer(wr);
    lv_obj_t *sw = lv_switch_create(wr);
    lv_obj_set_size(sw, 96, 52);
    lv_obj_set_ext_click_area(sw, 12);
    if (ADB.tcp_port) lv_obj_set_checked(sw, true);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_GREEN), LV_PART_INDICATOR | LV_STATE_CHECKED);
    on_action(sw, LV_EVENT_VALUE_CHANGED, act_wireless, 0);

    if (!ADB.tcp_port) {
        wrap_text(w, "Off", &lv_font_montserrat_20, C_MUTED);
    } else {
        if (ADB.wifi_ip[0]) snprintf(t, sizeof t, "%s:%d", ADB.wifi_ip, ADB.tcp_port);
        else snprintf(t, sizeof t, "port %d", ADB.tcp_port);
        text(w, t, &lv_font_montserrat_36, C_TEXT);
        lv_obj_t *code = box(w, C_BG, 12);
        lv_obj_set_size(code, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(code, 16, 0);
        if (ADB.wifi_ip[0]) snprintf(t, sizeof t, "adb connect %s:%d", ADB.wifi_ip, ADB.tcp_port);
        else snprintf(t, sizeof t, "adb forward tcp:%d tcp:%d\nadb connect 127.0.0.1:%d", ADB.tcp_port, ADB.tcp_port, ADB.tcp_port);
        wrap_text(code, t, &lv_font_montserrat_24, C_ACCENT);
        if (!ADB.wifi_ip[0])
            wrap_text(w, "Wi-Fi is not connected. adb is listening; a computer on the cable can reach it with the "
                         "commands above.", &lv_font_montserrat_20, C_MUTED);
        if (!ADB.secure) {
            lv_obj_t *wa = row(w, 12);
            text(wa, LV_SYMBOL_WARNING, &lv_font_montserrat_24, C_AMBER);
            wrap_text(wa, "No key check: anyone on this network gets a root shell.", &lv_font_montserrat_20, C_AMBER);
            lv_obj_set_flex_grow(lv_obj_get_child(wa, 1), 1);
        }
    }

    /* Who is connected over the network, live */
    lv_obj_t *k = card(s);
    lv_obj_t *kr = row(k, 12);
    bool usb_peer = ADB.usb_cable && ADB.usb_adb;
    snprintf(t, sizeof t, "Connected computers  (%d)", ADB.npeers + usb_peer);
    text(kr, t, &lv_font_montserrat_28, C_TEXT);
    spacer(kr);
    if (live) chip(kr, LV_SYMBOL_REFRESH " live", C_GREEN);
    if (usb_peer) {
        lv_obj_t *pr = row(k, 14);
        lv_obj_set_style_pad_ver(pr, 4, 0);
        text(pr, LV_SYMBOL_USB, &lv_font_montserrat_24, C_GREEN);
        lv_obj_t *pc = column(box(pr, C_CARD, 0), 2);
        lv_obj_set_size(pc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(pc, 1);
        text(pc, "USB cable", &lv_font_montserrat_24, C_TEXT);
        text(pc, "Always allowed", &lv_font_montserrat_20, C_MUTED);
    }
    if (!ADB.npeers && !usb_peer) wrap_text(k, "None.", &lv_font_montserrat_20, C_MUTED);
    for (int i = 0; i < ADB.npeers; i++) {
        const rb_adb_peer *p = &ADB.peers[i];
        lv_obj_t *pr = row(k, 14);
        lv_obj_set_style_pad_ver(pr, 4, 0);
        bool local = !strcmp(p->addr, "127.0.0.1") || !strcmp(p->addr, "::1");
        text(pr, LV_SYMBOL_WIFI, &lv_font_montserrat_24, C_GREEN);
        lv_obj_t *pc = column(box(pr, C_CARD, 0), 2);
        lv_obj_set_size(pc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(pc, 1);
        snprintf(t, sizeof t, "%s:%d", p->addr, p->port);
        text(pc, t, &lv_font_montserrat_24, C_TEXT);
        text(pc, local ? "Network, forwarded over the cable" : "Over the network", &lv_font_montserrat_20, C_MUTED);
        on_action(small_button(pr, "Disconnect", C_RED), LV_EVENT_CLICKED, act_disconnect, i);
    }
    if (ADB.npeers > 1)
        on_action(button(k, LV_SYMBOL_CLOSE "  Disconnect all", C_CARD2, C_RED, 72), LV_EVENT_CLICKED, act_disconnect, -1);

    lv_obj_t *sd = row_box(s, C_CARD, 22, 16);
    lv_obj_set_style_pad_all(sd, 22, 0);
    text(sd, LV_SYMBOL_DOWNLOAD, &lv_font_montserrat_28, C_ACCENT);
    lv_obj_t *sdc = column(box(sd, C_CARD, 0), 2);
    lv_obj_set_size(sdc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(sdc, 1);
    text(sdc, "Sideload", &lv_font_montserrat_28, C_TEXT);
    text(sdc, "Install a zip straight from the computer", &lv_font_montserrat_20, C_MUTED);
    text(sd, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
    on_tap(sd, SCR_SIDELOAD);

    if (ADB.nblocked) {
        lv_obj_t *b = card(s);
        snprintf(t, sizeof t, "Blocked  (%d)", ADB.nblocked);
        text(b, t, &lv_font_montserrat_28, C_TEXT);
        wrap_text(b, "Their connections are refused, so they cannot simply redial. Allow lets one back in; "
                     "switching Wireless off clears the list.", &lv_font_montserrat_20, C_MUTED);
        for (int i = 0; i < ADB.nblocked; i++) {
            lv_obj_t *br = row(b, 14);
            text(br, LV_SYMBOL_CLOSE, &lv_font_montserrat_24, C_RED);
            bool lo = !strcmp(ADB.blocked[i], "127.0.0.1") || !strcmp(ADB.blocked[i], "::1");
            lv_obj_t *l = text(br, lo ? "localhost (adb forward)" : ADB.blocked[i], &lv_font_montserrat_24, C_TEXT);
            lv_obj_set_flex_grow(l, 1);
            on_action(small_button(br, "Allow", C_GREEN), LV_EVENT_CLICKED, act_allow, i);
        }
    }
    return s;
}

/* ---------- Reboot ---------- */

/* Reboot targets go to init's sys.powerctl. Previews do nothing. */
static void reboot_cb(lv_event_t *e) {
    const char *how = lv_event_get_user_data(e);
    if (!live) return;
    sync();
    char cmd[96];
    snprintf(cmd, sizeof cmd, "setprop sys.powerctl '%s'", how);
    if (system(cmd)) fprintf(stderr, "rb-ui: %s failed\n", cmd);
}

static lv_obj_t *reboot_item(lv_obj_t *parent, const char *sym, const char *title, const char *sub, uint32_t color) {
    lv_obj_t *b = box(parent, C_CARD, 20);
    lv_obj_set_size(b, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(b, 22, 0);
    lv_obj_set_clickable(b, true);
    mark_control(b);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 20, 0);
    text(b, sym, &lv_font_montserrat_36, color);
    lv_obj_t *c = column(box(b, C_CARD, 0), 4);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_28, color == C_RED ? C_RED : C_TEXT);
    wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    return b;
}
static void reboot_to(lv_obj_t *b, const char *how) { lv_obj_add_event_cb(b, reboot_cb, LV_EVENT_CLICKED, (void *)how); }

static lv_obj_t *build_reboot(void) {
    lv_obj_t *s = scroll_screen("Reboot", SCR_HOME);
    reboot_to(reboot_item(s, LV_SYMBOL_HOME, "System", rb_get("os_name", "Android"), C_ACCENT), "reboot,");
    /* RobustBoot in boot: a plain restart reaches it (recovery is the launch slot, holding the last system started) */
    reboot_to(reboot_item(s, LV_SYMBOL_REFRESH, "RobustBoot", "Restart this environment", C_ACCENT),
              rb_in_boot() ? "reboot" : "reboot,recovery");
    reboot_to(reboot_item(s, LV_SYMBOL_DOWNLOAD, "Bootloader", "fastboot mode", C_ACCENT), "reboot,bootloader");
    reboot_to(reboot_item(s, LV_SYMBOL_DRIVE, "Fastboot (userspace)", "fastbootd, for partitions inside super",
                          C_ACCENT), "reboot,fastboot");
    reboot_to(reboot_item(s, LV_SYMBOL_POWER, "Power off", "Shut the phone down", C_ACCENT), "shutdown,");
    reboot_to(reboot_item(s, LV_SYMBOL_WARNING, "Emergency download (EDL)",
                          "Qualcomm 9008, for unbricking", C_RED), "reboot,edl");
    const char *slot = rb_get("slot", NULL);   /* A/B phones only (BOOT_AB in the device profile) */
    if (slot) {
        char t[64];
        snprintf(t, sizeof t, "Active slot: %s", slot);
        lv_obj_t *sb = reboot_item(s, LV_SYMBOL_SHUFFLE, t, "Switch with: bootctl set-active-boot-slot (Terminal)",
                                   C_ACCENT);
        on_tap(sb, SCR_TERMINAL);
    }
    return s;
}

/* ---------- registry ---------- */

typedef struct { const char *name; lv_obj_t *(*build)(void); } screen_def;
static char op_seen[64];
/* Write speed while installing: the disk the action named ("watch mmcblk1") and its sectors written, from
 * /sys/block/<disk>/stat (7th field), sampled each second */
static uint64_t disk_written(const char *d) {
    char p[64], l[256];
    snprintf(p, sizeof p, "/sys/block/%s/stat", d);
    if (rb_read_line(p, l, sizeof l)) return 0;
    unsigned long long v[7] = {0};
    sscanf(l, "%llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]);
    return (uint64_t)v[6] * 512;
}
static void op_poll_cb(lv_timer_t *t) {
    if (current != SCR_OP) { lv_timer_delete(t); op_timer = NULL; return; }
    char now[64];   /* redrawn when the status or the log grew, it ended, or (while writing) each second */
    long sec = (long)time(NULL);
    if (op_disk[0] && sec != op_tlast) {
        uint64_t w = disk_written(op_disk);
        if (op_tlast) op_bps = (w - op_wlast) / (uint64_t)(sec - op_tlast);
        op_wlast = w;
        op_tlast = sec;
    }
    snprintf(now, sizeof now, "%ld|%ld|%d|%ld", file_size("/tmp/rb-op.status"), file_size("/tmp/rb-op.log"),
             access("/tmp/rb-op.exit", F_OK) == 0, op_disk[0] ? sec : 0);
    if (strcmp(now, op_seen)) { snprintf(op_seen, sizeof op_seen, "%s", now); lv_async_call(go_now, (void *)(intptr_t)SCR_OP); }
}
static bool op_show_log = true;
static void op_log_cb(lv_event_t *e) {
    (void)e;
    op_show_log = !op_show_log;
    lv_async_call(go_now, (void *)(intptr_t)SCR_OP);
}
static void op_wipe_caches_cb(lv_event_t *e) {   /* /cache (RobustBoot's own kept) and the ART cache */
    (void)e;
    op_start(op_back, "sh /system/bin/rb-do.sh wipe cache && sh /system/bin/rb-do.sh wipe dalvik");
}
static lv_obj_t *build_op(void) {
    lv_obj_t *s = scroll_screen("Working", -1);
    char line[300], title[200] = "", why[300] = "", done[300] = "", step[200] = "", disk[24] = "";
    static char oks[24][200];
    int nok = 0, pct = -1;
    FILE *f = live ? fopen("/tmp/rb-op.status", "r") : NULL;
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (!strncmp(line, "title ", 6)) snprintf(title, sizeof title, "%s", line + 6);
        else if (!strncmp(line, "step ", 5)) snprintf(step, sizeof step, "%s", line + 5);
        else if (!strncmp(line, "ok ", 3) && nok < 24) snprintf(oks[nok++], sizeof oks[0], "%s", line + 3);
        else if (!strncmp(line, "fail ", 5)) snprintf(why, sizeof why, "%s", line + 5);
        else if (!strncmp(line, "done ", 5)) snprintf(done, sizeof done, "%s", line + 5);
        else if (!strncmp(line, "progress ", 9)) pct = atoi(line + 9);
        else if (!strncmp(line, "watch ", 6)) snprintf(disk, sizeof disk, "%.23s", line + 6);
    }
    if (f) fclose(f);
    if (!op_t0) op_t0 = time(NULL);
    if (strcmp(disk, op_disk)) {   /* a new disk to watch: counting starts now */
        snprintf(op_disk, sizeof op_disk, "%s", disk);
        op_w0 = op_wlast = disk[0] ? disk_written(disk) : 0;
        op_tlast = (long)time(NULL);
        op_bps = 0;
    }
    bool ended = !live || access("/tmp/rb-op.exit", F_OK) == 0;
    if (!live) snprintf(done, sizeof done, "Preview: nothing was done");
    if (ended && !op_reloaded) { op_reloaded = true; model_reload(); }

    lv_obj_t *c = card(s);
    text(c, title[0] ? title : "Starting", &lv_font_montserrat_28, C_TEXT);
    int first = nok > 10 ? nok - 10 : 0;   /* the newest ten */
    for (int i = first; i < nok; i++) {
        lv_obj_t *r = row(c, 12);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        text(r, LV_SYMBOL_OK, &lv_font_montserrat_24, C_GREEN);
        lv_obj_t *t = wrap_text(r, oks[i], &lv_font_montserrat_20, C_TEXT);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_width(t, 1);
    }
    if (!live && !strcmp(rb_get("demo_op_progress", ""), "1")) { pct = 42; snprintf(op_disk, sizeof op_disk, "mmcblk1"); }
    if (!ended && (pct >= 0 || op_disk[0])) {   /* how far, how fast, how long */
        lv_obj_t *pb = lv_bar_create(c);
        lv_obj_set_size(pb, LV_PCT(100), 14);
        lv_obj_set_style_bg_color(pb, lv_color_hex(C_CARD2), 0);
        lv_obj_set_style_bg_color(pb, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
        lv_bar_set_value(pb, pct >= 0 ? pct : 0, LV_ANIM_OFF);
        if (pct < 0) lv_obj_set_style_bg_opa(pb, LV_OPA_TRANSP, LV_PART_INDICATOR);
        char a[32], b[32], m[160];
        long el = (long)(time(NULL) - op_t0);
        int n = 0;
        m[0] = 0;
        if (pct >= 0) n += snprintf(m + n, sizeof m - n, "%d%%  " LV_SYMBOL_BULLET "  ", pct);
        if (op_disk[0]) {
            uint64_t tot = live ? op_wlast - op_w0 : 310ull << 20, bps = live ? op_bps : 2800ull << 10;
            rb_human_size(bps, a, sizeof a);
            rb_human_size(tot, b, sizeof b);
            n += snprintf(m + n, sizeof m - n, "%s/s  " LV_SYMBOL_BULLET "  %s written  " LV_SYMBOL_BULLET "  ", a, b);
        }
        snprintf(m + n, sizeof m - n, "%ld:%02ld", el / 60, el % 60);
        text(c, m, &lv_font_montserrat_20, C_MUTED);
    }
    if (!ended) {
        lv_obj_t *r = row(c, 12);
        lv_obj_t *sp = lv_spinner_create(r);
        lv_obj_set_size(sp, 36, 36);
        lv_obj_set_style_arc_width(sp, 5, LV_PART_INDICATOR);
        lv_obj_set_style_arc_width(sp, 5, LV_PART_MAIN);
        lv_obj_set_style_arc_color(sp, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
        lv_obj_t *t = wrap_text(r, step[0] ? step : "Starting", &lv_font_montserrat_24, C_ACCENT);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_width(t, 1);
        if (!op_timer) op_timer = lv_timer_create(op_poll_cb, 500, NULL);
    } else if (why[0]) {
        lv_obj_t *t = wrap_text(c, why, &lv_font_montserrat_24, C_RED);
        lv_obj_set_width(t, LV_PCT(100));
        if (step[0]) {
            char at[240];
            snprintf(at, sizeof at, "During: %s", step);
            wrap_text(c, at, &lv_font_montserrat_20, C_MUTED);
        }
    } else {
        lv_obj_t *t = wrap_text(c, done[0] ? done : "Finished", &lv_font_montserrat_24, C_GREEN);
        lv_obj_set_width(t, LV_PCT(100));
    }
    if (op_show_log) {
        if (live) log_card(s, "/tmp/rb-op.log", op_log_from, ended ? 40 : 14, op_log_cb);
        else {
            lv_obj_t *lg = card(s);
            text(lg, LV_SYMBOL_LIST "  Log", &lv_font_montserrat_24, C_TEXT);
            static char demo[1200];
            size_t k = 0;   /* the model keeps one line per key: \n stands for a line break */
            for (const char *q = rb_get("demo_oplog", "(the live log of the operation)"); *q && k < sizeof demo - 1; q++)
                demo[k++] = q[0] == '\\' && q[1] == 'n' ? (q++, '\n') : *q;
            demo[k] = 0;
            wrap_text(lg, demo, &lv_font_montserrat_16, C_MUTED);
        }
    }
    if (!op_show_log || ended) {
        lv_obj_t *r = row(s, 12);
        if (!op_show_log) {
            lv_obj_t *lb = button(r, LV_SYMBOL_LIST "  Show the log", C_CARD, C_TEXT, 76);
            lv_obj_set_flex_grow(lb, 1);
            lv_obj_add_event_cb(lb, op_log_cb, LV_EVENT_CLICKED, NULL);
        }
    }
    if (ended && op_was_install && !why[0]) {   /* TWRP's end of an install: wipe the caches, or start it */
        lv_obj_t *r = row(s, 12);
        lv_obj_t *wb = button(r, LV_SYMBOL_TRASH "  Wipe cache/dalvik", C_CARD, C_TEXT, 76);
        lv_obj_set_flex_grow(wb, 1);
        lv_obj_add_event_cb(wb, op_wipe_caches_cb, LV_EVENT_CLICKED, NULL);
        load_boots();
        int k = -1;
        for (int i = 0; i < nboots; i++)
            if (!strcmp(BOOTS[i].id, op_new_id) || (k < 0 && !strcmp(BOOTS[i].name, op_new_name))) k = i;
        if (k >= 0 && boot_image_of(&BOOTS[k])) {
            lv_obj_t *go = button(r, LV_SYMBOL_PLAY "  Start it now", C_CARD, C_GREEN, 76);
            lv_obj_set_flex_grow(go, 1);
            on_pick(go, SCR_BOOTING, &sel_boot, k);
        }
    }
    if (ended) {
        lv_obj_t *r = row(s, 12);
        lv_obj_t *d = button(r, "Done", why[0] ? C_CARD : C_ACCENT, why[0] ? C_TEXT : 0xffffff, 76);
        lv_obj_set_flex_grow(d, 1);
        on_tap(d, op_back);
    }
    return s;
}

/* ---- delete a boot item: the item, and (switch) its own partitions emptied, the ones RobustBoot made removed ---- */
static bool del_free = true;
static bool made_by_rb(const char *name) {   /* /cache/robustboot/made: one name a line (rb-do.sh part_apply) */
    if (!live) return false;
    FILE *f = fopen("/cache/robustboot/made", "r");
    char l[64];
    bool y = false;
    while (f && !y && fgets(l, sizeof l, f)) { l[strcspn(l, "\n")] = 0; y = !strcmp(l, name); }
    if (f) fclose(f);
    return y;
}
static void bi_delete_go(void) {
    if (sel_boot < 0 || sel_boot >= nboots) return;
    op_run(SCR_BOOT, "delete-item", BOOTS[sel_boot].id, del_free ? "free" : NULL, NULL);
}
static lv_obj_t *build_bi_delete(void) {
    lv_obj_t *s = scroll_screen("Delete a system", SCR_BOOT);
    load_boots();
    rb_disks_load(&DK, live);
    if (sel_boot < 0 || sel_boot >= nboots) { wrap_text(s, "No system chosen.", &lv_font_montserrat_20, C_MUTED); return s; }
    const boot_entry *b = &BOOTS[sel_boot];
    char t[300], a[24];
    lv_obj_t *c = card(s);
    text(c, b->name, &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", b->kind, b->where);
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    if (!rb_in_boot() && !item_own_parts(b->id)) {
        wrap_text(c, "It is in the boot partition: the phone starts it. Install RobustBoot to the boot partition "
                     "first (Boot), then it can be deleted.", &lv_font_montserrat_20, C_RED);
        return s;
    }
    lv_obj_t *pc = card(s);
    text(pc, "Its partitions", &lv_font_montserrat_24, C_TEXT);
    flag_switch(pc, "Free its partitions", "Off: only its entry in the boot menu goes; its partitions stay as they are.", &del_free);
    for (int i = 0; i < DK.nparts; i++) {
        const rb_dpart *p = &DK.part[i];
        const char *role = p->gap ? NULL : uses_role(b->id, p->name);
        if (!role) continue;
        int first, users = part_users(p->name, &first);
        rb_human_size(p->bytes, a, sizeof a);
        const char *what; uint32_t col = C_MUTED;
        if (!strcmp(role, "fw") || rb_hidden(p->name)) what = "kept: firmware, the phone's";
        else if (!strcmp(p->name, "cache")) what = "kept: RobustBoot's systems list and settings are there";
        else if (users > 1) what = "kept: another system uses it";
        else if (!del_free) what = "kept as it is";
        else if (made_by_rb(p->name)) { what = "emptied and removed: unallocated space"; col = C_AMBER; }
        else { what = "emptied (the phone's own partition: it stays)"; col = C_AMBER; }
        snprintf(t, sizeof t, "%s  %s  " LV_SYMBOL_RIGHT "  %s", p->name, a, what);
        wrap_text(pc, t, &lv_font_montserrat_20, col);
    }
    wrap_text(s, "Firmware, shared partitions and this phone's identity are never touched. The table is saved first.",
              &lv_font_montserrat_20, C_GREEN);
    slide_do(slide_to(s, "Slide to delete"), bi_delete_go);
    return s;
}

static const screen_def SCREENS[] = {   /* same order as the SCR_ enum */
    {"home", build_home},
    {"backup", build_backup},
    {"restore", build_restore},
    {"snapshot", build_snapshot},
    {"advanced-backup", build_adv_backup},
    {"advanced-restore", build_adv_restore},
    {"restore-confirm", build_restore_confirm},
    {"advanced-confirm", build_adv_confirm},
    {"storage", build_storage},
    {"partitions", build_parts},
    {"files", build_files},
    {"file-actions", build_file},
    {"flash", build_flash},
    {"format", build_format},
    {"adb", build_adb},
    {"reboot", build_reboot},
    {"wipe", build_wipe},
    {"wipe-confirm", build_wipe_confirm},
    {"install", build_install},
    {"sideload", build_sideload},
    {"unlock", build_unlock},
    {"partition", build_part_sheet},
    {"boot", build_boot},
    {"logs", build_logs},
    {"terminal", build_terminal},
    {"settings", build_settings},
    {"install-from", build_install_from},
    {"modules", build_modules},
    {"boot-menu", build_bootmenu},
    {"booting", build_booting},
    {"install-robustboot", build_rb_install},
    {"uninstall-robustboot", build_rb_uninstall},
    {"add-system", build_add},
    {"boot-item-name", build_bi_name},
    {"boot-item-partition", build_bi_disk},
    {"lock", build_lock},
    {"install-check", build_inst_review},
    {"boot-item-role", build_bi_slot},
    {"operation", build_op},
    {"about", build_about},
    {"wifi", build_wifi},
    {"wifi-password", build_wifi_pass},
    {"update-robustboot", build_rb_update},
    {"delete-boot-item", build_bi_delete},
    {"add-system-disk", build_add_disk},
    {"add-system-room", build_add_room},
    {"add-system-confirm", build_install},
    {"new-partition", build_part_new},
    {"splash", build_splash},
};
/* SCREENS[] must follow the screen enum: a mismatch opens the wrong screen */
_Static_assert(sizeof SCREENS / sizeof SCREENS[0] == SCR_SPLASH + 1, "SCREENS[] does not match the screen enum");

/* On the phone: look at adb twice a second and redraw the screen if something changed (a computer connected
 * or left, wireless switched, cable plugged). Only screens that show adb state are redrawn. */
static void adb_tick(lv_timer_t *t) {
    (void)t;
    if (!live) return;
    rb_adb_state now;
    if (rb_adb_read(&now) || rb_adb_same(&now, &ADB)) return;
    ADB = now;
    if (current == SCR_ADB || current == SCR_HOME) lv_async_call(go_now, (void *)(intptr_t)current);
}

void rb_ui_set_size(int w, int h) { W = w; H = h; }
/* the display turned: lay the current screen out again for its new width */
void rb_ui_resize(int w, int h) {
    rb_ui_set_size(w, h);
    lv_async_call(go_now, (void *)(intptr_t)current);
}

void rb_ui_init(rb_model *m, bool on_phone) {
    M = m;
    live = on_phone;
    load_snapshots();
    lock_demo = !live;
    if (live) {
        lock_on = rb_setting_int("lock", 0);
        lock_secs = rb_setting_int("lock_timeout", 60);
        snprintf(lock_pin, sizeof lock_pin, "%s", rb_setting_str("lock_hash", NULL) ? "set" : "");
    } else {
        lock_on = rb_get_int("lock", 0);
        lock_secs = rb_get_int("lock_timeout", 60);
        snprintf(lock_pin, sizeof lock_pin, "%s", rb_get("lock_pin_demo", ""));
    }
    if (live && lock_on && lock_pin[0]) locked = true;   /* locked from power-up */
    if (live) {
        rb_adb_ensure_usb();
        rb_adb_read(&ADB);
        lv_timer_create(adb_tick, 500, NULL);
        lv_timer_create(lock_tick, 1000, NULL);
        lv_timer_create(screen_off_tick, 1000, NULL);
        bl_set(rb_setting_int("brightness", 70) > 0 ? rb_setting_int("brightness", 70) : 70);   /* always: also lights a backlight LED the panel driver left at 0 */
    } else {
        rb_adb_from_model(&ADB);
    }
}
int rb_ui_count(void) { return (int)(sizeof SCREENS / sizeof SCREENS[0]); }
const char *rb_ui_name(int i) { return SCREENS[i].name; }
/* At power-up (from the boot partition): Volume Down = RobustBoot's home; the menu when it is set to show, when
 * there is more than one system or Volume Up is held; otherwise the default system starts at once */
int rb_ui_power_up(bool vol_down, bool vol_up) {
    if (vol_down) return current = SCR_HOME;
    load_boots();
    const char *w = cfg("bootmenu_show", "always");
    bool menu = vol_up || !strcmp(w, "always") || (!strcmp(w, "multi") && nboots > 1) || default_boot() < 0;
    if (!menu) { sel_boot = default_boot(); return current = SCR_BOOTING; }
    return current = SCR_BOOTMENU;
}

/* ---------- keys: Volume Up / Down move between the controls in screen order, Power presses ---------- */
static lv_group_t *keys;
static int keys_collect(lv_obj_t *o, bool top) {
    if (lv_obj_is_hidden(o)) return 0;
    bool kb = lv_obj_check_type(o, &lv_keyboard_class) || lv_obj_check_type(o, &lv_textarea_class);   /* touch */
    bool widget = lv_obj_check_type(o, &lv_button_class) || lv_obj_check_type(o, &lv_switch_class) ||
                  lv_obj_check_type(o, &lv_checkbox_class) || lv_obj_check_type(o, &lv_slider_class);
    int n = 0;
    if (!top && !kb && lv_obj_is_clickable(o) && (widget || lv_obj_get_event_count(o) > 0)) {
        lv_group_add_obj(keys, o);
        lv_obj_set_style_outline_width(o, 4, LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_color(o, lv_color_hex(C_ACCENT), LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_pad(o, -4, LV_STATE_FOCUS_KEY);   /* inside the edge: a card cannot clip it */
        n++;
    }
    if (kb) return n;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) n += keys_collect(lv_obj_get_child(o, i), false);
    return n;
}
static void keys_fill(lv_obj_t *scr) {
    if (!keys) return;
    lv_group_remove_all_objs(keys);
    keys_collect(scr, true);
    /* the boot menu: its rows come first; the default one has the focus */
    if (current == SCR_BOOTMENU && default_boot() > 0)
        for (int k = 0; k < default_boot(); k++) lv_group_focus_next(keys);
}

/* The first key on a screen only shows where the focus is (it was not drawn): it moves and presses nothing */
bool rb_ui_key_first(void) {
    lv_obj_t *f = keys ? lv_group_get_focused(keys) : NULL;
    if (!f || lv_obj_has_state(f, LV_STATE_FOCUS_KEY)) return false;
    lv_obj_add_state(f, LV_STATE_FOCUS_KEY);
    lv_obj_scroll_to_view_recursive(f, LV_ANIM_ON);
    lv_display_trigger_activity(NULL);
    return true;
}
void rb_ui_keys(lv_group_t *g) { keys = g; keys_fill(lv_screen_active()); }   /* after the first screen */

int rb_ui_splash_screen(void) { return current = SCR_SPLASH; }

lv_obj_t *rb_ui_build(int i) {
    npicks = 0;
    /* While locked only the lock screen and the boot menu are built */
    if (locked && i != SCR_LOCK && i != SCR_BOOTMENU && i != SCR_BOOTING) {
        lock_return = i;
        lock_mode = 0;
        current = i = SCR_LOCK;
    }
    pinned_bar = NULL;
    lv_obj_t *scr = SCREENS[i].build();
    if (pinned_bar) lv_obj_move_foreground(pinned_bar);
    pinned_bar = NULL;
    return scr;
}
