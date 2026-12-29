/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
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
        if (!STOR[k].mounted || !strcmp(STOR[k].kind, "data")) continue;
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
static void plan_from_entry(void) {   /* the name and the plan, from the chosen zip (ENT[sel_entry]) */
    char how[200];
    uint64_t sys = 0;
    zip_need(how, sizeof how, &sys);
    int zk = zip_kind(sys);
    const char *os = zip_os(zk);
    if (zk == ZK_LINUX && strcmp(os, zk_name(zk))) snprintf(bi_name, sizeof bi_name, "%s", os);   /* it says its name itself */
    else if (side_chosen()) {   /* adb does not tell the file's name: the ROM's own ("lineage_ugg"), else what it is */
        char rom[64];
        int sdk;
        zip_rom(rom, sizeof rom, &sdk);
        rom[strcspn(rom, "_")] = 0;
        if (rom[0]) name_from_file(rom, zk, bi_name, sizeof bi_name);
        else if (zk_android(zk)) {   /* only its version, from the API level */
            static const char *const V[] = {"7.0", "7.1", "8.0", "8.1", "9", "10", "11", "12", "12.1"};
            if (sdk >= 24 && sdk <= 32) snprintf(bi_name, sizeof bi_name, "Android %s", V[sdk - 24]);
            else if (sdk > 32) snprintf(bi_name, sizeof bi_name, "Android %d", sdk - 20);
            else snprintf(bi_name, sizeof bi_name, "Android");
        } else snprintf(bi_name, sizeof bi_name, "%s", zk_name(zk));
    } else name_from_file(ENT[sel_entry].name, zk, bi_name, sizeof bi_name);
    add_force = -2;
    add_data_gib = 0;
    nsl = 0;   /* its room: worked out by the screen that shows it (new_plan_anywhere) */
    shrink_part = -1;
    don_reset();
    plan_from_zip_done = false;
}
static void add_select(int i) {
    if (i < 0 || i >= npk) return;
    cwd_stor = PK[i].stor;
    snprintf(cwd, sizeof cwd, "%s", PK[i].dir);
    open_stor = open_entry = -1;
    nent = rb_dir_list(cwd, ENT, RB_MAX_ENTRIES);
    sel_entry = -1;
    for (int k = 0; k < nent; k++) if (!strcmp(ENT[k].name, PK[i].name)) sel_entry = k;
    plan_from_entry();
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
    inst_asked = false;
    inst_into = INTO_UNSET;   /* where it goes is worked out again, and the queue starts empty */
    nq = 0;
    plan_from_entry();
}
static void add_pick(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    bool more = add_queue_mode;
    if (add_queue_mode) {   /* one more zip for the queue */
        add_queue_mode = false;
        if (i >= 0 && i < npk && nq < QMAX) {
            snprintf(QZ[nq], sizeof QZ[0], "%s/%s", PK[i].dir, PK[i].name);
            if (!strpbrk(QZ[nq], "'|")) nq++;
        }
    } else add_select(i);
    lv_async_call(go_now, (void *)(intptr_t)(more ? SCR_INSTALL : SCR_WHERE));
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
/* Something to add to a system: an installer that is neither a whole system nor a plugin for RobustBoot. Read once per file */
static bool pk_adds(int i) {
    static struct { char path[300]; uint64_t size; bool adds; } S[32];
    static int ns;
    char path[300], cmd[700], l[300];
    if (!live) return true;
    snprintf(path, sizeof path, "%s/%s", PK[i].dir, PK[i].name);
    if (strchr(path, '\'')) return true;
    for (int k = 0; k < ns; k++) if (S[k].size == PK[i].size && !strcmp(S[k].path, path)) return S[k].adds;
    bool inst = false, whole = false;
    snprintf(cmd, sizeof cmd, "unzip -l '%s' 2>/dev/null | awk '$1 ~ /^[0-9]+$/ && NF > 3 {print $4}'", path);
    FILE *f = popen(cmd, "r");
    while (f && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        inst |= !strcmp(l, "META-INF/com/google/android/update-binary");
        whole |= !strcmp(l, "dynamic_partitions_op_list") || !strncmp(l, "system.transfer.list", 20) || !strncmp(l, "system.new.dat", 14) ||
                 !strcmp(l, "payload.bin") || !strcmp(l, "addon.prop") || !strcmp(l, "rootfs.img") || !strncmp(l, "rootfs.img.", 11);
    }
    if (f) pclose(f);
    int k = ns < 32 ? ns++ : 0;
    snprintf(S[k].path, sizeof S[k].path, "%s", path);
    S[k].size = PK[i].size;
    return S[k].adds = inst && !whole;
}
static lv_obj_t *build_add(void) {
    bool q = add_queue_mode && zip_chosen_now();
    lv_obj_t *s = scroll_screen(q ? "add a zip" : "install", q ? SCR_INSTALL : add_back);
    if (!rb_in_boot()) { multiboot_gate(s); return s; }
    lv_obj_t *c = card(s);
    text(c, q ? "which zip after it?" : "which system?", F_BIG, C_TEXT);
    wrap_text(c, q ? "It runs after the system's zip, into the same partitions: GApps and other additions."
                   : "Its install package: an Android or Sailfish OS zip, or Ubuntu Touch's files (all in one folder).",
              F_SMALL, C_MUTED);
    add_scan();
    char t[200], a[32];
    int shown = 0;
    for (int i = 0; i < npk; i++) {
        if (q && sel_entry >= 0 && !strcmp(PK[i].name, ENT[sel_entry].name) && PK[i].size == ENT[sel_entry].size) continue;   /* the zip it comes after */
        if (q && !pk_adds(i)) continue;
        shown++;
        lv_obj_t *r = list_row(row(c, 18));
        text(r, LV_SYMBOL_FILE, F_ROW, C_ACCENT);
        lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        lv_obj_t *n = text(col, PK[i].name, F_ROW, C_TEXT);
        lv_label_set_long_mode(n, LV_LABEL_LONG_DOT);
        lv_obj_set_width(n, LV_PCT(100));
        rb_human_size(PK[i].size, a, sizeof a);
        snprintf(t, sizeof t, "%s, %s", a, PK[i].dir);
        text(col, t, F_TINY, C_MUTED);
        lv_obj_set_clickable(r, true);
        lv_obj_add_event_cb(r, add_pick, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    if (!shown) wrap_text(c, live ? "None found on the storages. Copy one there, or send it from a computer."
                                : "The packages on internal storage, SD card and USB are listed here.",
                        F_SMALL, C_MUTED);
    if (q) {
        lv_obj_t *cb = button(s, "cancel", C_CARD, C_MUTED, 72);
        lv_obj_add_event_cb(cb, add_cancel_cb, LV_EVENT_CLICKED, NULL);
        return s;
    }
    lv_obj_t *br = row(s, 12);
    lv_obj_t *fb = button(br, LV_SYMBOL_DIRECTORY "  browse files", C_CARD, C_TEXT, 72);
    lv_obj_set_flex_grow(fb, 1);
    on_tap(fb, SCR_FILES);
    lv_obj_t *pb = button(br, LV_SYMBOL_USB "  from a computer", C_CARD, C_TEXT, 72);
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
    lv_obj_t *s = scroll_screen("new system", SCR_INSTALL);
    load_boots();
    rb_disks_load(&DK, live);
    char t[260], how[200], a[32];
    uint64_t need = zip_need(how, sizeof how, NULL);
    if (!need) return s;
    lv_obj_t *nh = card(s);
    snprintf(t, sizeof t, "which disk for %s?", bi_name);
    text(nh, t, F_BIG, C_TEXT);
    wrap_text(nh, how, F_SMALL, C_MUTED);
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
        snprintf(t, sizeof t, "%s, %s", DK.disk[k].label, a);
        text(c, t, F_ROW, C_TEXT);
        int over = 0;   /* room is not all: each new partition needs a name in the disk's table */
        if (ok && DK.disk[k].entries) {
            over = g.n - DK.disk[k].entries;
            for (int i = 0; i < DK.nparts; i++) over += DK.part[i].disk == k && !DK.part[i].gap;
        }
        nsl = 0; shrink_part = -1;   /* drawn as it is */
        disk_map(c, k, false);
        if (!ok) snprintf(t, sizeof t, LV_SYMBOL_WARNING "  no one partition gives enough: take room from several "
                                     "(next step)");
        else if (over > 0) snprintf(t, sizeof t, LV_SYMBOL_WARNING "  enough space, but its partition table is full: tap a partition to give up (next step)");
        else if (g.shrink < 0) snprintf(t, sizeof t, LV_SYMBOL_OK "  fits in its free space");
        else snprintf(t, sizeof t, LV_SYMBOL_WARNING "  fits if %d GiB is taken from %s (next step)", g.shrink_gib,
                      pname(&DK.part[g.shrink]));
        wrap_text(c, t, F_SMALL, ok && over <= 0 && g.shrink < 0 ? C_GREEN : C_AMBER);
        {
            lv_obj_t *b = button(c, k == keep_disk ? "use this disk  " LV_SYMBOL_RIGHT : "use this disk", k == keep_disk ?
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
/* a Linux on one partition: its image is the fixed part, the slider moves what is left for files in the same partition */
static bool room_one(void) { return nsl == 1 && SL[0].role == R_ROOT && SL[0].src < 0 && zip_kind(0) == ZK_LINUX; }
static void room_total_cb(lv_event_t *e) {
    int v = lv_slider_get_value(lv_event_get_target(e));
    char t[64];
    snprintf(t, sizeof t, "%d GiB", v);
    if (room_size_lbl) lv_label_set_text(room_size_lbl, t);
    if (lv_event_get_code(e) != LV_EVENT_RELEASED) return;
    add_data_gib = v - room_sys_gib;
    if (don_manual) {   /* the chosen partitions stay: only the size changes */
        for (int i = 0; i < nsl; i++)
            if (room_one()) SL[i].gib = v;
            else if (SL[i].src < 0 && (SL[i].role == R_DATA || SL[i].role == R_HOME)) { SL[i].gib = add_data_gib; break; }
    } else add_replan();
    lv_async_call(go_now, (void *)(intptr_t)SCR_ADD_ROOM);
}
static lv_obj_t *build_add_room(void) {
    add_preview_pick();
    lv_obj_t *s = scroll_screen("install", SCR_INSTALL);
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
        else if (holds_pkg(p)) snprintf(msg, sizeof msg, "%s holds the package being installed, and its files cannot be "
                                        "kept (%s): move the package to another storage first (Files)", pname(p),
                                        p->fs[0] ? p->fs : "no filesystem");
        else {
            if (!don_manual) { shrink_part = -1; nxd = 0; don_manual = true; }
            shrink_keep = 1;
            if (don_max_gib(bi_part) < 1) snprintf(msg, sizeof msg, "%s has less than 1 GiB to give", pname(p));
            else if (shrink_part < 0) shrink_part = bi_part;
            else if (nxd < MAX_XDON) xdon[nxd++] = bi_part;
            else snprintf(msg, sizeof msg, "at most %d partitions", MAX_XDON + 1);
        }
    }
    bi_part = -1;
    if (don_manual) don_layout(bi_disk);

    lv_obj_t *mc = card(s);
    snprintf(t, sizeof t, "room for %s on the %s", bi_name, DK.disk[bi_disk].label);
    wrap_text(mc, t, F_BIG, C_TEXT);
    lv_obj_t *hint = row(mc, 12);
    text(hint, LV_SYMBOL_DOWN, F_ROW, C_ACCENT);
    lv_obj_t *ht = wrap_text(hint, "tap a partition below to take room from it", F_SMALL, C_ACCENT);
    lv_obj_set_flex_grow(ht, 1);
    lv_obj_set_width(ht, 1);
    {
        int ks = nsl, kp = shrink_part, kx = nxd;
        bool km = don_manual;
        text(mc, "now", F_SMALL, C_MUTED);
        nsl = 0; shrink_part = -1; nxd = 0; don_manual = false;
        disk_map(mc, bi_disk, true);
        nsl = ks; shrink_part = kp; nxd = kx; don_manual = km;
        text(mc, "after the install", F_SMALL, C_MUTED);
        disk_map(mc, bi_disk, false);
    }
    if (msg[0]) wrap_text(mc, msg, F_SMALL, C_RED);
    msg[0] = 0;

    /* the size: available / total, one slider (its fixed part: the system; the slider moves userdata) */
    uint64_t total = 0, have = 0, fixed = 0;
    int data_slot = -1;
    bool one = room_one();
    for (int i = 0; i < nsl; i++) {
        if (SL[i].src >= 0 || SL[i].disk != bi_disk) continue;
        total += slot_bytes(&SL[i]);
        if (one) { char w[200]; uint64_t s0 = 0; data_slot = i; fixed = zip_need(w, sizeof w, &s0); }
        else if ((SL[i].role == R_DATA || SL[i].role == R_HOME) && data_slot < 0) data_slot = i;
        else fixed += slot_bytes(&SL[i]);
    }
    for (int i = 0; i < DK.nparts; i++) if (DK.part[i].disk == bi_disk) have += room_fill(i);
    lv_obj_t *zc = card(s);
    lv_obj_t *zr = row(zc, 8);
    snprintf(t, sizeof t, "size of %s", bi_name);
    text(zr, t, F_ROW, C_TEXT);
    spacer(zr);
    rb_human_size(total, a, sizeof a);
    room_size_lbl = text(zr, a, F_ROW, C_ACCENT);
    room_sys_gib = (int)((fixed + (1ull << 30) - 1) >> 30);
    if (data_slot >= 0) {
        int keep_force = add_force, keep_nsl = nsl, keep_shrink = shrink_part, keep_gib = shrink_gib;
        bi_slot keep_sl[sizeof SL / sizeof SL[0]];
        memcpy(keep_sl, SL, sizeof keep_sl);
        int dmax = don_manual ? room_data_max_manual(data_slot) - (one ? room_sys_gib : 0) : room_data_max();
        add_force = keep_force; nsl = keep_nsl; shrink_part = keep_shrink; shrink_gib = keep_gib;
        memcpy(SL, keep_sl, sizeof keep_sl);
        if (don_manual) don_layout(bi_disk);
        int lo = room_sys_gib + 2, hi = room_sys_gib + (dmax > 2 ? dmax : 2), now = (one ? 0 : room_sys_gib) + SL[data_slot].gib;
        if (hi > lo) {
            lv_obj_t *sl_ = slider(zc);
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
    uint64_t freeb = 0, could = 0;   /* not enough: all there is, not only the part the planned pieces would fill */
    for (int i = 0; i < DK.nparts; i++) {
        if (DK.part[i].disk != bi_disk) continue;
        if (DK.part[i].gap) { freeb += ok ? room_fill(i) : DK.part[i].bytes; could += DK.part[i].bytes; }
        else if (don_manual && whole_set(i)) could += DK.part[i].bytes;
        else if (is_don(i)) could += (uint64_t)don_max_gib(i) << 30;
    }
    rb_human_size(ok ? (have < total ? have : total) : could, a, sizeof a);
    rb_human_size(needed, b, sizeof b);
    snprintf(t, sizeof t, "available %s / needed by the zip %s", a, b);
    text(zc, t, F_SMALL, ok ? C_GREEN : C_AMBER);
    /* where it comes from */
    if (freeb) {
        rb_human_size(freeb, a, sizeof a);
        snprintf(t, sizeof t, LV_SYMBOL_OK "  %s of free space", a);
        wrap_text(zc, t, F_SMALL, C_TEXT);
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
            snprintf(t, sizeof t, LV_SYMBOL_OK "  all %s of %s: the partition is removed, everything in it erased", a,
                     pname_files(p));
        else if (gib > 0)
            snprintf(t, sizeof t, LV_SYMBOL_OK "  %d GiB from %s (%s " LV_SYMBOL_RIGHT " %s), %s", gib,
                     kp ? pname(p) : pname_files(p), a, b, kp ? "its files kept" : "erased");
        else snprintf(t, sizeof t, "%s: not needed (up to %d GiB)", pname(p), don_max_gib(pi));
        lv_obj_t *l = wrap_text(r, t, F_SMALL, all ? C_RED : gib <= 0 ? C_MUTED : kp ? C_TEXT : C_RED);
        lv_obj_set_flex_grow(l, 1);
        lv_obj_set_width(l, 1);
        lv_obj_t *x = small_button(r, LV_SYMBOL_CLOSE, C_MUTED);
        lv_obj_add_event_cb(x, room_untake_cb, LV_EVENT_CLICKED, (void *)(intptr_t)pi);
        if (don_manual && whole_ok(pi) && whole_last(pi, false)) {   /* no system uses it: it can go entirely */
            lv_obj_t *wb = small_button(zc, xwhole[pi] ? "keep it, smaller" : "take all of it (remove it)",
                                        xwhole[pi] ? C_MUTED : C_ACCENT);
            lv_obj_add_event_cb(wb, room_whole_cb, LV_EVENT_CLICKED, (void *)(intptr_t)pi);
            if (xwhole[pi] && !all)
                wrap_text(zc, "Only with every partition after it in the table taken whole too: the phone stops "
                              "reading its table at a gap.", F_TINY, C_AMBER);
        }
    }
    if (!ok) wrap_text(zc, "Not enough: tap more partitions above to take room from them, or make it smaller.",
                       F_SMALL, C_AMBER);
    else if (don_manual) wrap_text(zc, "Tap another partition to take room from it too.", F_TINY,
                                   C_MUTED);
    int over = nsl ? entries_short(bi_disk) : 0;
    if (over) {
        snprintf(t, sizeof t, LV_SYMBOL_WARNING "  The partition table is full: %d more needed. Tap a partition above that you do not need, then \"take all of it\".", over);
        wrap_text(zc, t, F_SMALL, C_AMBER);
    }
    if (nsl && ok) on_tap(button(s, LV_SYMBOL_OK "  done", C_ACCENT, 0xffffff, 84), SCR_INSTALL);
    return s;
}
