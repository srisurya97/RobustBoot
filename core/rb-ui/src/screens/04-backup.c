/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Backup & Restore ---------- */
/* The normal screens handle ordinary partitions only. Identity partitions (this phone's IMEI, calibration, MACs)
 * and protected ones (boot chain, firmware) are reached only through Advanced. */

/* A choice of a few, side by side: the chosen one is raised in the accent */
static lv_obj_t *seg_box(lv_obj_t *parent) {
    lv_obj_t *seg = row_box(parent, C_CARD, R_TILE, 6);
    lv_obj_set_style_pad_all(seg, 4, 0);
    return seg;
}
static lv_obj_t *seg_item_as_is(lv_obj_t *seg, const char *name, bool on) {
    lv_obj_t *o = box(seg, on ? C_ACCENT : C_CARD, 20);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_size(o, 1, 84);
    lv_obj_set_flex_grow(o, 1);
    lv_obj_set_clickable(o, true);
    mark_control(o);
    lv_obj_center(text_as_is(o, name, F_ROW, on ? th_on(C_ACCENT) : C_TEXT));
    return o;
}
#define seg_item(seg, name, on) seg_item_as_is(seg, th_lower(name), on)

/* Two-way switch at the top of the screen: the inactive half takes you to the other mode */
static void switch2(lv_obj_t *parent, const char *a, const char *b, int active, int ta, int tb) {
    lv_obj_t *seg = seg_box(parent);
    const char *names[2] = {a, b};
    for (int k = 0; k < 2; k++) {
        lv_obj_t *o = seg_item(seg, names[k], k == active);
        if (k != active) on_tap(o, k ? tb : ta);
        else lv_obj_set_clickable(o, false);
    }
}

static void segmented(lv_obj_t *parent, bool restore) {
    switch2(parent, "backup", "restore", restore, SCR_BACKUP, SCR_RESTORE);
}

/* check: -1 no box, 0 unticked, 1 ticked, 2 locked (cannot be chosen) */
static uint32_t dot_color(const char *name);
static lv_obj_t *part_row(lv_obj_t *list, const rb_part *p, int check, const char *right_override,
                          uint32_t right_color) {
    lv_obj_t *r = list_row(row(list, 16)), *cb = NULL;
    dot(r, check == 2 ? C_LINE : dot_color(p->name));
    if (check >= 0) {
        cb = tick_box(r);
        lv_checkbox_set_text(cb, "");
        if (check == 1) lv_obj_set_checked(cb, true);
        if (check == 2) lv_obj_add_state(cb, LV_STATE_DISABLED);
    }
    text(r, p->name, F_ROW, check == 2 || p->cls == RB_PART_SKIP ? C_MUTED : C_TEXT);
    spacer(r);
    char sz[32];
    rb_human_size(p->bytes, sz, sizeof sz);
    text(r, right_override ? right_override : sz, F_SMALL, right_override ? right_color : C_MUTED);
    if (cb) { lv_obj_move_to_index(cb, -1); row_taps(r, cb); }
    return cb;
}

/* Which partitions are ticked, kept while RobustBoot runs:
 *   part_off   ordinary partitions left out of a backup; all ticked at first
 *   rs_off     ordinary partitions left out of a restore; ticked at first: what the snapshot holds, but not where
 *              RobustBoot itself is (recovery; boot when it is there too): only an update writes those
 *   adv_off    critical and do-not-touch partitions left out of an Advanced backup; all ticked at first
 *   adv_on     critical partitions chosen for an Advanced restore; none at first */
static bool part_off[RB_MAX_PARTS], rs_off[RB_MAX_PARTS], rs_in[RB_MAX_PARTS], adv_off[RB_MAX_PARTS], adv_on[RB_MAX_PARTS];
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
    scrolls_here(list);
    return list;
}

static lv_obj_t *grow_card(lv_obj_t *s) {
    lv_obj_t *c = card(s);
    lv_obj_set_flex_grow(c, 1);
    lv_obj_set_height(c, 1);
    if (W > H) {   /* turned there is little height: the screen scrolls */
        lv_obj_set_style_min_height(c, 400, 0);
        scrolls_here(s);
        lv_obj_set_scroll_dir(s, LV_DIR_VER);
    }
    return c;
}

