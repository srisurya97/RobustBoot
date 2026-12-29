/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- navigation (touch) ---------- */
/* The order here is the order of SCREENS[] at the bottom */
enum { SCR_HOME, SCR_BACKUP, SCR_RESTORE, SCR_SNAPSHOT, SCR_ADV_BACKUP, SCR_ADV_RESTORE,
       SCR_RESTORE_CONFIRM, SCR_ADV_CONFIRM, SCR_STORAGE, SCR_PARTS, SCR_FILES, SCR_FILE, SCR_FLASH, SCR_FORMAT,
       SCR_ADB, SCR_REBOOT, SCR_WIPE, SCR_WIPE_CONFIRM, SCR_INSTALL, SCR_SIDELOAD, SCR_UNLOCK, SCR_PART_SHEET,
       SCR_BOOT, SCR_LOGS, SCR_TERMINAL, SCR_SETTINGS, SCR_INSTALL_FROM, SCR_BOOTMENU, SCR_BOOTING, SCR_RB_INSTALL, SCR_RB_UNINSTALL, SCR_ADD, SCR_BI_NAME, SCR_BI_DISK, SCR_LOCK, SCR_INST_REVIEW, SCR_BI_SLOT, SCR_OP, SCR_ABOUT, SCR_WIFI, SCR_WIFI_PASS, SCR_RB_UPDATE, SCR_BI_DELETE, SCR_ADD_DISK, SCR_ADD_ROOM, SCR_ADD_OK, SCR_PART_NEW, SCR_RENAME, SCR_PART_RESIZE, SCR_ITEM_NAME, SCR_UNLOCK_FILES, SCR_CREDITS, SCR_WIPE_ADV, SCR_CARD_PART, SCR_FASTBOOT, SCR_VIEW, SCR_ARCHIVE, SCR_ACCENT, SCR_ADDON, SCR_ADDONS, SCR_ADDON_INFO, SCR_WHERE, SCR_SPLASH };
static int current = SCR_HOME;
static uint32_t shown_at;   /* when the screen appeared (stray_tap) */
static void go_now(void *p);
/* starting a system: from the power-up boot menu (or at power-up directly) it starts at once; from anywhere else
 * in RobustBoot it is asked first (a tap there was taken for a start by mistake) */
/* RobustBoot's version: the image's own (ro.robustboot.version, written by make-image.sh from VERSION), so it is
 * right even when rb-ui was built for an earlier version; RB_VERSION (rb-ui's build) in the preview */
static const char *rb_version(void) {
    static char v[32];
    if (!v[0] && rb_prop_get("/rb/prop.default", "ro.robustboot.version", v, sizeof v)) snprintf(v, sizeof v, "%s", RB_VERSION);
    return v;
}
/* the image's build (ro.robustboot.build: commit and day, written by make-image.sh); RB_BUILD in the preview */
static const char *rb_build(void) {
    static char b[48];
    if (!b[0] && rb_prop_get("/rb/prop.default", "ro.robustboot.build", b, sizeof b)) snprintf(b, sizeof b, "%s", RB_BUILD);
    return b;
}
static int boot_from = SCR_BOOTMENU;
static bool boot_confirmed;

/* Switching screens deletes the old one, including the object that was just tapped. Doing that inside the
 * tap's own event leaves LVGL's input handling pointing at a deleted object (taps then stop working), so the
 * switch is scheduled to run right after the event has finished. */
static void keys_fill(lv_obj_t *scr);
static int screen_back = -1;   /* the screen's back target (its status bar's back button): Esc on a keyboard */
/* Back-navigation history for the bottom nav bar: the screens we came through, so Back returns to where we
 * actually were, not one hard-coded target. Forward moves push; Back/Home pop and set nav_back_move so they
 * don't re-push. */
static int nav_hist[48];
static int nav_hp;
static bool nav_back_move;
/* Back leads through the menu's screens only: not to a finished job, a question, an entry field or the lock */
static bool nav_keeps(int scr) {
    switch (scr) {
    case SCR_SPLASH: case SCR_BOOTING: case SCR_BOOTMENU: case SCR_LOCK: case SCR_OP: case SCR_FILE: case SCR_RESTORE_CONFIRM:
    case SCR_ADV_CONFIRM: case SCR_WIPE_CONFIRM: case SCR_WIFI_PASS: case SCR_UNLOCK_FILES: case SCR_RENAME: case SCR_ITEM_NAME:
    case SCR_BI_NAME: case SCR_BI_DELETE: case SCR_ADD_OK: case SCR_INST_REVIEW: return false;
    default: return true;
    }
}
static void model_refresh(void);
static void go_now(void *p) {
    int target = (int)(intptr_t)p;
    screen_back = -1;   /* set again by the new screen's status bar, if it has a back button */
    lv_obj_t *old = lv_screen_active();
    int prev = current;
    int32_t y = old ? lv_obj_get_scroll_y(old) : 0;
    if (!nav_back_move && target != prev) {
        if (nav_keeps(prev) && nav_hp < (int)(sizeof nav_hist / sizeof nav_hist[0])) nav_hist[nav_hp++] = prev;
        /* a screen that was open on the way here: back at it, and what came after it is forgotten */
        for (int i = 0; i < nav_hp; i++) if (nav_hist[i] == target) { nav_hp = i; break; }
        if (target == SCR_HOME) nav_hp = 0;
    }
    nav_back_move = false;
    current = target;
    if (current == SCR_BOOTING && prev != SCR_BOOTING) { boot_from = prev; boot_confirmed = false; }
    if (current == SCR_HOME || current == SCR_STORAGE || current == SCR_INSTALL_FROM || current == SCR_BACKUP || current == SCR_WIPE)
        model_refresh();
    lv_obj_t *s = rb_ui_build(current);
    lv_screen_load(s);
    if (prev != current || current == SCR_FILES) shown_at = lv_tick_get();
    keys_fill(s);
    /* Redrawing the same screen (a stepper, a choice) keeps its scroll position */
    if (prev == current && y > 0) {
        lv_obj_update_layout(s);
        lv_obj_scroll_to_y(s, y, LV_ANIM_OFF);
    }
    if (old) lv_obj_delete(old);
}

/* Not a tap that was meant: the finger that stopped a list still moving, or a second tap that landed on a screen shown
 * a moment ago (opening a folder and, at once, the one that appeared under the finger) */
static bool stray_tap(void) { return live && (rb_touch_caught() || lv_tick_elaps(shown_at) < 250); }
static void go_cb(lv_event_t *e) {
    if (stray_tap()) return;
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
    if (stray_tap()) return;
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
