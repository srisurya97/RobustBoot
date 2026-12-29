/* Part of ui.c (included by it, in this order): what a zip writes, read from its own script. */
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
    char zh[200];
    uint64_t zs = 0;
    zip_need(zh, sizeof zh, &zs);
    for (int i = 0; i < nzw; i++) {   /* block images of a zip without a super partition: read by zip_need */
        if (!strcmp(ZW[i].part, "system") && !ZW[i].logical && !ZW[i].files) ZW[i].bytes = zip_legacy_sys;
        for (int k = 0; k < nzx; k++) if (!strcmp(ZW[i].part, ZX[k].part)) ZW[i].bytes = ZX[k].bytes;
    }
    if (!nzw && zip_kind(zs) == ZK_LINUX) {   /* its installer is a shell script: the by-name partitions it names (as rb-do.sh zip_names) */
        snprintf(cmd, sizeof cmd, "unzip -p '%s' META-INF/com/google/android/update-binary 2>/dev/null | head -c 200000 | "
                 "tr -c 'A-Za-z0-9_/.-' '\\n' | grep -a 'by-name/' | sed 's#.*by-name/##' | grep -E '^[A-Za-z0-9_]+$' | sort -u",
                 path);
        f = popen(cmd, "r");
        while (f && fgets(line, sizeof line, f) && nzw < 16) {
            zip_write w;
            memset(&w, 0, sizeof w);
            if (sscanf(line, "%31s", w.name) != 1) continue;
            snprintf(w.part, sizeof w.part, "%s", w.name);
            snprintf(w.file, sizeof w.file, "%s", strcmp(w.name, "boot") ? "rootfs.img" : "boot.img");
            ZW[nzw++] = w;
        }
        if (f) pclose(f);
    }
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
        if (zw_off[i]) l += snprintf(out + l, len - l, "%s%s", l ? " " : "", ZW[i].part);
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
        text(mc, "where the new system goes", F_ROW, C_TEXT);
        if (!rb_in_boot()) {
            wrap_text(mc, LV_SYMBOL_WARNING "  Multi-boot needs RobustBoot in boot first; installing it breaks "
                          "nothing.", F_SMALL, C_AMBER);
            on_tap(button(mc, LV_SYMBOL_DOWNLOAD "  install RobustBoot to boot", C_CARD2, C_ACCENT, 64), SCR_RB_INSTALL);
        }
        if (!bi_disk_present(bi_disk)) bi_disk = 0;
        lv_obj_t *dr = row(mc, 10);
        const char *kinds[3] = {"Internal eMMC", "SD card", "USB drive"}, *shown[3] = {"eMMC", "SD card", "USB"};
        const char *icons[3] = {LV_SYMBOL_DRIVE, LV_SYMBOL_SD_CARD, LV_SYMBOL_USB};
        for (int kd = 0; kd < 3; kd++) {   /* a picture per disk: what it is, its size, its unallocated room */
            int k = -1;
            for (int i = 0; i < DK.ndisks; i++) if (!strcmp(DK.disk[i].label, kinds[kd])) k = i;
            bool on = k == bi_disk;
            lv_obj_t *c = box(dr, C_CARD2, R_IN);
            lv_obj_set_size(c, 1, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(c, 1);
            lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_all(c, 10, 0);
            lv_obj_set_style_pad_row(c, 4, 0);
            lv_obj_set_style_border_width(c, on ? 3 : 0, 0);
            lv_obj_set_style_border_color(c, lv_color_hex(C_ACCENT), 0);
            text(c, icons[kd], F_HEAD, k < 0 ? C_LOCKED : on ? C_ACCENT : C_TEXT);
            text(c, shown[kd], F_SMALL, k < 0 ? C_MUTED : C_TEXT);
            if (k >= 0) {
                rb_human_size(DK.disk[k].bytes, a, sizeof a);
                text(c, a, F_TINY, C_MUTED);
            } else text(c, "not there", F_TINY, C_MUTED);
            if (k >= 0 && !on) {
                lv_obj_set_clickable(c, true);
                lv_obj_add_event_cb(c, zw_disk, LV_EVENT_CLICKED, (void *)(intptr_t)k);
            }
        }
        plan_from_zip();
        disk_map(mc, bi_disk, false);   /* the disk as it is, with the new system's partitions in the accent */
        legend(mc);
        snprintf(t, sizeof t, "\"%s\": ", bi_name);
        bi_where(t + strlen(t), sizeof t - strlen(t));
        wrap_text(mc, t, F_SMALL, C_MUTED);
        if (!nsl && suggest_need_gib) {
            rb_human_size(DK.disk[bi_disk].bytes, a, sizeof a);
            snprintf(t, sizeof t, LV_SYMBOL_WARNING "  The zip needs at least %d GiB (its system + 2 GiB of userdata); "
                     "the %s is %s and none of it can be freed. Choose another disk.", suggest_need_gib,
                     DK.disk[bi_disk].label, a);
            wrap_text(mc, t, F_SMALL, C_AMBER);
        } else if (shrink_part >= 0 && shrink_part < DK.nparts && DK.part[shrink_part].disk == bi_disk) {
            char w[200];
            bool kp = shrink_keep && keep_ok(&DK.part[shrink_part], w, sizeof w);
            snprintf(t, sizeof t, "%s  Room made by shrinking %s by %d GiB: %s", kp ? LV_SYMBOL_OK : LV_SYMBOL_WARNING,
                     pname(&DK.part[shrink_part]), shrink_gib, kp ? "its files are kept" :
                     "its contents are erased");
            wrap_text(mc, t, F_SMALL, kp ? C_GREEN : C_RED);
        }
        on_pick(button(mc, LV_SYMBOL_EDIT "  choose the disk and make room", C_CARD2, C_TEXT, 60), SCR_ADD_DISK,
                &add_back, SCR_INSTALL);
    }

    lv_obj_t *c = card(s);
    text(c, "what the zip writes", F_BIG, C_TEXT);
    zip_writes_load();
    if (!nzw) {
        if (live) wrap_text(c, chosen("zip") ? "The zip's script does not say it in a way RobustBoot can read." : "Choose a zip first.", F_SMALL, C_MUTED);
        return;
    }
    int nlog = 0;
    for (int i = 0; i < nzw; i++) nlog += ZW[i].logical;
    int off = 0;
    for (int i = 0; i < nzw; i++) off += ZW[i].logical && zw_off[i];
    if (nlog > 1 && off && !multiboot)
        wrap_text(c, LV_SYMBOL_WARNING "  The zip builds the whole system layout anew: what you leave out is copied aside first and put "
                  "back after. Parts of two ROMs seldom start together.", F_SMALL, C_AMBER);
    int sys_slot = -1;
    for (int i = 0; i < nsl; i++) if (SL[i].role == R_SYSTEM || SL[i].role == R_ROOT) sys_slot = i;
    char lab[40], *q = lab;
    for (const char *ch = bi_name; *ch && q < lab + 20; ch++)
        *q++ = (*ch >= 'a' && *ch <= 'z') || (*ch >= '0' && *ch <= '9') ? *ch : (*ch >= 'A' && *ch <= 'Z') ? (char)(*ch + 32) : '-';
    *q = 0;
    for (int i = 0; i < nzw; i++) {
        const zip_write *w = &ZW[i];
        lv_obj_t *r = list_row(row(c, 18));
        lv_obj_t *cb = tick_box(r);
        row_taps(r, cb);
        lv_checkbox_set_text(cb, "");
        if (w->logical && multiboot) zw_off[i] = false;   /* a new super of its own: there is no old one to keep */
        if (w->never) zw_off[i] = true;      /* before RobustBoot in the chain (its recovery): never written */
        if (!zw_off[i]) lv_obj_add_state(cb, LV_STATE_CHECKED);
        if ((w->logical && multiboot) || w->never) lv_obj_add_state(cb, LV_STATE_DISABLED);
        else lv_obj_add_event_cb(cb, zw_toggle, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
        lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        lv_obj_t *hr = row(col, 8);
        text(hr, w->name, F_ROW, zw_off[i] ? C_MUTED : C_TEXT);
        spacer(hr);
        rb_human_size(w->bytes, a, sizeof a);
        text(hr, w->bytes ? a : "", F_SMALL, C_MUTED);
        bool is_boot = !w->logical && !strcmp(w->part, "boot");
        if (w->never) snprintf(t, sizeof t, "never written: RobustBoot stays the recovery");
        else if (zw_off[i]) snprintf(t, sizeof t, w->logical ? "the one there now is kept" : "skipped");
        else if (multiboot && w->logical)
            snprintf(t, sizeof t, sys_slot >= 0 ? "inside rb-%s-system, its own super (%s)" :
                     "no system partition planned yet", lab, sys_slot >= 0 ? DK.disk[SL[sys_slot].disk].label : "");
        else if (multiboot && is_boot) snprintf(t, sizeof t, "kept as a file for the boot menu (the boot partition is "
                                                "not touched)");
        else if (multiboot && zip_legacy_sys) snprintf(t, sizeof t, "written to a partition of its own");
        else if (multiboot && sys_slot >= 0) snprintf(t, sizeof t, "written to a partition of its own");   /* the plan's map= lines: plan_write */
        else if (multiboot) snprintf(t, sizeof t, "not written: %s belongs to the system in boot", w->part);
        else if (w->logical && target && IP.repart) snprintf(t, sizeof t, "into its new system partition");
        else if (w->logical) snprintf(t, sizeof t, "inside super, replacing %s%s %s", target ? target->name : "its",
                                      target ? "'s" : "", w->name);
        else if (is_boot && rb_in_boot()) snprintf(t, sizeof t, "into the boot menu as %s%s boot image; RobustBoot "
                                                   "stays in boot", target && !IP.repart ? target->name : "its", target && !IP.repart ? "'s" : "");
        else {
            const char *to = w->part;   /* the overlay onto the target's own partitions (fit card) */
            for (int m = 0; m < IP.nmap; m++) if (!strcmp(IP.mfrom[m], w->part)) to = IP.mto[m];
            if (IP.zk == ZK_UT && w->files) to = !strcmp(w->part, "system") ? IP.sys : IP.data;
            if (!to[0]) to = "a new";
            bool um = false;
            for (int m = 0; m < IP.nunm; m++) um |= !strcmp(IP.unm[m], w->part);
            if (IP.repart && !is_boot) snprintf(t, sizeof t, "into %s%s remade partitions", target ? target->name : "its",
                                                    target ? "'s" : "");
            else if (um) snprintf(t, sizeof t, LV_SYMBOL_WARNING "  unmatched: %s has no %s partition",
                                  target ? target->name : "it", w->part);
            else if (is_boot && target && item_own_parts(target->id))
                snprintf(t, sizeof t, "kept as %s's boot image for the boot menu", target->name);
            else snprintf(t, sizeof t, "written to the %s partition", to);
        }
        wrap_text(col, t, F_SMALL, zw_off[i] ? C_MUTED : multiboot ? C_ACCENT :
                  strstr(t, "unmatched") ? C_AMBER : C_TEXT);
    }
    if (multiboot && !zw_no_where) {
        for (int i = 0; i < nsl; i++) if (SL[i].role == R_DATA || SL[i].role == R_HOME || SL[i].role == R_META) {
            rb_human_size(slot_bytes(&SL[i]), a, sizeof a);
            snprintf(t, sizeof t, "also made: its %s, %s, empty", ROLE[SL[i].role], a);
            wrap_text(c, t, F_SMALL, C_MUTED);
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
        wrap_text(c, t, F_SMALL, C_AMBER);
    }
}
