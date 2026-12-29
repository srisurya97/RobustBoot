/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Install a zip (TWRP: flash_confirm, zip queue, options) ---------- */

/* Installing: into a boot item that exists (an update), or into a new boot item made in the boot item editor */
static int inst_target = 0;     /* index into BOOTS */
static bool role_part(const char *bootid, const char *role, char *out, size_t len);
static uint64_t zip_need(char *how, int hl, uint64_t *sysp);
static void multiboot_gate(lv_obj_t *s);
static uint32_t item_color(int b);
static void disk_map(lv_obj_t *parent, int k, bool pick);
static void disk_map_now(lv_obj_t *parent, int k, bool pick);
static int plan_scr = SCR_BI_DISK;   /* the screen the plan is edited on: the hand editor, or Install's Room */
static void legend(lv_obj_t *parent);
static void legend_with(lv_obj_t *parent, bool planner);
#define C_LOCKED 0x2f3542
static char bi_name[40] = "My system";   /* the new system's name in the boot menu */
/* Install's choice: >= 0 a system in BOOTS (update or replace), INTO_PHONE the phone's own partitions, INTO_NEW a new
 * system on partitions of its own, INTO_UNSET worked out from the zip (same kind first) */
#define INTO_NEW (-1)
#define INTO_PHONE (-2)
#define INTO_UNSET (-9)
static int inst_into = INTO_UNSET;
static bool inst_asked;   /* "Where should this zip go?" was answered for this zip */
/* TWRP's zip queue: more zips run after the chosen one, into the same partitions (rb-do.sh RB_EXTRA) */
#define QMAX 4
static char QZ[QMAX][600];
static int nq;
static bool add_queue_mode;   /* the zip picker adds to the queue */
static void queue_env(char *out, size_t len) {   /* RB_EXTRA='a|b' (paths with ' or | are never queued) */
    out[0] = 0;
    if (!nq) return;
    size_t n = snprintf(out, len, "RB_EXTRA='");
    for (int i = 0; i < nq && n < len; i++) n += snprintf(out + n, len - n, "%s%s", i ? "|" : "", QZ[i]);
    if (n < len) snprintf(out + n, len - n, "' ");
}
static void finish_info(const char *id, const char *name) {   /* after op_start: what Start it now starts */
    op_was_install = true;
    snprintf(op_new_id, sizeof op_new_id, "%s", id);
    snprintf(op_new_name, sizeof op_new_name, "%s", name);
}
static bool inst_phone;   /* Install into the phone's own partitions (Where step) */
static int add_back = SCR_BOOT;  /* where "Add a system" returns to (Boot, or Install's "New system") */
static int add_force = -2;      /* the room the plan uses: -2 the suggestion's, -1 free space only, >= 0 shrink that */

