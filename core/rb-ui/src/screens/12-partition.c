/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- One partition (TWRP: Mount, Repair / Resize / Change File System) ---------- */

/* The partition sheet's actions: each is one rb-do.sh command on the chosen partition */
static void part_action_cb(lv_event_t *e) {
    if (sel_part < 0 || sel_part >= M->nparts) return;
    op_run(SCR_PARTS, (const char *)lv_event_get_user_data(e), M->parts[sel_part].name, NULL);
}
static void part_action(lv_obj_t *r, const char *label, uint32_t color, const char *cmd) {
    lv_obj_t *b = button(r, label, C_CARD, color, 68);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_width(b, 1);
    lv_obj_add_event_cb(b, part_action_cb, LV_EVENT_CLICKED, (void *)cmd);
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
     * stages stop reading it at the first empty entry. Those after a removed one move up in it (rb-do.sh part_delete),
     * and only partitions RobustBoot made may move. */
    bool boot_disk = false;
    int mine = -1, last = -1;   /* last: the highest entry that stays where it is */
    for (int i = 0; i < DK.nparts; i++) {
        const rb_dpart *q = &DK.part[i];
        if (q->disk != k || q->gap) continue;
        boot_disk |= rb_hidden(q->name);
        const char *d = q->dev + strlen(q->dev);
        while (d > q->dev && d[-1] >= '0' && d[-1] <= '9') d--;
        int n = atoi(d);
        if (n > last && !made_by_rb(q->name)) last = n;
        if (!strcmp(q->name, name)) mine = n;
    }
    if (boot_disk && mine >= 0 && mine < last)
        return "the phone starts from this disk, and a gap in its partition table stops it from starting. This one is "
               "before the phone's own partitions in the table (it can be formatted)";
    if (rb_hidden(name)) return "it is critical";
    char w[40];
    snprintf(w, sizeof w, " %s ", name);
    char kl[400];
    snprintf(kl, sizeof kl, " %s ", rb_get("keep", ""));
    if (strstr(kl, w)) return "it holds firmware the phone needs to run (it can be formatted or flashed)";
    return NULL;
}
/* The user's files a deleted system left here ("keep your files"): that system's name, else NULL */
static const char *kept_files_of(const char *part) {
    static char nm[64];
    if (!strcmp(part, "userdata")) { nm[0] = 0; if (live) rb_read_line("/tmp/rb-data-saved", nm, sizeof nm); return nm[0] ? nm : NULL; }
    const char *v;
    char at[80];
    int first;
    snprintf(at, sizeof at, "|/mnt/rbos/%s/", part);
    if (part_users(part, &first)) return NULL;
    for (int i = 0; (v = rb_get_n("storage", i)); i++) {
        const char *e = strstr(v, " (deleted) storage|");
        if (!e || !strstr(v, at)) continue;
        snprintf(nm, sizeof nm, "%.*s", (int)(e - v), v);
        return nm;
    }
    return NULL;
}
/* What deleting it breaks, shown before the Delete button is armed */
static const char *part_delete_warn(const char *name) {
    const char *kept = kept_files_of(name);
    if (kept) {
        static char t[200];
        snprintf(t, sizeof t, "Your files from %s are here: they were kept when it was deleted. All of them are lost.", kept);
        return t;
    }
    if (!strcmp(name, "system") || !strcmp(name, "cust"))
        return "The phone's own Android lives here (super). Installing Android over the phone's own partitions "
               "needs it: delete it only when every system has partitions of its own.";
    if (!strcmp(name, "userdata"))
        return "The phone's own Android keeps its apps and files here (/data). Everything in it is lost.";
    return "Everything in it is lost. Its space becomes unallocated (green). To give it to the partition before or "
           "after it: tap that one, then resize. Or tap the green space for a new partition.";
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
    else snprintf(t, sizeof t, "%s, %s stays free", a, b);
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
/* The keyboard comes when the name is tapped and goes with Enter: without it the screen has its back / home bar */
static bool pn_typing;
static void pn_field_cb(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_VALUE_CHANGED) { snprintf(pn_name, sizeof pn_name, "%s", lv_textarea_get_text(lv_event_get_target(e))); return; }
    if (c != LV_EVENT_CLICKED && c != LV_EVENT_READY) return;
    pn_typing = c == LV_EVENT_CLICKED;
    lv_async_call(go_now, (void *)(intptr_t)SCR_PART_NEW);
}
static bool pn_taken(const char *n) {
    for (int i = 0; i < DK.nparts; i++) if (!DK.part[i].gap && !strcmp(DK.part[i].name, n)) return true;
    return false;
}
static lv_obj_t *build_part_new(void) {
    bool typing = pn_typing;
    pn_typing = false;   /* once: any other way here starts without it */
    lv_obj_t *s = screen_base();
    status_bar(s, "new partition", SCR_PARTS);
    rb_disks_load(&DK, live);
    pn_ta = pn_err = NULL;
    if (pn_gap < 0 || pn_gap >= DK.nparts || !DK.part[pn_gap].gap) {
        for (int i = 0; i < DK.nparts && pn_gap < 0; i++) if (DK.part[i].gap) pn_gap = i;   /* previews */
        if (pn_gap < 0) { wrap_text(card(s), "No free space.", F_ROW, C_MUTED); return s; }
    }
    int named = 0, holds = DK.disk[DK.part[pn_gap].disk].entries;
    for (int i = 0; i < DK.nparts; i++) named += !DK.part[i].gap && DK.part[i].disk == DK.part[pn_gap].disk;
    if (holds && named >= holds) {   /* the maker's table; making it longer can stop the phone's bootloader */
        char w[300];
        lv_obj_t *f = card(s);
        text(f, "the partition table is full", F_ROW, C_TEXT);
        snprintf(w, sizeof w, "The table of the %s can name %d partitions, and %d are there. Delete a system or a partition you do not need first.", DK.disk[DK.part[pn_gap].disk].label, holds, named);
        wrap_text(f, w, F_SMALL, C_MUTED);
        return s;
    }
    static int last = -2;   /* another free space chosen: start from all of it again */
    if (pn_gap != last) { pn_steps = -1; last = pn_gap; }
    const rb_dpart *g = &DK.part[pn_gap];
    char t[160], a[32];
    lv_obj_t *c = card(s);
    rb_human_size(g->bytes, a, sizeof a);
    snprintf(t, sizeof t, "in %s of free space on the %s", a, DK.disk[g->disk].label);
    wrap_text(c, t, F_SMALL, C_MUTED);
    pn_lbl = text(c, "", F_BIG, C_TEXT);
    if (pn_max(g) >= 2) {   /* the size: 64 MiB steps, up to all of it */
        lv_obj_t *sl = slider(c);
        lv_obj_set_width(sl, LV_PCT(96));
        lv_slider_set_range(sl, 1, pn_max(g));
        lv_slider_set_value(sl, pn_all(g) ? pn_max(g) : pn_steps, LV_ANIM_OFF);
        lv_obj_add_event_cb(sl, pn_slide, LV_EVENT_VALUE_CHANGED, NULL);
    } else pn_steps = -1;
    pn_label(g);
    static const char *const FSL[4] = {"FAT32", "exFAT", "ext4", "f2fs"};
    lv_obj_t *fr = seg_box(c);
    for (int i = 0; i < 4; i++) on_pick(seg_item_as_is(fr, FSL[i], i == pn_fs), SCR_PART_NEW, &pn_fs, i);
    wrap_text(c, pn_fs < 2 ? "Readable by phones and computers: for files and install packages."
                           : "Linux filesystems: for a system's own partitions.", F_TINY, C_MUTED);
    if (!pn_name[0] && !typing) {
        snprintf(pn_name, sizeof pn_name, "storage");
        for (int k = 2; k < 99 && pn_taken(pn_name); k++) snprintf(pn_name, sizeof pn_name, "storage%d", k);
    }
    pn_ta = field(c);
    lv_obj_set_size(pn_ta, LV_PCT(100), 96);
    lv_textarea_set_one_line(pn_ta, true);
    lv_textarea_set_max_length(pn_ta, sizeof pn_name - 1);
    lv_textarea_set_text(pn_ta, pn_name);
    if (!typing) lv_obj_add_event_cb(pn_ta, pn_field_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(pn_ta, pn_field_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(pn_ta, pn_field_cb, LV_EVENT_VALUE_CHANGED, NULL);
    pn_err = text(c, typing ? "its name in the partition table" : "its name in the partition table: tap to change it", F_TINY, C_MUTED);
    lv_obj_t *ok = button(s, LV_SYMBOL_PLUS "  make it", C_ACCENT, 0xffffff, 72);
    lv_obj_add_event_cb(ok, pn_go, LV_EVENT_CLICKED, NULL);
    if (typing) keyboard(s, pn_ta);
    return s;
}

static int rs_part = -1;   /* the partition being resized: an index in DK */
static int rs_find(const char *name) {
    for (int i = 0; i < DK.nparts; i++) if (!DK.part[i].gap && !strcmp(DK.part[i].name, name)) return i;
    return -1;
}
static void rs_open_cb(lv_event_t *e) {
    rb_disks_load(&DK, live);
    rs_part = rs_find((const char *)lv_event_get_user_data(e));
    if (rs_part >= 0) lv_async_call(go_now, (void *)(intptr_t)SCR_PART_RESIZE);
}
static int pdel_open;
static void part_delete_go(void) {
    pdel_open = 0;
    op_run(SCR_PARTS, "part-delete", M->parts[sel_part].name, NULL);
}
/* A wipe or format asked for on the sheet, waiting for its slide */
enum { PSELF_WIPE = 1, PSELF_FMT = 2 };   /* PSELF_FMT: a format, which one not chosen yet; +1.. SELF_FS */
static const char *const SELF_FS[4] = {"ext4", "f2fs", "vfat", "exfat"};
static int pself;
static void pself_go(void) {
    if (sel_part < 0 || sel_part >= M->nparts) return;
    char cmd[200];
    const char *n = M->parts[sel_part].name;
    if (pself == PSELF_WIPE) snprintf(cmd, sizeof cmd, "RB_SELF_OK=1 sh /system/bin/rb-do.sh wipe-part '%s'", n);
    else if (pself > PSELF_FMT) snprintf(cmd, sizeof cmd, "RB_SELF_OK=1 sh /system/bin/rb-do.sh format '%s' %s", n, SELF_FS[pself - PSELF_FMT - 1]);
    else return;
    pself = 0;
    op_start(SCR_PARTS, cmd);
}
static void pself_formats(lv_obj_t *d) {
    if (pself < PSELF_FMT) return;
    lv_obj_t *r = seg_box(d);
    for (int k = 0; k < 4; k++)
        on_pick(seg_item_as_is(r, SELF_FS[k], pself == PSELF_FMT + 1 + k), SCR_PART_SHEET, &pself, PSELF_FMT + 1 + k);
}
static void pself_slide(lv_obj_t *d, const char *name) {
    char sl[64];
    if (pself == PSELF_WIPE) snprintf(sl, sizeof sl, "slide to wipe %s", name);
    else snprintf(sl, sizeof sl, "slide to format %s as %s", name, SELF_FS[pself - PSELF_FMT - 1]);
    slide_do(slide_to(d, sl, C_RED), pself_go);
}
/* What the phone's hardware needs (the profile's keep list): its content came with the phone, no system brings it back */
static bool part_kept(const char *name) {
    const char *k = rb_get("keep", "");
    size_t n = strlen(name);
    for (const char *q = k; (q = strstr(q, name)); q += n)
        if ((q == k || q[-1] == ' ') && (!q[n] || q[n] == ' ')) return true;
    return false;
}
static lv_obj_t *build_part_sheet(void) {
    lv_obj_t *s = build_parts();
    if (sel_part >= 0 && sel_part < M->nparts && rb_hidden(M->parts[sel_part].name)) sel_part = -1;
    if (sel_part < 0 || sel_part >= M->nparts)
        for (int i = 0; i < M->nparts && sel_part < 0; i++) if (!strcmp(M->parts[i].name, "cache")) sel_part = i;
    if (sel_part < 0) return s;
    static int last = -1;   /* another partition: Delete starts unarmed */
    if (sel_part != last) { pdel_open = 0; pself = 0; last = sel_part; }
    const rb_part *p = &M->parts[sel_part];
    rb_part_info pi;
    memset(&pi, 0, sizeof pi);
    bool known = live && rb_part_probe(rb_get("byname", "/dev/block/by-name"), p->name, &pi) == 0;
    if (!live) {   /* previews: what the phone reported for this partition, if the model has it */
        char k[64];
        snprintf(k, sizeof k, "fs_%s", p->name);
        const char *v = rb_get(k, NULL);
        if (v) { sscanf(v, "%63[^|]|%11[^|]|%127[^|]", pi.dev, pi.fs, pi.mnt); known = true; }
    }
    lv_obj_t *d = sheet_over(s, SCR_PARTS);
    lv_obj_t *h = row(d, 20);
    lv_obj_set_size(box(h, dot_color(p->name), R_IN), 56, 56);
    text(h, p->name, F_HEAD, C_TEXT);
    uint32_t col;
    const char *cn = class_name(p->cls, &col);
    if (cn) chip(h, cn, col);
    char t[256], sz[32];
    rb_human_size(p->bytes, sz, sizeof sz);
    if (known)
        snprintf(t, sizeof t, "%s, %s, %s, %s", sz, pi.dev,
                 pi.fs[0] ? pi.fs : "raw data", pi.mnt[0] ? pi.mnt : "not mounted");
    else snprintf(t, sizeof t, "%s", sz);
    wrap_text(d, t, F_SMALL, C_MUTED);
    struct statvfs vf;
    if (live && pi.mnt[0] && !statvfs(pi.mnt, &vf) && vf.f_blocks) {
        char fr[32];
        bar(d, (int)(100 - vf.f_bfree * 100 / vf.f_blocks), dot_color(p->name), 10);
        rb_human_size((uint64_t)(vf.f_blocks - vf.f_bfree) * vf.f_frsize, sz, sizeof sz);
        rb_human_size((uint64_t)vf.f_bavail * vf.f_frsize, fr, sizeof fr);
        snprintf(t, sizeof t, "%s used, %s free", sz, fr);
        text(d, t, F_SMALL, C_MUTED);
    }

    bool self = !strcmp(p->name, "boot") || !strcmp(p->name, "recovery");
    if (self) {   /* what starts the phone: the same jobs as any other, but a wipe or format says what it means and takes a slide */
        lv_obj_t *r1 = row(d, 12);
        lv_obj_t *bb = button(r1, LV_SYMBOL_SAVE " back up", C_CARD, C_TEXT, 68);
        lv_obj_add_event_cb(bb, part_backup_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *fl = button(r1, LV_SYMBOL_DRIVE " flash", C_CARD, C_TEXT, 68);
        on_tap(fl, SCR_FILES);
        lv_obj_t *r2 = row(d, 12);
        lv_obj_t *fb = button(r2, LV_SYMBOL_SETTINGS " format as", C_CARD, C_TEXT, 68);
        on_pick(fb, SCR_PART_SHEET, &pself, pself >= PSELF_FMT ? 0 : PSELF_FMT);
        lv_obj_t *wb = button(r2, LV_SYMBOL_TRASH " wipe", C_CARD, C_RED, 68);
        on_pick(wb, SCR_PART_SHEET, &pself, pself == PSELF_WIPE ? 0 : PSELF_WIPE);
        lv_obj_t *all[4] = {bb, fl, fb, wb};
        for (int i = 0; i < 4; i++) { lv_obj_set_flex_grow(all[i], 1); lv_obj_set_width(all[i], 1); }
        pself_formats(d);
        bool boot = !strcmp(p->name, "boot"), ours = boot ? rb_in_boot() : rb_get("recovery_label", NULL) != NULL;
        if (ours) wrap_text(d, boot ? LV_SYMBOL_WARNING "  RobustBoot is installed here."
                                    : LV_SYMBOL_WARNING "  RobustBoot's recovery is here.", F_ROW, C_AMBER);
        if (pself == PSELF_WIPE || pself > PSELF_FMT) {
            if (boot && rb_get("recovery_label", NULL))
                snprintf(t, sizeof t, "Afterwards the phone does not start by itself: no boot menu, no %s. Hold Volume Up + Power for "
                         "RobustBoot in recovery, then install it to boot again.", data_os());
            else if (boot) snprintf(t, sizeof t, "Recovery does not hold RobustBoot: afterwards nothing on the phone starts, only fastboot is left.");
            else if (rb_in_boot()) snprintf(t, sizeof t, "Afterwards Volume Up + Power starts nothing. RobustBoot stays in boot and puts itself back "
                                            "here at the next power-up.");
            else snprintf(t, sizeof t, "Afterwards RobustBoot is gone from the phone. Only fastboot can put it back.");
            wrap_text(d, t, F_SMALL, C_RED);
            pself_slide(d, p->name);
        }
    } else if (p->cls == RB_PART_PROTECTED) {
        wrap_text(d, "Never written (write guard).", F_SMALL, C_RED);
    } else if (p->cls == RB_PART_IDENTITY) {
        wrap_text(d, "This phone's identity: only in Backup " LV_SYMBOL_RIGHT " Advanced.", F_SMALL, C_AMBER);
    } else {
        bool fs = known && pi.fs[0] && strcmp(pi.fs, "encrypted");
        if (fs) {
            lv_obj_t *r1 = row(d, 12);
            part_action(r1, pi.mnt[0] ? LV_SYMBOL_EJECT " unmount" : LV_SYMBOL_DOWNLOAD " mount", C_TEXT,
                        pi.mnt[0] ? "unmount" : "mount");
            part_action(r1, LV_SYMBOL_REFRESH " repair", C_TEXT, "repair");
            part_action(r1, LV_SYMBOL_SHUFFLE " fill", C_TEXT, "grow");
        }
        lv_obj_t *r2 = row(d, 12);
        lv_obj_t *fb = button(r2, LV_SYMBOL_SETTINGS " format as", C_CARD, C_TEXT, 68);
        lv_obj_set_flex_grow(fb, 1);
        lv_obj_set_width(fb, 1);
        on_pick(fb, SCR_PART_SHEET, &pself, pself >= PSELF_FMT ? 0 : PSELF_FMT);
        lv_obj_t *bb = button(r2, LV_SYMBOL_SAVE " back up", C_CARD, C_TEXT, 68);
        lv_obj_set_flex_grow(bb, 1);
        lv_obj_set_width(bb, 1);
        lv_obj_add_event_cb(bb, part_backup_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *fl = button(r2, LV_SYMBOL_DRIVE " flash", C_CARD, C_TEXT, 68);
        lv_obj_set_flex_grow(fl, 1);
        lv_obj_set_width(fl, 1);
        on_tap(fl, SCR_FILES);
        pself_formats(d);   /* a quick format: only the filesystem's own structures are written */
        lv_obj_t *r4 = row(d, 12);
        lv_obj_t *rz = button(r4, LV_SYMBOL_SHUFFLE " resize", C_CARD, C_TEXT, 68);   /* smaller, or into free space */
        lv_obj_set_flex_grow(rz, 1);
        lv_obj_set_width(rz, 1);
        lv_obj_add_event_cb(rz, rs_open_cb, LV_EVENT_CLICKED, (void *)p->name);
        lv_obj_t *wb = button(r4, LV_SYMBOL_TRASH " wipe", C_CARD, C_RED, 68);
        lv_obj_set_flex_grow(wb, 1);
        lv_obj_set_width(wb, 1);
        on_pick(wb, SCR_PART_SHEET, &pself, pself == PSELF_WIPE ? 0 : PSELF_WIPE);
        if (pself == PSELF_WIPE || pself > PSELF_FMT) {
            if (part_kept(p->name))
                snprintf(t, sizeof t, LV_SYMBOL_WARNING "  %s came with the phone and its hardware needs it (firmware, settings of the maker). No system "
                         "brings it back: without it Wi-Fi, SIM or sound can stop working in every system. Back it up first.", p->name);
            else {
                int first, n = part_users(p->name, &first);
                const char *kept = kept_files_of(p->name);
                if (kept) snprintf(t, sizeof t, "Everything on %s is lost: your files from %s, kept when it was deleted.", p->name, kept);
                else if (n) snprintf(t, sizeof t, "Everything on %s is lost. It belongs to %s%s.", p->name, BOOTS[first].name,
                                n > 1 ? " and other systems" : "");
                else snprintf(t, sizeof t, "Everything on %s is lost.", p->name);
            }
            wrap_text(d, t, F_SMALL, C_RED);
            pself_slide(d, p->name);
        }
        const char *why = part_delete_why(p->name);
        if (!why) {
            lv_obj_t *db = button(r4, LV_SYMBOL_BACKSPACE " unallocate", C_CARD, C_RED, 68);
            lv_obj_set_flex_grow(db, 1);
            lv_obj_set_width(db, 1);
            on_pick(db, SCR_PART_SHEET, &pdel_open, !pdel_open);
            if (pdel_open) {   /* armed: what it breaks, then a slide */
                wrap_text(d, part_delete_warn(p->name), F_SMALL, C_AMBER);
                slide_do(slide_to(d, "slide to unallocate", C_RED), part_delete_go);
            }
        } else {
            snprintf(t, sizeof t, "it cannot be unallocated: %s", why);
            wrap_text(d, t, F_TINY, C_MUTED);
        }
        if (!pdel_open) wrap_text(d, why ? "Resize: smaller, or larger into unallocated space beside it." :
                                  "Unallocate: it goes and its space is free. Resize: a partition beside free space can take it.", F_SMALL, C_MUTED);
    }
    on_tap(button(d, "close", C_CARD2, C_TEXT, 88), SCR_PARTS);
    return s;
}
