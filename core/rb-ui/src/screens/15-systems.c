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
static const char *ROLE_HINT[R_N] = {"the OS itself (an Android super image)", "apps, settings and files",
                                     "temporary files", "encryption metadata", "the OS itself (/)",
                                     "your files (/home)", "memory overflow", "anything else"};
static const int KIND_ROLES[2][5] = {{R_SYSTEM, R_DATA, R_CACHE, R_META, R_OTHER}, {R_ROOT, R_HOME, R_SWAP, R_OTHER, -1}};
static const char *FSN[3] = {"ext4", "f2fs", "swap"};

typedef struct { int role, disk, src, act, fs, gib, zx; } bi_slot;   /* src: DK index, -1 new; act 0 format, 1 as is;
                                                                      zx: ZX[zx - 1], one more partition the zip writes */
/* An Android zip without a super partition may write more than system: vendor to "cust"... Each needs a partition of its
 * own, as big as its image (zip_need reads them). zip_sdk: the zip's Android version (API level), 0 unknown */
static struct { char part[32]; uint64_t bytes; } ZX[4];
static int nzx, zip_sdk;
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
static lv_obj_t *rs_lbl, *rs_note;
static uint64_t rs_free_after(int i) {
    const rb_dpart *p = &DK.part[i];
    if (i + 1 < DK.nparts && DK.part[i + 1].gap && DK.part[i + 1].disk == p->disk) return DK.part[i + 1].bytes;
    return 0;
}
/* The unallocated space right before it: used when what is after it is not enough. The partition then starts there and
 * its files are copied, which needs room for the copy beside the old one (rb-do.sh move_front): as much as it is large;
 * ext4 is first made as small as its files allow. */
