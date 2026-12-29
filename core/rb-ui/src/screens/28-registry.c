/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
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
    for (lv_indev_t *d = lv_indev_get_next(NULL); d; d = lv_indev_get_next(d))   /* not under a finger: it reads the log, or presses cancel */
        if (lv_indev_get_type(d) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(d) == LV_INDEV_STATE_PRESSED) return;
    char now[64];   /* redrawn when the status or the log grew, it ended, or (while writing) each second */
    long sec = (long)time(NULL);
    if (op_disk[0] && sec != op_tlast) {
        uint64_t w = disk_written(op_disk);
        if (op_tlast) op_bps = (w - op_wlast) / (uint64_t)(sec - op_tlast);
        op_wlast = w;
        op_tlast = sec;
    }
    snprintf(now, sizeof now, "%ld|%ld|%d|%ld", file_size("/tmp/rb-op.status"), file_size("/tmp/rb-op.log"),
             op_refused ? !op_busy() : access("/tmp/rb-op.exit", F_OK) == 0, op_disk[0] ? sec : 0);
    if (strcmp(now, op_seen)) { snprintf(op_seen, sizeof op_seen, "%s", now); lv_async_call(go_now, (void *)(intptr_t)SCR_OP); }
}
static bool op_show_log = true, op_log_folded;
static void op_log_cb(lv_event_t *e) {
    (void)e;
    op_show_log = !op_show_log;
    lv_async_call(go_now, (void *)(intptr_t)SCR_OP);
}
static void op_wipe_caches_cb(lv_event_t *e) {   /* /cache (RobustBoot's own kept) and the ART cache */
    (void)e;
    op_start(op_back, "sh /system/bin/rb-do.sh wipe cache && sh /system/bin/rb-do.sh wipe dalvik");
}
/* Cancel, where the operation says it can stop (rb-do.sh can_cancel): a second tap is the answer to "sure?" */
static int op_stop;   /* 0 no, 1 asked once, 2 stopping (set back by op_start) */
static void op_cancel_cb(lv_event_t *e) {
    (void)e;
    if (++op_stop >= 2) {
        op_stop = 2;
        int fd = open("/tmp/rb-op.cancel", O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
        if (fd >= 0) close(fd);
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_OP);
}
static const char *low_first(char *s) {   /* the job's words begin small, as every title does; names in them stay */
    if (isupper((unsigned char)s[0]) && islower((unsigned char)s[1]) && !strchr(s, '.')) {
        size_t n = strcspn(s, " ");
        for (size_t i = 1; i < n; i++) if (!islower((unsigned char)s[i])) return s;
        s[0] = (char)tolower((unsigned char)s[0]);
    }
    return s;
}
/* a stopped install: back to its page as it was filled in; when partitions changed already, to "where should it go?" */
static void inst_again_cb(lv_event_t *e) {
    if (!lv_event_get_user_data(e)) inst_into = INTO_UNSET;
    lv_async_call(go_now, (void *)(intptr_t)SCR_INSTALL);
}
static lv_obj_t *build_op(void) {
    char line[300], title[200] = "", why[300] = "", done[300] = "", step[200] = "", disk[24] = "";
    static char oks[10][200];   /* the newest ten, going round */
    int nok = 0, pct = -1;
    bool can_stop = false, risky = false;
    FILE *f = live ? fopen("/tmp/rb-op.status", "r") : NULL;
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (!strncmp(line, "title ", 6)) snprintf(title, sizeof title, "%s", line + 6);
        else if (!strncmp(line, "step ", 5)) snprintf(step, sizeof step, "%s", line + 5);
        else if (!strncmp(line, "ok ", 3)) snprintf(oks[nok++ % 10], sizeof oks[0], "%s", line + 3);
        else if (!strncmp(line, "fail ", 5)) snprintf(why, sizeof why, "%s", line + 5);
        else if (!strncmp(line, "done ", 5)) snprintf(done, sizeof done, "%s", line + 5);
        else if (!strncmp(line, "progress ", 9)) pct = atoi(line + 9);
        else if (!strncmp(line, "cancel ", 7)) { can_stop = line[7] != '0'; risky = line[7] == '2'; }
        else if (!strncmp(line, "watch ", 6)) snprintf(disk, sizeof disk, "%.23s", line + 6);
    }
    if (f) fclose(f);
    low_first(title);
    low_first(step);
    if (!op_t0) op_t0 = time(NULL);
    if (strcmp(disk, op_disk)) {   /* a new disk to watch: counting starts now */
        snprintf(op_disk, sizeof op_disk, "%s", disk);
        op_w0 = op_wlast = disk[0] ? disk_written(disk) : 0;
        op_tlast = (long)time(NULL);
        op_bps = 0;
    }
    /* a job this screen did not start (another one is shown instead) leaves no exit code here: over when its lock is gone */
    bool ended = !live || (op_refused ? !op_busy() : access("/tmp/rb-op.exit", F_OK) == 0);
    if (!live) snprintf(done, sizeof done, "preview: nothing was done");
    lv_obj_t *s = scroll_screen(!ended ? "working" : why[0] ? "not done" : "done", -1);
    if (!ended && op_log_folded) { op_log_folded = false; op_show_log = true; }   /* the next one shows its log again */
    if (ended && !op_reloaded) {
        op_reloaded = true;
        model_reload();
        if (live && !why[0]) { op_log_folded = op_show_log; op_show_log = false; }   /* it went well: what to do next comes first */
        /* felt with the phone face down or in a pocket; a quick one (rename, delete a file) only when it failed */
        if (live && !op_refused && (why[0] || !op_quick)) rb_buzz(why[0] ? RB_BUZZ_FAIL : RB_BUZZ_DONE);
    }

    if (ended && live && op_quick && !op_refused && !why[0] && done[0]) {
        op_quick = false;
        lv_async_call(go_now, (void *)(intptr_t)op_back);
        return s;
    }
    if (op_refused) {
        lv_obj_t *b = card(s);
        lv_obj_set_style_border_color(b, lv_color_hex(C_AMBER), 0);
        wrap_text(b, "What you asked for was not started: this other job was still running. Try again when it is done.",
                  F_ROW, C_AMBER);
    }
    lv_obj_t *c = card(s);
    wrap_text(c, title[0] ? title : "starting", F_BIG, C_TEXT);
    int first = nok > 10 ? nok - 10 : 0;
    for (int i = first; i < nok; i++) {
        lv_obj_t *r = row(c, 12);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        text(r, LV_SYMBOL_OK, F_ROW, C_GREEN);
        lv_obj_t *t = wrap_text(r, oks[i % 10], F_SMALL, C_TEXT);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_width(t, 1);
    }
    if (!live && !strcmp(rb_get("demo_op_progress", ""), "1")) { pct = 42; snprintf(op_disk, sizeof op_disk, "mmcblk1"); }
    if (!ended && (pct >= 0 || op_disk[0])) {   /* how far, how fast, how long */
        if (pct >= 0) {   /* large, over the card: read from across the room */
            char n[8];
            snprintf(n, sizeof n, "%d%%", pct);
            lv_obj_move_to_index(text_as_is(s, n, &rb_font_light_200, C_TEXT), lv_obj_get_index(c));
        }
        lv_obj_t *pb = bar(c, pct >= 0 ? pct : 0, C_ACCENT, 10);
        if (pct < 0) lv_obj_set_style_bg_opa(pb, LV_OPA_TRANSP, LV_PART_INDICATOR);
        char a[32], b[32], m[160];
        long el = (long)(time(NULL) - op_t0);
        int n = 0;
        m[0] = 0;
        if (op_disk[0]) {
            uint64_t tot = live ? op_wlast - op_w0 : 310ull << 20, bps = live ? op_bps : 2800ull << 10;
            rb_human_size(bps, a, sizeof a);
            rb_human_size(tot, b, sizeof b);
            n += snprintf(m + n, sizeof m - n, "%s/s, %s written, ", a, b);
        }
        snprintf(m + n, sizeof m - n, "%ld:%02ld", el / 60, el % 60);
        text(c, m, F_SMALL, C_MUTED);
    }
    if (!ended) {
        lv_obj_t *r = row(c, 12);
        lv_obj_t *sp = lv_spinner_create(r);
        lv_obj_set_size(sp, 36, 36);
        lv_obj_set_style_arc_width(sp, 5, LV_PART_INDICATOR);
        lv_obj_set_style_arc_width(sp, 5, LV_PART_MAIN);
        lv_obj_set_style_arc_color(sp, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
        lv_obj_t *t = wrap_text(r, step[0] ? step : "starting", F_ROW, C_ACCENT);
        lv_obj_set_flex_grow(t, 1);
        lv_obj_set_width(t, 1);
        if (!op_timer) op_timer = lv_timer_create(op_poll_cb, 500, NULL);
    } else if (why[0]) {
        bool cancelled = !strncmp(why, "Cancelled", 9);
        lv_obj_t *t = wrap_text(c, why, F_ROW, cancelled ? C_AMBER : C_RED);
        lv_obj_set_width(t, LV_PCT(100));
        if (step[0] && !cancelled) {
            char at[240];
            snprintf(at, sizeof at, "during: %s", step);
            wrap_text(c, at, F_SMALL, C_MUTED);
        }
    } else {
        lv_obj_t *t = wrap_text(c, done[0] ? done : "finished", F_ROW, C_GREEN);
        lv_obj_set_width(t, LV_PCT(100));
    }
    if (!ended && op_refused) on_tap(button(s, LV_SYMBOL_LEFT "  back", C_CARD, C_TEXT, 76), op_back);   /* it goes on without us */
    if (!ended && (can_stop || op_stop == 2)) {
        lv_obj_t *cb = button(s, op_stop == 2 ? "Stopping ..." : op_stop == 1 ? (risky ? "tap again: the system may not start" : "tap again to cancel") : LV_SYMBOL_CLOSE "  cancel",
                              op_stop == 1 ? C_RED : C_CARD, op_stop == 1 ? 0xffffff : C_TEXT, 80);
        if (op_stop < 2) lv_obj_add_event_cb(cb, op_cancel_cb, LV_EVENT_CLICKED, NULL);
        else lv_obj_set_clickable(cb, false);
    }
    if (op_show_log) {
        if (live) log_card(s, "/tmp/rb-op.log", op_log_from, 0, op_log_cb);
        else {
            lv_obj_t *lg = card(s);
            text(lg, LV_SYMBOL_LIST "  log", F_ROW, C_TEXT);
            static char demo[1200];
            size_t k = 0;   /* the model keeps one line per key: \n stands for a line break */
            for (const char *q = rb_get("demo_oplog", "(the live log of the operation)"); *q && k < sizeof demo - 1; q++)
                demo[k++] = q[0] == '\\' && q[1] == 'n' ? (q++, '\n') : *q;
            demo[k] = 0;
            log_fill(lg, "demo", demo);
        }
    }
    if (!op_show_log || ended) {
        lv_obj_t *r = row(s, 12);
        if (!op_show_log) {
            lv_obj_t *lb = button(r, LV_SYMBOL_LIST "  show the log", C_CARD, C_TEXT, 76);
            lv_obj_set_flex_grow(lb, 1);
            lv_obj_add_event_cb(lb, op_log_cb, LV_EVENT_CLICKED, NULL);
        }
    }
    if (ended && op_was_install && !why[0]) {   /* TWRP's end of an install: wipe the caches, or start it */
        lv_obj_t *r = row(s, 12);
        load_boots();
        int k = -1;
        for (int i = 0; i < nboots; i++)
            if (!strcmp(BOOTS[i].id, op_new_id) || (k < 0 && !strcmp(BOOTS[i].name, op_new_name))) k = i;
        bool in_data = false;   /* the caches are those of the Android in /data: not of a system on partitions of its own */
        nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
        for (int i = 0; i < nstor; i++) in_data |= !strcmp(STOR[i].kind, "internal") && STOR[i].mounted;
        if (in_data && (k < 0 || !item_own_parts(BOOTS[k].id))) {
            lv_obj_t *wb = button(r, LV_SYMBOL_TRASH "  wipe cache/dalvik", C_CARD, C_TEXT, 76);
            lv_obj_set_flex_grow(wb, 1);
            lv_obj_add_event_cb(wb, op_wipe_caches_cb, LV_EVENT_CLICKED, NULL);
        }
        if (k >= 0 && boot_image_of(&BOOTS[k])) {
            lv_obj_t *go = button(r, LV_SYMBOL_PLAY "  start it now", C_CARD, C_GREEN, 76);
            lv_obj_set_flex_grow(go, 1);
            on_pick(go, SCR_BOOTING, &sel_boot, k);
        }
    }
    if (ended) {
        lv_obj_t *r = row(s, 12);
        if (!strncmp(why, "wrong ", 6)) {   /* a mistyped PIN, password or pattern (rb-unlock-env.sh) */
            lv_obj_t *ag = button(r, LV_SYMBOL_REFRESH "  try again", C_ACCENT, 0xffffff, 76);
            lv_obj_set_flex_grow(ag, 1);
            on_tap(ag, SCR_UNLOCK_FILES);
        }
        if (op_was_install && why[0] && strncmp(why, "Cancelled", 9) && zip_chosen_now() && !side_chosen()) {   /* one switch forgotten: not all of it again */
            lv_obj_t *ag = button(r, LV_SYMBOL_LEFT "  change and retry", C_ACCENT, 0xffffff, 76);
            lv_obj_set_flex_grow(ag, 2);
            lv_obj_add_event_cb(ag, inst_again_cb, LV_EVENT_CLICKED, strstr(why, "Nothing was changed") ? (void *)1 : NULL);
        }
        lv_obj_t *d = button(r, "done", why[0] ? C_CARD : C_ACCENT, why[0] ? C_TEXT : 0xffffff, 76);
        lv_obj_set_flex_grow(d, 1);
        on_tap(d, op_back);
    }
    return s;
}

/* ---- delete a boot item: the item, and (switch) its own partitions emptied, the ones RobustBoot made removed ---- */
static bool del_free = true;
static bool del_keep = true;   /* the user's files stay in its data partition and open without it (rb-saved.sh) */
/* the data partition only this system uses ("" none), and why its files cannot be kept now ("" they can) */
static void del_data(const boot_entry *b, char *part, size_t pl, char *why, size_t wl) {
    part[0] = why[0] = 0;
    for (int i = 0; i < DK.nparts && !part[0]; i++) {
        const rb_dpart *p = &DK.part[i];
        const char *role = p->gap ? NULL : uses_role(b->id, p->name);
        int first;
        if (role && !strcmp(role, "data") && part_users(p->name, &first) < 2) snprintf(part, pl, "%s", p->name);
    }
    if (!part[0] || !live || strchr(part, '\'')) return;
    char cmd[160];
    snprintf(cmd, sizeof cmd, "sh /system/bin/rb-saved.sh can '%s' 2>&1", part);
    FILE *f = popen(cmd, "r");
    if (f && fgets(why, wl, f)) why[strcspn(why, "\n")] = 0;
    if (f) pclose(f);
}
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
    char dp[40], why[120];
    rb_disks_load(&DK, live);
    del_data(&BOOTS[sel_boot], dp, sizeof dp, why, sizeof why);
    op_run(SCR_BOOT, "delete-item", BOOTS[sel_boot].id, del_free ? "free" : NULL, dp[0] && !why[0] && del_keep ? "keep" : NULL, NULL);
}
static void del_open_cb(lv_event_t *e) { (void)e; op_run(SCR_BI_DELETE, "unlock-data", NULL); }
static lv_obj_t *build_bi_delete(void) {
    lv_obj_t *s = scroll_screen("delete a system", SCR_BOOT);
    load_boots();
    rb_disks_load(&DK, live);
    if (sel_boot < 0 || sel_boot >= nboots) { wrap_text(s, "No system chosen.", F_SMALL, C_MUTED); return s; }
    const boot_entry *b = &BOOTS[sel_boot];
    char t[300], a[24];
    lv_obj_t *c = card(s);
    text(c, b->name, F_BIG, C_TEXT);
    snprintf(t, sizeof t, "%s, %s", item_os(b), b->where);
    wrap_text(c, t, F_SMALL, C_MUTED);
    if (!rb_in_boot() && !item_own_parts(b->id)) {
        wrap_text(c, "It is in the boot partition: the phone starts it. Install RobustBoot to the boot partition "
                     "first (Boot), then it can be deleted.", F_SMALL, C_RED);
        return s;
    }
    lv_obj_t *pc = card(s);
    text(pc, "its partitions", F_ROW, C_TEXT);
    lv_obj_t *fs = flag_switch(pc, "free its partitions", "Off: only its entry in the boot menu goes; its partitions stay as they are.", &del_free);
    lv_obj_add_event_cb(lv_obj_get_child(fs, -1), zw_toggle_redraw, LV_EVENT_VALUE_CHANGED, NULL);   /* the list below says what goes */
    char dp[40], why[120];
    del_data(b, dp, sizeof dp, why, sizeof why);
    bool keep = del_free && dp[0] && !why[0] && del_keep;
    if (del_free && dp[0] && !why[0]) {
        lv_obj_t *ks = flag_switch(pc, "keep your files", "Photos, downloads and the like stay and open without this system, until the next one is "
                    "installed. No screen lock protects them any more: whoever holds the phone can read them.", &del_keep);
        lv_obj_add_event_cb(lv_obj_get_child(ks, -1), zw_toggle_redraw, LV_EVENT_VALUE_CHANGED, NULL);
    } else if (del_free && dp[0]) {
        snprintf(t, sizeof t, "Your files in it will be erased: %s. To keep them, open them first.", why);
        wrap_text(pc, t, F_SMALL, C_AMBER);
        lv_obj_t *ob = small_button(pc, LV_SYMBOL_EYE_OPEN "  open my files", C_ACCENT);
        if (strcmp(dp, "userdata")) snprintf(t, sizeof t, "/mnt/rbos/%s/media", dp);
        else snprintf(t, sizeof t, "/data/media");
        if (live && access(t, F_OK) == 0) on_tap(ob, SCR_STORAGE);   /* open, its files behind a screen lock: asked for there */
        else lv_obj_add_event_cb(ob, del_open_cb, LV_EVENT_CLICKED, NULL);
    }
    bool own = false;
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
        else if (keep && !strcmp(p->name, dp)) { what = "kept: your files"; col = C_GREEN; }
        else if (made_by_rb(p->name)) { what = "emptied and removed: unallocated space"; col = C_AMBER; }
        else { what = "emptied (the phone's own partition: it stays)"; col = C_AMBER; }
        snprintf(t, sizeof t, "%s  %s  " LV_SYMBOL_RIGHT "  %s", p->name, a, what);
        wrap_text(pc, t, F_SMALL, col);
        own |= col == C_AMBER;
    }
    if (own && !dp[0]) wrap_text(pc, "Its apps and your files are inside it: they are erased too. Copy out what you need first.", F_SMALL, C_AMBER);
    wrap_text(s, "Firmware, shared partitions and this phone's identity are never touched. The table is saved first.",
              F_SMALL, C_GREEN);
    slide_do(slide_to(s, "slide to delete", C_RED), bi_delete_go);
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
    {"rename", build_rename},
    {"resize-partition", build_part_resize},
    {"system-name", build_item_name},
    {"unlock-files", build_unlock_files},
    {"credits", build_credits},
    {"advanced-wipe", build_wipe_adv},
    {"card-partition", build_card_part},
    {"fastboot", build_fastboot},
    {"view-file", build_view},
    {"archive", build_archive},
    {"accent", build_accent},
    {"plugin", build_addon},
    {"plugins", build_addons},
    {"plugin-page", build_addon_info},
    {"install-where", build_where},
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
    theme_load();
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
        if (data_unlocking()) watch_unlock(SCR_HOME);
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
int rb_ui_first(void) { return current = unlink("/tmp/rb-want-fastboot") ? SCR_HOME : SCR_FASTBOOT; }   /* (rb-ui-start.sh) */
/* At power-up (from the boot partition): Volume Down = RobustBoot's home; the menu when it is set to show, when
 * there is more than one system or Volume Up is held; otherwise the default system starts at once */
int rb_ui_power_up(bool vol_down, bool vol_up) {
    if (vol_down) return current = SCR_HOME;
    load_boots();
    const char *w = cfg("bootmenu_show", "always");
    char lf[80];
    bool menu = vol_up || launch_failed(lf, sizeof lf) || !strcmp(w, "always") || (!strcmp(w, "multi") && nboots > 1) || default_boot() < 0;
    if (!menu) { sel_boot = default_boot(); return current = SCR_BOOTING; }
    return current = SCR_BOOTMENU;
}

/* a screen as itself, whatever the lock says (the splash and the benchmark: neither takes input) */
lv_obj_t *rb_ui_build_bare(int i) { locked = false; lock_on = 0; return rb_ui_build(i); }

/* the screen is off (Settings, "screen off after"): nothing to draw, only a touch to wait for */
bool rb_ui_dark(void) { return wake_layer != NULL; }
