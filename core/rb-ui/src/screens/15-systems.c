/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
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
    if (!strcmp(fs, "f2fs") && !p->name[0]) { snprintf(why, wl, "f2fs on this card: only erasing works."); return false; }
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
/* ---- Resize a partition: smaller (the rest becomes unallocated), or larger into the unallocated space right after
 * it; its files kept (ext4, f2fs) or formatted. rb-do.sh resize-part does it (the table is saved first). ---- */
#define RS_STEP (64ull << 20)
static int rs_steps = -1, rs_fs;   /* rs_steps: the new size in 64 MiB steps (-1: its current size) */
static bool rs_keep = true;
static lv_obj_t *rs_lbl;
static uint64_t rs_free_after(int i) {
    const rb_dpart *p = &DK.part[i];
    if (i + 1 < DK.nparts && DK.part[i + 1].gap && DK.part[i + 1].disk == p->disk) return DK.part[i + 1].bytes;
    return 0;
}
static const char *rs_why(const rb_dpart *p) {
    if (!strcmp(p->name, "cache")) return "it holds RobustBoot's systems list and settings";
    if (!strcmp(p->name, "boot") || !strcmp(p->name, "recovery")) return "it holds RobustBoot";
    if (rb_hidden(p->name)) return "it is critical";
    char w[48], kl[400];
    snprintf(w, sizeof w, " %s ", p->name);
    snprintf(kl, sizeof kl, " %s ", rb_get("keep", ""));
    if (strstr(kl, w)) return "it holds firmware the phone needs to run";
    /* an ordinary SD card or USB drive (MBR: no names) goes by its device; the phone's own disk never does */
    if (!p->name[0] && !strcmp(DK.disk[p->disk].label, "Internal eMMC")) return "it has no name in the table";
    return NULL;
}
static void rs_text(const rb_dpart *p, uint64_t nb) {
    char a[32], b[32], c[32], t[200];
    rb_human_size(p->bytes, a, sizeof a);
    rb_human_size(nb, b, sizeof b);
    if (nb == p->bytes) snprintf(t, sizeof t, "%s (as it is)", a);
    else if (nb < p->bytes) { rb_human_size(p->bytes - nb, c, sizeof c); snprintf(t, sizeof t, "%s " LV_SYMBOL_RIGHT " %s  " LV_SYMBOL_BULLET "  %s freed", a, b, c); }
    else { rb_human_size(nb - p->bytes, c, sizeof c); snprintf(t, sizeof t, "%s " LV_SYMBOL_RIGHT " %s  " LV_SYMBOL_BULLET "  %s added", a, b, c); }
    if (rs_lbl) lv_label_set_text(rs_lbl, t);
}
static uint64_t rs_bytes(const rb_dpart *p) { return rs_steps < 0 ? p->bytes : (uint64_t)rs_steps * RS_STEP; }
static void rs_slide(lv_event_t *e) {
    if (rs_part < 0) return;
    const rb_dpart *p = &DK.part[rs_part];
    rs_steps = lv_slider_get_value(lv_event_get_target(e));
    if ((uint64_t)rs_steps * RS_STEP > p->bytes + rs_free_after(rs_part)) rs_steps = -1;
    rs_text(p, rs_bytes(p));
}
static void rs_redraw(lv_event_t *e) { (void)e; lv_async_call(go_now, (void *)(intptr_t)SCR_PART_RESIZE); }
static void rs_go(void) {
    static char nm[48], by[32], fsn[16];
    static const char *const FS[4] = {"ext4", "f2fs", "vfat", "exfat"};
    if (rs_part < 0 || rs_part >= DK.nparts) return;
    const rb_dpart *p = &DK.part[rs_part];
    snprintf(nm, sizeof nm, "%s%s", p->name[0] ? "" : "/dev/block/", p->name[0] ? p->name : p->dev);
    snprintf(by, sizeof by, "%llu", (unsigned long long)rs_bytes(p));
    char w[160];
    snprintf(fsn, sizeof fsn, "%s", rs_keep && keep_ok(p, w, sizeof w) ? "keep" : FS[rs_fs]);
    if (!strcmp(fsn, "f2fs") && !strcmp(nm, "userdata")) snprintf(fsn, sizeof fsn, "f2fs-android");   /* Android's options */
    rs_steps = -1;
    op_run(SCR_PARTS, "resize-part", nm, by, fsn, NULL);
}
static lv_obj_t *build_part_resize(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Resize", SCR_PARTS);
    rb_disks_load(&DK, live);
    rs_lbl = NULL;
    if (rs_part < 0 || rs_part >= DK.nparts || DK.part[rs_part].gap)   /* previews: the first named partition with room after */
        for (int i = 0; i < DK.nparts; i++)
            if (!DK.part[i].gap && !rs_why(&DK.part[i])) { rs_part = i; if (rs_free_after(i)) break; }
    if (rs_part < 0) { wrap_text(card(s), "No partition to resize.", &lv_font_montserrat_24, C_MUTED); return s; }
    static int last = -2;   /* another partition: from its current size, files kept */
    if (rs_part != last) { rs_steps = -1; rs_keep = true; last = rs_part; }
    const rb_dpart *p = &DK.part[rs_part];
    char t[300], a[32];
    lv_obj_t *h = card(s);
    snprintf(t, sizeof t, "%s", p->name[0] ? p->name : p->dev);
    text(h, t, &lv_font_montserrat_36, C_TEXT);
    rb_human_size(p->bytes, a, sizeof a);
    snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  %s", a, p->fs[0] ? p->fs : "no filesystem",
             DK.disk[p->disk].label);
    wrap_text(h, t, &lv_font_montserrat_20, C_MUTED);
    const char *why = rs_why(p);
    if (why) {
        snprintf(t, sizeof t, "Not resized here: %s.", why);
        wrap_text(h, t, &lv_font_montserrat_20, C_AMBER);
        return s;
    }
    int first;
    if (part_users(p->name, &first)) {
        snprintf(t, sizeof t, "%s uses it: resize it only if that system's files fit (or after formatting it).",
                 BOOTS[first].name);
        wrap_text(h, t, &lv_font_montserrat_16, C_AMBER);
    }
    char w[160];
    bool kok = keep_ok(p, w, sizeof w);
    bool keep = rs_keep && kok;
    uint64_t fa = rs_free_after(rs_part);
    uint64_t mx = p->bytes + fa, mn = keep ? keep_min(p, true) : RS_STEP;
    if (mn > p->bytes) mn = p->bytes;
    lv_obj_t *c = card(s);
    text(c, "New size", &lv_font_montserrat_24, C_TEXT);
    rs_lbl = text(c, "", &lv_font_montserrat_28, C_TEXT);
    int smin = (int)((mn + RS_STEP - 1) / RS_STEP), smax = (int)(mx / RS_STEP);
    if (smax > smin) {
        lv_obj_t *sl = lv_slider_create(c);
        lv_obj_set_width(sl, LV_PCT(94));
        lv_obj_set_height(sl, 18);
        lv_slider_set_range(sl, smin, smax);
        lv_slider_set_value(sl, rs_steps < 0 ? (int)(p->bytes / RS_STEP) : rs_steps, LV_ANIM_OFF);
        lv_obj_add_event_cb(sl, rs_slide, LV_EVENT_VALUE_CHANGED, NULL);
    }
    rs_text(p, rs_bytes(p));
    rb_human_size(fa, a, sizeof a);
    snprintf(t, sizeof t, fa ? "Smaller frees space after it; larger takes the %s unallocated right after it." :
             "Smaller frees space after it. Larger needs unallocated space right after it (there is none).", a);
    wrap_text(c, t, &lv_font_montserrat_16, C_MUTED);
    lv_obj_t *k = card(s);
    if (kok) {
        lv_obj_t *r = flag_switch(k, "Keep its files", w, &rs_keep);
        lv_obj_add_event_cb(lv_obj_get_child(r, -1), rs_redraw, LV_EVENT_VALUE_CHANGED, NULL);
    } else {
        snprintf(t, sizeof t, "%s: its files cannot be kept; it is formatted.", p->fs[0] ? p->fs : "No filesystem");
        wrap_text(k, t, &lv_font_montserrat_20, C_AMBER);
    }
    if (!keep) {
        static const char *const FSL[4] = {"ext4", "f2fs", "FAT32", "exFAT"};
        if (rs_fs == 0 && (!strcmp(p->fs, "vfat") || !strcmp(p->fs, "exfat")))   /* as it was, by default */
            rs_fs = !strcmp(p->fs, "vfat") ? 2 : 3;
        lv_obj_t *fr = row(k, 10);
        for (int i = 0; i < 4; i++) {
            lv_obj_t *b = button(fr, FSL[i], i == rs_fs ? C_ACCENT : C_CARD2, i == rs_fs ? 0xffffff : C_TEXT, 56);
            lv_obj_set_flex_grow(b, 1);
            on_pick(b, SCR_PART_RESIZE, &rs_fs, i);
        }
        wrap_text(k, "Everything in it is lost.", &lv_font_montserrat_20, C_RED);
    }
    slide_do(slide_to(s, "Slide to resize"), rs_go);
    return s;
}