/* The way into identity and protected partitions */
static void advanced_link(lv_obj_t *s, int target) {
    lv_obj_t *a = row_box(s, C_CARD, R_CARD, 22);
    lv_obj_set_style_pad_all(a, 24, 0);
    text(a, LV_SYMBOL_WARNING, F_BIG, C_AMBER);
    lv_obj_t *c = column(box(a, C_CARD, 0), 2);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, "advanced", F_BIG, C_TEXT);
    int ni, np;
    class_total(RB_PART_IDENTITY, &ni);
    class_total(RB_PART_PROTECTED, &np);
    char t[96];
    snprintf(t, sizeof t, "%d critical, %d do-not-touch partitions", ni, np);
    text(c, t, F_SMALL, C_MUTED);
    text(a, LV_SYMBOL_RIGHT, F_ROW, C_MUTED);
    on_tap(a, target);
}

static const char *where_symbol(const char *w) {
    return !strncmp(w, "SD", 2) ? LV_SYMBOL_SD_CARD : !strncmp(w, "Internal", 8) ? LV_SYMBOL_DRIVE : LV_SYMBOL_USB;
}

static void op_runv(int back, int argc, const char *const *argv);
__attribute__((sentinel)) static void op_run(int back, ...);   /* the last argument is NULL */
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
/* The screen lock of the installed Android ("PIN", "pattern", "password"), NULL: none, or /data is not open. The security
 * chip keeps its half of a lock, and every Android has the chip forget all of them at its very first start: a lock in a
 * backup, or the one of another Android, is then refused for ever, with the right PIN too (seen 2026-12-24). */
