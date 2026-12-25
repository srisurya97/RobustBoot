/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Home ---------- */

static lv_obj_t *tile_base(lv_obj_t *grid, int w, int h, int target) {
    lv_obj_t *t = column(box(grid, C_CARD, R_TILE), 6);
    lv_obj_set_size(t, w, h);
    lv_obj_set_style_pad_all(t, 20, 0);
    lv_obj_set_clickable(t, true);
    on_tap(t, target);
    return t;
}

static void tile(lv_obj_t *grid, const char *sym, const char *title, const char *sub, uint32_t sym_color, int target) {
    lv_obj_t *t = tile_base(grid, (W - 2 * PAD - 16) / 2, 172, target);
    text(t, sym, &lv_font_montserrat_36, sym_color);
    spacer(t);
    wrap_text(t, th_lower(title), &lv_font_montserrat_28, C_TEXT);
    lv_obj_t *l = text(t, th_lower(sub), &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
}

/* The main job gets the full width */
static void wide_tile(lv_obj_t *grid, const char *sym, const char *title, const char *sub, int target) {
    lv_obj_t *t = tile_base(grid, LV_PCT(100), LV_SIZE_CONTENT, target);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(t, 20, 0);
    lv_obj_set_style_pad_ver(t, 26, 0);
    text(t, sym, &lv_font_montserrat_48, C_ACCENT);
    lv_obj_t *c = column(box(t, C_CARD, 0), 4);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, th_lower(title), &lv_font_montserrat_28, C_TEXT);
    wrap_text(c, th_lower(sub), &lv_font_montserrat_20, C_MUTED);
    text(t, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
}

/* Tools used now and then: a slim strip under the main tiles */
static void tool_button(lv_obj_t *strip, const char *sym, const char *label, uint32_t color, int target) {
    lv_obj_t *b = column(box(strip, C_CARD, R_IN), 6);
    lv_obj_set_size(b, 1, 112);   /* the strip's buttons share its width */
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    text(b, sym, &lv_font_montserrat_28, color);
    text(b, th_lower(label), &lv_font_montserrat_20, C_TEXT);
    on_tap(b, target);
}

static void modules_summary(char *out, int len);
static int load_boots(void);
static int default_boot(void);
typedef struct { char id[24], name[48], kind[24], kernel[64], where[96], flags[32]; } boot_entry;
static const char *boot_image_of(const boot_entry *b);
static boot_entry BOOTS[8];
static int nboots;
static bool magisk_installed(void);
static lv_obj_t *small_button(lv_obj_t *parent, const char *s, uint32_t fg);

/* Critical (identity: IMEI, calibration, keys) and do-not-touch (bootloader, firmware) partitions. Outside Backup &
 * Restore > Advanced they are never listed, offered, formatted, resized or written: every list goes through this. */
static bool rb_hidden(const char *name) {
    for (int i = 0; i < M->nparts; i++)
        if (!strcmp(M->parts[i].name, name))
            return M->parts[i].cls == RB_PART_PROTECTED || M->parts[i].cls == RB_PART_IDENTITY;
    return false;
}

/* The system whose data is in userdata: the first Android entry of the boot menu. Nothing about the OS is built
 * into RobustBoot; the name comes from the entries (read from the system's own build.prop when it is added). */
static bool item_own_parts(const char *bootid);
static const char *data_os(void) {
    load_boots();
    /* with several Android items: the one in the phone's own partitions (super, userdata), not one with its own */
    for (int i = 0; i < nboots; i++)
        if (!strcmp(BOOTS[i].kind, "android") && strcmp(BOOTS[i].id, "new") && !item_own_parts(BOOTS[i].id)) return BOOTS[i].name;
    for (int i = 0; i < nboots; i++) if (!strcmp(BOOTS[i].kind, "android")) return BOOTS[i].name;
    static char held[48];
    if (sscanf(rb_get("boot_holds", ""), "os|%47[^|]", held) == 1) return held;
    return rb_get("os_name", "Android");
}

/* What the boot partition holds now, as rbd reads it from the image header and ramdisk:
 *   boot_holds=robustboot|<version>           RobustBoot is installed there
 *   boot_holds=os|<name>|<kernel>|<bytes>     a system's own boot image (RobustBoot not installed) */
static bool rb_in_boot(void) { return !strncmp(rb_get("boot_holds", "robustboot"), "robustboot", 10); }
/*   boot_holds=robustboot|<boot's label>|<same|differs|norecovery>|<recovery's label>
 * The labels are the images' header name: "<version> <yymmddHHMM>" (empty in images built before labels).
 * True when boot holds a different RobustBoot than recovery (compared by header id: kernel + ramdisk). */
static bool rb_boot_differs(char *bl, int bn, char *rl, int rn) {
    char b[24] = "", st[16] = "", r[24] = "";
    const char *v = rb_get("boot_holds", "");
    if (strncmp(v, "robustboot|", 11)) return false;
    const char *p = v + 11, *q = strchr(p, '|');
    if (!q) return false;
    snprintf(b, sizeof b, "%.*s", (int)(q - p), p);
    p = q + 1; q = strchr(p, '|');
    if (!q) return false;
    snprintf(st, sizeof st, "%.*s", (int)(q - p), p);
    snprintf(r, sizeof r, "%s", q + 1);
    if (bl) snprintf(bl, bn, "%s", b);
    if (rl) snprintf(rl, rn, "%s", r);
    return !strcmp(st, "differs");
}
/* "0.1.0 2612151030" -> "15 Dec 10:30" (short) */
static void rb_label_short(const char *l, char *out, int n) {
    static const char *mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const char *t = strrchr(l, ' ');
    int m = t && strlen(t + 1) == 10 ? (t[3] - '0') * 10 + (t[4] - '0') : 0;
    if (m < 1 || m > 12) { snprintf(out, n, "older build"); return; }
    snprintf(out, n, "%.2s %s %.2s:%.2s", t + 5, mon[m - 1], t + 7, t + 9);
}
/* "0.1.0 2612151030" -> "0.1.0, built 2026-12-15 10:30" */
static void rb_label_text(const char *l, char *out, int n) {
    char v[16] = "", t[16] = "";
    if (!l[0] || sscanf(l, "%15s %15s", v, t) != 2 || strlen(t) != 10) { snprintf(out, n, "%s", l[0] ? l : "an older build"); return; }
    snprintf(out, n, "%s, built 20%.2s-%.2s-%.2s %.2s:%.2s", v, t, t + 2, t + 4, t + 6, t + 8);
}
static void boot_os(char *name, int nl, char *kern, int kl, uint64_t *bytes) {
    char n[48] = "", k[64] = "";
    unsigned long long b = 0;
    sscanf(rb_get("boot_holds", ""), "os|%47[^|]|%63[^|]|%llu", n, k, &b);
    snprintf(name, nl, "%s", n[0] ? n : "Android");
    snprintf(kern, kl, "%s", k[0] ? k : "?");
    *bytes = b;
}
static uint64_t part_bytes(const char *name);

static void adb_summary(char *out, int len) {
    char wifi[48];
    if (!ADB.tcp_port) snprintf(wifi, sizeof wifi, "Wi-Fi off");
    else if (ADB.npeers) snprintf(wifi, sizeof wifi, "%d connected", ADB.npeers);
    else snprintf(wifi, sizeof wifi, "Wi-Fi on :%d", ADB.tcp_port);
    snprintf(out, len, "USB %s  " LV_SYMBOL_BULLET "  %s", ADB.usb_adb ? "on" : "OFF", wifi);
}

static bool watch_unlock(int scr);
static const char *files_locked(void);
/* The cores: a bar each with how busy it was since the last look, dimmed when switched off (rb-cores.sh leaves one on while
 * nothing works). Looked at every two seconds, and only while Home is shown. */
#define MAX_CPU 16
static lv_obj_t *cpu_bar[MAX_CPU], *cpu_txt, *cpu_ma;
static lv_timer_t *cpu_timer;
static unsigned long long cpu_was[MAX_CPU][2];   /* all, idle */
static int ncpu;
static bool cpu_card;   /* a card of its own: with words; else the bars beside the phone's name */
static void cpu_gone(lv_event_t *e) { (void)e; cpu_txt = cpu_ma = NULL; if (cpu_timer) { lv_timer_delete(cpu_timer); cpu_timer = NULL; } }
static void cpu_tick(lv_timer_t *t) {
    (void)t;
    if (!cpu_txt || current != SCR_HOME) return;
    bool on[MAX_CPU] = {false};
    int busy[MAX_CPU] = {0}, sum = 0, non = 0;
    char l[256], b[64];
    FILE *f = live ? fopen("/proc/stat", "r") : NULL;
    while (f && fgets(l, sizeof l, f)) {
        int c; unsigned long long v[8] = {0}, all = 0;
        if (strncmp(l, "cpu", 3)) break;   /* they come first */
        if (!isdigit((unsigned char)l[3])) continue;
        if (sscanf(l + 3, "%d %llu %llu %llu %llu %llu %llu %llu %llu", &c, v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7) < 5 || c < 0 || c >= ncpu) continue;
        for (int i = 0; i < 8; i++) all += v[i];
        unsigned long long idle = v[3] + v[4], da = all - cpu_was[c][0], di = idle - cpu_was[c][1];
        /* a core that was off starts again with old counts: nothing to compare the first time */
        if (cpu_was[c][0] && all > cpu_was[c][0] && di <= da) busy[c] = (int)((da - di) * 100 / da);
        cpu_was[c][0] = all; cpu_was[c][1] = idle; on[c] = true;
    }
    if (f) fclose(f);
    if (!live) for (int i = 0; i < ncpu; i++) { on[i] = i < 4; busy[i] = (i * 37 + 18) % 90; }
    for (int i = 0; i < ncpu; i++) {
        lv_bar_set_value(cpu_bar[i], on[i] ? busy[i] : 0, LV_ANIM_OFF);
        lv_obj_set_style_bg_opa(cpu_bar[i], on[i] ? LV_OPA_COVER : LV_OPA_30, 0);
        if (!on[i]) { cpu_was[i][0] = 0; continue; }
        non++; sum += busy[i];
    }
    int pc = non ? sum / non : 0;   /* of the ones that are on */
    if (cpu_card) snprintf(b, sizeof b, "%d of %d core%s on  " LV_SYMBOL_BULLET "  %d%%", non, ncpu, ncpu == 1 ? "" : "s", pc);
    else snprintf(b, sizeof b, "%d%%", pc);
    lv_label_set_text(cpu_txt, b);
    if (!cpu_ma) return;
    /* what goes into the battery (+) or out of it (-): battery_current=<file>|<1 or -1: kernels count either way>.
     * On the cable the phone lives off the charger first, so without it this is what the phone uses. */
    char p[160] = ""; int sign = 1; long ma = -148;
    if (live) {
        ma = 0;
        if (sscanf(rb_get("battery_current", ""), "%159[^|]|%d", p, &sign) != 2 || rb_read_line(p, l, sizeof l)) { lv_label_set_text(cpu_ma, ""); return; }
        ma = atol(l) / 1000 * sign;
    }
    snprintf(b, sizeof b, "%s%ld mA", ma > 0 ? "+" : "", ma);
    lv_label_set_text(cpu_ma, b);
    lv_obj_set_style_text_color(cpu_ma, lv_color_hex(ma < 0 ? C_AMBER : C_GREEN), 0);
}
static bool cpu_bars(lv_obj_t *r, int w, int h) {
    char p[64];
    for (ncpu = 0; ncpu < MAX_CPU; ncpu++) {
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d", ncpu);
        if (live ? access(p, F_OK) != 0 : ncpu == 8) break;
    }
    for (int i = 0; i < ncpu; i++) {
        lv_obj_t *b = cpu_bar[i] = lv_bar_create(r);
        lv_obj_set_size(b, w, h);   /* taller than wide: it fills upwards */
        lv_obj_set_style_radius(b, 4, 0);
        lv_obj_set_style_radius(b, 4, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(b, lv_color_hex(th_mix(C_CARD, C_TEXT, 25)), 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
        lv_obj_set_clickable(b, false);
    }
    return ncpu > 0;
}
static void cpu_watch(lv_obj_t *label) {
    cpu_txt = label;
    lv_obj_add_event_cb(cpu_txt, cpu_gone, LV_EVENT_DELETE, NULL);
    cpu_tick(NULL);
    if (live && !cpu_timer) cpu_timer = lv_timer_create(cpu_tick, 2000, NULL);
}
static void cpu_beside(lv_obj_t *r) {
    if (!cpu_bars(r, 12, 36)) return;
    cpu_card = false;
    lv_obj_t *l = text(r, "", &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_width(l, 58);   /* "100%": the bars do not move with it */
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    cpu_watch(l);
}
static void cpu_tile(lv_obj_t *grid) {
    lv_obj_t *t = tile_base(grid, (W - 2 * PAD - 16) / 2, 172, SCR_HOME);
    lv_obj_set_clickable(t, false);   /* it only shows */
    if (!cpu_bars(row(t, 8), 16, 52)) { lv_obj_delete(t); return; }
    cpu_card = true;
    spacer(t);
    lv_obj_t *tr = row(t, 8);
    text(tr, th_lower("CPU"), &lv_font_montserrat_28, C_TEXT);
    spacer(tr);
    cpu_ma = text(tr, "", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *l = text(t, "", &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    cpu_watch(l);
}
static lv_obj_t *build_home(void) {
    if (live && access("/tmp/rb-home", F_OK)) {   /* the menu was left: remembered Wi-Fi may start (rb-ui-start.sh) */
        FILE *f = fopen("/tmp/rb-home", "w");
        if (f) fclose(f);
    }
    lv_obj_t *s = screen_base();
    status_bar(s, "RobustBoot", -1);

    lv_obj_t *c = card(s);
    lv_obj_t *hr = row(c, 5);
    lv_obj_t *dn = text(hr, rb_get("device_name", "Unknown device"), &lv_font_montserrat_36, C_TEXT);
    lv_obj_set_size(dn, 1, lv_font_get_line_height(&lv_font_montserrat_36));
    lv_obj_set_flex_grow(dn, 1);
    lv_label_set_long_mode(dn, LV_LABEL_LONG_DOT);
    if (magisk_installed()) cpu_beside(hr);   /* else a card of its own, next to ADB */
    char line[160];
    snprintf(line, sizeof line, "%s  " LV_SYMBOL_BULLET "  kernel %s", rb_get("codename", "?"), rb_get("kernel", "?"));
    lv_obj_t *kl = text(c, line, &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_size(kl, LV_PCT(100), lv_font_get_line_height(&lv_font_montserrat_20));
    lv_label_set_long_mode(kl, LV_LABEL_LONG_DOT);
    lv_obj_t *chips = row(c, 10);
    lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(chips, 10, 0);
    const char *dst = rb_get("devstatus", "");
    if (!strcmp(dst, "wrong")) chip(chips, LV_SYMBOL_WARNING " Built for another phone: read-only", C_RED);
    else if (!strcmp(dst, "unverified")) chip(chips, LV_SYMBOL_WARNING " Unconfirmed phone: no partition table changes", C_AMBER);
    /* partitions the profile and the built-in rules do not explain (left alone), or profile names this phone
     * lacks: the profile may be for another layout (rb-part-class.sh) */
    if (rb_get("parts_unknown", NULL) || rb_get("parts_missing", NULL))
        chip(chips, LV_SYMBOL_WARNING " Unknown partitions: left alone", C_AMBER);
    if (strcmp(rb_get("guard", "on"), "on")) chip(chips, LV_SYMBOL_WARNING " Write guard OFF", C_RED);
    snprintf(line, sizeof line, !strcmp(rb_get("booted_from", "boot partition"), "recovery") ? "Running in recovery mode"
             : "Running from the %s", rb_get("booted_from", "boot partition"));
    chip(chips, line, C_ACCENT);
    if (watch_unlock(SCR_HOME)) chip(chips, LV_SYMBOL_REFRESH " Unlocking /data", C_ACCENT);
    else if (files_locked()) chip(chips, LV_SYMBOL_EYE_CLOSE " Files locked by Android", C_AMBER);

    if (!rb_in_boot()) {
        /* Started from recovery and the boot partition still holds the system's own image */
        lv_obj_t *ib = card(s);
        lv_obj_set_style_border_width(ib, 2, 0);
        lv_obj_set_style_border_color(ib, lv_color_hex(C_ACCENT), 0);
        lv_obj_t *ir = row(ib, 14);
        text(ir, LV_SYMBOL_DOWNLOAD, &lv_font_montserrat_28, C_ACCENT);
        lv_obj_t *ic = column(box(ir, C_CARD, 0), 4);
        lv_obj_set_size(ic, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(ic, 1);
        lv_obj_set_width(ic, 1);
        text(ic, "RobustBoot is not in boot yet", &lv_font_montserrat_24, C_TEXT);
        snprintf(line, sizeof line, "Needed for the boot menu.");
        wrap_text(ic, line, &lv_font_montserrat_20, C_MUTED);
        lv_obj_t *go = small_button(ir, "Install", C_ACCENT);
        on_tap(go, SCR_RB_INSTALL);
    } else {
        char bl[24], rl[24];
        if (rb_boot_differs(bl, sizeof bl, rl, sizeof rl)) {
            /* boot holds an other RobustBoot than recovery (recovery was updated, or boot was) */
            lv_obj_t *ib = card(s);
            lv_obj_set_style_border_width(ib, 2, 0);
            lv_obj_set_style_border_color(ib, lv_color_hex(C_AMBER), 0);
            lv_obj_t *ir = row(ib, 14);
            text(ir, LV_SYMBOL_REFRESH, &lv_font_montserrat_28, C_AMBER);
            lv_obj_t *ic = column(box(ir, C_CARD, 0), 4);
            lv_obj_set_size(ic, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(ic, 1);
            lv_obj_set_width(ic, 1);
            text(ic, "RobustBoot in boot differs", &lv_font_montserrat_24, C_TEXT);
            char bs[24], rs[24];
            rb_label_short(bl, bs, sizeof bs);
            rb_label_short(rl, rs, sizeof rs);
            snprintf(line, sizeof line, "Boot: %s  " LV_SYMBOL_BULLET "  recovery: %s", bs, rs);
            wrap_text(ic, line, &lv_font_montserrat_20, C_MUTED);
            lv_obj_t *go = small_button(ir, "Update", C_AMBER);
            on_tap(go, SCR_RB_UPDATE);
        }
    }

    lv_obj_t *grid = row(s, 16);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 16, 0);

    int protected_n = 0;
    for (int i = 0; i < M->nparts; i++) protected_n += M->parts[i].cls == RB_PART_PROTECTED;
    char br[128], adb[96], parts[96];
    if (nsnaps) snprintf(br, sizeof br, "%d snapshot%s  " LV_SYMBOL_BULLET "  latest %s on %s", nsnaps, nsnaps == 1 ? "" : "s",
                         SNAPS[0].id, SNAPS[0].where);
    else snprintf(br, sizeof br, "No snapshots yet");
    adb_summary(adb, sizeof adb);
    snprintf(parts, sizeof parts, "%d locked by the guard", protected_n);
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++)
        if (STOR[k].mounted && !strcmp(STOR[k].kind, "sd")) {
            char fr[32];
            rb_human_size(STOR[k].avail, fr, sizeof fr);
            snprintf(parts, sizeof parts, "Files  " LV_SYMBOL_BULLET "  SD card %s free", fr);
            break;
        }

    /* Organised by how often a job comes up: the safety net first, then the jobs a recovery is for, then
     * tools in a strip. Every TWRP main-menu entry is one tap away. */
    char mods[96];
    bool magisk = magisk_installed();
    if (magisk) modules_summary(mods, sizeof mods);
    wide_tile(grid, LV_SYMBOL_SAVE, "Backup & Restore", br, SCR_BACKUP);
    tile(grid, LV_SYMBOL_DOWNLOAD, "Install", "Zip, image, sideload", C_GREEN, SCR_INSTALL_FROM);
    tile(grid, LV_SYMBOL_TRASH, "Wipe", "Factory reset, cache, data", C_RED, SCR_WIPE);
    tile(grid, LV_SYMBOL_DRIVE, "Partitions & filesystem", parts, C_ACCENT, SCR_STORAGE);
    if (magisk) tile(grid, LV_SYMBOL_GPS, "Modules", mods, C_ACCENT, SCR_MODULES);   /* Magisk's modules, once it is installed */
    char boots[96];
    load_boots();
    if (!rb_in_boot()) snprintf(boots, sizeof boots, "%s starts directly", data_os());
    else if (nboots) snprintf(boots, sizeof boots, "%d system%s  " LV_SYMBOL_BULLET "  %s", nboots, nboots == 1 ? "" : "s",
                         BOOTS[default_boot() < 0 ? 0 : default_boot()].name);
    else snprintf(boots, sizeof boots, "Boot menu");
    tile(grid, LV_SYMBOL_LIST, "Operating systems", boots, C_ACCENT, SCR_BOOT);
    tile(grid, LV_SYMBOL_USB, "ADB", adb, C_GREEN, SCR_ADB);
    if (!magisk) cpu_tile(grid);   /* the place the modules have otherwise */
    lv_obj_t *strip = row(s, 12);
    tool_button(strip, LV_SYMBOL_WIFI, "Wi-Fi", C_ACCENT, SCR_WIFI);
    tool_button(strip, LV_SYMBOL_FILE, "Logs", C_ACCENT, SCR_LOGS);
    tool_button(strip, LV_SYMBOL_KEYBOARD, "Terminal", C_ACCENT, SCR_TERMINAL);
    tool_button(strip, LV_SYMBOL_SETTINGS, "Settings", C_ACCENT, SCR_SETTINGS);
    tool_button(strip, LV_SYMBOL_POWER, "Reboot", C_AMBER, SCR_REBOOT);

    spacer(s);
    lv_obj_t *hint = text(s, "Touch, or Volume keys + Power", &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(hint, LV_PCT(100));
    return s;
}