static bool shrink_keeps(void) {
    char w[160];
    return shrink_part >= 0 && shrink_part < DK.nparts && shrink_keep && keep_ok(&DK.part[shrink_part], w, sizeof w);
}
static int sl_edit = -1;                       /* slot being edited (nsl: a new one) */
static bi_slot ST;                             /* the slot editor's copy */

static const char *pname(const rb_dpart *p) { return p->name[0] ? p->name : p->dev; }
/* A partition's name, and when it is a mounted storage with files, which and how much: "storage (SD card, 2.1 GiB
 * of files)". Used wherever a partition is about to be erased, so a card full of photos is never just "storage". */
static const char *pname_files(const rb_dpart *p) {
    static char out[4][120];
    static int k;
    char *o = out[k++ & 3];
    snprintf(o, 120, "%s", pname(p));
    if (!live || p->gap) return o;
    char mp[256];
    struct statvfs v;
    if (!rb_dev_mount(p->dev, mp, sizeof mp) || statvfs(mp, &v)) return o;
    uint64_t used = (uint64_t)(v.f_blocks - v.f_bfree) * v.f_frsize;
    if (used < (1ull << 20)) return o;
    char a[32];
    rb_human_size(used, a, sizeof a);
    const char *what = "files";
    for (int i = 0; i < nstor; i++) if (!strcmp(STOR[i].path, mp)) what = STOR[i].name;
    snprintf(o, 120, "%s (%s, %s of files)", pname(p), what, a);
    return o;
}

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
/* The package being installed is on this partition, and taking room from it would erase it (its files cannot be kept
 * there: FAT, exFAT, encrypted). rb-do.sh refuses such a plan as well. */