static const char *android_lock(void) {
    if (!live) return rb_get("demo_android_lock", NULL);
    DIR *d = opendir("/data/system_de/0/spblob");
    const char *k = NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        const char *x = strrchr(e->d_name, '.');
        if (!x || strcmp(x, ".pwd")) continue;
        char p[320];
        unsigned char t[4] = {0};
        snprintf(p, sizeof p, "/data/system_de/0/spblob/%s", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        if (fread(t, 1, 4, f) == 4 && t[0] != 0xff) k = t[3] == 1 ? "pattern" : t[3] == 3 ? "PIN" : "password";
        fclose(f);
    }
    if (d) closedir(d);
    return k;
}
/* "18 partitions, 4.1 GiB": what Start backup will really read, the critical ones that always come along included */
static lv_obj_t *bk_sum, *bk_lock;
static const char *uses_role(const char *id, const char *part);
static bool holds_files(const char *part) {   /* someone's files and apps: userdata, a system's own data, a Linux with both in one */
    if (!strcmp(part, "userdata")) return true;
    for (int i = 0; i < nboots; i++) {
        const char *r = uses_role(BOOTS[i].id, part);
        if (r && (!strcmp(r, "data") || (!strcmp(r, "sys") && !strcmp(BOOTS[i].kind, "linux")))) return true;
    }
    return false;
}
static uint64_t holds_bytes(const char *part) {   /* what its file system says it holds; 0: not known */
    char k[48];
    const char *v;
    unsigned long long u = 0;
    snprintf(k, sizeof k, "%s|", part);
    for (int i = 0; (v = rb_get_n("fsinfo", i)); i++)
        if (!strncmp(v, k, strlen(k))) sscanf(v, "%*[^|]|%*[^|]|%*[^|]|%llu", &u);
    return u;
}
static void bk_sum_now(void) {
    int n = 0, ni = 0;
    uint64_t held = 0;
    uint64_t t = class_total(RB_PART_IDENTITY, &ni);
    bool data = false;
    for (int i = 0; i < M->nparts; i++) {
        if (M->parts[i].cls != RB_PART_NORMAL || part_off[i]) continue;
        t += M->parts[i].bytes;
        n++;
        data |= holds_files(M->parts[i].name);
        held += holds_bytes(M->parts[i].name);
    }
    char sz[32], b[200];
    rb_human_size(t, sz, sizeof sz);
    snprintf(b, sizeof b, "%d + %d critical, %s, %s", n, ni, sz,
             data ? "with your files and apps" : "without your files and apps");
    int dk = backup_storage();
    bool tight = dk >= 0 && held / 2 > STOR[dk].avail;   /* packed, a system takes about half */
    if (tight) {
        rb_human_size(held, sz, sizeof sz);
        size_t l = strlen(b);
        snprintf(b + l, sizeof b - l, ".\nThey hold %s or more: this will probably not fit on the %s. Untick some.", sz, STOR[dk].name);
    }
    lv_label_set_text(bk_sum, b);
    lv_obj_set_style_text_color(bk_sum, lv_color_hex(tight ? C_AMBER : C_MUTED), 0);
    if (bk_lock) lv_obj_set_hidden(bk_lock, !data);
}
static void bk_sum_cb(lv_event_t *e) { (void)e; bk_sum_now(); }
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
    status_bar(s, "backup & Restore", SCR_HOME);
    segmented(s, false);

    text(s, "save the new snapshot to", F_SMALL, C_MUTED);
    lv_obj_t *opts = seg_box(s);
    int dk = backup_storage(), places = 0;
    for (int k = 0; k < nstor; k++) places += strcmp(STOR[k].kind, "pc") && strcmp(STOR[k].kind, "data");
    for (int k = 0; k < nstor; k++) {
        const rb_storage *st = &STOR[k];
        if (!strcmp(st->kind, "pc") || !strcmp(st->kind, "data")) continue;
        if (places > 3 && !st->mounted) continue;   /* no room for the names of those that are not there */
        bool on = k == dk;
        lv_obj_t *b = seg_item(opts, !strcmp(st->kind, "internal") ? "internal" : st->name, on);
        if (!st->mounted) lv_obj_set_style_opa(b, LV_OPA_40, 0);
        if (!st->mounted || on) lv_obj_set_clickable(b, false);
        else on_pick(b, SCR_BACKUP, &bk_dest, k);
    }
    char di[160], fr[32];
    if (dk >= 0) {
        rb_human_size(STOR[dk].avail, fr, sizeof fr);
        snprintf(di, sizeof di, "%s free. Compressed: empty space takes no room.", fr);
    } else snprintf(di, sizeof di, "No storage mounted.");
    wrap_text(s, di, dk >= 0 ? F_SMALL : F_ROW, dk >= 0 ? C_MUTED : C_AMBER);

    char t[160];
    lv_obj_t *lc = grow_card(s);
    char day[16];
    time_t now = time(NULL);
    strftime(day, sizeof day, "%Y-%m-%d", localtime(&now));
    snprintf(t, sizeof t, "new snapshot  %s", live ? day : rb_get("today", ""));
    text(lc, t, F_BIG, C_TEXT);
    bk_sum = wrap_text(lc, "", F_SMALL, C_MUTED);
    const char *lock = android_lock();
    bk_lock = NULL;
    if (lock) {
        snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Better take Android's %s off first: after a reset the security chip refuses "
                 "it, and a restore stays locked.", lock);
        bk_lock = wrap_text(lc, t, F_SMALL, C_AMBER);
    }
    lv_obj_t *list = scroll_list(lc);
    for (int i = 0; i < M->nparts; i++) {
        if (M->parts[i].cls != RB_PART_NORMAL) continue;
        lv_obj_t *cb = part_row(list, &M->parts[i], !part_off[i], NULL, 0);
        tick_bind(cb, &part_off[i], true);
        if (cb) lv_obj_add_event_cb(cb, bk_sum_cb, LV_EVENT_VALUE_CHANGED, NULL);   /* after tick_bind's */
    }
    load_boots();
    bk_sum_now();

    advanced_link(s, SCR_ADV_BACKUP);
    if (dk >= 0)
        lv_obj_add_event_cb(button(s, "start backup", C_ACCENT, 0xffffff, 96), backup_cb,
                            LV_EVENT_CLICKED, NULL);
    return s;
}

