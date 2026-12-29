/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Install: one screen (TWRP's flash screen, plus where it goes) ----------
 * First "Where should this zip go?": update or replace a system, the phone's own partitions, or a new system (its disk and room
 * worked out, or chosen by hand). Then the answer, what the zip writes, the name, the queue, the options, and the slide. */
static bool remake_for(int v) {   /* the zip does not fit the system's partitions, and does once they are made again */
    bool was = inst_remake;
    inst_remake = false;
    inst_plan_make(&IP, v);
    if (!IP.ok && IP.own && strcmp(IP.cmd, "install-add")) { inst_remake = true; inst_plan_make(&IP, v); }
    bool r = inst_remake && IP.ok;
    inst_remake = was;
    return r;
}
static void into_set(int v) {
    inst_into = v;
    inst_asked = true;
    inst_phone = inst_into == INTO_PHONE;
    if (inst_into >= 0) inst_target = inst_into;
    inst_fmt_data = inst_into == INTO_PHONE;   /* another system's data would not start there */
    inst_fmt_set = false;
    inst_remake = v >= 0 && remake_for(v);
}
static void into_cb(lv_event_t *e) {
    into_set((int)(intptr_t)lv_event_get_user_data(e));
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
/* partitions of this disk that only hold the files of a deleted system: the first to go when the table is full */
static const char *kept_hint(int k) {
    static char h[200];
    h[0] = 0;
    for (int i = 0; i < DK.nparts && !h[0]; i++) {
        char p[200];
        if (DK.part[i].gap || DK.part[i].disk != k) continue;
        snprintf(p, sizeof p, "/cache/robustboot/open/%s", DK.part[i].name);
        if (!access(p, F_OK)) snprintf(h, sizeof h, " %s only holds the files of a system you deleted: copy out what you need, then delete it in partitions.", DK.part[i].name);
    }
    return h;
}
/* An addition that writes an image over the whole system partition (converters, "empty super" zips): no addition at all */
static bool zip_erases(int zk) {
    if (zk != ZK_OTHER || zip_legacy_sys) return false;
    zip_writes_load();
    for (int i = 0; i < nzw; i++) if (!ZW[i].logical && !ZW[i].files && !strcmp(ZW[i].part, "system")) return true;
    return false;
}
/* what a choice is called and does; false: this zip cannot go there */
static bool into_words(int v, int zk, uint64_t need, char *t, size_t tn, char *how, size_t hn, uint32_t *col) {
    *col = C_MUTED;
    if (v >= 0) {
        bool same = zk_updates(zk, v);
        bool again = remake_for(v);   /* leaves its plan in IP */
        snprintf(t, tn, "%s %s", zk == ZK_OTHER && !zip_legacy_sys ? "add to" : same ? "update" : "replace", BOOTS[v].name);
        if (IP.ok && zip_erases(zk)) {
            snprintf(how, hn, "this zip writes over its whole system partition: %s is lost. It is no addition; RobustBoot makes a system's partitions itself", BOOTS[v].name);
            *col = C_RED;
            return true;
        }
        bool fmt = v == inst_into && inst_fmt_data && IP.data[0] && !IP.repart;
        bool na = !IP.ok && zk == ZK_OTHER && !zip_legacy_sys && IP.own;
        snprintf(how, hn, "%.70s%s%s", BOOTS[v].where, !IP.ok && !na && IP.why[0] ? ". " : ", ",
                 !IP.ok ? (na ? "not an Android" : IP.why[0] ? IP.why : "does not fit") : again ? "its partitions are made again for this zip: everything in it is erased" : !same && (zk != ZK_OTHER || zip_legacy_sys) ? "it is erased" :
                 fmt ? "apps and files erased" : "apps and files kept");
        if (IP.ok && (again || fmt || (!same && (zk != ZK_OTHER || zip_legacy_sys)))) *col = C_RED;
        return IP.ok;
    }
    if (v == INTO_PHONE) {
        uint64_t ps = 0, pd = 0, sys = 0;
        char x[8], a[32], b[32];
        zip_need(x, sizeof x, &sys);
        bool fits = phone_parts_free(&ps, &pd) && ps >= sys;
        rb_human_size(ps, a, sizeof a);
        rb_human_size(pd, b, sizeof b);
        snprintf(t, tn, "the phone's own partitions");
        snprintf(how, hn, fits ? "system + cust (%s), userdata (%s)" : "system + cust (%s) is too small for this zip", a, b);
        if (!fits) *col = C_RED;
        return fits;
    }
    bool short_ = nsl && don_manual && !don_layout(bi_disk);   /* the Room step was left half done */
    snprintf(t, tn, "a new system");
    if (short_) snprintf(how, hn, "the room chosen on the %s is not enough yet", DK.disk[bi_disk].label);
    else if (nsl) {
        char w[200];
        bi_where(w, sizeof w);
        size_t l = snprintf(how, hn, "on the %s: %s", DK.disk[bi_disk].label, w);
        for (int j = -1; j < (don_manual ? nxd : 0) && l < hn; j++) {   /* what it costs, by name */
            int p = j < 0 ? shrink_part : xdon[j];
            if (p < 0 || p >= DK.nparts || (don_gib_of(p) <= 0 && !(don_manual && whole_set(p)))) continue;
            bool all = don_manual && whole_set(p), kp = !all && (don_manual ? don_keep(p) : shrink_keeps());
            int own = -1;
            char of[60] = "";
            if (part_users(DK.part[p].name, &own) && own >= 0) snprintf(of, sizeof of, " of %s", BOOTS[own].name);
            l += snprintf(how + l, hn - l, ". %s%s %s", DK.part[p].name, of, all ? "is removed, with everything in it" : kp ? "is made smaller, its files kept" : "is made smaller, everything in it erased");
            if (!kp) *col = C_RED;
        }
    } else snprintf(how, hn, "no disk has room for it");
    int over = nsl ? entries_short(bi_disk) : 0;
    if (over) snprintf(how, hn, "the partition table of the %s is full: %d more needed.%s", DK.disk[bi_disk].label, over, kept_hint(bi_disk));
    if (short_ || !nsl || over) *col = C_RED;
    return need > 0;
}
static void where_parts_cb(lv_event_t *e) {   /* a new system, its partitions chosen by hand */
    (void)e;
    into_set(INTO_NEW);
    lv_async_call(go_now, (void *)(intptr_t)SCR_ADD_DISK);
}
static void where_row(lv_obj_t *c, uint32_t strip, const char *title, const char *how, uint32_t col, bool usable, bool best, lv_event_cb_t cb, int v) {
    lv_obj_t *r = list_row(row(c, 18));
    if (strip) dot(r, strip);
    lv_obj_t *k = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(k, 1, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(k, 1);
    wrap_text(k, title, F_ROW, usable ? C_TEXT : C_MUTED);
    if (best) text(k, "suggested", F_SMALL, C_ACCENT);
    wrap_text(k, how, F_SMALL, col);
    if (!usable) return;
    text(r, LV_SYMBOL_RIGHT, F_ROW, C_MUTED);
    lv_obj_set_clickable(r, true);
    lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, (void *)(intptr_t)v);
}
/* A zip that installs nothing here: why, in words ("" = it can be tried). Read once per file */
static const char *zip_cannot(const rb_entry *e, const char **title) {
    static char last[600];
    static int is;
    static const char *const W[][2] = {{"", ""},
        {"this file is damaged", "It is no whole zip: its download or copy did not finish. Get it again, and compare its SHA-256 with the maker's."},
        {"nothing to install in it", "This zip has no installer. A zip can also hold only files: \"extract\" in files unpacks it."},
        {"not for this kind of phone", "It is made for phones with A/B slots (payload.bin), and this phone has none. Look for the A-only version."},
        {"a Magisk module", "It is added in Android: open the Magisk app, modules, and choose this file there."}};
    char path[600], cmd[900], l[300];
    if (!live || !e || strchr(cwd, '\'') || strchr(e->name, '\'') || rb_ostype_of_name(e->name) >= 0) return "";
    snprintf(path, sizeof path, "%s/%s", cwd, e->name);
    if (strcmp(path, last)) {
        bool any = false, bin = false, ab = false, mod = false;
        snprintf(last, sizeof last, "%s", path);
        snprintf(cmd, sizeof cmd, "unzip -l '%s' 2>/dev/null | awk '$1 ~ /^[0-9]+$/ && NF > 3 {print $4}'", path);
        FILE *f = popen(cmd, "r");
        while (f && fgets(l, sizeof l, f)) {
            l[strcspn(l, "\n")] = 0;
            any = true;
            bin |= !strcmp(l, "META-INF/com/google/android/update-binary");
            ab |= !strcmp(l, "payload.bin");
            mod |= !strcmp(l, "module.prop");
        }
        if (f) pclose(f);
        is = !any ? 1 : ab && !bin ? 3 : mod ? 4 : !bin ? 2 : 0;
    }
    *title = W[is][0];
    return W[is][1];
}
/* "Where should this zip go?": asked before Install for every zip, from the computer, the card or a USB stick */
static lv_obj_t *where_page(int zk, uint64_t need, const char *what, const rb_entry *ze, bool phone) {
    lv_obj_t *s = scroll_screen("install", side_chosen() ? SCR_HOME : add_back);
    char t[200], how[300];
    uint32_t col;
    lv_obj_t *h = card(s), *zr = row(h, 10);
    text(zr, LV_SYMBOL_FILE, F_BIG, C_GREEN);
    lv_obj_t *zn = text(zr, side_chosen() ? "a zip from the computer" : ze ? ze->name : "?", F_ROW, C_TEXT);
    lv_label_set_long_mode(zn, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(zn, 1);
    lv_obj_set_width(zn, 1);
    if (side_chosen()) lv_obj_add_event_cb(small_button(zr, "cancel", C_RED), side_cancel_cb, LV_EVENT_CLICKED, NULL);
    else on_tap(small_button(zr, "change", C_ACCENT), SCR_ADD);
    bool adds = zk == ZK_OTHER && !zip_legacy_sys;   /* no system RobustBoot knows: an addition to one */
    const char *ct = "", *cannot = adds ? zip_cannot(ze, &ct) : "";
    if (cannot[0]) {
        text(h, ct, F_BIG, C_AMBER);
        wrap_text(h, cannot, F_SMALL, C_MUTED);
        return s;
    }
    if (zk != ZK_OTHER) text(h, zip_os(zk), F_BIG, C_TEXT);
    wrap_text(h, need && !adds ? what : zip_erases(zk) ? "It writes over a whole system partition." : "An addition to a system, such as Google apps, or a zip RobustBoot does not know.", F_SMALL, C_MUTED);

    lv_obj_t *c = card(s);
    wrap_text(c, !adds ? "where should this zip go?" : "which system is this zip for?", F_BIG, C_TEXT);
    int n = 0;
    for (int first = 1; first >= 0; first--) {   /* the suggested one on top */
        for (int i = 0; i < nboots; i++) {
            if (!strcmp(BOOTS[i].id, "new") || (i == inst_into) != first) continue;
            bool ok = into_words(i, zk, need, t, sizeof t, how, sizeof how, &col);
            where_row(c, item_color(i), t, how, col, ok, first && ok && !zip_erases(zk), into_cb, i);
            n += ok;
        }
        for (int v = INTO_NEW; v >= INTO_PHONE; v--) {
            if ((v == inst_into) != first || (v == INTO_PHONE ? !phone : !need || adds)) continue;
            bool ok = into_words(v, zk, need, t, sizeof t, how, sizeof how, &col);
            where_row(c, 0, t, how, col, ok, first && ok && col != C_RED && (v == INTO_PHONE || (nsl && !entries_short(bi_disk))), into_cb, v);
            n++;
        }
    }
    if (need) where_row(c, 0, "choose the partitions myself", "a new system, on the disk and partitions you pick", C_MUTED, true, false, where_parts_cb, INTO_NEW);
    if (adds && !n) wrap_text(c, "There is no Android to add it to yet. Install one first; this zip can be added to its zip there.", F_SMALL, C_AMBER);
    wrap_text(s, "Nothing is written yet: the next page shows the details.", F_SMALL, C_MUTED);
    return s;
}
/* a new system: the first disk whose free space holds it, else the first where one partition can give the room */
static void new_plan_anywhere(void) {
    if (nsl) return;
    int keep = bi_disk;
    for (int take = 0; take < 2 && !nsl; take++)
        for (int k = 0; k < DK.ndisks && !nsl; k++) {
            bi_disk = k; add_force = -2; add_replan();
            if (!take && shrink_part >= 0) { nsl = 0; shrink_part = -1; }
        }
    if (!nsl) { bi_disk = keep; add_replan(); }
}
/* RobustBoot only in recovery: the phone starts one system, and a zip from the computer goes into that */
static void side_direct_go(void) {
    static char cmd[900];
    char path[600];
    if (!side_chosen()) return;
    snprintf(path, sizeof path, "%s/%s", cwd, ENT[sel_entry].name);
    snprintf(cmd, sizeof cmd, "RB_AS_DEVICE=%d RB_WIPE_CACHE=%d sh /system/bin/rb-do.sh install", inst_as_dev, inst_wipe);
    sh_arg(cmd, sizeof cmd, path);
    op_start(SCR_HOME, cmd);
}
static lv_obj_t *build_install_one(void) {
    add_from_chosen();
    if (!rb_in_boot()) {
        lv_obj_t *s = scroll_screen("install", add_back);
        multiboot_gate(s);
        if (!side_chosen()) return s;
        char w[200];
        const char *od = zip_other_device();
        lv_obj_t *c = card(s);
        snprintf(w, sizeof w, "or install this zip into %s", data_os());
        wrap_text(c, w, F_ROW, C_TEXT);
        if (od[0]) {
            snprintf(w, sizeof w, LV_SYMBOL_WARNING "  Made for %s; this phone is %s.", od, rb_get("codename", "another"));
            wrap_text(c, w, F_SMALL, C_AMBER);
            flag_switch(c, "install it anyway", NULL, &inst_as_dev);
        }
        flag_switch(c, "wipe caches afterwards", NULL, &inst_wipe);
        slide_do(slide_to(s, "slide to install", C_ACCENT), side_direct_go);
        lv_obj_add_event_cb(button(s, LV_SYMBOL_CLOSE "  cancel", C_CARD, C_TEXT, 76), side_cancel_cb, LV_EVENT_CLICKED, NULL);
        return s;
    }
    load_boots();
    rb_disks_load(&DK, live);
    files_enter();
    const rb_entry *ze = chosen("zip");
    char t[700], how[300];
    uint64_t sys = 0, need = zip_need(how, sizeof how, &sys);
    int zk = zip_kind(sys);
    uint64_t psys = 0, pdata = 0;
    bool phone = zk == ZK_ANDROID && phone_parts_free(&psys, &pdata), phone_fits = phone && psys >= sys;
    /* where it goes, worked out once per zip: a system of the same kind (an update), else the phone's own
     * partitions when free, else a new system */
    if (inst_into == INTO_UNSET || (inst_into >= 0 && inst_into >= nboots)) {
        inst_into = INTO_NEW;
        if (phone_fits) inst_into = INTO_PHONE;
        for (int i = 0; i < nboots; i++)
            if (strcmp(BOOTS[i].id, "new") && (zk_updates(zk, i) || (zk == ZK_OTHER && !zip_legacy_sys && !strcmp(BOOTS[i].kind, "android")))) { inst_into = i; break; }
        inst_phone = inst_into == INTO_PHONE;
        if (inst_into >= 0) inst_target = inst_into;
        inst_fmt_data = inst_into == INTO_PHONE;
        inst_fmt_set = false;
        inst_wipe = rb_setting_int("install_wipe_cache", 0);
        inst_reboot = rb_setting_int("install_reboot", 0);
        inst_asked = false;
    }
    bool ask = where_shown || (live && !inst_asked);
    if (inst_into == INTO_NEW || (ask && need && (zk != ZK_OTHER || zip_legacy_sys))) new_plan_anywhere();
    if (ask) return where_page(zk, need, how, ze, phone);
    lv_obj_t *s = scroll_screen("install", SCR_WHERE);

    /* the zip */
    lv_obj_t *h = card(s);
    lv_obj_t *zr = row(h, 10);
    text(zr, LV_SYMBOL_FILE, F_BIG, C_GREEN);
    const char *zname = side_chosen() ? "a zip from the computer" : ze ? ze->name : "?";
    lv_obj_t *zn = text(zr, zname, F_ROW, C_TEXT);
    lv_label_set_long_mode(zn, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(zn, 1);
    lv_obj_set_width(zn, 1);
    if (side_chosen()) {
        lv_obj_add_event_cb(small_button(zr, "cancel", C_RED), side_cancel_cb, LV_EVENT_CLICKED, NULL);
        wrap_text(h, "It is read while it installs: keep the cable in.", F_SMALL, C_MUTED);
    } else on_tap(small_button(zr, "change", C_ACCENT), SCR_ADD);
    if (zk != ZK_OTHER) text(h, zip_os(zk), F_BIG, C_TEXT);   /* which system it is */
    wrap_text(h, need ? how : "RobustBoot cannot tell what this zip installs.", F_SMALL, C_MUTED);

    const char *od = zip_other_device();
    if (od[0]) {
        snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Made for %s; this phone is %s. That can be the name of a whole family: install it "
                 "only if its maker says it is for this phone too.", od, rb_get("codename", "another"));
        wrap_text(h, t, F_SMALL, C_AMBER);
        flag_switch(h, "install it anyway", NULL, &inst_as_dev);
    }

    /* Into: what was answered */
    bool loses = false;   /* files of a system go: the slider is red */
    {
        char w[300];
        uint32_t col;
        lv_obj_t *ic = card(s), *r = row(ic, 12);
        into_words(inst_into, zk, need, t, sizeof t, w, sizeof w, &col);
        loses = col == C_RED;
        if (inst_into >= 0) dot(r, item_color(inst_into));
        lv_obj_t *k = column(box(r, C_CARD, 0), 2);
        lv_obj_set_size(k, 1, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(k, 1);
        text(k, "where it goes", F_SMALL, C_MUTED);
        wrap_text(k, t, F_BIG, C_TEXT);
        on_tap(small_button(r, "change", C_ACCENT), SCR_WHERE);
        wrap_text(ic, w, F_SMALL, col);
        const char *lock = inst_into == INTO_NEW ? android_lock() : NULL;
        if (lock) {
            snprintf(w, sizeof w, LV_SYMBOL_WARNING "  Your Android has a %s. A second Android makes the security chip forget it at "
                     "its first start: take it off first, or you are locked out.", lock);
            wrap_text(ic, w, F_SMALL, C_AMBER);
        }
        if (inst_into == INTO_NEW) on_tap(button(ic, LV_SYMBOL_EDIT "  set partitions for the system", C_CARD2, C_TEXT, 72), SCR_ADD_DISK);
    }

    /* what it writes, and where */
    bool ok;
    if (inst_into >= 0) {
        inst_plan_make(&IP, inst_into);
        ok = IP.ok;
        fit_card(s);   /* how it fits: the sizes, what is kept */
        if (strcmp(IP.cmd, "install-add") || nzw) zip_writes_card(s, false, &BOOTS[inst_into]);   /* an addition seldom names its partitions */
    } else if (inst_into == INTO_PHONE) {
        ok = phone_fits;
        zip_writes_card(s, false, NULL);
    } else {
        ok = nsl > 0 && (!don_manual || don_layout(bi_disk));
        zw_no_where = true;
        zip_writes_card(s, true, NULL);
        zw_no_where = false;
    }

    /* the name, for a system that is made now */
    if (inst_into < 0 || ((zk_android(zk) || zk == ZK_LINUX) && !zk_updates(zk, inst_into))) {
        lv_obj_t *nc = card(s);
        lv_obj_t *nr = row(nc, 12);
        lv_obj_t *col = column(box(nr, C_CARD, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        text(col, "name in the boot menu", F_SMALL, C_MUTED);
        wrap_text(col, bi_name, F_BIG, C_TEXT);
        on_tap(small_button(nr, LV_SYMBOL_EDIT " rename", C_ACCENT), SCR_BI_NAME);
        if (inst_into == INTO_NEW)
            flag_switch(nc, "start it by default", NULL, &bi_default);
    }

    /* the queue: additions are made for Android */
    if (zk != ZK_UT && zk != ZK_LINUX) {
        lv_obj_t *qc = card(s);
        text(qc, "zips, in order", F_ROW, C_TEXT);
        snprintf(t, sizeof t, "1  %s", zname);
        lv_obj_t *l1 = text(qc, t, F_SMALL, C_TEXT);
        lv_label_set_long_mode(l1, LV_LABEL_LONG_DOT);
        lv_obj_set_width(l1, LV_PCT(100));
        for (int i = 0; i < nq; i++) {
            lv_obj_t *r = row(qc, 10);
            const char *bn = strrchr(QZ[i], '/');
            snprintf(t, sizeof t, "%d  %s", i + 2, bn ? bn + 1 : QZ[i]);
            lv_obj_t *l = text(r, t, F_SMALL, C_TEXT);
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
            lv_obj_set_flex_grow(l, 1);
            lv_obj_set_width(l, 1);
            lv_obj_t *x = small_button(r, LV_SYMBOL_CLOSE, C_RED);
            lv_obj_add_event_cb(x, queue_del_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        }
        if (nq < QMAX) {
            lv_obj_t *ab = small_button(qc, LV_SYMBOL_PLUS " add a zip (GApps...)", C_ACCENT);
            lv_obj_add_event_cb(ab, queue_add_cb, LV_EVENT_CLICKED, NULL);
        }
    }

    /* options, as TWRP's */
    lv_obj_t *o = card(s);
    text(o, "options", F_ROW, C_TEXT);
    if (inst_into == INTO_PHONE)
        flag_switch(o, "erase userdata first", NULL, &inst_fmt_data);
    flag_switch(o, "wipe caches afterwards", NULL, &inst_wipe);
    flag_switch(o, "restart when done", NULL, &inst_reboot);

    if (inst_into == INTO_NEW) rev_err = wrap_text(s, "", F_SMALL, C_RED);
    int no_entry = inst_into == INTO_NEW && nsl ? entries_short(bi_disk) : 0;
    if (no_entry) {
        snprintf(t, sizeof t, LV_SYMBOL_WARNING "  The partition table of the %s can name %d partitions, and this system needs %d more than "
                 "are left. Delete a system or a partition you do not need, or use another disk.%s", DK.disk[bi_disk].label, DK.disk[bi_disk].entries, no_entry, kept_hint(bi_disk));
        lv_label_set_text(rev_err, t);
    }
    if (no_entry) {
        lv_obj_t *nb = button(s, LV_SYMBOL_CLOSE "  no room in the partition table", C_CARD, C_MUTED, 84);
        lv_obj_add_state(nb, LV_STATE_DISABLED);
    } else if (!ok) {
        lv_obj_t *nb = button(s, LV_SYMBOL_CLOSE "  it does not fit there", C_CARD, C_MUTED, 84);
        lv_obj_add_state(nb, LV_STATE_DISABLED);
    } else
        slide_do(slide_to(s, inst_into >= 0 && IP.replace ? "slide to replace" : "slide to install", loses || (inst_into >= 0 && IP.replace) ? C_RED : C_ACCENT),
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
    text(r, state > 0 ? LV_SYMBOL_OK : state < 0 ? LV_SYMBOL_CLOSE : LV_SYMBOL_WARNING, F_ROW,
         state > 0 ? C_GREEN : state < 0 ? C_RED : C_AMBER);
    lv_obj_t *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_width(col, 1);
    text(col, what, F_ROW, C_TEXT);
    wrap_text(col, detail, F_SMALL, C_MUTED);
}


static int role_slot(int r) {
    for (int i = 0; i < nsl; i++) if (SL[i].role == r) return i;
    return -1;
}

static lv_obj_t *build_inst_review(void) {
    lv_obj_t *s = scroll_screen("check the plan", SCR_INSTALL);
    rev_slide = NULL;
    if (!rb_in_boot()) { multiboot_gate(s); return s; }
    load_boots();
    rb_disks_load(&DK, live);
    files_enter();
    const rb_entry *e = chosen("zip");
    char t[400], how[200], a[32], b[32];
    if (!nsl || !e) {
        wrap_text(card(s), "Choose a zip and plan the partitions first.", F_ROW,
                  C_MUTED);
        if (e) on_tap(button(s, LV_SYMBOL_DRIVE "  partitions (sized from the zip)", C_CARD2, C_TEXT, 76),
                      SCR_BI_DISK);
        return s;
    }
    if (bi_kind != 0) {
        wrap_text(card(s), "A zip installs an Android system. A Linux system (root, home) is installed from its "
                  "image in Boot > Add a system.", F_ROW, C_MUTED);
        return s;
    }
    uint64_t sys = 0, need = zip_need(how, sizeof how, &sys);
    lv_obj_t *c = card(s);
    snprintf(t, sizeof t, "into \"%s\"", bi_name);
    text(c, t, F_BIG, C_TEXT);
    wrap_text(c, e->name, F_SMALL, C_MUTED);

    /* 1. sizes, per role */
    bool ok = true;
    if (need) {
        int main = role_slot(sys ? R_SYSTEM : R_ROOT);
        uint64_t mb = main >= 0 ? slot_bytes(&SL[main]) : 0, want = sys ? sys : need;
        rb_human_size(want, a, sizeof a);
        rb_human_size(mb, b, sizeof b);
        snprintf(t, sizeof t, "%s. Its %s partition: %s.", how, sys ? "system" : "root", main >= 0 ? b : "none");
        bool fit = main >= 0 && mb >= want;
        checkpoint(c, fit ? 1 : -1, fit ? "size: it fits" : "size: too small", t);
        ok &= fit;
        if (sys) {
            int d = role_slot(R_DATA);
            uint64_t db = d >= 0 ? slot_bytes(&SL[d]) : 0;
            rb_human_size(db, b, sizeof b);
            snprintf(t, sizeof t, "userdata: %s (at least 2 GiB)", d >= 0 ? b : "none");
            checkpoint(c, db >= (2ull << 30) ? 1 : -1, "data partition", t);
            ok &= db >= (2ull << 30);
        }
    } else {
        checkpoint(c, 0, "size: checked first", "Read from the zip on the phone before anything is written.");
    }
    /* 2. every partition touched */
    for (int i = 0; i < nsl; i++) {
        slot_text(&SL[i], t, sizeof t);
        size_t l = strlen(t);
        snprintf(t + l, sizeof t - l, ". Not a critical or do-not-touch partition.");
        char w[64];
        snprintf(w, sizeof w, "partition: %s", slot_role(&SL[i]));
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
        checkpoint(c, 0, kp ? "shrink, files kept" : "shrink", t);
    }
    uint64_t left = 0;
    for (int k = 0; k < DK.ndisks; k++) left += disk_left(k, -1);
    rb_human_size(left, a, sizeof a);
    snprintf(t, sizeof t, "%s stays unallocated for later.", left ? a : "nothing");
    checkpoint(c, 1, "left unallocated", t);
    checkpoint(c, 1, "snapshot first", "The partition table and the systems are saved before any change, so the "
                                       "layout can be put back.");
    if (!ok) {
        on_tap(button(s, LV_SYMBOL_DRIVE "  change the plan", C_CARD2, C_TEXT, 76), SCR_BI_DISK);
        return s;
    }
    /* the acknowledgement names every partition that loses data */
    char lose[400] = "";
    for (int i = 0; i < nsl; i++)
        if (SL[i].src >= 0 && SL[i].act == 0) {
            size_t l = strlen(lose);
            snprintf(lose + l, sizeof lose - l, "%s%s", l ? ", " : "", pname_files(&DK.part[SL[i].src]));
        }
    if (shrink_part >= 0 && shrink_part < DK.nparts && !shrink_keeps()) {
        size_t l = strlen(lose);
        snprintf(lose + l, sizeof lose - l, "%s%s", l ? ", " : "", pname_files(&DK.part[shrink_part]));
    }
    for (int j = -1; don_manual && j < nxd; j++) {
        int pi = j < 0 ? shrink_part : xdon[j];
        if (pi < 0 || (j < 0 && !whole_set(pi))) continue;
        if (!whole_set(pi) && (xdon_gib[j] <= 0 || don_keep(pi))) continue;
        size_t l = strlen(lose);
        snprintf(lose + l, sizeof lose - l, "%s%s", l ? ", " : "", pname_files(&DK.part[pi]));
    }
    /* a checkbox label does not wrap: the details go in a line above it, the box gets a short label */
    lv_obj_t *ack = card(s);
    const char *label = "i checked the plan";
    if (lose[0]) {
        char lt[500];
        snprintf(lt, sizeof lt, LV_SYMBOL_WARNING "  Everything in %s is erased.", lose);
        wrap_text(ack, lt, F_ROW, C_RED);
        label = "i copied off what I need";
    } else if (shrink_keeps()) {
        snprintf(t, sizeof t, "Files in %s are moved: keep the charger in.",
                 pname(&DK.part[shrink_part]));
        wrap_text(ack, t, F_SMALL, C_TEXT);
        label = "charger in, copy made";
    }
    lv_obj_t *cb = tick_box(ack);
    snprintf(t, sizeof t, "%s", label);
    lv_checkbox_set_text(cb, t);
    lv_obj_add_event_cb(cb, rev_ack, LV_EVENT_VALUE_CHANGED, NULL);
    rev_slide = slide_to(s, "slide to install", C_ACCENT);
    slide_do(rev_slide, rev_go);
    rev_err = wrap_text(s, "", F_SMALL, C_RED);
    lv_obj_add_state(rev_slide, LV_STATE_DISABLED);
    lv_obj_set_style_opa(rev_slide, LV_OPA_40, 0);
    return s;
}
