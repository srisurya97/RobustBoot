/* Part of ui.c (included by it, in this order): planning partitions for a new system. */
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
    ST = (bi_slot){r, bi_disk, src, 0, r == R_SWAP ? 2 : 0, (int)(left < 4 ? left : 4), 0};
    lv_async_call(go_now, (void *)(intptr_t)SCR_BI_SLOT);
}

/* ---- a plan suggested by the zip queued in Install ----
 * Android zip: system = the op list's total + 10% (whole GiB), userdata 4 GiB. Other zips: root = 1.5 x the
 * unpacked size, home 2 GiB. When the disk has too little free room, the largest partition that may be shrunk gives
 * the difference (it keeps at least 1 GiB). */
typedef struct { int kind, n, role[8], gib[8], zx[8], shrink, shrink_gib; } suggestion;
static uint64_t zip_need(char *how, int hl, uint64_t *sysp);

/* Android's metadata partition (the /data encryption key): its size from the catalogue (os-types.conf), else 16 MiB */
static int zip_kind(uint64_t sys);
static uint64_t meta_bytes(void) {
    const rb_ostype *T;
    int n = rb_ostypes(&T);
    uint32_t m = ZK_ANDROID >= 0 && ZK_ANDROID < n ? T[ZK_ANDROID].meta_mib : 0;
    return (uint64_t)(m ? m : 16) << 20;
}
/* Where new partitions go, all of them together (rb-do.sh part_apply): into the disk's largest free space, or right after a
 * partition that is made smaller. The room there is, without the alignment; after < 0: the largest free space. */
static uint64_t room_free(int k, int after) {
    uint64_t best = 0;
    for (int i = 0; i < DK.nparts; i++) {
        if (DK.part[i].disk != k || !DK.part[i].gap) continue;
        if (after >= 0) { if (i == after + 1) best = DK.part[i].bytes; }
        else if (DK.part[i].bytes > best) best = DK.part[i].bytes;
    }
    return best > (1u << 20) ? best - (1u << 20) : 0;
}
/* how many partitions the plan makes beyond what the disk's table can still name (0: enough entries) */
static int entries_short(int k) {
    if (k < 0 || k >= DK.ndisks || !DK.disk[k].entries) return 0;
    int n = 0;
    for (int i = 0; i < DK.nparts; i++) n += DK.part[i].disk == k && !DK.part[i].gap && !(don_manual && whole_set(i));
    for (int i = 0; i < nsl; i++) n += SL[i].src < 0 && SL[i].disk == k;
    return n > DK.disk[k].entries ? n - DK.disk[k].entries : 0;
}
/* A partition on the chosen disk that the new system can have as it is, named for the role (the zip's own names: system
 * or super, userdata, metadata): no system uses it, it is not critical or firmware, and big enough. Formatted for it. */