static bool keep_ok(const rb_dpart *p, char *why, int wl);
static bool holds_pkg(const rb_dpart *p) {
    char w[160];
    if (!live || p->gap || keep_ok(p, w, sizeof w)) return false;
    const rb_entry *e = chosen("zip");
    if (!e || !cwd[0]) return false;
    char mp[256];
    if (!rb_dev_mount(p->dev, mp, sizeof mp)) return false;
    size_t n = strlen(mp);
    return !strncmp(cwd, mp, n) && (cwd[n] == '/' || !cwd[n]);
}
static const char *part_mnt(const rb_dpart *p) {
    static char m[64];
    m[0] = 0;
    char by[128];
    if (!live) {   /* previews: what the phone reported */
        snprintf(by, sizeof by, "fs_%s", p->name);
        const char *v = rb_get(by, NULL);
        if (v && sscanf(v, "%*[^|]|%*[^|]|%63[^|]", m) != 1) m[0] = 0;
    } else if (!rb_dev_mount(p->dev, m, sizeof m)) m[0] = 0;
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
/* A partition of an SD card or USB drive: the same jobs as the phone's own partitions have. It has no name in the
 * model's list, so rb-do.sh gets its device. (rs_part: the partition, as for its Resize screen) */
static int cp_fmt;   /* a format was chosen: FS + 1, waiting for its slide */
static const char *const CP_FS[4] = {"vfat", "exfat", "ext4", "f2fs"}, *const CP_FSL[4] = {"FAT32", "exFAT", "ext4", "f2fs"};
static const char *cp_dev(void) {
    static char d[40];
    snprintf(d, sizeof d, "/dev/block/%s", DK.part[rs_part].dev);
    return d;
}
static void cp_cb(lv_event_t *e) {
    if (rs_part < 0 || rs_part >= DK.nparts) return;
    const char *cmd = lv_event_get_user_data(e);
    cp_fmt = 0;
    if (!strcmp(cmd, "mount")) op_run(SCR_PARTS, "mount-storage", !strncmp(DK.part[rs_part].dev, "sd", 2) ? "usb" : "sd", NULL);
    else op_run(SCR_PARTS, cmd, cp_dev(), NULL);
}
static void cp_format_go(void) {
    if (rs_part < 0 || rs_part >= DK.nparts || cp_fmt < 1) return;
    int k = cp_fmt - 1;
    cp_fmt = 0;
    op_run(SCR_PARTS, "format", cp_dev(), CP_FS[k], NULL);
}
static void cp_action(lv_obj_t *r, const char *label, const char *cmd) {
    lv_obj_t *b = button(r, label, C_CARD, C_TEXT, 68);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_width(b, 1);
    lv_obj_add_event_cb(b, cp_cb, LV_EVENT_CLICKED, (void *)cmd);
}
static lv_obj_t *build_parts(void);
static lv_obj_t *build_card_part(void) {
    lv_obj_t *s = build_parts();
    if (rs_part < 0 || rs_part >= DK.nparts || DK.part[rs_part].gap)   /* previews: the first of another disk */
        for (int i = 0; i < DK.nparts; i++) if (!DK.part[i].gap && model_part(DK.part[i].name) < 0 && !rb_hidden(DK.part[i].name)) { rs_part = i; break; }
    if (rs_part < 0 || rs_part >= DK.nparts) return s;
    static int last = -1;   /* another partition: no format chosen */
    if (rs_part != last) { cp_fmt = 0; last = rs_part; }
    const rb_dpart *p = &DK.part[rs_part];
    const char *mp = part_mnt(p);
    char t[300], a[32];
    lv_obj_t *d = sheet_over(s, SCR_PARTS);
    lv_obj_t *h = row(d, 14);
    text(h, LV_SYMBOL_SD_CARD, &lv_font_montserrat_36, C_ACCENT);
    text(h, p->name[0] ? p->name : DK.disk[p->disk].label, &lv_font_montserrat_36, C_TEXT);
    rb_human_size(p->bytes, a, sizeof a);
    snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  %s  " LV_SYMBOL_BULLET "  %s", a, p->dev,
             p->fs[0] ? p->fs : "no filesystem", mp[0] ? mp : "not mounted");
    wrap_text(d, t, &lv_font_montserrat_20, C_MUTED);
    if (p->fs[0]) {
        lv_obj_t *r1 = row(d, 12);
        cp_action(r1, mp[0] ? LV_SYMBOL_EJECT " Unmount" : LV_SYMBOL_DOWNLOAD " Mount", mp[0] ? "unmount" : "mount");
        cp_action(r1, LV_SYMBOL_REFRESH " Repair", "repair");
        if (!strcmp(p->fs, "ext4") || !strcmp(p->fs, "f2fs")) cp_action(r1, LV_SYMBOL_SHUFFLE " Fill", "grow");
    }
    on_tap(button(d, LV_SYMBOL_SHUFFLE "  Resize", C_CARD, C_TEXT, 68), SCR_PART_RESIZE);
    text(d, LV_SYMBOL_SETTINGS "  Format as", &lv_font_montserrat_24, C_TEXT);
    lv_obj_t *r = row(d, 10);
    for (int k = 0; k < 4; k++) {
        bool on = cp_fmt == k + 1;
        lv_obj_t *b = small_button(r, CP_FSL[k], on ? C_TEXT : C_ACCENT);
        if (on) { lv_obj_set_style_border_width(b, 3, 0); lv_obj_set_style_border_color(b, lv_color_hex(C_ACCENT), 0); }
        lv_obj_set_flex_grow(b, 1);
        on_pick(b, SCR_CARD_PART, &cp_fmt, on ? 0 : k + 1);
    }
    wrap_text(d, "FAT32 and exFAT: for phones and computers (FAT32: files up to 4 GB). ext4 and f2fs: Linux and Android only.",
              &lv_font_montserrat_16, C_MUTED);
    if (cp_fmt) {
        snprintf(t, sizeof t, "Everything on it is lost: %s.", pname_files(p));
        wrap_text(d, t, &lv_font_montserrat_20, C_RED);
        snprintf(t, sizeof t, "Slide to format as %s", CP_FSL[cp_fmt - 1]);
        slide_do(slide_to(d, t), cp_format_go);
    }
    on_tap(button(d, "Close", C_CARD, C_MUTED, 68), SCR_PARTS);
    return s;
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
            const char *mp = p->gap ? "" : part_mnt(p);
            if (mp[0]) {
                char ml[80];
                snprintf(ml, sizeof ml, "on %s", mp);
                lv_obj_t *mw = text(b, ml, &lv_font_montserrat_16, C_ACCENT);
                lv_label_set_long_mode(mw, LV_LABEL_LONG_DOT);
                lv_obj_set_width(mw, tw - 26);
            }
            int mi = p->gap ? -1 : model_part(p->name);
            if (mi >= 0) on_pick(b, SCR_PART_SHEET, &sel_part, mi);
            else if (!p->gap) on_pick(b, SCR_CARD_PART, &rs_part, i);   /* another disk's: SD card, USB drive */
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
            lv_obj_t *c = box(dr, C_CARD2, R_IN);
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
    int nlog = 0;
    for (int i = 0; i < nzw; i++) nlog += ZW[i].logical;
    int off = 0;
    for (int i = 0; i < nzw; i++) off += ZW[i].logical && zw_off[i];
    if (nlog > 1 && off && !multiboot)
        wrap_text(c, LV_SYMBOL_WARNING "  The zip builds the whole system layout anew: what you leave out is copied aside first and put "
                  "back after. Parts of two ROMs seldom start together.", &lv_font_montserrat_20, C_AMBER);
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
        text(hr, w->name, &lv_font_montserrat_24, zw_off[i] ? C_MUTED : C_TEXT);
        spacer(hr);
        rb_human_size(w->bytes, a, sizeof a);
        text(hr, w->bytes ? a : "", &lv_font_montserrat_20, C_MUTED);
        bool is_boot = !w->logical && !strcmp(w->part, "boot");
        if (w->never) snprintf(t, sizeof t, "Never written: RobustBoot stays the recovery");
        else if (zw_off[i]) snprintf(t, sizeof t, w->logical ? "The one there now is kept" : "Skipped");
        else if (multiboot && w->logical)
            snprintf(t, sizeof t, sys_slot >= 0 ? "Inside rb-%s-system, its own super (%s)" :
                     "No system partition planned yet", lab, sys_slot >= 0 ? DK.disk[SL[sys_slot].disk].label : "");
        else if (multiboot && is_boot) snprintf(t, sizeof t, "Kept as a file for the boot menu (the boot partition is "
                                                "not touched)");
        else if (multiboot) snprintf(t, sizeof t, "Not written: %s belongs to the system in boot", w->part);
        else if (w->logical) snprintf(t, sizeof t, "Inside super, replacing %s%s %s", target ? target->name : "its",
                                      target ? "'s" : "", w->name);
        else if (is_boot && rb_in_boot()) snprintf(t, sizeof t, "Into the boot menu as %s%s boot image; RobustBoot "
                                                   "stays in boot", target ? target->name : "its", target ? "'s" : "");
        else {
            const char *to = w->part;   /* the overlay onto the target's own partitions (fit card) */
            for (int m = 0; m < IP.nmap; m++) if (!strcmp(IP.mfrom[m], w->part)) to = IP.mto[m];
            if (IP.zk == ZK_UT && w->files) to = !strcmp(w->part, "system") ? IP.sys : IP.data;
            if (!to[0]) to = "a new";
            bool um = false;
            for (int m = 0; m < IP.nunm; m++) um |= !strcmp(IP.unm[m], w->part);
            if (IP.repart && !is_boot) snprintf(t, sizeof t, "Into %s%s remade partitions", target ? target->name : "its",
                                                    target ? "'s" : "");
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
    P->replace = !zk_updates(P->zk, target);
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
        else if (IP.zk == ZK_ANDROID && zk_same(IP.zk, b->kind) && rom_vs(inst_target) != ROM_SAME)
            snprintf(sub, sizeof sub, rom_vs(inst_target) == ROM_OLDER
                     ? "This zip's Android is older than %s's: it does not start with the newer one's data."
                     : "Another ROM than %s: it seldom starts with that one's data.", b->name);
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