static void choice_row_as_is(lv_obj_t *parent, bool on, const char *title, const char *sub, int *dst, int val, int target) {
    lv_obj_t *r = list_row(row(parent, 16));
    lv_obj_t *c = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(c, 1, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    wrap_text_as_is(c, title, F_ROW, C_TEXT);
    if (sub) wrap_text_as_is(c, sub, F_SMALL, C_MUTED);
    radio(r, on);
    on_pick(r, target, dst, val);
}

static void zip_writes_card(lv_obj_t *s, bool multiboot, const boot_entry *target);
/* An install's options: set from Settings each time a zip is chosen, changeable for this one install */
static bool inst_keep_boot = true, inst_wipe, inst_reboot, inst_as_dev;   /* as_dev: a zip for another phone name */
/* what a package installs: an index into the system-type catalogue (os-types.conf); ZK_OTHER: none of them */
#define ZK_OTHER (-1)
static int ZK_ANDROID = -9, ZK_HYBRIS = -9, ZK_UT = -9, ZK_LINUX = -9;
static void zk_init(void) {
    ZK_ANDROID = rb_ostype_id("android");
    ZK_HYBRIS = rb_ostype_id("hybris");
    ZK_UT = rb_ostype_id("ubuntu-touch");
    ZK_LINUX = rb_ostype_id("linux");   /* one partition, written as an image: installing over it erases it */
}
static const char *zk_name(int zk) {
    const rb_ostype *T;
    return zk >= 0 && zk < rb_ostypes(&T) ? T[zk].name : "something RobustBoot does not know";
}
/* the item already holds this kind of system (its kind= is the catalogue id) */
static bool zk_same(int zk, const char *kind) {
    const rb_ostype *T;
    return zk >= 0 && zk < rb_ostypes(&T) && !strcmp(T[zk].id, kind);
}
/* An Android zip over an Android already there: the same ROM (an update keeps its data), another one, or an older Android
 * (neither starts with the data of what was there). The zip says it in its metadata; an item remembers it (rom=, sdk=:
 * rb-do.sh item_rom_set). One installed before that is told by the first word of its name. */
enum { ROM_SAME, ROM_OTHER, ROM_OLDER };
static void zip_rom(char *rom, size_t len, int *sdk) {
    static char last[600], r[64];
    static int s;
    char path[600];
    rom[0] = 0;
    *sdk = 0;
    if (sel_entry < 0 || sel_entry >= nent) return;
    snprintf(path, sizeof path, "%s/%s", cwd, ENT[sel_entry].name);
    if (strcmp(path, last)) {
        char cmd[800], l[400];
        snprintf(last, sizeof last, "%s", path);
        r[0] = 0;
        s = 0;
        if (strchr(path, '\'')) return;
        snprintf(cmd, sizeof cmd, "unzip -p '%s' META-INF/com/android/metadata 2>/dev/null", path);
        FILE *f = popen(cmd, "r");
        while (f && fgets(l, sizeof l, f)) {
            char dev[64];   /* product and device alike: the phone maker's words, many ROMs copy them */
            if (sscanf(l, "post-build=%*[^/]/%63[^/]/%63[^:]", r, dev) == 2 && !strcmp(r, dev)) r[0] = 0;
            sscanf(l, "post-sdk-level=%d", &s);
        }
        if (f) pclose(f);
    }
    snprintf(rom, len, "%s", r);
    *sdk = s;
}
/* The phones the zip's own script allows, when this one is not among them ("" else): rb-img.sh reads it, as rb-do.sh does */
static const char *zip_other_device(void) {
    static char last[600], d[120];
    char path[600], cmd[800], l[64];
    if (!live || sel_entry < 0 || sel_entry >= nent) return "";
    snprintf(path, sizeof path, "%s/%s", cwd, ENT[sel_entry].name);
    if (!strcmp(path, last)) return d;
    snprintf(last, sizeof last, "%s", path);
    d[0] = 0;
    inst_as_dev = false;   /* chosen anew for every zip */
    if (strchr(path, '\'')) return d;
    snprintf(cmd, sizeof cmd, "BB=/rb/bin/busybox; . /system/bin/rb-img.sh; zip_other_device '%s'", path);
    FILE *f = popen(cmd, "r");
    while (f && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        size_t n = strlen(d);
        snprintf(d + n, sizeof d - n, "%s%s", n ? ", " : "", l);
    }
    if (f) pclose(f);
    return d;
}
static int rom_vs(int i) {
    char rom[64], have[64];
    int sdk, was = 0;
    const char *v;
    zip_rom(rom, sizeof rom, &sdk);
    for (int k = 0; (v = rb_get_n("bootrom", k)); k++) {
        size_t il = strlen(BOOTS[i].id);
        if (strncmp(v, BOOTS[i].id, il) || v[il] != '|') continue;
        const char *h = v + il + 1, *q = strchr(h, '|');
        snprintf(have, sizeof have, "%.*s", q ? (int)(q - h) : (int)strlen(h), h);
        was = q ? atoi(q + 1) : 0;
        if (sdk && was && sdk < was) return ROM_OLDER;
        if (rom[0] && have[0]) return !strcmp(rom, have) ? ROM_SAME : ROM_OTHER;
        break;   /* one of them does not say it: by their names */
    }
    const char *a = bi_name, *b = BOOTS[i].name;
    size_t n = strcspn(a, " "), m = strcspn(b, " ");
    return n == m && strncasecmp(a, "Android", n) && !strncasecmp(a, b, n) ? ROM_SAME : ROM_OTHER;
}
/* an Android without a super partition says no kind of its own (ZK_OTHER): it is one all the same */
static uint64_t zip_legacy_sys;
static bool zk_android(int zk) { return zk == ZK_ANDROID || (zk == ZK_OTHER && zip_legacy_sys); }
static bool zk_updates(int zk, int i) { if (zk_android(zk)) zk = ZK_ANDROID; return zk_same(zk, BOOTS[i].kind) && zk != ZK_LINUX && (zk != ZK_ANDROID || rom_vs(i) == ROM_SAME); }
typedef struct {
    int zk;                       /* what the zip installs */
    bool replace, ok, bootpart;   /* another kind than the target; it fits; the target is the one in boot */
    bool repart;                  /* its partitions lack one the zip needs: removed and made again in their space */
    char sys[40], data[40], meta[40], why[300], warn[300], disk[20], datafs[16];
    char dels[6][40];
    int ndels;
    char mfrom[16][32], mto[16][40];   /* the overlay: the zip's partition names onto the target's (@skip: unticked) */
    int nmap;
    int nunm;                     /* the zip's partitions the target has none for (unmatched) */
    char unm[8][32];
    bool own;                     /* the target has partitions of its own (it can be remade, TWRP-style) */
    uint64_t need_sys, room_sys, need_data, room_data, need_meta, room_meta, need_tot, room_tot;
    bool legacy;                  /* an Android without a super partition: system and more, an image each */
    uint64_t new_sys, new_meta;   /* repartition: the sizes made (data gets the rest) */
    uint64_t left, new_rest;      /* free space beside it that stays free for one more system; data's size then (0: all of it) */
    const char *cmd;              /* install | install-item | install-zip */
} inst_plan;
static bool inst_fmt_data;        /* format the target's data partition first (TWRP: wipe before installing) */
static bool inst_fmt_set;         /* inst_fmt_data decided for this target: from then on it is the user's switch */
static bool inst_adb;             /* Ubuntu Touch: developer mode (ADB) on from the first start */
static bool inst_remake;          /* remake the target's own partitions for this zip (all of them erased, TWRP-style) */
static inst_plan IP;
static void zip_skipped(char *out, size_t len);
static void inst_plan_make(inst_plan *P, int target);
static bool inst_plan_write(const inst_plan *P, const boot_entry *b, const char *zip);
static void shell_name(char *out, size_t len) {   /* bi_name for the shell: letters, digits, space . _ - only */
    size_t j = 0;
    for (const char *c = bi_name; *c && j < len - 1; c++)
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr(" ._-", *c)) out[j++] = *c;
    out[j] = 0;
}
static void install_go(void) {
    static char cmd[3500];
    char qe[2500];
    queue_env(qe, sizeof qe);
    if (sel_entry < 0 || sel_entry >= nent) return;
    char path[600];
    snprintf(path, sizeof path, "%s/%s", cwd, ENT[sel_entry].name);
    load_boots();
    if (inst_target < 0 || inst_target >= nboots) return;
    const boot_entry *b = &BOOTS[inst_target];
    inst_plan_make(&IP, inst_target);   /* checked again: what is on screen is what runs */
    if (!IP.ok) return;
    if (!strcmp(IP.cmd, "install")) {   /* the phone's own partitions: the zip's own installer, as TWRP runs it */
        char skip[300], fmt[80] = "", nm[48] = "";
        zip_skipped(skip, sizeof skip);
        if (!zk_updates(IP.zk, inst_target) && zk_android(IP.zk)) shell_name(nm, sizeof nm);   /* another ROM: its name too */
        if (inst_fmt_data && IP.data[0])
            snprintf(fmt, sizeof fmt, "%s:%s", IP.data, IP.datafs[0] ? IP.datafs : zk_android(IP.zk) ? "f2fs-android" : "ext4");
        snprintf(cmd, sizeof cmd, "%sRB_AS_DEVICE=%d RB_ITEM_ID='%s' RB_ITEM_NAME='%s' RB_SKIP='%s' RB_FORMAT='%s' RB_KEEP_BOOT=%d RB_WIPE_CACHE=%d "
                 "RB_REBOOT=%d sh /system/bin/rb-do.sh install", qe, inst_as_dev, b->id, nm, skip, fmt, inst_keep_boot, inst_wipe, inst_reboot);
        sh_arg(cmd, sizeof cmd, path);
        op_start(SCR_HOME, cmd);
        finish_info(b->id, nm[0] ? nm : b->name);
        return;
    }
    if (!strcmp(IP.cmd, "install-add")) {
        snprintf(cmd, sizeof cmd, "%sRB_AS_DEVICE=%d RB_WIPE_CACHE=%d RB_REBOOT=%d sh /system/bin/rb-do.sh install-add", qe, inst_as_dev, inst_wipe, inst_reboot);
        sh_arg(cmd, sizeof cmd, path);
        sh_arg(cmd, sizeof cmd, b->id);
        op_start(SCR_HOME, cmd);
        finish_info(b->id, b->name);
        return;
    }
    /* its own partitions: updated (data kept), replaced (formatted), or repartitioned for the zip */
    if (!inst_plan_write(&IP, b, path)) return;
    /* formatting its data first is in the plan (use= ... f2fs-android), from the fit card's switch */
    snprintf(cmd, sizeof cmd, "%sRB_AS_DEVICE=%d RB_WIPE_CACHE=%d RB_REBOOT=%d RB_REPLACE=1 sh /system/bin/rb-do.sh %s /tmp/rb-plan.txt",
             qe, inst_as_dev, inst_wipe, inst_reboot, IP.cmd);
    op_start(SCR_HOME, cmd);
    char nm[48] = "";
    if (IP.zk == ZK_LINUX || (zk_android(IP.zk) && !zk_updates(IP.zk, inst_target))) shell_name(nm, sizeof nm);
    finish_info(b->id, nm[0] ? nm : b->name);
}