/* Restore: first choose a snapshot */
static lv_obj_t *build_restore(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "backup & Restore", SCR_HOME);
    segmented(s, true);

    lv_obj_t *c = grow_card(s);
    char t[160];
    snprintf(t, sizeof t, "snapshots  (%d)", nsnaps);
    text(c, t, F_BIG, C_TEXT);
    lv_obj_t *list = scroll_list(c);
    if (!nsnaps) wrap_text(list, "No snapshots yet: make one with Backup.", F_ROW, C_MUTED);
    for (int k = 0; k < nsnaps; k++) {
        const snapshot *p = &SNAPS[k];
        lv_obj_t *r = list_row(row(list, 20));
        text(r, where_symbol(p->where), F_BIG, C_ACCENT);
        lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        text(col, p->id, F_ROW, C_TEXT);
        char sz[32];
        rb_human_size(p->bytes, sz, sizeof sz);
        snprintf(t, sizeof t, "%s, %s", p->where, sz);
        text(col, t, F_SMALL, C_MUTED);
        bool ok = !strcmp(p->state, "verified");
        chip(r, ok ? "verified" : p->state, ok ? C_GREEN : C_AMBER);
        text(r, LV_SYMBOL_RIGHT, F_ROW, C_MUTED);
        on_pick(r, SCR_SNAPSHOT, &sel_snap, k);
    }
    advanced_link(s, SCR_ADV_RESTORE);
    return s;
}