static int part_there(int role, uint64_t need) {
    static const char *const N[][2] = {{"super", "system"}, {"userdata", ""}, {"metadata", ""}};
    int n = role == R_SYSTEM ? 0 : role == R_DATA ? 1 : role == R_META ? 2 : -1;
    for (int k = 0; n >= 0 && k < 2; k++)
        for (int j = 0; j < DK.nparts; j++)
            if (N[n][k][0] && DK.part[j].disk == bi_disk && !DK.part[j].gap && !strcmp(DK.part[j].name, N[n][k]) &&
                DK.part[j].bytes >= need && whole_ok(j)) return j;
    return -1;
}
static bool suggest_any;   /* Room: the new partitions planned even when no one partition gives the room */
static bool suggest_keep;   /* room only from a partition whose files stay */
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
        for (int i = 0; i < nzx; i++) { g->role[g->n] = R_OTHER; g->zx[g->n++] = i + 1; }   /* ZX: vendor... */
        if (zip_sdk >= 29) g->role[g->n++] = R_META;   /* since Android 10 there is /metadata */
    } else if (zip_kind(0) == ZK_LINUX) {   /* one partition: the image, and room for the user's files */
        g->kind = 1;
        g->role[0] = R_ROOT; g->gib[0] = (int)((need + G - 1) / G) + data_gib;
        g->n = 1;
    } else {
        g->kind = 1;
        g->role[0] = R_ROOT; g->gib[0] = (int)((need + need / 2 + G - 1) / G);
        if (g->gib[0] < 2) g->gib[0] = 2;
        g->role[1] = R_HOME; g->gib[1] = 2;
        g->n = 2;
    }
    uint64_t want = 0;
    for (int i = 0; i < g->n; i++) {
        uint64_t b = g->zx[i] ? ZX[g->zx[i] - 1].bytes : g->role[i] == R_META && !g->gib[i] ? meta_bytes() : (uint64_t)g->gib[i] * G;
        if (part_there(g->role[i], g->role[i] == R_DATA ? 2 * G : b) >= 0) continue;   /* one is there already */
        want += b + (b % G ? 1u << 20 : 0);
    }
    bool fits = want <= room_free(bi_disk, -1);
    if (!fits && add_force == -1) return false;   /* free space only, and it is not enough */
    if (!fits) {
        int best = -1, best_gib = 0;
        for (int i = 0; i < DK.nparts; i++) {
            const rb_dpart *p = &DK.part[i];
            if (add_force >= 0 && i != add_force) continue;
            if (p->disk != bi_disk || p->gap || rb_hidden(p->name) || locked_why(p)) continue;
            bool sys_of_other = false;
            for (int k = 0; k < nboots; k++) {
                const char *r = uses_role(BOOTS[k].id, p->name);
                sys_of_other |= r && !strcmp(r, "sys") && (!suggest_keep || !strcmp(BOOTS[k].kind, "android"));   /* (a Linux root is an ordinary filesystem) */
            }
            char w[200];
            if (suggest_keep && !keep_ok(p, w, sizeof w)) continue;
            uint64_t mn = keep_min(p, keep_ok(p, w, sizeof w)), at = room_free(bi_disk, i);
            int deficit = want > at ? (int)((want - at + G - 1) / G) : 1;
            if (sys_of_other || p->bytes < mn || (int)((p->bytes - mn) >> 30) < deficit) continue;
            if (best < 0 || p->bytes > DK.part[best].bytes) { best = i; best_gib = deficit; }
        }
        if (best < 0) { if (suggest_any) { g->shrink = -1; return true; } return false; }
        g->shrink = best;
        g->shrink_gib = best_gib;
    }
    return true;
}

