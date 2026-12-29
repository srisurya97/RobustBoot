/* Part of ui.c (included by it, in this order): where a zip goes and how it fits there. */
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
    text(hr, what, F_SMALL, C_TEXT);
    spacer(hr);
    rb_human_size(need, a, sizeof a);
    rb_human_size(room, b, sizeof b);
    bool fits = need <= room;
    snprintf(t, sizeof t, room ? "%s of %s" : "%s", a, b);
    text(hr, t, F_SMALL, fits ? C_MUTED : C_RED);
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
/* What the chosen zip installs, by its own name: a Linux says it in os-release (the file every distribution has, put at
 * the zip's top: PRETTY_NAME="..."); any other kind, and a Linux without one, by the catalogue's name. */
static const char *zip_os(int zk) {
    static char last[300], name[48];
    const rb_entry *e = zk == ZK_LINUX && live ? chosen("zip") : NULL;
    if (!e || strchr(cwd, '\'') || strchr(e->name, '\'')) return zk_name(zk);
    char path[300], cmd[400], l[200];
    snprintf(path, sizeof path, "%s/%s", cwd, e->name);
    if (strcmp(path, last)) {
        name[0] = 0;
        snprintf(cmd, sizeof cmd, "unzip -p '%s' os-release 2>/dev/null", path);
        FILE *f = popen(cmd, "r");
        while (f && fgets(l, sizeof l, f)) {
            if (strncmp(l, "PRETTY_NAME=", 12)) continue;
            size_t n = 0;
            for (const char *c = l + 12; *c && n < sizeof name - 1; c++)   /* what a menu name may hold */
                if (isalnum((unsigned char)*c) || strchr(" ._-", *c)) name[n++] = *c;
            name[n] = 0;
        }
        if (f) pclose(f);
        snprintf(last, sizeof last, "%s", path);
    }
    return name[0] ? name : zk_name(zk);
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
/* the target's partition made for the zip's zp: the same name with a number at its end (zpart_name) */
static bool made_for(const char *id, const char *zp, char *out, size_t len) {
    size_t zl = strlen(zp);
    for (int i = 0; i < DK.nparts; i++) {
        const char *n = DK.part[i].name;
        size_t l = strlen(n), k = l;
        while (k && n[k - 1] >= '0' && n[k - 1] <= '9') k--;
        if (DK.part[i].gap || k == l || !k || l < zl || strncmp(n, zp, k) || !uses_role(id, n)) continue;
        snprintf(out, len, "%s", n);
        return true;
    }
    return false;
}
/* the item's own partitions of which this plan uses none: made for another kind of zip */
static bool own_left(const inst_plan *P, const char *id) {
    for (int i = 0; i < DK.nparts; i++) {
        const rb_dpart *p = &DK.part[i];
        const char *r = p->gap || rb_hidden(p->name) ? NULL : uses_role(id, p->name);
        int first;
        if (!r || (strcmp(r, "sys") && strcmp(r, "data") && strcmp(r, "meta")) || part_users(p->name, &first) != 1) continue;
        bool used = !strcmp(p->name, P->sys) || !strcmp(p->name, P->data) || (P->need_meta && !strcmp(p->name, P->meta));
        for (int k = 0; k < P->nmap; k++) used |= !strcmp(p->name, P->mto[k]);
        if (!used) return true;
    }
    return false;
}
static uint64_t part_bytes_of(const char *name) {
    for (int i = 0; i < DK.nparts; i++) if (!strcmp(DK.part[i].name, name)) return DK.part[i].bytes;
    return 0;
}
static void zpart_name(const char *part, int n, char *out, size_t len);
static uint64_t meta_bytes(void);
static void inst_plan_make(inst_plan *P, int target) {
    char how[200];
    const uint64_t G = 1ull << 30, MB = 1ull << 20;
    memset(P, 0, sizeof *P);
    rb_disks_load(&DK, live);
    zip_writes_load();
    uint64_t sys = 0, need = zip_need(how, sizeof how, &sys);
    if (!live) { sys = 3100ull << 20; need = sys + (2ull << 30); }
    P->zk = zip_kind(sys);
    P->legacy = P->zk == ZK_OTHER && zip_legacy_sys;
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
        if (P->zk == ZK_LINUX) {   /* an image for one partition: super and userdata cannot hold it */
            P->ok = false;
            snprintf(P->why, sizeof P->why, "It needs a partition of its own: install it as a new system.");
            return;
        }
        snprintf(P->sys, sizeof P->sys, "super");
        role_part(b->id, "data", P->data, sizeof P->data);
        P->room_data = part_bytes_of(P->data);
        P->need_sys = sys;
        char sysp[40] = "";
        role_part(b->id, "sys", sysp, sizeof sysp);
        if (sys > P->room_sys) { P->ok = false; snprintf(P->why, sizeof P->why, "Its system partitions need %llu MiB; "
                                 "%s's %s holds %llu MiB.", (unsigned long long)(sys / MB), b->name, sysp[0] ? sysp : "super",
                                 (unsigned long long)(P->room_sys / MB)); }
        if (P->zk == ZK_HYBRIS) { P->need_data = need * 4; P->need_sys = 0; }
        if (P->need_data && P->need_data > P->room_data) { P->ok = false; snprintf(P->why, sizeof P->why, "It needs about "
                "%llu MiB in %s, which holds %llu MiB.", (unsigned long long)(P->need_data / MB), P->data,
                (unsigned long long)(P->room_data / MB)); }
        for (int i = 0; i < nzw; i++) {   /* each image it writes must fit its partition */
            if (zw_off[i] || ZW[i].logical || ZW[i].files || !ZW[i].bytes) continue;
            uint64_t pb = part_bytes_of(ZW[i].part);
            if (!pb) { P->ok = false; snprintf(P->why, sizeof P->why, "The zip writes %s, and this phone has no such partition "
                                               "now: install it as a new system.", ZW[i].part); }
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
    if (P->zk == ZK_OTHER && !zip_legacy_sys) {   /* an addition: Google apps, a kernel */
        P->cmd = "install-add";
        P->replace = false;
        P->ok = !strcmp(b->kind, "android");
        if (!P->ok) snprintf(P->why, sizeof P->why, "This zip is for an Android; %s is not one.", b->name);
        return;
    }
    P->cmd = P->zk == ZK_ANDROID ? "install-item" : "install-zip";
    P->need_sys = P->zk == ZK_ANDROID ? sys : P->legacy ? zip_legacy_sys : P->zk == ZK_LINUX ? need : 0;
    P->need_data = zk_android(P->zk) ? 2 * G : P->zk == ZK_HYBRIS ? need * 4 : 0;
    P->need_meta = P->zk == ZK_ANDROID || (P->legacy && zip_sdk >= 29) ? 16 * MB : 0;
    P->room_sys = own_part(b->id, "sys", P->sys, sizeof P->sys);
    P->room_data = own_part(b->id, "data", P->data, sizeof P->data);
    P->room_meta = own_part(b->id, "meta", P->meta, sizeof P->meta);
    bool same = P->sys[0] && (P->data[0] || P->zk == ZK_LINUX) && (!P->need_meta || P->meta[0]) && P->room_sys >= P->need_sys &&
                P->room_data >= P->need_data && P->room_meta >= P->need_meta;
    if (P->zk != ZK_ANDROID) {   /* the overlay: each partition the zip names onto the target's */
        for (int i = 0; i < nzw && P->nmap < 16; i++) {
            if (ZW[i].logical || !strcmp(ZW[i].part, "boot")) continue;
            char to[40];
            if (zw_off[i]) snprintf(to, sizeof to, "@skip");
            else if (P->zk == ZK_LINUX && P->sys[0]) snprintf(to, sizeof to, "%s", P->sys);   /* its one partition, whatever the names */
            else if (!overlay_to(b->id, ZW[i].part, to, sizeof to) && !made_for(b->id, ZW[i].part, to, sizeof to)) {   /* unmatched */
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
        if (P->zk == ZK_OTHER && !P->legacy) { P->ok = false; snprintf(P->why, sizeof P->why, "RobustBoot cannot tell what this zip "
                                 "installs, so it cannot make it start from %s's partitions.", b->name); }
        if (P->zk == ZK_HYBRIS && P->sys[0] && strcmp(part_fs_of(P->sys), "ext4"))
            snprintf(P->warn, sizeof P->warn, "It runs on an Android base system (an ext4 image the zip does not carry) "
                     "in %s: flash it there too (Install > image), or it installs but does not start.", P->sys);
        if (P->legacy && !inst_remake) {
            if (P->ok && (!same || own_left(P, b->id))) {
                P->ok = false;
                snprintf(P->why, sizeof P->why, "%s's partitions were made for another kind of zip, or are too small for this one: "
                         "remake them, or install as a new system.", b->name);
            }
            return;
        }
        if (!inst_remake && (same || !P->ok)) return;
    } else if (same && !own_left(P, b->id) && !inst_remake) return;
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
    uint64_t had = 0;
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
        had += p->bytes;
    }
    if (disk < 0) { P->ok = false; snprintf(P->why, sizeof P->why, "%s has no partitions of its own to replace: "
                    "install it as a new system.", b->name); return; }
    snprintf(P->disk, sizeof P->disk, "%s", DK.disk[disk].dev);
    P->room_tot = 0;   /* the new ones go into one piece: the largest free one there is once its own are gone */
    uint64_t piece = 0;
    int names = 0;
    for (int i = 0; i < DK.nparts; i++) {
        if (DK.part[i].disk != disk) continue;
        bool goes = DK.part[i].gap;
        for (int k = 0; k < P->ndels; k++) goes |= !strcmp(DK.part[i].name, P->dels[k]);
        names += !goes;
        piece = goes ? piece + DK.part[i].bytes : 0;
        if (piece > P->room_tot) P->room_tot = piece;
    }
    P->new_sys = P->legacy ? (zip_legacy_sys + G - 1) / G * G : P->zk == ZK_ANDROID ? (sys + sys / 10 + G - 1) / G * G : P->zk == ZK_UT || P->zk == ZK_LINUX ? (P->need_sys + G - 1) / G * G :
                 (uint64_t)T[P->zk >= 0 ? P->zk : 0].sys_mib * MB;
    P->new_meta = P->need_meta ? P->legacy ? meta_bytes() : 64 * MB : 0;
    P->need_tot = P->new_sys + P->new_meta + (P->need_data ? P->need_data : G);
    if (P->legacy) for (int i = 0; i < nzx; i++) P->need_tot += ZX[i].bytes + MB;
    names += P->zk == ZK_LINUX ? 1 : 2 + (P->new_meta > 0) + (P->legacy ? nzx : 0);
    if (DK.disk[disk].entries && names > DK.disk[disk].entries) {
        P->ok = false;
        snprintf(P->why, sizeof P->why, "The partition table can name %d partitions; with this system there would be %d. Delete a "
                 "partition you do not need first.", DK.disk[disk].entries, names);
        return;
    }
    if (P->need_tot > P->room_tot) {
        P->ok = false;
        snprintf(P->why, sizeof P->why, "It needs %llu MiB in all; %s's own partitions and the unallocated space hold "
                 "%llu MiB.", (unsigned long long)(P->need_tot / MB), b->name, (unsigned long long)(P->room_tot / MB));
    }
    else {   /* the free space beside it: room for one more system stays, as for a new one (suggest) */
        uint64_t beside = P->room_tot > had ? P->room_tot - had : 0, next = (uint64_t)NEXT_GIB << 30,
                 fixed = P->need_tot - (P->need_data ? P->need_data : G);
        if (P->zk == ZK_LINUX) fixed = P->need_sys;
        if (beside / 2 > next) next = beside / 2 / G * G;
        if (beside >= next && P->room_tot >= fixed + next + 4 * G) {
            P->left = next;
            P->new_rest = (P->room_tot - next - (P->zk == ZK_LINUX ? 0 : fixed)) / MB * MB - 8 * MB;   /* 8: alignment of each */
        }
    }
    if (P->zk == ZK_HYBRIS) snprintf(P->warn, sizeof P->warn, "Then flash its Android base system image to the new "
                                     "system partition, or it installs but does not start.");
}
/* the plan file for rb-do.sh, from the plan on screen */
static bool inst_plan_write(const inst_plan *P, const boot_entry *b, const char *zip) {
    FILE *f = fopen("/tmp/rb-plan.txt", "w");
    if (!f) return false;
    char nm[48] = "";
    if (P->zk == ZK_LINUX || (zk_android(P->zk) && !zk_updates(P->zk, inst_target))) shell_name(nm, sizeof nm);   /* another system in its place: its name too */
    fprintf(f, "zip=%s\nitem=%s\nname=%s\n", zip, b->id, nm[0] ? nm : b->name);
    if (P->bootpart) fprintf(f, "bootpart=1\n");
    char rest[24] = "rest";
    if (P->new_rest) snprintf(rest, sizeof rest, "%llu", (unsigned long long)P->new_rest);
    if (P->zk == ZK_UT) {   /* install-sysimg: system made fresh (ext4); data kept only when it is ext4 already */
        fprintf(f, "pkg=%s\n", zip);
        if (inst_adb) fprintf(f, "adb=1\n");
        if (P->repart) {
            int n = plan_num();
            fprintf(f, "disk=%s\n", P->disk);
            for (int i = 0; i < P->ndels; i++) fprintf(f, "delete=%s\n", P->dels[i]);
            fprintf(f, "new=sys%d %llu ext4 sys\nnew=data%d %s ext4 data\n", n, (unsigned long long)P->new_sys, n, rest);
        } else {
            bool keep = !inst_fmt_data && !strcmp(part_fs_of(P->data), "ext4");
            fprintf(f, "use=%s sys ext4\nuse=%s data %s\n", P->sys, P->data, keep ? "keep" : "ext4");
        }
        fclose(f);
        return true;
    }
    const char *dfs = P->datafs[0] ? P->datafs : zk_android(P->zk) ? "f2fs-android" : "ext4";
    if (P->repart) {
        int n = plan_num();
        fprintf(f, "disk=%s\n", P->disk);
        for (int i = 0; i < P->ndels; i++) fprintf(f, "delete=%s\n", P->dels[i]);
        if (P->zk == ZK_ANDROID) {
            fprintf(f, "new=super%d %llu none sys\n", n, (unsigned long long)P->new_sys);
            fprintf(f, "new=md%d %llu ext4 meta\n", n, (unsigned long long)P->new_meta);
            fprintf(f, "new=data%d %s f2fs-android data\n", n, rest);
        } else if (P->legacy) {   /* as plan_write makes a new one */
            char nm2[40];
            fprintf(f, "new=super%d %llu none sys\nmap=system super%d\n", n, (unsigned long long)P->new_sys, n);
            for (int i = 0; i < nzx; i++) {
                zpart_name(ZX[i].part, n, nm2, sizeof nm2);
                fprintf(f, "new=%s %llu none other\nmap=%s %s\n", nm2, (unsigned long long)ZX[i].bytes, ZX[i].part, nm2);
            }
            if (P->new_meta) fprintf(f, "new=md%d %llu ext4 meta\n", n, (unsigned long long)P->new_meta);
            fprintf(f, "new=data%d %s %s data\n", n, rest, dfs);
        } else if (P->zk == ZK_LINUX) {   /* one partition for all of it */
            fprintf(f, "new=root%d %s none sys\n", n, rest);
            for (int i = 0; i < nzw; i++)
                if (!ZW[i].logical && strcmp(ZW[i].part, "boot")) fprintf(f, "map=%s root%d\n", ZW[i].part, n);
        } else {
            fprintf(f, "new=sys%d %llu none sys\n", n, (unsigned long long)P->new_sys);
            fprintf(f, "new=data%d %s %s data\nmap=userdata data%d\nmap=system sys%d\n", n, rest, dfs, n, n);
        }
    } else if (P->zk == ZK_ANDROID) {
        fprintf(f, "use=%s sys keep\n", P->sys);
        fprintf(f, "use=%s data %s\n", P->data, inst_fmt_data ? "f2fs-android" : "keep");
        fprintf(f, "use=%s meta %s\n", P->meta, inst_fmt_data ? "ext4" : "keep");
    } else {
        if (P->legacy) {   /* its data and metadata: what its fstab is pointed at */
            fprintf(f, "use=%s data %s\n", P->data, inst_fmt_data ? dfs : "keep");
            if (P->need_meta) fprintf(f, "use=%s meta %s\n", P->meta, inst_fmt_data ? "ext4" : "keep");
        } else if (inst_fmt_data && P->data[0]) fprintf(f, "use=%s data %s\n", P->data, dfs);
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
        text(c, "how it fits", F_BIG, C_TEXT);
        wrap_text(c, "The new system gets its own partitions, planned below; nothing of the others is written.",
                  F_SMALL, C_MUTED);
        return;
    }
    const boot_entry *b = &BOOTS[inst_target];
    inst_plan_make(&IP, inst_target);
    snprintf(t, sizeof t, IP.replace ? "replace %s" : "install over %s", b->name);
    text(c, t, F_BIG, IP.replace ? C_AMBER : C_TEXT);
    if (!strcmp(IP.cmd, "install-add")) {
        lv_label_set_text(lv_obj_get_child(c, -1), "what happens");
        snprintf(t, sizeof t, "The zip's installer runs on %s's own partitions and its boot image. The other systems are locked meanwhile.", b->name);
        wrap_text(c, t, F_SMALL, C_MUTED);
        return;
    }
    uint32_t col = item_color(inst_target);
    if (!IP.repart) {
        if (IP.need_sys) { snprintf(t, sizeof t, "system into %s", IP.sys[0] ? IP.sys : "-");
                           fit_bar(c, t, IP.need_sys, IP.room_sys, col); }
        if (IP.need_data) { snprintf(t, sizeof t, "%s into %s", IP.zk == ZK_HYBRIS ? "its files" : "data",
                                     IP.data[0] ? IP.data : "-");
                            fit_bar(c, t, IP.need_data, IP.room_data, col); }
        if (IP.need_meta) { snprintf(t, sizeof t, "metadata into %s", IP.meta[0] ? IP.meta : "-");
                            fit_bar(c, t, IP.need_meta, IP.room_meta, col); }
    } else {
        snprintf(t, sizeof t, LV_SYMBOL_WARNING "  Repartitioning: %s's partitions do not fit the zip. Removed:", b->name);
        size_t l = strlen(t);
        for (int i = 0; i < IP.ndels; i++) l += snprintf(t + l, sizeof t - l, " %s", IP.dels[i]);
        snprintf(t + l, sizeof t - l, ". Made in their space and the free space beside it: system %llu MiB%s, data ",
                 (unsigned long long)(IP.new_sys >> 20), IP.new_meta ? ", metadata" : "");
        if (IP.new_rest) {
            char ra[32], rl[32];
            rb_human_size(IP.new_rest, ra, sizeof ra); rb_human_size(IP.left, rl, sizeof rl);
            l = strlen(t);
            snprintf(t + l, sizeof t - l, "%s. %s stays free, for one more system.", ra, rl);
        } else { l = strlen(t); snprintf(t + l, sizeof t - l, "the rest."); }
        wrap_text(c, t, F_SMALL, C_AMBER);
        fit_bar(c, "all of it", IP.need_tot, IP.room_tot, col);
    }
    if (IP.zk == ZK_UT) {
        if (!IP.repart) {
            snprintf(t, sizeof t, "%s is made fresh (ext4) and Ubuntu Touch unpacked into it. Its recovery image is "
                     "never written: RobustBoot stays the recovery.", IP.sys);
            wrap_text(c, t, F_TINY, C_MUTED);
        }
        flag_switch(c, "ADB (developer mode)", "on from the first start, also when locked: for a computer to reach it",
                    &inst_adb);
    }
    if (IP.data[0] && !IP.repart) {   /* TWRP's wipe before installing, offered here */
        snprintf(t, sizeof t, "format %s first", IP.data);
        char sub[160];
        const char *now = part_fs_of(IP.data);
        if (IP.zk == ZK_UT && strcmp(now, "ext4"))
            snprintf(sub, sizeof sub, "It is %s now: formatted to ext4 in any case (Ubuntu Touch needs ext4).",
                     now[0] ? now : "empty");
        else if (IP.datafs[0] && strcmp(IP.datafs, now))
            snprintf(sub, sizeof sub, "The zip expects %s there; it is %s now: format it, or the zip may stop.",
                     IP.datafs, now[0] ? now : "empty");
        else if (zk_android(IP.zk) && zk_same(ZK_ANDROID, b->kind) && rom_vs(inst_target) != ROM_SAME)
            snprintf(sub, sizeof sub, rom_vs(inst_target) == ROM_OLDER
                     ? "This zip's Android is older than %s's: it does not start with the newer one's data."
                     : "Another ROM than %s: it seldom starts with that one's data.", b->name);
        else sub[0] = 0;
        /* on at first when the zip needs it (another filesystem there than the zip expects); the user may turn it off */
        if (!inst_fmt_set) { if (sub[0]) { inst_fmt_data = true; lv_async_call(go_now, (void *)(intptr_t)current); } inst_fmt_set = true; }
        lv_obj_t *r = flag_switch(c, t, sub[0] ? sub : NULL, &inst_fmt_data);
        lv_obj_add_event_cb(lv_obj_get_child(r, -1), zw_toggle_redraw, LV_EVENT_VALUE_CHANGED, NULL);
    }
    if (IP.own) {   /* TWRP's way, for this system alone: its partitions removed and made again for the zip */
        snprintf(t, sizeof t, "remake %s's partitions for this zip", b->name);
        lv_obj_t *r = flag_switch(c, t, "all of its partitions are erased; the other systems are not touched",
                                  &inst_remake);
        lv_obj_add_event_cb(lv_obj_get_child(r, -1), zw_toggle_redraw, LV_EVENT_VALUE_CHANGED, NULL);
    }
    if (IP.replace && IP.ok)
        wrap_text(c, "Kept: firmware, shared partitions and this phone's identity.", F_SMALL, C_GREEN);
    if (IP.warn[0]) wrap_text(c, IP.warn, F_SMALL, C_AMBER);
    if (!IP.ok) wrap_text(c, IP.why, F_SMALL, C_RED);
}

/* Multi-boot needs RobustBoot to start first: say so, and that installing it breaks nothing */
static void multiboot_gate(lv_obj_t *s) {
    lv_obj_t *g = card(s);
    lv_obj_set_style_border_width(g, 2, 0);
    lv_obj_set_style_border_color(g, lv_color_hex(C_ACCENT), 0);
    text(g, "multi-boot needs RobustBoot in boot", F_BIG, C_TEXT);
    char t[400];
    snprintf(t, sizeof t, "Needed for the boot menu. Now %s starts directly.", data_os());
    wrap_text(g, t, F_SMALL, C_MUTED);
    lv_obj_t *r = row(g, 12);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    text(r, LV_SYMBOL_OK, F_ROW, C_GREEN);
    snprintf(t, sizeof t, "%s's boot image is kept and starts from the menu. Uninstall any time.", data_os());
    lv_obj_t *w = wrap_text(r, t, F_SMALL, C_TEXT);
    lv_obj_set_flex_grow(w, 1);
    lv_obj_set_width(w, 1);
    on_tap(button(g, LV_SYMBOL_DOWNLOAD "  install RobustBoot to boot", C_ACCENT, 0xffffff, 76), SCR_RB_INSTALL);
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
/* The name of an item's own partition for one the zip names (cust -> cus2): no longer than that name, which it replaces
 * in the fstab in place */
static void zpart_name(const char *part, int n, char *out, size_t len) {
    char num[8];
    int d = snprintf(num, sizeof num, "%d", n), k = (int)strlen(part) - d;
    snprintf(out, len, "%.*s%s", k > 0 ? k : 0, part, num);
}
static int plan_num(void) {
    char a[16], b[16], c[16], x[40];
    for (int n = 2; n < 100; n++) {
        snprintf(a, sizeof a, "super%d", n); snprintf(b, sizeof b, "data%d", n); snprintf(c, sizeof c, "md%d", n);
        bool more = false;
        for (int i = 0; i < nzx; i++) { zpart_name(ZX[i].part, n, x, sizeof x); more |= part_exists(x); }
        if (!more && !part_exists(a) && !part_exists(b) && !part_exists(c)) return n;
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
    if (sl->zx) return "none";                                   /* the zip writes an image */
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
            char nm[40];
            if (sl->zx) zpart_name(ZX[sl->zx - 1].part, n, nm, sizeof nm);
            else switch (sl->role) {
            case R_SYSTEM: snprintf(nm, sizeof nm, "super%d", n); break;
            case R_DATA: snprintf(nm, sizeof nm, "data%d", n); break;
            case R_META: snprintf(nm, sizeof nm, "md%d", n); break;
            case R_CACHE: snprintf(nm, sizeof nm, "cache%d", n); break;
            case R_ROOT: if (zip_kind(sys0) == ZK_LINUX) { snprintf(nm, sizeof nm, "root%d", n); break; }
                         if (ut) { snprintf(nm, sizeof nm, "sys%d", n); break; } /* fall through */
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
            for (int k = 0; k < nsl && k < RB_MAX_SLOTS_PW; k++)
                if (SL[k].zx && !strcmp(ZX[SL[k].zx - 1].part, ZW[i].part)) sl = k;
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
    snprintf(cmd, sizeof cmd, "%sRB_AS_DEVICE=%d RB_REBOOT=%d sh /system/bin/rb-do.sh %s /tmp/rb-plan.txt", qe, inst_as_dev, inst_reboot,
             sys ? "install-item" : zip_kind(0) == ZK_UT ? "install-sysimg" : "install-zip");
    op_start(SCR_BOOT, cmd);
    finish_info(nid, bi_name);
}