static void snapshot_header(lv_obj_t *parent, const snapshot *p) {
    lv_obj_t *r = row(parent, 14);
    text(r, where_symbol(p->where), F_HEAD, C_ACCENT);
    lv_obj_t *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    text(col, p->id, F_HEAD, C_TEXT);
    char t[96];
    snprintf(t, sizeof t, "%s, made on this phone", p->where);
    text(col, t, F_SMALL, C_MUTED);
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

static void rs_load(const snapshot *p) {   /* another snapshot was opened: its partitions, ticked as above */
    static char now[sizeof p->dir + 32];
    char key[sizeof now], f[sizeof p->dir + 16], l[400];
    snprintf(key, sizeof key, "%s|%s", p->dir, p->id);
    if (!strcmp(now, key)) return;
    snprintf(now, sizeof now, "%s", key);
    memset(rs_in, 0, sizeof rs_in);
    snprintf(f, sizeof f, "%s/SHA256SUMS", p->dir);
    FILE *h = fopen(f, "r");
    bool known = h != NULL;
    while (h && fgets(l, sizeof l, h)) {
        char *n = strstr(l, "  "), *e = n ? strstr(n, ".img") : NULL;
        if (!e) continue;
        *e = 0;
        for (int i = 0; i < M->nparts; i++) if (!strcmp(M->parts[i].name, n + 2)) rs_in[i] = true;
    }
    if (h) fclose(h);
    bool own = !strncmp(rb_get("boot_holds", ""), "robustboot", 10);
    for (int i = 0; i < M->nparts; i++) {
        if (!known) rs_in[i] = true;   /* a preview */
        rs_off[i] = !rs_in[i] || !strcmp(M->parts[i].name, "recovery") || (own && !strcmp(M->parts[i].name, "boot"));
    }
}
static lv_obj_t *build_snapshot(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "snapshot", SCR_RESTORE);
    if (!nsnaps) return s;
    const snapshot *p = &SNAPS[sel_snap < nsnaps ? sel_snap : 0];

    rs_load(p);
    lv_obj_t *h = card(s);
    snapshot_header(h, p);
    lv_obj_t *chips = row(h, 10);
    bool ok = !strcmp(p->state, "verified");
    chip(chips, ok ? "verified" : p->state, ok ? C_GREEN : C_AMBER);
    char t[160], sz[32];
    snprintf(t, sizeof t, p->nparts == 1 ? "%d partition" : "%d partitions", p->nparts);
    chip(chips, t, C_ACCENT);
    rb_human_size(p->bytes, sz, sizeof sz);
    chip(chips, sz, C_ACCENT);
    if (p->nadv) {
        snprintf(t, sizeof t, "+ %d critical images (Advanced)", p->nadv);
        wrap_text(h, t, F_SMALL, C_MUTED);
    }

    lv_obj_t *lc = grow_card(s);
    text(lc, "partitions in this snapshot", F_BIG, C_TEXT);
    lv_obj_t *list = scroll_list(lc);
    for (int i = 0; i < M->nparts; i++)
        if (M->parts[i].cls == RB_PART_NORMAL && rs_in[i])
            tick_bind(part_row(list, &M->parts[i], !rs_off[i], NULL, 0), &rs_off[i], true);

    lv_obj_t *br = row(s, 16);
    lv_obj_t *dl = button(br, del_armed == sel_snap ? LV_SYMBOL_TRASH "  tap again" : LV_SYMBOL_TRASH "  delete",
                          del_armed == sel_snap ? C_RED : C_CARD, del_armed == sel_snap ? 0xffffff : C_RED, 96);
    lv_obj_set_flex_grow(dl, 1);
    lv_obj_set_width(dl, 1);
    lv_obj_add_event_cb(dl, snap_delete_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *go = button(br, "restore", C_ACCENT, 0xffffff, 96);
    lv_obj_set_flex_grow(go, 1);
    lv_obj_set_width(go, 1);
    on_tap(go, SCR_RESTORE_CONFIRM);
    return s;
}

/* Advanced: identity (critical) and protected (do-not-touch) partitions */
static void op_run(int back, ...);
static void adv_section(lv_obj_t *list, rb_part_class cls, bool restore) {
    bool idn = cls == RB_PART_IDENTITY;
    lv_obj_t *h = row(list, 10);
    lv_obj_set_style_pad_top(h, 10, 0);
    text(h, idn ? LV_SYMBOL_WARNING : LV_SYMBOL_CLOSE, F_ROW, idn ? C_AMBER : C_RED);
    text(h, idn ? "critical" : "do not touch", F_BIG, idn ? C_AMBER : C_RED);
    wrap_text(list, idn ? (restore ? "This phone's IMEI, radio calibration, MAC addresses and keys. Written only from this "
                                     "phone's own snapshot, one at a time, after a slide to confirm."
                                   : "This phone's IMEI, radio calibration, MAC addresses and keys. Back them up once and "
                                     "keep the copy safe: they cannot be downloaded anywhere.")
                        : (restore ? "Bootloaders and firmware. The write guard never writes them: a copy is for "
                                     "unbricking with the phone maker's tools."
                                   : "Bootloaders and firmware. Reading them is safe; a copy helps with unbricking."),
              F_SMALL, C_MUTED);
    for (int i = 0; i < M->nparts; i++) {
        if (M->parts[i].cls != cls) continue;
        if (!idn && restore) part_row(list, &M->parts[i], 2, LV_SYMBOL_CLOSE " write guard", C_MUTED);
        else if (restore) tick_bind(part_row(list, &M->parts[i], adv_on[i], NULL, 0), &adv_on[i], false);
        else tick_bind(part_row(list, &M->parts[i], !adv_off[i], NULL, 0), &adv_off[i], true);
    }
}

static lv_obj_t *build_advanced(bool restore) {
    lv_obj_t *s = screen_base();
    status_bar(s, "advanced", restore ? SCR_RESTORE : SCR_BACKUP);
    lv_obj_t *w = card(s);
    lv_obj_set_style_border_width(w, 2, 0);
    lv_obj_set_style_border_color(w, lv_color_hex(C_AMBER), 0);
    lv_obj_t *wr = row(w, 12);
    text(wr, LV_SYMBOL_WARNING, F_BIG, C_AMBER);
    text(wr, restore ? "advanced restore" : "advanced backup", F_BIG, C_TEXT);
    char t[160];
    if (restore && nsnaps) {
        const snapshot *p = &SNAPS[sel_snap < nsnaps ? sel_snap : 0];
        snprintf(t, sizeof t, "from snapshot %s on %s", p->id, p->where);
    } else {
        snprintf(t, sizeof t, restore ? "no snapshot to restore from" : "a snapshot of their own (-advanced)");
    }
    text(w, t, F_SMALL, C_MUTED);
    wrap_text(w, "A wrong image can lose the IMEI or stop the phone starting.",
              F_SMALL, C_AMBER);

    lv_obj_t *lc = grow_card(s);
    lv_obj_t *list = scroll_list(lc);
    adv_section(list, RB_PART_IDENTITY, restore);
    adv_section(list, RB_PART_PROTECTED, restore);

    int chosen_n = 0;
    for (int i = 0; i < M->nparts; i++) chosen_n += M->parts[i].cls == RB_PART_IDENTITY && adv_on[i];
    if (restore && !chosen_n)   /* ticks are read when the button is built: redraw on each tick */
        wrap_text(s, "Tick what to restore.", F_SMALL, C_MUTED);
    if (restore) on_tap(button(s, LV_SYMBOL_UPLOAD "  restore selected", C_AMBER, 0x000000, 96), SCR_ADV_CONFIRM);
    else lv_obj_add_event_cb(button(s, LV_SYMBOL_SAVE "  back up selected", C_ACCENT, 0xffffff, 96), adv_backup_cb,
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