static uint64_t rs_free_before(int i, bool keep) {
    const rb_dpart *p = &DK.part[i];
    if (i < 2 || !DK.part[i - 1].gap || DK.part[i - 1].disk != p->disk || DK.part[i - 2].disk != p->disk || !DK.part[i - 2].name[0]) return 0;
    uint64_t g = DK.part[i - 1].bytes;
    if (!keep || g >= p->bytes) return g;
    char fs[16];
    bool meta;
    uint64_t used;
    fsinfo(p, fs, sizeof fs, &meta, &used);
    return !strcmp(fs, "ext4") && used && used + used / 8 + RS_STEP <= g ? g : 0;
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
    else if (nb < p->bytes) { rb_human_size(p->bytes - nb, c, sizeof c); snprintf(t, sizeof t, "%s " LV_SYMBOL_RIGHT " %s, %s freed", a, b, c); }
    else { rb_human_size(nb - p->bytes, c, sizeof c); snprintf(t, sizeof t, "%s " LV_SYMBOL_RIGHT " %s, %s added", a, b, c); }
    if (rs_lbl) lv_label_set_text(rs_lbl, t);
    if (rs_note) lv_label_set_text(rs_note, nb <= p->bytes + rs_free_after(rs_part) ? "" : rs_keep ?
        "It moves to the start of the space before it: its files are copied there and compared first, which takes some minutes. "
        "If the phone goes off meanwhile, nothing is lost." : "It moves to the start of the space before it.");
}
static uint64_t rs_max;   /* the slider at its end: all of the room, not only whole steps */
static uint64_t rs_bytes(const rb_dpart *p) { return rs_steps < 0 ? p->bytes : (uint64_t)(rs_steps + 1) * RS_STEP > rs_max ? rs_max : (uint64_t)rs_steps * RS_STEP; }
static void rs_slide(lv_event_t *e) {
    if (rs_part < 0) return;
    const rb_dpart *p = &DK.part[rs_part];
    rs_steps = lv_slider_get_value(lv_event_get_target(e));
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
    status_bar(s, "resize", SCR_PARTS);
    rb_disks_load(&DK, live);
    rs_lbl = rs_note = NULL;
    if (rs_part < 0 || rs_part >= DK.nparts || DK.part[rs_part].gap)   /* previews: the first named partition with room after */
        for (int i = 0; i < DK.nparts; i++)
            if (!DK.part[i].gap && !rs_why(&DK.part[i])) { rs_part = i; if (rs_free_after(i)) break; }
    if (rs_part < 0) { wrap_text(card(s), "No partition to resize.", F_ROW, C_MUTED); return s; }
    static int last = -2;   /* another partition: from its current size, files kept */
    if (rs_part != last) { rs_steps = -1; rs_keep = true; last = rs_part; }
    const rb_dpart *p = &DK.part[rs_part];
    char t[300], a[32];
    lv_obj_t *h = card(s);
    snprintf(t, sizeof t, "%s", p->name[0] ? p->name : p->dev);
    text(h, t, F_HEAD, C_TEXT);
    rb_human_size(p->bytes, a, sizeof a);
    snprintf(t, sizeof t, "%s, %s, %s", a, p->fs[0] ? p->fs : "no filesystem",
             DK.disk[p->disk].label);
    wrap_text(h, t, F_SMALL, C_MUTED);
    const char *why = rs_why(p);
    if (why) {
        snprintf(t, sizeof t, "Not resized here: %s.", why);
        wrap_text(h, t, F_SMALL, C_AMBER);
        return s;
    }
    int first;
    if (part_users(p->name, &first)) {
        snprintf(t, sizeof t, "%s uses it.",
                 BOOTS[first].name);
        wrap_text(h, t, F_TINY, C_AMBER);
    }
    char w[160];
    bool kok = keep_ok(p, w, sizeof w);
    bool keep = rs_keep && kok;
    uint64_t fa = rs_free_after(rs_part), fb = rs_free_before(rs_part, keep), fb0 = rs_free_before(rs_part, false);
    uint64_t mx = p->bytes + fa + fb, mn = keep ? keep_min(p, true) : RS_STEP;
    if (mn > p->bytes) mn = p->bytes;
    lv_obj_t *c = card(s);
    text(c, "new size", F_ROW, C_TEXT);
    rs_lbl = text(c, "", F_BIG, C_TEXT);
    int smin = (int)((mn + RS_STEP - 1) / RS_STEP), smax = (int)(mx / RS_STEP);
    if (smax > smin) {
        lv_obj_t *sl = slider(c);
        lv_obj_set_width(sl, LV_PCT(96));
        lv_slider_set_range(sl, smin, smax);
        lv_slider_set_value(sl, rs_steps < 0 ? (int)(p->bytes / RS_STEP) : rs_steps, LV_ANIM_OFF);
        lv_obj_add_event_cb(sl, rs_slide, LV_EVENT_VALUE_CHANGED, NULL);
    }
    if (rs_steps > smax) rs_steps = smax;
    rs_max = mx;
    char bf[32];
    rb_human_size(fa, a, sizeof a);
    rb_human_size(fb0, bf, sizeof bf);
    if (fa + fb0) snprintf(t, sizeof t, "Unallocated beside it: %s before, %s after. Slide right to take it, left to free some of this one.", fb0 ? bf : "nothing", fa ? a : "nothing");
    else snprintf(t, sizeof t, "Nothing unallocated beside it, so it can only be made smaller. To make it larger, first tap "
                  "the partition next to it and unallocate that one.");
    wrap_text(c, t, F_SMALL, C_MUTED);
    if (fb0 && !fb) wrap_text(c, "The space before it is too small to copy its files into: it can be used only when it is formatted.", F_SMALL, C_AMBER);
    rs_note = wrap_text(c, " ", F_SMALL, C_AMBER);
    rs_text(p, rs_bytes(p));
    lv_obj_t *k = card(s);
    if (kok) {
        lv_obj_t *r = flag_switch(k, "keep its files", w, &rs_keep);
        lv_obj_add_event_cb(lv_obj_get_child(r, -1), rs_redraw, LV_EVENT_VALUE_CHANGED, NULL);
    } else {
        snprintf(t, sizeof t, "%s: its files cannot be kept; it is formatted.", p->fs[0] ? p->fs : "no filesystem");
        wrap_text(k, t, F_SMALL, C_AMBER);
    }
    if (!keep) {
        static const char *const FSL[4] = {"ext4", "f2fs", "FAT32", "exFAT"};
        if (rs_fs == 0 && (!strcmp(p->fs, "vfat") || !strcmp(p->fs, "exfat")))   /* as it was, by default */
            rs_fs = !strcmp(p->fs, "vfat") ? 2 : 3;
        lv_obj_t *fr = seg_box(k);
        for (int i = 0; i < 4; i++) on_pick(seg_item_as_is(fr, FSL[i], i == rs_fs), SCR_PART_RESIZE, &rs_fs, i);
        wrap_text(k, "Everything in it is lost.", F_SMALL, C_RED);
    }
    slide_do(slide_to(s, "slide to resize", keep ? C_ACCENT : C_RED), rs_go);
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
            if (M->parts[i].cls == RB_PART_PROTECTED) return "bootloader and firmware: locked by the guard";
            if (M->parts[i].cls == RB_PART_IDENTITY) return "identity (IMEI, calibration, keys): locked";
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
static uint64_t slot_bytes(const bi_slot *s);
static uint64_t disk_planned(int k, int skip) {
    uint64_t u = 0;
    for (int i = 0; i < nsl; i++) if (i != skip && SL[i].src < 0 && SL[i].disk == k) u += slot_bytes(&SL[i]);
    return u;
}
static uint64_t disk_left(int k, int skip) {
    uint64_t f = disk_free(k), u = disk_planned(k, skip);
    return f > u ? f - u : 0;
}
static uint64_t meta_bytes(void);
static uint64_t slot_bytes(const bi_slot *s) {
    if (s->src < 0 && s->role == R_META && s->gib == 0) return meta_bytes();   /* metadata: MiB, not GiB */
    if (s->src < 0 && s->zx > 0 && s->zx <= nzx) return ZX[s->zx - 1].bytes;
    if (s->src < 0) return (uint64_t)s->gib << 30;
    return s->src < DK.nparts ? DK.part[s->src].bytes : 0;
}
static int slot_of_part(int idx) {
    for (int i = 0; i < nsl; i++) if (SL[i].src == idx) return i;
    return -1;
}
static const char *slot_role(const bi_slot *s) { return s->zx > 0 && s->zx <= nzx ? ZX[s->zx - 1].part : ROLE[s->role]; }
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
    if (s->src < 0) snprintf(out, len, "new %s %s on the %s", a, slot_super(s) ? "(super)" : s->zx ? "" : FSN[s->fs],
                             DK.disk[s->disk].label);
    else if (s->act == 1) snprintf(out, len, "%s (%s) as it is", pname(&DK.part[s->src]), a);
    else if (slot_super(s)) snprintf(out, len, "%s (%s), erased for super", pname(&DK.part[s->src]), a);
    else snprintf(out, len, "%s (%s), formatted %s", pname(&DK.part[s->src]), a, FSN[s->fs]);
}