#define NEXT_GIB 8   /* room left for one more system: about 4 GiB for it and 4 for its files */
/* userdata at least 4 GiB if the free space holds it, else 3 or 2 there; only then room is taken from a partition (4, else the 2 GiB minimum); how much was needed is kept for the "does not fit" message */
static int suggest_need_gib;
static int add_data_gib;   /* the userdata (home) size the user chose in Install's Room step; 0: the planner's */
static bool suggest(suggestion *g) {
    if (add_data_gib > 0) return suggest_with(g, add_data_gib);
    if (add_force == -2) {   /* nothing is taken from another system while the free space holds a smaller one */
        bool in_free = false;
        add_force = -1;
        for (int d = 3; d >= 2 && !in_free && !suggest_with(g, 4); d--) in_free = suggest_with(g, d);
        add_force = -2;
        if (in_free) return true;
    }
    if (add_force == -2) {   /* then one that keeps its files; only then one that is erased */
        bool kept = false;
        suggest_keep = true;
        for (int d = 4; d >= 2 && !kept; d--) kept = suggest_with(g, d) && g->shrink >= 0;
        suggest_keep = false;
        if (kept) return true;
    }
    if (suggest_with(g, 4)) {   /* free space is there to be used: all of it, but the room for one more system where there is plenty */
        if (g->shrink >= 0) return true;
        int rest = (int)(room_free(bi_disk, -1) >> 30);
        for (int i = 0; i < g->n; i++) if (part_there(g->role[i], (uint64_t)g->gib[i] << 30) < 0) rest -= g->gib[i];
        int keep = rest < NEXT_GIB + 4 ? 0 : rest / 2 > NEXT_GIB ? rest / 2 : NEXT_GIB;
        for (int d = 4 + rest - keep; d >= 4; d--) if (suggest_with(g, d) && g->shrink < 0) return true;   /* (what is left over of a GiB) */
        return suggest_with(g, 4);
    }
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
static void plan_from_zip(void) {
    if (plan_from_zip_done || nsl || shrink_part >= 0) return;
    suggestion g;
    if (!suggest(&g)) return;
    plan_from_zip_done = true;
    files_enter();
    const rb_entry *e = chosen("zip");
    snprintf(plan_zip, sizeof plan_zip, "%s", e ? e->name : "the zip");
    bi_kind = g.kind;
    for (int i = 0; i < g.n; i++) SL[nsl++] = (bi_slot){g.role[i], bi_disk, -1, 0, g.role[i] == R_DATA ? 1 : 0, g.gib[i], g.zx[i]};
    shrink_part = g.shrink;
    for (int i = 0; i < nsl; i++) SL[i].src = part_there(SL[i].role, SL[i].role == R_DATA ? 2ull << 30 : slot_bytes(&SL[i]));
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
        lv_obj_t *ac = column(box(parent, C_CARD, R_IN), 10);   /* right under its row */
        lv_obj_set_size(ac, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(ac, 14, 0);
        lv_obj_set_style_border_width(ac, 2, 0);
        lv_obj_set_style_border_color(ac, lv_color_hex(C_ACCENT), 0);
        rb_human_size(p->bytes, a, sizeof a);
        snprintf(t, sizeof t, "%s, %s", pname(p), a);
        text(ac, t, F_BIG, C_TEXT);
        int sl = slot_of_part(bi_part);
        if (sl >= 0) {
            snprintf(t, sizeof t, "planned as %s", slot_role(&SL[sl]));
            lv_obj_t *eb = button(ac, t, C_CARD2, C_TEXT, 64);
            lv_obj_add_event_cb(eb, slot_open, LV_EVENT_CLICKED, (void *)(intptr_t)sl);
        } else if (bi_part != shrink_part) {
            lv_obj_t *ub = button(ac, LV_SYMBOL_OK "  use it for a role", C_CARD2, C_TEXT, 64);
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
                snprintf(hd, sizeof hd, "shrinking keeps %s's files", pname(p));
                if (kok) choice_row(ac, keep, "keep its files", kwhy, &shrink_keep, 1, plan_scr);
                else wrap_text(ac, kwhy, F_SMALL, C_MUTED);
                snprintf(hd, sizeof hd, "everything in %s is erased; quicker", pname(p));
                choice_row(ac, !keep, "erase it", hd, &shrink_keep, 0, plan_scr);
                if (maxg < 1) maxg = 1;
            }
            if (shrink_gib > maxg) shrink_gib = maxg;
            /* how much to shrink: what the new partitions still need beyond the free space, and the most it gives */
            uint64_t gaps = room_free(p->disk, -1), newb = 0;   /* the free space they can go into: the largest, or the one after it */
            for (int j = 0; j < nsl; j++)
                if (SL[j].src < 0 && SL[j].disk == p->disk) newb += slot_bytes(&SL[j]) + (1ull << 20);   /* + alignment */
            if (newb > gaps) gaps = room_free(p->disk, bi_part);
            int need_gib = newb > gaps ? (int)((newb - gaps + (1ull << 30) - 1) >> 30) : 0;
            char nb_[32], gb_[32], km_[32];
            rb_human_size(newb, nb_, sizeof nb_);
            rb_human_size(gaps, gb_, sizeof gb_);
            rb_human_size(kmin, km_, sizeof km_);
            if (need_gib > 0)
                snprintf(t, sizeof t, "Needed: at least %d GiB. The new partitions take %s; free right after it: %s.",
                         need_gib, nb_, gb_);
            else if (newb)
                snprintf(t, sizeof t, "Needed: nothing. The %s free already holds the new partitions (%s).", gb_, nb_);
            else t[0] = 0;
            if (t[0]) wrap_text(ac, t, F_SMALL, need_gib > maxg ? C_RED : need_gib ? C_AMBER : C_GREEN);
            snprintf(t, sizeof t, "Most it can give: %d GiB (it keeps at least %s%s).", maxg, km_,
                     keep ? ": what it holds + 10% + 1 GiB" : "");
            wrap_text(ac, t, F_SMALL, C_MUTED);
            if (need_gib > maxg)
                wrap_text(ac, LV_SYMBOL_CLOSE "  not enough here alone: make the new partitions smaller, or choose "
                          "another partition or disk.", F_SMALL, C_RED);
            else if (on && shrink_gib < need_gib)
                wrap_text(ac, LV_SYMBOL_WARNING "  Not enough yet: shrink it more.", F_SMALL, C_RED);
            lv_obj_t *zr = row(ac, 12);
            text(zr, on ? "shrink by" : "or shrink it to make room", F_ROW, C_TEXT);
            spacer(zr);
            if (on) {
                int step = maxg > 16 ? 2 : 1;
                lv_obj_t *mi = small_button(zr, LV_SYMBOL_MINUS, shrink_gib - step >= 1 ? C_TEXT : C_MUTED);
                if (shrink_gib - step >= 1) on_pick(mi, plan_scr, &shrink_gib, shrink_gib - step);
                snprintf(t, sizeof t, "%d GiB", shrink_gib);
                text(zr, t, F_BIG, C_ACCENT);
                lv_obj_t *pl = small_button(zr, LV_SYMBOL_PLUS, shrink_gib + step <= maxg ? C_TEXT : C_MUTED);
                if (shrink_gib + step <= maxg) on_pick(pl, plan_scr, &shrink_gib, shrink_gib + step);
                rb_human_size(p->bytes - ((uint64_t)shrink_gib << 30), b, sizeof b);
                snprintf(t, sizeof t, "%s %s " LV_SYMBOL_RIGHT " %s. The room goes to the plan; what you do not use "
                         "stays unallocated.", pname(p), a, b);
                wrap_text(ac, t, F_SMALL, C_MUTED);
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
                    wrap_text(ac, t, F_SMALL, C_MUTED);
                }
                on_pick(button(ac, "do not shrink it", C_CARD2, C_MUTED, 60), plan_scr, &shrink_part, -1);
            } else {
                on_pick(small_button(zr, "shrink", C_ACCENT), plan_scr, &shrink_part, bi_part);
            }
        }
        if (shrink_part == bi_part && keep) {
            /* kept: how it is done, and what still matters */
            lv_obj_t *wc = box(ac, C_CARD, 0);
            lv_obj_set_size(wc, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(wc, LV_FLEX_FLOW_COLUMN);
            snprintf(t, sizeof t, LV_SYMBOL_OK "  %s's files are kept", pname(p));
            text(wc, t, F_ROW, C_GREEN);
            for (int k = 0; k < nboots; k++) {
                const char *r = uses_role(BOOTS[k].id, p->name);
                if (r && !strcmp(r, "data")) {
                    snprintf(t, sizeof t, "%s keeps its apps and files, with less free space.", BOOTS[k].name);
                    wrap_text(wc, t, F_SMALL, C_TEXT);
                }
            }
            wrap_text(wc, LV_SYMBOL_WARNING "  Files are moved: keep the charger in and back them up first.",
                      F_SMALL, C_AMBER);
        }
        if ((shrink_part == bi_part && !keep) || sl >= 0) {
            /* what is lost */
            lv_obj_t *wc = box(ac, C_CARD, 0);
            lv_obj_set_size(wc, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(wc, LV_FLEX_FLOW_COLUMN);
            if (sl < 0 || SL[sl].act == 0) {
                snprintf(t, sizeof t, LV_SYMBOL_WARNING "  everything in %s is erased", pname(p));
                text(wc, t, F_ROW, C_RED);
                for (int k = 0; k < nboots; k++) {
                    const char *r = uses_role(BOOTS[k].id, p->name);
                    if (!r) continue;
                    if (!strcmp(r, "sys")) snprintf(t, sizeof t, "%s is installed here: it will no longer start.",
                                                    BOOTS[k].name);
                    else if (sl >= 0) snprintf(t, sizeof t, "%s uses it too. Shrink it instead.", BOOTS[k].name);
                    else if (!strcmp(r, "data")) snprintf(t, sizeof t, "%s's apps and files here are erased.", BOOTS[k].name);
                    else snprintf(t, sizeof t, "%s uses it; it rebuilds what it needs.", BOOTS[k].name);
                    wrap_text(wc, t, F_SMALL, C_TEXT);
                }
            }
        }
    }
}
static void parts_pick_cards(lv_obj_t *lc, const char *title) {
    char t[260], a[32];
    /* existing partitions */
    text(lc, title, F_ROW, C_TEXT);
    int small = 0;
    for (int i = 0; i < DK.nparts; i++) {
        const rb_dpart *p = &DK.part[i];
        if (p->disk != bi_disk || p->gap) continue;
        if (rb_hidden(p->name)) continue;   /* critical / do-not-touch: not even listed */
        const char *lk = locked_why(p);
        if (!bi_all && (p->bytes < (64ull << 20) || (lk && p->bytes < (256ull << 20)))) { small++; continue; }
        bool on = i == bi_part;
        lv_obj_t *r = list_row(row(lc, 18));
        dot(r, part_color(p, i));
        lv_obj_t *col = column(box(r, C_CARD, 0), 2);
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        rb_human_size(p->bytes, a, sizeof a);
        lv_obj_t *nr = row(col, 8);
        text(nr, pname(p), F_ROW, lk ? C_MUTED : C_TEXT);
        spacer(nr);
        text(nr, a, F_SMALL, C_MUTED);
        const char *user = NULL;
        for (int k = 0; k < nboots && !user; k++) if (uses_role(BOOTS[k].id, p->name)) user = BOOTS[k].name;
        char fsd[32], fs[16];
        bool meta;
        uint64_t used;
        fsinfo(p, fs, sizeof fs, &meta, &used);
        snprintf(fsd, sizeof fsd, "%s%s", fs, meta ? ", encrypted" : "");
        int sl = slot_of_part(i);
        if (lk) snprintf(t, sizeof t, LV_SYMBOL_CLOSE " %s", lk);
        else if (sl >= 0) snprintf(t, sizeof t, "planned: %s", slot_role(&SL[sl]));
        else if (user) snprintf(t, sizeof t, "%s, used by %s", fsd, user);
        else snprintf(t, sizeof t, "%s, %s", fsd, p->dev);
        wrap_text(col, t, F_SMALL, lk ? C_MUTED : sl >= 0 ? C_AMBER : user ? C_ACCENT : C_MUTED);
        if (!lk) on_pick(r, plan_scr, &bi_part, i);
        if (on) part_actions(lc);
    }
    if (small || bi_all) {
        snprintf(t, sizeof t, bi_all ? "hide the small and locked ones" : "show all (%d more: small or locked)", small);
        on_pick(button(lc, t, C_CARD2, C_MUTED, 60), plan_scr, &bi_all, !bi_all);
    }
}

static lv_obj_t *build_bi_disk(void) {
    lv_obj_t *s = scroll_screen("by hand", SCR_ADD_ROOM);
    plan_scr = SCR_BI_DISK;
    load_boots();
    rb_disks_load(&DK, live);
    if (!bi_disk_present(bi_disk)) bi_disk = 0;
    char t[260], a[32], b[32];

    lv_obj_t *dc = seg_box(s);
    const char *kinds[3] = {"Internal eMMC", "SD card", "USB drive"}, *shown[3] = {"internal", "SD card", "USB"};
    for (int kind = 0; kind < 3; kind++) {
        int k = -1;
        for (int i = 0; i < DK.ndisks; i++) if (!strcmp(DK.disk[i].label, kinds[kind])) k = i;
        bool on = k == bi_disk;
        lv_obj_t *c = seg_item(dc, shown[kind], on);
        if (k < 0) lv_obj_set_style_opa(c, LV_OPA_40, 0);
        if (k >= 0 && !on) on_pick(c, SCR_BI_DISK, &bi_disk, k);
        else lv_obj_set_clickable(c, false);
    }
    if (!DK.ndisks) { wrap_text(card(s), "no disks found", F_ROW, C_MUTED); return s; }
    if (bi_part >= 0 && (bi_part >= DK.nparts || DK.part[bi_part].disk != bi_disk)) bi_part = -1;

    /* the map */
    lv_obj_t *mc = card(s);
    rb_human_size(DK.disk[bi_disk].bytes, a, sizeof a);
    snprintf(t, sizeof t, "%s, %s, %s", DK.disk[bi_disk].label, a,
             DK.disk[bi_disk].dev);
    text(mc, t, F_ROW, C_TEXT);
    plan_from_zip();
    disk_map(mc, bi_disk, true);
    legend(mc);

    /* the plan on this disk */
    lv_obj_t *pc = card(s);
    snprintf(t, sizeof t, "plan for \"%s\"", bi_name);
    text(pc, t, F_BIG, C_TEXT);

    if (shrink_part >= 0 && shrink_part < DK.nparts && DK.part[shrink_part].disk == bi_disk) {
        const rb_dpart *p = &DK.part[shrink_part];
        rb_human_size(p->bytes, a, sizeof a);
        rb_human_size(p->bytes - ((uint64_t)shrink_gib << 30), b, sizeof b);
        snprintf(t, sizeof t, "shrink %s %s " LV_SYMBOL_RIGHT " %s: %d GiB of room (%s)", pname(p), a, b,
                 shrink_gib, shrink_keeps() ? "its files are kept" : "it is erased");
        lv_obj_t *r = list_row(row(pc, 16));
        lv_obj_t *w = wrap_text(r, t, F_SMALL, C_AMBER);
        lv_obj_set_flex_grow(w, 1);
        lv_obj_set_width(w, 1);
        on_pick(small_button(r, LV_SYMBOL_EDIT " edit", C_ACCENT), plan_scr, &bi_part, shrink_part);
    }
    int here = 0;
    for (int i = 0; i < nsl; i++) {
        if (SL[i].disk != bi_disk) continue;
        here++;
        lv_obj_t *r = list_row(row(pc, 16));
        dot(r, C_ACCENT);
        lv_obj_set_width(text(r, slot_role(&SL[i]), F_ROW, C_TEXT), 140);
        slot_text(&SL[i], t, sizeof t);
        lv_obj_t *w = wrap_text(r, t, F_SMALL, C_TEXT);
        lv_obj_set_flex_grow(w, 1);
        lv_obj_set_width(w, 1);
        lv_obj_t *eb = small_button(r, LV_SYMBOL_EDIT " edit", C_ACCENT);
        lv_obj_add_event_cb(eb, slot_open, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    uint64_t left = disk_left(bi_disk, -1);
    rb_human_size(left, a, sizeof a);
    snprintf(t, sizeof t, "unallocated: %s", left ? a : "none");
    text(pc, t, F_ROW, left ? C_GREEN : C_MUTED);
    if (left >= (1ull << 30)) {
        lv_obj_t *nb = button(pc, LV_SYMBOL_PLUS "  new partition in unallocated space", C_CARD2, C_TEXT, 68);
        lv_obj_add_event_cb(nb, slot_new, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    } else if (!here) {
        wrap_text(pc, "No unallocated space: tap a partition to shrink or use it.",
                  F_SMALL, C_MUTED);
    }

    parts_pick_cards(card(s), "partitions on this disk");
    on_tap(button(s, LV_SYMBOL_OK "  done", C_ACCENT, 0xffffff, 84), SCR_ADD_ROOM);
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
    lv_obj_t *s = scroll_screen("partition for a role", plan_scr);
    rb_disks_load(&DK, live);
    char t[240], a[32];
    lv_obj_t *rc = card(s);
    snprintf(t, sizeof t, "what \"%s\" uses it for", bi_name);
    text(rc, t, F_ROW, C_TEXT);
    for (int k = 0; k < 5 && KIND_ROLES[bi_kind][k] >= 0; k++) {
        int r = KIND_ROLES[bi_kind][k];
        bool taken = false;
        for (int i = 0; i < nsl; i++) if (i != sl_edit && SL[i].role == r && r != R_OTHER) taken = true;
        if (taken) continue;
        choice_row(rc, ST.role == r, ROLE[r], ROLE_HINT[r], &ST.role, r, SCR_BI_SLOT);
    }

    lv_obj_t *wc = card(s);
    text(wc, "where", F_ROW, C_TEXT);
    if (ST.src < 0) {
        uint64_t left = disk_left(ST.disk, sl_edit) >> 30;
        if (ST.gib > (int)left) ST.gib = (int)left;
        if (ST.gib < 1) ST.gib = 1;
        snprintf(t, sizeof t, "a new partition on the %s", DK.disk[ST.disk].label);
        text(wc, t, F_SMALL, C_MUTED);
        lv_obj_t *zr = row(wc, 12);
        text(zr, "size", F_ROW, C_TEXT);
        spacer(zr);
        lv_obj_t *mi = small_button(zr, LV_SYMBOL_MINUS, ST.gib > 1 ? C_TEXT : C_MUTED);
        if (ST.gib > 1) on_pick(mi, SCR_BI_SLOT, &ST.gib, ST.gib - 1);
        snprintf(t, sizeof t, "%d GiB", ST.gib);
        text(zr, t, F_BIG, C_ACCENT);
        lv_obj_t *pl = small_button(zr, LV_SYMBOL_PLUS, ST.gib < (int)left ? C_TEXT : C_MUTED);
        if (ST.gib < (int)left) on_pick(pl, SCR_BI_SLOT, &ST.gib, ST.gib + 1);
        if (ST.gib < (int)left) {
            lv_obj_t *all = small_button(zr, "all", C_ACCENT);
            on_pick(all, SCR_BI_SLOT, &ST.gib, (int)left);
        }
        snprintf(t, sizeof t, "%d GiB stays unallocated", (int)left - ST.gib);
        text(wc, t, F_SMALL, C_GREEN);
    } else {
        const rb_dpart *p = &DK.part[ST.src];
        rb_human_size(p->bytes, a, sizeof a);
        snprintf(t, sizeof t, "%s on the %s, %s, now %s", pname(p),
                 DK.disk[p->disk].label, a, p->fs);
        wrap_text(wc, t, F_SMALL, C_MUTED);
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
                wrap_text(wc, t, F_SMALL, C_RED);
            }
        } else {
            if (ST.act == 1 && !usable) ST.act = 0;
            snprintf(t, sizeof t, "everything in %s is erased", pname(p));
            choice_row(wc, ST.act == 0, "format it", t, &ST.act, 0, SCR_BI_SLOT);
            if (usable) choice_row(wc, ST.act == 1, "use it as it is", "nothing is erased", &ST.act, 1, SCR_BI_SLOT);
        }
    }
    if (slot_super(&ST))
        wrap_text(wc, "Holds the zip's system partitions, like super.", F_SMALL, C_MUTED);
    else if (ST.role != R_SWAP && !(ST.src >= 0 && ST.act == 1)) {
        lv_obj_t *fr = row(wc, 10);
        text(fr, "filesystem", F_ROW, C_TEXT);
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
    wrap_text(wc, t, F_SMALL, C_MUTED);

    lv_obj_t *br = row(s, 12);
    lv_obj_t *kb = button(br, LV_SYMBOL_OK "  keep", taken ? C_CARD2 : C_ACCENT, taken ? C_MUTED : 0xffffff, 80);
    lv_obj_set_flex_grow(kb, 1);
    if (!taken) lv_obj_add_event_cb(kb, slot_keep, LV_EVENT_CLICKED, NULL);
    if (sl_edit >= 0 && sl_edit < nsl) {
        lv_obj_t *rb = button(br, LV_SYMBOL_TRASH "  remove", C_CARD, C_RED, 80);
        lv_obj_set_flex_grow(rb, 1);
        lv_obj_add_event_cb(rb, slot_remove, LV_EVENT_CLICKED, NULL);
    }
    return s;
}

/* What the zip queued in Install needs, read from the zip itself (read-only, on the phone): an Android zip's
 * dynamic_partitions_op_list sizes every system partition it creates (the zip decides those sizes); *sys gets that
 * total. Any other zip: its unpacked size. 0 when it cannot be read (previews). */
/* The size a block image needs: the highest block any command of its transfer list touches */
static uint64_t zip_image_bytes(const char *zip, const char *list) {
    char cmd[800], line[64];
    snprintf(cmd, sizeof cmd, "unzip -p '%s' '%s' 2>/dev/null | awk 'NR>4 {for (f = 2; f <= NF; "
             "f++) if ($f ~ /^[0-9]+,[0-9,]+$/) {n = split($f, a, \",\"); for (i = 3; i <= n; i += 2) if (a[i] + 0 > m)"
             " m = a[i] + 0}} END {print m + 0}'", zip, list);
    FILE *f = popen(cmd, "r");
    unsigned long long blk = 0;
    if (f && fgets(line, sizeof line, f)) sscanf(line, "%llu", &blk);
    if (f) pclose(f);
    return blk * 4096;
}
/* ZX: what such a zip writes besides system, from its script: block_image_update("/dev/block/.../cust",
 * package_extract_file("vendor.transfer.list"), ...) */
static void zip_more_parts(const char *zip) {
    char cmd[400], l[600], rom[64];
    zip_rom(rom, sizeof rom, &zip_sdk);
    snprintf(cmd, sizeof cmd, "unzip -p '%s' META-INF/com/google/android/updater-script 2>/dev/null", zip);
    FILE *f = popen(cmd, "r");
    static const char BIO[] = "block_image_update(\"", PEF[] = "package_extract_file(\"";
    while (f && fgets(l, sizeof l, f) && nzx < 4) {
        char dev[96], list[64], *p = strstr(l, BIO), *q = p ? strstr(p, PEF) : NULL, *b;
        if (!q || sscanf(p + strlen(BIO), "%95[^\"]", dev) != 1 || sscanf(q + strlen(PEF), "%63[A-Za-z0-9_.-]", list) != 1) continue;
        if (!(b = strstr(dev, "by-name/")) || !strcmp(b += 8, "system") || !b[0] || strlen(b) > 31) continue;
        uint64_t n = zip_image_bytes(zip, list);
        if (!n) continue;
        snprintf(ZX[nzx].part, sizeof ZX[0].part, "%s", b);
        ZX[nzx++].bytes = n;
    }
    if (f) pclose(f);
}
static uint64_t zip_need(char *how, int hl, uint64_t *sysp) {
    how[0] = 0;
    if (sysp) *sysp = 0;
    if (!live) {   /* the preview reads no package: an Android one with a 3.1 GiB system stands in (as in Install) */
        snprintf(how, hl, "its system: 3.1 GiB, plus room for your apps and files");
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
    nzx = zip_sdk = 0;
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
        snprintf(how, hl, "unpacked: %s (the system and its Android image)", sb);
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
        if (tot) snprintf(how, hl, "unpacked size of the zip: %s", sb);
        /* an older Android zip: system as a block image. The partition it expects reaches the highest block any
         * command of its transfer list touches (erase, new, zero, move...: ranges "n,a,b,c,d", ends b, d...);
         * line 2 counts only the blocks written, less than that */
        uint64_t img = zip_image_bytes(path, "system.transfer.list");
        if (img) {
            zip_legacy_sys = img;
            zip_more_parts(path);
            for (int i = 0; i < nzx; i++) img += ZX[i].bytes;
            need = img + (2ull << 30);
            rb_human_size(img, sb, sizeof sb);
            snprintf(how, hl, nzx ? "an Android system of %s, without a super partition; its userdata needs at least 2 GiB" :
                     "an Android system of %s (one image); its userdata needs at least 2 GiB", sb);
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
