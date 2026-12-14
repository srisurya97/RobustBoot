/* ui.c: RobustBoot screens (LVGL). Everything shown comes from the model (model.h) or, for adb, from the
 * live adb state (adb.h); nothing here knows a device. */
#include "ui.h"
#include "adb.h"
#include "model.h"
#include <stdio.h>
#include <string.h>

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

#define W 720
#define PAD 24

static rb_model *M;
static bool live;              /* on the phone: real adb state and real adb actions. Previews: model only */
static rb_adb_state ADB;

/* ---------- navigation (touch) ---------- */
/* The order here is the order of SCREENS[] at the bottom */
enum { SCR_HOME, SCR_BACKUP, SCR_RESTORE, SCR_BACKUP_RUNNING, SCR_RESTORE_CONFIRM, SCR_ADB, SCR_REBOOT };
static int current = SCR_HOME;

/* Switching screens deletes the old one, including the object that was just tapped. Doing that inside the
 * tap's own event leaves LVGL's input handling pointing at a deleted object (taps then stop working), so the
 * switch is scheduled to run right after the event has finished. */
static void go_now(void *p) {
    lv_obj_t *old = lv_screen_active();
    current = (int)(intptr_t)p;
    lv_screen_load(rb_ui_build(current));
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

static lv_obj_t *button(lv_obj_t *parent, const char *s, uint32_t bg, uint32_t fg, int h) {
    lv_obj_t *b = box(parent, bg, 18);
    lv_obj_set_size(b, LV_PCT(100), h);
    lv_obj_set_clickable(b, true);
    lv_obj_t *l = text(b, s, &lv_font_montserrat_28, fg);
    lv_obj_center(l);
    return b;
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

/* Status bar: title on the left; adb, battery, clock on the right */
static void status_bar(lv_obj_t *s, const char *title, bool back) {
    lv_obj_t *r = row(s, 14);
    lv_obj_set_height(r, 64);
    if (back) {
        lv_obj_t *b = text(r, LV_SYMBOL_LEFT, &lv_font_montserrat_28, C_TEXT);
        lv_obj_set_ext_click_area(b, 30);
        on_tap(b, SCR_HOME);
    }
    text(r, title, &lv_font_montserrat_36, C_TEXT);
    spacer(r);
    if (ADB.tcp_port) text(r, LV_SYMBOL_WIFI, &lv_font_montserrat_24, ADB.npeers ? C_GREEN : C_MUTED);
    if (ADB.usb_cable && ADB.usb_adb) text(r, LV_SYMBOL_USB, &lv_font_montserrat_24, C_TEXT);
    int bat = rb_get_int("battery", 0);
    char b[48];
    snprintf(b, sizeof b, "%s %d%%", bat > 75 ? LV_SYMBOL_BATTERY_FULL : bat > 50 ? LV_SYMBOL_BATTERY_3
                          : bat > 25 ? LV_SYMBOL_BATTERY_2 : LV_SYMBOL_BATTERY_1, bat);
    text(r, b, &lv_font_montserrat_24, C_TEXT);
    text(r, rb_get("time", ""), &lv_font_montserrat_24, C_TEXT);
}

static const char *cls_badge(rb_part_class c, uint32_t *color) {
    switch (c) {
    case RB_PART_PROTECTED: *color = C_RED;   return "PROTECTED";
    case RB_PART_IDENTITY:  *color = C_AMBER; return "IDENTITY";
    case RB_PART_SKIP:      *color = C_MUTED; return "SKIPPED";
    default:                *color = C_MUTED; return NULL;
    }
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
    lv_obj_t *t = tile_base(grid, (W - 2 * PAD - 16) / 2, 190, target);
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

static void adb_summary(char *out, int len) {
    char wifi[48];
    if (!ADB.tcp_port) snprintf(wifi, sizeof wifi, "Wi-Fi off");
    else if (ADB.npeers) snprintf(wifi, sizeof wifi, "%d connected", ADB.npeers);
    else snprintf(wifi, sizeof wifi, "Wi-Fi on :%d", ADB.tcp_port);
    snprintf(out, len, "USB %s  " LV_SYMBOL_BULLET "  %s", ADB.usb_adb ? "on" : "OFF", wifi);
}

static lv_obj_t *build_home(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "RobustBoot", false);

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
    chip(chips, rb_get("boot_from", "running from boot"), C_ACCENT);
    snprintf(line, sizeof line, LV_SYMBOL_SAVE " %s", rb_get("last_backup", "no backup yet"));
    chip(chips, line, rb_get("last_backup", NULL) ? C_GREEN : C_AMBER);

    lv_obj_t *grid = row(s, 16);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 16, 0);

    int protected_n = 0;
    for (int i = 0; i < M->nparts; i++) protected_n += M->parts[i].cls == RB_PART_PROTECTED;
    char br[128], adb[96], parts[96];
    snprintf(br, sizeof br, "%d partitions, raw + sha256. Restores are checked before and after writing.", M->nparts);
    adb_summary(adb, sizeof adb);
    snprintf(parts, sizeof parts, "%d locked by the guard", protected_n);

    wide_tile(grid, LV_SYMBOL_SAVE, "Backup & Restore", br, SCR_BACKUP);
    tile(grid, LV_SYMBOL_USB, "ADB", adb, C_GREEN, SCR_ADB);
    tile(grid, LV_SYMBOL_LIST, "Boot images", rb_get("boot_store", "none stored"), C_ACCENT, -1);
    tile(grid, LV_SYMBOL_DRIVE, "Partitions & filesystem", parts, C_ACCENT, -1);
    tile(grid, LV_SYMBOL_FILE, "Logs", rb_get("pstore", "pstore empty"), C_ACCENT, -1);
    tile(grid, LV_SYMBOL_KEYBOARD, "Terminal", "Shell with rb-tools", C_ACCENT, -1);
    tile(grid, LV_SYMBOL_POWER, "Reboot", "System, bootloader ...", C_AMBER, SCR_REBOOT);

    spacer(s);
    lv_obj_t *hint = text(s, "Touch, or Volume keys + Power", &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(hint, LV_PCT(100));
    return s;
}

/* ---------- Backup & Restore ---------- */

/* Two-way switch at the top of the screen: the inactive half takes you to the other mode */
static void segmented(lv_obj_t *parent, bool restore) {
    lv_obj_t *seg = row_box(parent, C_CARD, 18, 6);
    lv_obj_set_style_pad_all(seg, 6, 0);
    const char *names[2] = {LV_SYMBOL_SAVE "  Backup", LV_SYMBOL_UPLOAD "  Restore"};
    for (int k = 0; k < 2; k++) {
        bool on = (k == 1) == restore;
        lv_obj_t *b = button(seg, names[k], on ? C_ACCENT : C_CARD, on ? 0xffffff : C_MUTED, 68);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_width(b, 1);
        if (!on) on_tap(b, k ? SCR_RESTORE : SCR_BACKUP);
    }
}

static void part_row(lv_obj_t *list, const rb_part *p, bool checkbox, bool restore, const char *right_override,
                     uint32_t right_color) {
    lv_obj_t *r = row(list, 12);
    lv_obj_set_style_pad_ver(r, 8, 0);
    if (checkbox) {
        lv_obj_t *cb = lv_checkbox_create(r);
        lv_checkbox_set_text(cb, "");
        /* backup: everything but skipped. restore: the guard never writes protected partitions, and identity
         * ones are opt-in (each needs its own confirmation) */
        bool on = restore ? p->cls == RB_PART_NORMAL : p->cls != RB_PART_SKIP;
        if (on) lv_obj_set_checked(cb, true);
        if (restore && p->cls == RB_PART_PROTECTED) lv_obj_add_state(cb, LV_STATE_DISABLED);
    }
    bool dim = p->cls == RB_PART_SKIP || (restore && p->cls == RB_PART_PROTECTED);
    text(r, p->name, &lv_font_montserrat_24, dim ? C_MUTED : C_TEXT);
    uint32_t bc;
    const char *badge = cls_badge(p->cls, &bc);
    if (badge) chip(r, badge, bc);
    spacer(r);
    char sz[32];
    rb_human_size(p->bytes, sz, sizeof sz);
    if (restore && p->cls == RB_PART_PROTECTED) { right_override = LV_SYMBOL_CLOSE " never written"; right_color = C_MUTED; }
    text(r, right_override ? right_override : sz, &lv_font_montserrat_20, right_override ? right_color : C_MUTED);
}

static lv_obj_t *build_part_screen(bool restore) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Backup & Restore", true);
    segmented(s, restore);

    lv_obj_t *dest = card(s);
    if (!restore) {
        text(dest, "Save to", &lv_font_montserrat_20, C_MUTED);
        lv_obj_t *opts = row(dest, 12);
        lv_obj_t *a = button(opts, LV_SYMBOL_SD_CARD "  SD card", C_ACCENT, 0xffffff, 72);
        lv_obj_set_flex_grow(a, 1);
        lv_obj_t *b = button(opts, LV_SYMBOL_USB "  Computer", C_CARD2, C_TEXT, 72);
        lv_obj_set_flex_grow(b, 1);
        wrap_text(dest, rb_get("sd_info", ""), &lv_font_montserrat_20, C_MUTED);
    } else {
        text(dest, "Restore from", &lv_font_montserrat_20, C_MUTED);
        lv_obj_t *pick = row_box(dest, C_CARD2, 16, 14);
        lv_obj_set_style_pad_all(pick, 18, 0);
        text(pick, LV_SYMBOL_SD_CARD, &lv_font_montserrat_28, C_ACCENT);
        lv_obj_t *pc = column(box(pick, C_CARD2, 0), 2);
        lv_obj_set_size(pc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(pc, 1);
        text(pc, rb_get("last_backup", "No backup found"), &lv_font_montserrat_24, C_TEXT);
        text(pc, "SD card  " LV_SYMBOL_BULLET "  made on this phone", &lv_font_montserrat_20, C_MUTED);
        text(pick, "Change", &lv_font_montserrat_20, C_ACCENT);
    }

    uint64_t total = 0;
    int n = 0, skipped = 0, held = 0;
    for (int i = 0; i < M->nparts; i++) {
        rb_part_class c = M->parts[i].cls;
        if (c == RB_PART_SKIP) { skipped++; continue; }
        if (restore && c != RB_PART_NORMAL) { held++; continue; }
        total += M->parts[i].bytes;
        n++;
    }
    char tot[32], sum[160];
    rb_human_size(total, tot, sizeof tot);
    if (restore)
        snprintf(sum, sizeof sum, "%d selected  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  %d held back", n, tot, held);
    else
        snprintf(sum, sizeof sum, "%d partitions  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  %d skipped", n, tot, skipped);

    lv_obj_t *lc = card(s);
    lv_obj_set_flex_grow(lc, 1);
    lv_obj_set_height(lc, 1);
    text(lc, sum, &lv_font_montserrat_24, C_TEXT);
    wrap_text(lc, restore ? "Each image is checked against the backup's sha256 before writing, and the partition is "
                            "read back after. Identity partitions are opt-in; protected ones are never written."
                          : "Identity partitions go first. Every image is hashed on the phone before and after the copy.",
              &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *list = column(box(lc, C_CARD, 0), 0);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_scrollable(list, true);
    for (int i = 0; i < M->nparts; i++)
        if (!(restore && M->parts[i].cls == RB_PART_SKIP)) part_row(list, &M->parts[i], true, restore, NULL, 0);

    lv_obj_t *go = button(s, restore ? LV_SYMBOL_UPLOAD "  Restore selected" : LV_SYMBOL_SAVE "  Start backup", C_ACCENT, 0xffffff, 96);
    on_tap(go, restore ? SCR_RESTORE_CONFIRM : SCR_BACKUP_RUNNING);   /* demo: shows the next screen, does nothing */
    return s;
}

static lv_obj_t *build_backup(void) { return build_part_screen(false); }
static lv_obj_t *build_restore(void) { return build_part_screen(true); }

/* ---------- Backup: running ---------- */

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

static lv_obj_t *build_backup_running(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Backing up", false);
    int done = rb_get_int("demo_done", 6);
    int total = 0, cur = -1, k = 0;
    for (int i = 0; i < M->nparts; i++) {
        if (M->parts[i].cls == RB_PART_SKIP) continue;
        if (k == done) cur = i;
        k++;
        total++;
    }
    lv_obj_t *c = card(s);
    char t[96];
    snprintf(t, sizeof t, "Partition %d of %d", done + 1, total);
    text(c, t, &lv_font_montserrat_20, C_MUTED);
    text(c, cur >= 0 ? M->parts[cur].name : "-", &lv_font_montserrat_48, C_TEXT);
    bar(c, 64, C_ACCENT, 18);
    text(c, "Reading  " LV_SYMBOL_BULLET "  21.3 MB/s", &lv_font_montserrat_20, C_MUTED);
    text(c, "Overall", &lv_font_montserrat_20, C_MUTED);
    bar(c, (done * 100) / (total ? total : 1), C_GREEN, 18);

    lv_obj_t *lc = card(s);
    lv_obj_set_flex_grow(lc, 1);
    lv_obj_set_height(lc, 1);
    text(lc, "Verified (sha256: phone before = phone after = file)", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *list = column(box(lc, C_CARD, 0), 0);
    lv_obj_set_width(list, LV_PCT(100));
    lv_obj_set_flex_grow(list, 1);
    k = 0;
    for (int i = 0; i < M->nparts && k < done; i++) {
        if (M->parts[i].cls == RB_PART_SKIP) continue;
        part_row(list, &M->parts[i], false, false, LV_SYMBOL_OK " verified", C_GREEN);
        k++;
    }

    lv_obj_t *w = row(s, 12);
    text(w, LV_SYMBOL_WARNING, &lv_font_montserrat_24, C_AMBER);
    wrap_text(w, "Keep the cable connected. An interrupted backup resumes where it stopped.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_flex_grow(lv_obj_get_child(w, 1), 1);
    on_tap(button(s, LV_SYMBOL_CLOSE "  Stop", C_CARD2, C_TEXT, 84), SCR_HOME);
    return s;
}

/* ---------- Restore: confirmation for an identity partition ---------- */

static void check_row(lv_obj_t *parent, const char *what, const char *detail) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    text(r, LV_SYMBOL_OK, &lv_font_montserrat_24, C_GREEN);
    lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    text(col, what, &lv_font_montserrat_24, C_TEXT);
    wrap_text(col, detail, &lv_font_montserrat_20, C_MUTED);
}

static lv_obj_t *build_restore_confirm(void) {
    lv_obj_t *s = build_part_screen(true);   /* the dialog sits over the Restore screen, dimmed */
    lv_obj_t *dim = box(s, 0x000000, 0);
    lv_obj_set_ignore_layout(dim, true);
    lv_obj_set_style_bg_opa(dim, LV_OPA_70, 0);
    lv_obj_set_size(dim, W, 1280);
    lv_obj_set_pos(dim, -PAD, -12);

    lv_obj_t *d = column(box(dim, C_CARD2, 26), 16);
    lv_obj_set_size(d, W - 2 * PAD, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(d, 26, 0);
    lv_obj_align(d, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *h = row(d, 14);
    text(h, LV_SYMBOL_WARNING, &lv_font_montserrat_36, C_AMBER);
    text(h, "Restore persist?", &lv_font_montserrat_36, C_TEXT);
    wrap_text(d, "persist is an IDENTITY partition: it holds this phone's calibration, MAC addresses and keys. "
                 "It is written only from this phone's own verified backup.", &lv_font_montserrat_20, C_MUTED);
    check_row(d, "Same phone", "Backup was made on this device (device id and GPT match)");
    check_row(d, "Image intact", "sha256 matches the backup manifest");
    check_row(d, "Same geometry", "32 MiB, same start sector as in the current GPT");
    check_row(d, "Read-back", "The partition will be re-read and hashed after writing");

    lv_obj_t *sl = lv_slider_create(d);
    lv_obj_set_size(sl, LV_PCT(100), 76);
    lv_slider_set_range(sl, 0, 100);
    lv_slider_set_value(sl, 8, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_BG), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_AMBER), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0xffffff), LV_PART_KNOB);
    lv_obj_set_style_radius(sl, 38, LV_PART_MAIN);
    lv_obj_set_style_radius(sl, 38, LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(sl, -6, LV_PART_KNOB);   /* knob inside the track, not larger than it */
    lv_obj_t *sll = text(sl, "Slide to restore  " LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
    lv_obj_center(sll);
    on_tap(button(d, "Cancel", C_CARD, C_TEXT, 76), SCR_RESTORE);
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
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_center(text(b, s, &lv_font_montserrat_20, fg));
    return b;
}

static lv_obj_t *build_adb(void) {
    nactions = 0;
    lv_obj_t *s = screen_base();
    status_bar(s, "ADB", true);
    char t[160];

    /* USB */
    lv_obj_t *u = card(s);
    lv_obj_t *ur = row(u, 12);
    text(ur, LV_SYMBOL_USB, &lv_font_montserrat_28, ADB.usb_adb ? C_GREEN : C_RED);
    text(ur, "USB", &lv_font_montserrat_28, C_TEXT);
    spacer(ur);
    chip(ur, ADB.usb_adb ? LV_SYMBOL_OK " Always on" : LV_SYMBOL_WARNING " Off", ADB.usb_adb ? C_GREEN : C_RED);
    text(u, ADB.usb_cable ? "A computer is connected by cable" : "No computer on the cable", &lv_font_montserrat_24,
         ADB.usb_cable ? C_TEXT : C_MUTED);
    wrap_text(u, "On from the first second of every boot, so a phone that does not start can still be reached.",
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
        wrap_text(w, "Off. Switch on to let computers on the same Wi-Fi connect. Turning it on or off restarts adb, "
                     "and USB reconnects by itself.", &lv_font_montserrat_20, C_MUTED);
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
            wrap_text(wa, "No key check (ro.adb.secure=0): anyone who can reach this port gets a root shell. "
                          "Switch off when done.", &lv_font_montserrat_20, C_AMBER);
            lv_obj_set_flex_grow(lv_obj_get_child(wa, 1), 1);
        }
    }

    /* Who is connected over the network, live */
    lv_obj_t *k = card(s);
    lv_obj_t *kr = row(k, 12);
    snprintf(t, sizeof t, "Connected computers  (%d)", ADB.npeers);
    text(kr, t, &lv_font_montserrat_28, C_TEXT);
    spacer(kr);
    if (live) chip(kr, LV_SYMBOL_REFRESH " live", C_GREEN);
    if (!ADB.npeers)
        wrap_text(k, ADB.tcp_port ? "Nobody is connected over the network." : "None. USB sessions are not listed here.",
                  &lv_font_montserrat_20, C_MUTED);
    for (int i = 0; i < ADB.npeers; i++) {
        const rb_adb_peer *p = &ADB.peers[i];
        lv_obj_t *pr = row(k, 14);
        lv_obj_set_style_pad_ver(pr, 4, 0);
        bool local = !strcmp(p->addr, "127.0.0.1") || !strcmp(p->addr, "::1");
        text(pr, local ? LV_SYMBOL_USB : LV_SYMBOL_WIFI, &lv_font_montserrat_24, C_GREEN);
        lv_obj_t *pc = column(box(pr, C_CARD, 0), 2);
        lv_obj_set_size(pc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(pc, 1);
        snprintf(t, sizeof t, "%s:%d", p->addr, p->port);
        text(pc, t, &lv_font_montserrat_24, C_TEXT);
        text(pc, local ? "Through the cable (adb forward)" : "Over the network", &lv_font_montserrat_20, C_MUTED);
        on_action(small_button(pr, "Disconnect", C_RED), LV_EVENT_CLICKED, act_disconnect, i);
    }
    if (ADB.npeers > 1)
        on_action(button(k, LV_SYMBOL_CLOSE "  Disconnect all", C_CARD2, C_RED, 72), LV_EVENT_CLICKED, act_disconnect, -1);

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

static void reboot_item(lv_obj_t *parent, const char *sym, const char *title, const char *sub, uint32_t color) {
    lv_obj_t *b = box(parent, C_CARD, 20);
    lv_obj_set_size(b, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(b, 22, 0);
    lv_obj_set_clickable(b, true);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 20, 0);
    text(b, sym, &lv_font_montserrat_36, color);
    lv_obj_t *c = column(box(b, C_CARD, 0), 4);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_28, color == C_RED ? C_RED : C_TEXT);
    wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
}

static lv_obj_t *build_reboot(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Reboot", true);
    reboot_item(s, LV_SYMBOL_HOME, "System", rb_get("os_name", "Android"), C_ACCENT);
    reboot_item(s, LV_SYMBOL_REFRESH, "RobustBoot", "Restart this environment", C_ACCENT);
    reboot_item(s, LV_SYMBOL_SETTINGS, "Recovery", rb_get("recovery_name", "Recovery partition"), C_ACCENT);
    reboot_item(s, LV_SYMBOL_DOWNLOAD, "Bootloader", "fastboot mode", C_ACCENT);
    reboot_item(s, LV_SYMBOL_POWER, "Power off", "Shut the phone down", C_ACCENT);
    reboot_item(s, LV_SYMBOL_WARNING, "Emergency download (EDL)",
                "Qualcomm 9008 mode. Only for unbricking with a firehose loader.", C_RED);
    return s;
}

/* ---------- registry ---------- */

typedef struct { const char *name; lv_obj_t *(*build)(void); } screen_def;
static const screen_def SCREENS[] = {   /* same order as the SCR_ enum */
    {"home", build_home},
    {"backup", build_backup},
    {"restore", build_restore},
    {"backup-running", build_backup_running},
    {"restore-confirm", build_restore_confirm},
    {"adb", build_adb},
    {"reboot", build_reboot},
};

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

void rb_ui_init(rb_model *m, bool on_phone) {
    M = m;
    live = on_phone;
    if (live) {
        rb_adb_ensure_usb();
        rb_adb_read(&ADB);
        lv_timer_create(adb_tick, 500, NULL);
    } else {
        rb_adb_from_model(&ADB);
    }
}
int rb_ui_count(void) { return (int)(sizeof SCREENS / sizeof SCREENS[0]); }
const char *rb_ui_name(int i) { return SCREENS[i].name; }
lv_obj_t *rb_ui_build(int i) { return SCREENS[i].build(); }
