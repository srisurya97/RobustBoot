/* Part of ui.c (included by it, in this order): the disk map and where room comes from. */
/* ---- the disk map: existing partitions to scale, with the plan drawn in ----
 * The shrunk partition at its new size, then the new partitions (in the accent) in the freed room and the gaps, then what is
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
 * the accent planned, dark locked: none of these is in the list). Counted along the disk, so neighbours differ. */
static bool color_each;
#define MAP_W (W - 2 * PAD - 2 * 26 - 4)   /* a card's inside */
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
/* the same colour on a list's dot, by name */
static uint32_t dot_color(const char *name) {
    if (!DK.nparts) rb_disks_load(&DK, live);
    for (int i = 0; i < DK.nparts; i++) if (!DK.part[i].gap && !strcmp(DK.part[i].name, name)) return part_own_color(&DK.part[i]);
    return C_OTHER;
}
static uint32_t part_color(const rb_dpart *p, int idx) {
    if (!p->gap && rb_hidden(p->name)) return C_LOCKED;
    if (color_each) return p->gap ? C_GREEN : part_own_color(p);
    if (idx == bi_part) return 0xa78bfa;
    if (slot_of_part(idx) >= 0) return C_ACCENT;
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
    lv_obj_t *h = row(d, 20);
    lv_obj_set_size(box(h, part_own_color(p), R_IN), 56, 56);
    text(h, p->name[0] ? p->name : DK.disk[p->disk].label, F_HEAD, C_TEXT);
    rb_human_size(p->bytes, a, sizeof a);
    snprintf(t, sizeof t, "%s, %s, %s, %s", a, p->dev,
             p->fs[0] ? p->fs : "no filesystem", mp[0] ? mp : "not mounted");
    wrap_text(d, t, F_SMALL, C_MUTED);
    if (p->fs[0]) {
        lv_obj_t *r1 = row(d, 12);
        cp_action(r1, mp[0] ? LV_SYMBOL_EJECT " unmount" : LV_SYMBOL_DOWNLOAD " mount", mp[0] ? "unmount" : "mount");
        cp_action(r1, LV_SYMBOL_REFRESH " repair", "repair");
        if (!strcmp(p->fs, "ext4") || !strcmp(p->fs, "f2fs")) cp_action(r1, LV_SYMBOL_SHUFFLE " Fill", "grow");
    }
    on_tap(button(d, LV_SYMBOL_SHUFFLE " resize", C_CARD, C_TEXT, 68), SCR_PART_RESIZE);
    text(d, "format as", F_SMALL, C_MUTED);
    lv_obj_t *r = seg_box(d);
    for (int k = 0; k < 4; k++) {
        bool on = cp_fmt == k + 1;
        lv_obj_t *b = seg_item_as_is(r, CP_FSL[k], on);
        on_pick(b, SCR_CARD_PART, &cp_fmt, on ? 0 : k + 1);
    }
    wrap_text(d, "FAT32 and exFAT: for phones and computers (FAT32: files up to 4 GB). ext4 and f2fs: Linux and Android only.",
              F_TINY, C_MUTED);
    if (cp_fmt) {
        snprintf(t, sizeof t, "Everything on it is lost: %s.", pname_files(p));
        wrap_text(d, t, F_SMALL, C_RED);
        snprintf(t, sizeof t, "slide to format as %s", CP_FSL[cp_fmt - 1]);
        slide_do(slide_to(d, t, C_RED), cp_format_go);
    }
    on_tap(button(d, "close", C_CARD2, C_TEXT, 88), SCR_PARTS);
    return s;
}
static lv_obj_t *build_parts(void) {
    lv_obj_t *s = scroll_screen("storage", SCR_HOME);
    storage_tabs(s, 1);
    char t[200], a[32];
    rb_disks_load(&DK, live);
    load_boots();
    int hidden = 0;
    for (int i = 0; i < DK.nparts; i++) if (!DK.part[i].gap && rb_hidden(DK.part[i].name)) hidden++;
    snprintf(t, sizeof t, LV_SYMBOL_EYE_CLOSE "  %d critical partitions are locked: the phone needs them to start. "
             "See and back them up in Backup " LV_SYMBOL_RIGHT " Advanced. Tap a partition for what it can do, or "
             "free (green) space to make a new one.", hidden);
    wrap_text(s, t, F_SMALL, C_MUTED);
    /* the map shows the disks as they are: no planned partitions, nothing picked */
    int keep_bi = bi_part;
    bi_part = -1;
    const int cols = W > H ? 5 : 3, tw = (MAP_W - (cols - 1) * 12) / cols;
    color_each = true;   /* until the end of this screen: its map, blocks and legend */
    for (int k = 0; k < DK.ndisks; k++) {
        rb_human_size(DK.disk[k].bytes, a, sizeof a);
        lv_obj_t *c = card(s), *hr = row(c, 12);
        text(hr, th_lower(DK.disk[k].label), F_BIG, C_TEXT);
        spacer(hr);
        snprintf(t, sizeof t, "%s, %s", a, DK.disk[k].dev);
        text(hr, t, F_SMALL, C_MUTED);
        disk_map_now(c, k, false);
        lv_obj_t *g = row(c, 12);
        lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_flex_align(g, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_row(g, 12, 0);
        for (int i = 0; i < DK.nparts; i++) {
            const rb_dpart *p = &DK.part[i];
            if (p->disk != k || (!p->gap && rb_hidden(p->name))) continue;
            uint32_t col = block_color(p);
            lv_obj_t *b = column(box(g, p->gap ? C_CARD : th_mix(C_CARD, col, 34), R_IN), 0);
            lv_obj_set_size(b, tw, LV_SIZE_CONTENT);
            lv_obj_set_style_min_height(b, 122, 0);
            lv_obj_set_style_pad_all(b, 14, 0);
            if (p->gap) lv_obj_set_style_border_color(b, lv_color_hex(C_GREEN), 0);
            rb_human_size(p->bytes, a, sizeof a);
            lv_obj_t *nr = row(b, 10);
            if (p->gap) text(nr, LV_SYMBOL_PLUS, F_SMALL, C_GREEN);
            else dot(nr, col);
            lv_obj_t *n = text(nr, p->gap ? "free" : pname(p), F_SMALL, p->gap ? C_GREEN : C_TEXT);
            lv_label_set_long_mode(n, LV_LABEL_LONG_DOT);
            lv_obj_set_size(n, 1, lv_font_get_line_height(F_SMALL));
            lv_obj_set_flex_grow(n, 1);
            text(b, a, F_SMALL, C_TEXT);
            int first;
            const char *who = p->gap ? "unallocated" : part_users(p->name, &first) == 1 ? BOOTS[first].name :
                              kept_files_of(p->name) ? "your files" :
                              p->fs[0] ? p->fs : "no filesystem";
            lv_obj_t *w = text(b, who, F_TINY, th_mix(C_CARD, C_TEXT, 85));
            lv_label_set_long_mode(w, LV_LABEL_LONG_DOT);
            lv_obj_set_size(w, tw - 28, lv_font_get_line_height(F_TINY));
            const char *mp = p->gap ? "" : part_mnt(p);
            if (mp[0]) {
                char ml[80];
                snprintf(ml, sizeof ml, "on %s", mp);
                lv_obj_t *mw = text(b, ml, F_TINY, C_TEXT);
                lv_label_set_long_mode(mw, LV_LABEL_LONG_DOT);
                lv_obj_set_size(mw, tw - 28, lv_font_get_line_height(F_TINY));
            }
            int mi = p->gap ? -1 : model_part(p->name);
            if (mi >= 0) on_pick(b, SCR_PART_SHEET, &sel_part, mi);
            else if (!p->gap) on_pick(b, SCR_CARD_PART, &rs_part, i);   /* another disk's: SD card, USB drive */
            if (p->gap) on_pick(b, SCR_PART_NEW, &pn_gap, i);
        }
    }
    bi_part = keep_bi;
    legend_with(s, false);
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
    lv_obj_t *g = box(m, col, R_IN);
    int gw = LV_MAX(10, (int)(bytes * w / tot));
    lv_obj_set_size(g, gw, LV_PCT(100));
    lv_obj_set_flex_grow(g, LV_CLAMP(1, (int)(bytes * 200 / tot), 200));   /* they share the width; none thinner than this */
    lv_obj_set_style_min_width(g, 10, 0);
    lv_obj_set_style_border_width(g, col == C_ACCENT ? 4 : 0, 0);   /* what is planned stands out */
    lv_obj_set_style_border_color(g, lv_color_hex(C_TEXT), 0);
    {   /* its name, and its size under it, as far as they fit */
        uint32_t tc = th_on(col);
        char sz_[32], both[96];
        rb_human_size(bytes, sz_, sizeof sz_);
        lv_point_t a, b;
        bool hasl = label && label[0];
        lv_text_get_size(&a, hasl ? label : "", F_TINY, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_text_get_size(&b, sz_, F_TINY, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        bool fl = hasl && a.x + 8 <= gw, fs = b.x + 8 <= gw;
        if (fl && fs) snprintf(both, sizeof both, "%s\n%s", label, sz_);
        else if (fl) snprintf(both, sizeof both, "%s", label);
        else if (fs) snprintf(both, sizeof both, "%s", sz_);
        else both[0] = 0;
        if (both[0]) {
            lv_obj_t *l = text(g, both, F_TINY, tc);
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
/* No used entry after it stays. now: with what is chosen; else: could that be, were all of them chosen */
static bool whole_last(int i, bool now) {
    int k = DK.part[i].disk, me = part_entry(&DK.part[i]);
    bool boot_disk = false;
    for (int j = 0; j < DK.nparts; j++) if (DK.part[j].disk == k && !DK.part[j].gap) boot_disk |= rb_hidden(DK.part[j].name);
    if (!boot_disk) return true;
    for (int j = 0; j < DK.nparts; j++) {
        const rb_dpart *q = &DK.part[j];
        if (q->disk != k || q->gap || j == i || part_entry(q) < me) continue;
        if (!whole_ok(j) || (now && !(xwhole[j] && is_don(j)))) return false;
    }
    return true;
}
static bool whole_set(int i) {   /* taken whole now: asked for, allowed, and no used entry after it stays */
    return xwhole[i] && is_don(i) && whole_ok(i) && whole_last(i, true);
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
    lv_obj_t *m = row(parent, 6);
    lv_obj_set_height(m, 88);
    int npieces = 3;   /* the gaps between the pieces are not theirs */
    for (int i = 0; i < DK.nparts; i++) npieces += DK.part[i].disk == k && DK.part[i].bytes * 100 / LV_MAX(1, DK.disk[k].bytes) > 0;
    const int w = MAP_W - 6 * npieces;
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
                snprintf(inf, sizeof inf, "new: %s, %s", bi_name, a);
                seg(m, sum, tot, w, C_ACCENT, -1, bi_name, pick ? -1 : k, inf);
            }
            if (room) {
                rb_human_size(room, a, sizeof a);
                snprintf(inf, sizeof inf, "unallocated, %s", a);
                seg(m, room, tot, w, C_GREEN, -1, "unallocated", pick ? -1 : k, inf);
            }
        }
    }
}

/* The disk as it is, also while a plan for a new system is kept (the Install page works one out by itself) */
static void disk_map_now(lv_obj_t *parent, int k, bool pick) {
    int n = nsl, sh = shrink_part, x = nxd;
    bool man = don_manual;
    nsl = 0; shrink_part = -1; nxd = 0; don_manual = false;
    disk_map(parent, k, pick);
    nsl = n; shrink_part = sh; nxd = x; don_manual = man;
}
static void legend_item(lv_obj_t *r, uint32_t c, const char *t) {
    lv_obj_t *it = row(r, 10);
    lv_obj_set_width(it, LV_SIZE_CONTENT);
    dot(it, c);
    text(it, t, F_SMALL, C_MUTED);
}
static void legend_with(lv_obj_t *parent, bool planner) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(r, 6, 0);
    if (!color_each) {   /* coloured by the system using it (the Partitions tab: each its own, named on its block) */
        for (int b = 0; b < nboots; b++) if (strcmp(BOOTS[b].id, "new")) legend_item(r, item_color(b), BOOTS[b].name);
        legend_item(r, C_SHARED, "shared");
        legend_item(r, C_OTHER, "other");
    }
    legend_item(r, C_GREEN, "unallocated");
    legend_item(r, C_LOCKED, "locked");
    if (!planner) return;
    legend_item(r, C_ACCENT, "planned");
    legend_item(r, 0xa78bfa, "tapped");
}
static void legend(lv_obj_t *parent) { legend_with(parent, true); }