static void bi_where(char *out, int len) {
    if (!nsl) { snprintf(out, len, "no partitions planned yet"); return; }
    out[0] = 0;
    char a[32];
    for (int i = 0; i < nsl; i++) {
        rb_human_size(slot_bytes(&SL[i]), a, sizeof a);
        size_t l = strlen(out);
        snprintf(out + l, len - l, "%s%s %s", i ? ", " : "", slot_role(&SL[i]), a);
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
    status_bar(s, "name", SCR_INSTALL);
    lv_obj_t *c = card(s);
    text(c, "name in the boot menu", F_ROW, C_TEXT);
    bi_name_ta = field(c);
    lv_obj_set_size(bi_name_ta, LV_PCT(100), 96);
    lv_textarea_set_one_line(bi_name_ta, true);
    lv_textarea_set_max_length(bi_name_ta, sizeof bi_name - 1);
    lv_textarea_set_text(bi_name_ta, bi_name);
    wrap_text(c, "Any name: it is only what the menu shows.", F_SMALL, C_MUTED);
    lv_obj_t *ok = button(s, LV_SYMBOL_OK "  done", C_ACCENT, 0xffffff, 76);
    lv_obj_add_event_cb(ok, bi_name_ok, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(bi_name_ta, bi_name_ok, LV_EVENT_READY, NULL);
    keyboard(s, bi_name_ta);
    return s;
}


static void plan_from_zip(void);
static void slot_open(lv_event_t *e);
