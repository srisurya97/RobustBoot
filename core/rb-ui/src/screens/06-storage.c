/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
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

/* /data is being unlocked in the background (rb-ui-start.sh, recovery's start) */
static bool data_unlocking(void) { return live && access("/tmp/rb-unlocking", F_OK) == 0; }
/* /data is mounted but its files are behind Android's screen lock (rb-unlock-env.sh): "PIN", "password" or "pattern" */
static const char *files_locked_in(const char *part) {   /* the data partition of another Android, NULL: the phone's own */
    static char kind[16];
    char l[120] = "", f[96];
    snprintf(f, sizeof f, "/tmp/rb-data-locked%s%s", part ? "." : "", part ? part : "");
    if (live) rb_read_line(f, l, sizeof l);
    else if (!part) snprintf(l, sizeof l, "%s", rb_get("data_locked", ""));
    return sscanf(l, "0 screen lock %15s", kind) == 1 && strcmp(kind, "kept") ? kind : NULL;
}
static const char *files_locked(void) { return files_locked_in(NULL); }
/* "/mnt/rbos/<data partition>/media/0", the storage of another installed Android: its partition (else NULL) */
static const char *os_part(const rb_storage *st) {
    static char p[48];
    return !strcmp(st->kind, "os") && sscanf(st->path, "/mnt/rbos/%47[^/]", p) == 1 ? p : NULL;
}
static char cred_part[48];   /* whose files the PIN screen is for: "" the phone's own */
static void enter_cred_cb(lv_event_t *e) {
    const char *p = os_part(&STOR[(intptr_t)lv_event_get_user_data(e)]);
    snprintf(cred_part, sizeof cred_part, "%s", p ? p : "");
    lv_async_call(go_now, (void *)(intptr_t)SCR_UNLOCK_FILES);
}
static lv_timer_t *unlock_timer;
static int unlock_seen;
static void unlock_tick(lv_timer_t *t) {   /* the background unlock ended: the screens that show it are drawn again */
    if (data_unlocking()) return;
    lv_timer_delete(t);
    unlock_timer = NULL;
    if (current == unlock_seen) lv_async_call(go_now, (void *)(intptr_t)current);
}
static bool watch_unlock(int scr) {
    bool on = data_unlocking();
    unlock_seen = scr;
    if (on && !unlock_timer) unlock_timer = lv_timer_create(unlock_tick, 500, NULL);
    return on;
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
    bool busy = watch_unlock(SCR_STORAGE);
    const char *lockkind = files_locked();
    char t[160], fr[32], tot[32];
    for (int k = 0; k < nstor; k++) {
        const rb_storage *st = &STOR[k];
        if (!strcmp(st->kind, "pc")) continue;   /* the folder a computer sends zips to (Install > From a computer) */
        if (!strcmp(st->kind, "data")) continue;   /* a button of internal storage, below */
        lv_obj_t *c = card(s);
        lv_obj_t *r = row(c, 14);
        text(r, storage_symbol(st->kind), &lv_font_montserrat_36, st->mounted ? C_ACCENT : C_MUTED);
        lv_obj_t *col = column(box(r, C_CARD, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        text(col, th_lower(st->name), &lv_font_montserrat_28, C_TEXT);
        snprintf(t, sizeof t, "%s", st->path);
        text(col, t, &lv_font_montserrat_20, C_MUTED);
        bool gone = !st->mounted && no_data_part(st), locked = !st->mounted && !gone && !strcmp(st->kind, "internal");
        const char *op = os_part(st), *lk = op ? files_locked_in(op) : !strcmp(st->kind, "internal") ? lockkind : NULL;
        bool files = st->mounted && lk;   /* mounted, the files still locked */
        busy = busy && !strcmp(st->kind, "internal");
        chip(r, busy ? LV_SYMBOL_REFRESH " Unlocking" : files ? LV_SYMBOL_EYE_CLOSE " Files locked" :
             st->mounted ? LV_SYMBOL_OK " Mounted" : gone ? "No partition" : locked ? "Locked" : "Not there",
             busy ? C_ACCENT : files ? C_AMBER : st->mounted ? C_GREEN : locked ? C_AMBER : C_MUTED);
        if (busy) {
            wrap_text(c, "Opening /data with Android's own Keymaster. This takes about 20 seconds; the rest of RobustBoot "
                         "can be used meanwhile.", &lv_font_montserrat_20, C_MUTED);
            continue;
        }
        if (st->mounted) {
            rb_human_size(st->avail, fr, sizeof fr);
            rb_human_size(st->total, tot, sizeof tot);
            int used = st->total ? (int)(100 - st->avail * 100 / st->total) : 0;
            bar(c, used, used > 90 ? C_RED : C_ACCENT, 14);
            snprintf(t, sizeof t, "%s free of %s  " LV_SYMBOL_BULLET "  %s", fr, tot, st->fs);
            text(c, t, &lv_font_montserrat_20, C_MUTED);
            if (files) {
                snprintf(t, sizeof t, "Your files are behind Android's screen lock. Enter its %s to open them.", lk);
                wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
                snprintf(t, sizeof t, LV_SYMBOL_EYE_OPEN "  Enter %s", lk);
                lv_obj_add_event_cb(button(c, t, C_ACCENT, 0xffffff, 68), enter_cred_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
            }
        } else {
            wrap_text(c, th_lower(storage_reason(st)), &lv_font_montserrat_20, C_MUTED);
            if (gone) on_tap(button(c, LV_SYMBOL_LIST "  Partitions", C_CARD2, C_TEXT, 64), SCR_PARTS);
            if (!strcmp(st->kind, "sd") || !strcmp(st->kind, "usb")) {
                lv_obj_t *mb = button(c, LV_SYMBOL_REFRESH "  Mount", C_CARD2, C_ACCENT, 64);
                lv_obj_add_event_cb(mb, mount_storage_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(st->kind[0] == 's'));
            }
        }
        if (st->mounted || locked) {
            lv_obj_t *br = row(c, 12);
            if (st->mounted && !files) {   /* locked files have scrambled names: nothing to browse yet */
                lv_obj_t *b = button(br, LV_SYMBOL_DIRECTORY "  Browse", C_ACCENT, 0xffffff, 68);
                lv_obj_set_flex_grow(b, 1);
                on_pick(b, SCR_FILES, &open_stor, k);
            }
            for (int d = 0; d < nstor && st->mounted && !strcmp(st->kind, "internal"); d++)
                if (!strcmp(STOR[d].kind, "data")) {
                    lv_obj_t *b = button(br, LV_SYMBOL_DRIVE "  All of /data", C_CARD2, C_TEXT, 68);
                    lv_obj_set_flex_grow(b, 1);
                    on_pick(b, SCR_FILES, &open_stor, d);
                }
            if (locked) {
                lv_obj_t *u = button(br, LV_SYMBOL_EYE_OPEN "  Unlock", C_ACCENT, 0xffffff, 68);
                lv_obj_set_flex_grow(u, 1);
                on_tap(u, SCR_UNLOCK);
            }
            if (!op && strcmp(st->kind, "internal")) {   /* internal storage: Wipe; another system's data: with its system */
                lv_obj_t *f = button(br, LV_SYMBOL_TRASH "  Format", C_CARD2, C_RED, 68);
                lv_obj_set_flex_grow(f, 1);
                on_pick(f, SCR_FORMAT, &sel_stor, k);
            }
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
        if (stat(p, &st)) {
            if (mkdir(p, 0775)) fprintf(stderr, "rb-ui: mkdir %s failed\n", p);
            else if (!stat(cwd, &st) && st.st_uid) {   /* internal storage: Android's apps have to open it (rb-do.sh, like_folder) */
                char x[256];
                ssize_t n_ = getxattr(cwd, "security.selinux", x, sizeof x);
                if (chown(p, st.st_uid, st.st_gid) || chmod(p, st.st_mode & 07777) ||
                    (n_ > 0 && setxattr(p, "security.selinux", x, (size_t)n_, 0))) fprintf(stderr, "rb-ui: %s stays root's\n", p);
            }
            break;
        }
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_FILES);
}

/* Copy / Move: what was chosen (one, or several with Select) is kept here while the user goes to where it goes, on any
 * storage, then pasted there: rb-do.sh copy-list / move-list */
static char clip_dir[512], clip_from[32];
static rb_entry CLIP[RB_MAX_ENTRIES];
static int nclip;
static bool clip_move;
static int clip_same;   /* a name that is there already: keep both, replace, skip */
static uint64_t clip_size;
static bool clip_more;  /* too many files to count at once: at least clip_size */
static int clip_files;
static int clip_count(const char *p, const struct stat *st, int type, struct FTW *w) {
    (void)p; (void)w;
    if (type == FTW_F) clip_size += (uint64_t)st->st_size;
    return ++clip_files > 20000 ? (clip_more = true) : 0;
}
static void clip_add(int i) {
    if (nclip >= RB_MAX_ENTRIES) return;
    CLIP[nclip++] = ENT[i];
    char p[800];
    snprintf(p, sizeof p, "%s/%s", cwd, ENT[i].name);
    if (!ENT[i].dir) clip_size += ENT[i].size;
    else if (live && !clip_more) nftw(p, clip_count, 16, FTW_PHYS | FTW_MOUNT);
}
static void clip_begin(bool move) {
    nclip = clip_files = clip_same = 0;
    clip_size = 0;
    clip_more = false;
    clip_move = move;
    snprintf(clip_dir, sizeof clip_dir, "%s", cwd);
    snprintf(clip_from, sizeof clip_from, "%s", cwd_stor >= 0 ? STOR[cwd_stor].name : "");
}
static void files_again(void) { lv_async_call(go_now, (void *)(intptr_t)SCR_FILES); }
static void clip_cancel_cb(lv_event_t *e) { (void)e; nclip = 0; files_again(); }
static void clip_same_cb(lv_event_t *e) { (void)e; clip_same = (clip_same + 1) % 3; files_again(); }
static void clip_paste_cb(lv_event_t *e) {
    (void)e;
    if (!nclip || !cwd[0]) return;
    FILE *f = live ? fopen("/tmp/rb-copy.list", "w") : NULL;
    if (!f) return;
    fprintf(f, "%s\n%s\n", clip_dir, cwd);
    for (int i = 0; i < nclip; i++) fprintf(f, "%s\n", CLIP[i].name);
    if (fclose(f)) return;
    nclip = 0;
    op_run(SCR_FILES, clip_move ? "move-list" : "copy-list", (const char *[]){"both", "replace", "skip"}[clip_same], NULL);
}
static void clip_one(bool move) {
    if (sel_entry < 0 || sel_entry >= nent) return;
    clip_begin(move);
    clip_add(sel_entry);
    sel_entry = -1;
    files_again();
}
static void clip_copy_cb(lv_event_t *e) { (void)e; clip_one(false); }
static void clip_move_cb(lv_event_t *e) { (void)e; clip_one(true); }
/* What is on its way, whether it fits here, and Paste */
static void clip_card(lv_obj_t *s, const rb_storage *st) {
    lv_obj_t *c = card(s);
    char t[400], sz[32], fr[32];
    lv_obj_t *h = row(c, 14);
    text(h, clip_move ? LV_SYMBOL_CUT : LV_SYMBOL_COPY, &lv_font_montserrat_28, C_ACCENT);
    if (nclip == 1) snprintf(t, sizeof t, "%s", CLIP[0].name);
    else snprintf(t, sizeof t, "%d items", nclip);
    lv_obj_t *l = text_as_is(h, t, &lv_font_montserrat_24, C_TEXT);
    lv_obj_set_flex_grow(l, 1);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    int there = 0;
    bool same_dir = !strcmp(clip_dir, cwd), fits = clip_size <= st->avail;
    struct stat a, b;
    if (clip_move && !stat(clip_dir, &a) && !stat(cwd, &b) && a.st_dev == b.st_dev) fits = true;   /* only renamed */
    for (int i = 0; i < nclip; i++) for (int k = 0; k < nent; k++) there += !strcmp(CLIP[i].name, ENT[k].name);
    rb_human_size(clip_size, sz, sizeof sz);
    rb_human_size(st->avail, fr, sizeof fr);
    snprintf(t, sizeof t, "%s%s from %s  " LV_SYMBOL_BULLET "  %s free here", clip_more ? "over " : "", sz, clip_from, fr);
    wrap_text(c, t, &lv_font_montserrat_20, fits ? C_MUTED : C_RED);
    bool can = fits && !(same_dir && clip_move);
    if (!fits) wrap_text(c, "It does not fit here.", &lv_font_montserrat_20, C_RED);
    else if (same_dir) wrap_text(c, clip_move ? "This is where it is now: open another folder or storage."
                                              : "Open another folder or storage, or paste a second copy here.", &lv_font_montserrat_20, C_MUTED);
    else if (there) {
        lv_obj_t *r = row(c, 12);
        snprintf(t, sizeof t, there == 1 && nclip == 1 ? "This name is here already" : "%d names are here already", there);
        lv_obj_set_flex_grow(wrap_text(r, t, &lv_font_montserrat_20, C_AMBER), 1);
        lv_obj_add_event_cb(small_button(r, (const char *[]){"Keep both", "Replace", "Leave out"}[clip_same], clip_same == 1 ? C_RED : C_ACCENT),
                            clip_same_cb, LV_EVENT_CLICKED, NULL);
    }
    lv_obj_t *r = row(c, 12);
    lv_obj_t *p = button(r, clip_move ? LV_SYMBOL_PASTE "  Move here" : LV_SYMBOL_PASTE "  Paste here", can ? C_ACCENT : C_CARD2, can ? 0xffffff : C_MUTED, 64);
    lv_obj_set_flex_grow(p, 1);
    if (can) lv_obj_add_event_cb(p, clip_paste_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *x = button(r, LV_SYMBOL_CLOSE "  Cancel", C_CARD2, C_TEXT, 64);
    lv_obj_set_flex_grow(x, 1);
    lv_obj_add_event_cb(x, clip_cancel_cb, LV_EVENT_CLICKED, NULL);
}
/* One button a storage: from one to another in a tap, each where it was left */
static char stor_cwd[RB_MAX_STORAGE][512];
static void stor_go_cb(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k == cwd_stor || k >= nstor || stray_tap()) return;
    if (cwd_stor >= 0) snprintf(stor_cwd[cwd_stor], sizeof stor_cwd[0], "%s", cwd);
    size_t n = strlen(STOR[k].path);
    struct stat st;
    bool back = !strncmp(stor_cwd[k], STOR[k].path, n) && (!stor_cwd[k][n] || stor_cwd[k][n] == '/') && !stat(stor_cwd[k], &st);
    snprintf(cwd, sizeof cwd, "%s", back ? stor_cwd[k] : STOR[k].path);
    cwd_stor = k;
    sel_entry = open_entry = -1;
    files_again();
}
static void stor_buttons(lv_obj_t *s) {
    int n = 0;
    for (int k = 0; k < nstor; k++) n += STOR[k].mounted && strcmp(STOR[k].kind, "pc");
    if (n < 2) return;
    lv_obj_t *r = row(s, 10);
    for (int k = 0; k < nstor; k++) {
        const rb_storage *st = &STOR[k];
        if (!st->mounted || !strcmp(st->kind, "pc")) continue;
        char t[64];
        snprintf(t, sizeof t, "%s  %s", storage_symbol(st->kind), !strcmp(st->kind, "internal") && n > 2 ? "Internal" : st->name);
        bool on = k == cwd_stor;
        lv_obj_t *b = button(r, t, on ? C_ACCENT : C_CARD2, on ? 0xffffff : C_TEXT, 60);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_width(b, 1);
        lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &lv_font_montserrat_20, 0);
        lv_label_set_long_mode(lv_obj_get_child(b, 0), LV_LABEL_LONG_DOT);
        lv_obj_add_event_cb(b, stor_go_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    }
}

/* Several at once: Select turns the rows into tick boxes; what is ticked is copied, moved or deleted together */
static bool sel_mode, ticked[RB_MAX_ENTRIES], sel_armed;
static lv_obj_t *sel_btn, *sel_cp, *sel_mv, *sel_boxes[RB_MAX_ENTRIES];
static int nticked(void) { int n = 0; for (int i = 0; i < nent; i++) n += ticked[i]; return n; }
static void sel_show(void) {   /* in place: a rebuilt screen would lose the list's position */
    int n = nticked();
    char t[64];
    if (sel_armed) snprintf(t, sizeof t, LV_SYMBOL_WARNING "  sure? %d", n);
    else snprintf(t, sizeof t, LV_SYMBOL_TRASH "  %d", n);
    lv_label_set_text(lv_obj_get_child(sel_btn, 0), t);
    lv_obj_set_style_bg_color(sel_btn, lv_color_hex(n ? C_RED : C_CARD2), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(sel_btn, 0), lv_color_hex(n ? th_on(C_RED) : C_MUTED), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(sel_cp, 0), lv_color_hex(n ? C_TEXT : C_MUTED), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(sel_mv, 0), lv_color_hex(n ? C_TEXT : C_MUTED), 0);
    for (int i = 0; i < nent; i++) if (sel_boxes[i]) lv_obj_set_checked(sel_boxes[i], ticked[i]);
}
static void sel_mode_cb(lv_event_t *e) {
    if (e && stray_tap()) return;
    sel_mode = !sel_mode;
    sel_armed = false;
    memset(ticked, 0, sizeof ticked);
    lv_async_call(go_now, (void *)(intptr_t)SCR_FILES);
}
static void sel_row_cb(lv_event_t *e) {
    if (stray_tap()) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    ticked[i] = !ticked[i];
    sel_armed = false;
    sel_show();
}
static void sel_all_cb(lv_event_t *e) {
    (void)e;
    bool all = nticked() < nent;
    for (int i = 0; i < nent; i++) ticked[i] = all;
    sel_armed = false;
    sel_show();
}
static void sel_clip_cb(lv_event_t *e) {
    if (!nticked()) return;
    clip_begin(lv_event_get_user_data(e) != NULL);
    for (int i = 0; i < nent; i++) if (ticked[i]) clip_add(i);
    sel_mode_cb(NULL);   /* the plain list again, with what was taken on top */
}
static void sel_delete_cb(lv_event_t *e) {
    (void)e;
    if (!nticked()) return;
    if (!sel_armed) { sel_armed = true; sel_show(); return; }
    FILE *f = live ? fopen("/tmp/rb-delete.list", "w") : NULL;
    if (!f) return;
    fprintf(f, "%s\n", cwd);   /* the folder, then a name a line */
    for (int i = 0; i < nent; i++) if (ticked[i]) fprintf(f, "%s\n", ENT[i].name);
    bool ok = !fclose(f);
    sel_mode = sel_armed = false;
    memset(ticked, 0, sizeof ticked);
    if (ok) { op_run(SCR_FILES, "delete-list", NULL); op_quick = true; }
}
static lv_obj_t *build_files(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Files", SCR_STORAGE);
    char was[sizeof cwd];
    snprintf(was, sizeof was, "%s", cwd);
    const rb_storage *st = files_enter();
    if (strcmp(was, cwd) || nent <= 0) { sel_mode = sel_armed = false; memset(ticked, 0, sizeof ticked); }
    memset(sel_boxes, 0, sizeof sel_boxes);
    if (!st) { wrap_text(s, "No storage is mounted.", &lv_font_montserrat_24, C_MUTED); return s; }
    if (!sel_mode) stor_buttons(s);
    if (nclip) clip_card(s, st);

    lv_obj_t *pb = row_box(s, C_CARD, R_IN, 12);
    lv_obj_set_style_pad_all(pb, 16, 0);
    text(pb, storage_symbol(st->kind), &lv_font_montserrat_28, C_ACCENT);
    char t[600];
    const char *rel = cwd + strlen(st->path);
    snprintf(t, sizeof t, "%s%s", st->name, rel[0] ? rel : "");
    lv_obj_t *pl = text(pb, t, &lv_font_montserrat_24, C_TEXT);
    lv_obj_set_flex_grow(pl, 1);
    lv_label_set_long_mode(pl, LV_LABEL_LONG_DOT);
    if (!sel_mode) lv_obj_add_event_cb(small_button(pb, LV_SYMBOL_PLUS " Folder", C_TEXT), new_folder_cb, LV_EVENT_CLICKED, NULL);
    if (nent > 0) lv_obj_add_event_cb(small_button(pb, sel_mode ? "Cancel" : "Select", C_TEXT), sel_mode_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *c = grow_card(s);
    lv_obj_t *list = scroll_list(c);
    if (rel[0] && !sel_mode) {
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
        if (sel_mode) {   /* the whole row ticks its box */
            lv_obj_t *cb = sel_boxes[i] = lv_checkbox_create(r);
            lv_checkbox_set_text(cb, "");
            lv_obj_set_clickable(cb, false);
            lv_obj_set_clickable(r, true);
            lv_obj_add_event_cb(r, sel_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        }
        lv_obj_t *ic = text(r, sym, &lv_font_montserrat_24, color);
        lv_obj_set_width(ic, 30);
        lv_obj_t *nm = text_as_is(r, e->name, &lv_font_montserrat_24, C_TEXT);
        lv_obj_set_flex_grow(nm, 1);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
        char sz[32];
        if (e->dir) snprintf(sz, sizeof sz, LV_SYMBOL_RIGHT);
        else rb_human_size(e->size, sz, sizeof sz);
        text(r, sz, &lv_font_montserrat_20, C_MUTED);
        if (sel_mode) { if (e->dir) nd++; else nf++; }
        else if (e->dir) {
            nd++;
            on_pick(r, SCR_FILES, &open_entry, i);
            on_pick(small_button(r, LV_SYMBOL_LIST, C_MUTED), SCR_FILE, &sel_entry, i);   /* copy, move, rename... */
        }
        else { nf++; on_pick(r, SCR_FILE, &sel_entry, i); }
    }
    if (sel_mode) {
        lv_obj_t *ar = row(s, 12);
        lv_obj_t *ab = button(ar, LV_SYMBOL_LIST " All", C_CARD2, C_TEXT, 76);
        lv_obj_set_flex_grow(ab, 1);
        sel_cp = button(ar, LV_SYMBOL_COPY " Copy", C_CARD2, C_MUTED, 76);
        lv_obj_set_flex_grow(sel_cp, 1);
        lv_obj_add_event_cb(sel_cp, sel_clip_cb, LV_EVENT_CLICKED, NULL);
        sel_mv = button(ar, LV_SYMBOL_CUT " Move", C_CARD2, C_MUTED, 76);
        lv_obj_set_flex_grow(sel_mv, 1);
        lv_obj_add_event_cb(sel_mv, sel_clip_cb, LV_EVENT_CLICKED, (void *)1);
        lv_obj_add_event_cb(ab, sel_all_cb, LV_EVENT_CLICKED, NULL);
        sel_btn = button(ar, "", C_CARD2, C_MUTED, 76);
        lv_obj_set_flex_grow(sel_btn, 1);
        lv_obj_add_event_cb(sel_btn, sel_delete_cb, LV_EVENT_CLICKED, NULL);
        sel_show();
        return s;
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
    op_quick = true;
}

static lv_obj_t *sheet_over(lv_obj_t *s, int close_to);   /* 07-shared.c */
static void file_more(lv_obj_t *d, const rb_entry *e);    /* 07b-view-file.c: view, contents, extract, zip, SHA-256 */
/* Actions for one file, as a sheet over the file list */
static lv_obj_t *build_file(void) {
    lv_obj_t *s = build_files();
    const rb_entry *e = sel_entry >= 0 && sel_entry < nent ? &ENT[sel_entry] : chosen("zip");
    if (!e) return s;
    const char *k = e->dir ? "" : rb_file_kind(e->name);
    flash_part = -1;   /* a new file: the flash target is guessed again from its name */

    lv_obj_t *d = sheet_over(s, SCR_FILES);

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
    struct stat fst;   /* with its date */
    char fp[700], dt[40] = "";
    snprintf(fp, sizeof fp, "%s/%s", cwd, e->name);
    if (!stat(fp, &fst)) {
        time_t mt = fst.st_mtime + rb_setting_int("time_zone", 0) * 60;
        struct tm tm;
        if (gmtime_r(&mt, &tm)) strftime(dt, sizeof dt, "  " LV_SYMBOL_BULLET "  %d %b %Y, %H:%M", &tm);
    }
    size_t tl = strlen(t);
    snprintf(e->dir ? t : t + tl, e->dir ? sizeof t : sizeof t - tl, "%s%s", e->dir ? "folder" : "", dt);
    text(d, t, &lv_font_montserrat_20, C_MUTED);

    if (!strcmp(k, "zip")) {
        on_tap(button(d, LV_SYMBOL_DOWNLOAD "  Install", C_ACCENT, 0xffffff, 84), SCR_INSTALL);
    } else if (!strcmp(k, "img")) {
        on_tap(button(d, LV_SYMBOL_DRIVE "  Flash to a partition", C_ACCENT, 0xffffff, 84), SCR_FLASH);
    }
    file_more(d, e);
    lv_obj_t *fr = row(d, 12);   /* copy / move (to any folder, any storage) / rename */
    lv_obj_t *cb = button(fr, LV_SYMBOL_COPY " Copy", C_CARD, C_TEXT, 68);
    lv_obj_set_flex_grow(cb, 1);
    lv_obj_set_width(cb, 1);
    lv_obj_add_event_cb(cb, clip_copy_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *mb = button(fr, LV_SYMBOL_CUT " Move", C_CARD, C_TEXT, 68);
    lv_obj_set_flex_grow(mb, 1);
    lv_obj_set_width(mb, 1);
    lv_obj_add_event_cb(mb, clip_move_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *rb = button(fr, LV_SYMBOL_EDIT " Rename", C_CARD, C_TEXT, 68);
    lv_obj_set_flex_grow(rb, 1);
    lv_obj_set_width(rb, 1);
    on_tap(rb, SCR_RENAME);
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

/* Rename the chosen file or folder */
static lv_obj_t *ren_ta;
static char ren_path[700];
static void ren_ok(lv_event_t *e) {
    (void)e;
    static char nn[256];
    const char *v = ren_ta ? lv_textarea_get_text(ren_ta) : "";
    if (!v || !v[0] || strchr(v, '/')) return;
    snprintf(nn, sizeof nn, "%s", v);
    ren_ta = NULL;
    op_run(SCR_FILES, "rename-file", ren_path, nn, NULL);
}
static lv_obj_t *build_rename(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Rename", SCR_FILES);
    const rb_entry *e = sel_entry >= 0 && sel_entry < nent ? &ENT[sel_entry] : chosen("zip");
    if (!e) { wrap_text(card(s), "Nothing chosen.", &lv_font_montserrat_24, C_MUTED); return s; }
    snprintf(ren_path, sizeof ren_path, "%s/%s", cwd, e->name);
    lv_obj_t *c = card(s);
    text(c, e->dir ? "New name of the folder" : "New name of the file", &lv_font_montserrat_24, C_TEXT);
    ren_ta = lv_textarea_create(c);
    lv_obj_set_size(ren_ta, LV_PCT(100), 70);
    lv_textarea_set_one_line(ren_ta, true);
    lv_textarea_set_max_length(ren_ta, 250);
    lv_textarea_set_text(ren_ta, e->name);
    lv_obj_set_style_text_font(ren_ta, &lv_font_montserrat_24, 0);
    wrap_text(c, "Any name without /.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *ok = button(s, LV_SYMBOL_OK "  Rename", C_ACCENT, 0xffffff, 76);
    lv_obj_add_event_cb(ok, ren_ok, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(ren_ta, ren_ok, LV_EVENT_READY, NULL);
    keyboard(s, ren_ta);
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
    if (strstr(low, "boot") && !strstr(low, "robustboot"))   /* a kernel: evox-boot.img, new-boot.img */
        for (int i = 0; i < M->nparts; i++) if (!strcmp(M->parts[i].name, "boot")) return i;
    if (strstr(low, "robustboot"))
        for (int i = 0; i < M->nparts; i++) if (!strcmp(M->parts[i].name, "recovery")) return i;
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
        lv_obj_t *r = row_box(list, i == target ? C_CARD2 : C_CARD, R_IN, 12);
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
    /* what does not fit together is said here; only critical and do-not-touch partitions are ever refused */
    if (target >= 0) {
        const char *pn = M->parts[target].name, *w = NULL;
        bool bootish = strstr(pn, "boot") || strstr(pn, "recovery"), img = false, own = strstr(e->name, "robustboot") != NULL;
        char path[800], mg[8] = "";
        snprintf(path, sizeof path, "%s/%s", cwd, e->name);
        FILE *ff = fopen(path, "rb");
        if (ff) { img = fread(mg, 1, 8, ff) == 8 && !memcmp(mg, "ANDROID!", 8); fclose(ff); }
        uint32_t wc = C_AMBER;
        if (live && bootish && !img) w = "This is not a boot image: the phone will not start from there afterwards.";
        else if (live && !bootish && img) w = "This is a boot image. It usually goes to boot or recovery; here it replaces everything on the partition.";
        else if (live && rb_in_boot() && !strcmp(pn, "boot")) {
            wc = C_ACCENT;
            if (own) w = "Updates the RobustBoot in boot.";
            else { snprintf(t, sizeof t, "RobustBoot stays in boot: %s starts with this image instead.", data_os()); w = t; }
        }
        if (w) wrap_text(c, w, &lv_font_montserrat_20, wc);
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
    if (fmt_internal) op_run(SCR_STORAGE, "wipe", "everything", NULL);   /* everything in /data, its encryption key too */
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
    text(col, th_lower(st->name), &lv_font_montserrat_28, C_TEXT);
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
        lv_obj_t *r = row_box(c, on ? C_CARD2 : C_CARD, 14, R_IN);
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