static bool zip_chosen_now(void);
static void fit_card(lv_obj_t *s);
static int plan_num(void);
static lv_obj_t *build_add(void);
static lv_obj_t *build_add_disk(void);
static void add_from_chosen(void);
static void install_phone_go(void) {
    static char cmd[3500];
    char qe[2500];
    queue_env(qe, sizeof qe);
    if (sel_entry < 0 || sel_entry >= nent) return;
    char path[600], skip[300], nm[48];
    snprintf(path, sizeof path, "%s/%s", cwd, ENT[sel_entry].name);
    zip_skipped(skip, sizeof skip);
    shell_name(nm, sizeof nm);
    snprintf(cmd, sizeof cmd, "%sRB_AS_DEVICE=%d RB_SKIP='%s' RB_FORMAT='%s' RB_KEEP_BOOT=1 RB_ITEM_NAME='%s' RB_WIPE_CACHE=%d "
             "RB_REBOOT=%d sh /system/bin/rb-do.sh install", qe, inst_as_dev, skip, inst_fmt_data ? "userdata:f2fs-android" : "",
             nm[0] ? nm : "Android", inst_wipe, inst_reboot);
    sh_arg(cmd, sizeof cmd, path);
    op_start(SCR_HOME, cmd);
    char id[24];   /* as rb-do.sh makes it: lower case, other characters one -, 20 at most */
    int k = 0;
    for (const char *c = nm[0] ? nm : "Android"; *c && k < 20; c++) {
        char ch = (char)tolower((unsigned char)*c);
        if (isalnum((unsigned char)ch)) id[k++] = ch;
        else if (k && id[k - 1] != '-') id[k++] = '-';
    }
    while (k && id[k - 1] == '-') k--;
    id[k] = 0;
    finish_info(id, nm[0] ? nm : "Android");
}
static lv_obj_t *build_install_one(void);
static bool addon_zip_now(void);           /* 27b-addon.c */
static lv_obj_t *build_addon_add(void);
static bool where_shown;
static lv_obj_t *build_install(void) {
    if (!zip_chosen_now()) return build_add();   /* no package yet: pick one */
    if (addon_zip_now()) return build_addon_add();
    return build_install_one();
}
static lv_obj_t *build_where(void) {   /* the question first, also for a zip that was here before */
    inst_asked = false;
    where_shown = true;
    lv_obj_t *s = build_install();
    where_shown = false;
    return s;
}
