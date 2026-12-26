/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Home ---------- */

static bool magisk_installed(void);
static bool addons_there(void);
static void addon_tiles(lv_obj_t *s, lv_obj_t **fill);
static bool home_low;   /* more than six cards: low ones */
/* A job: a card with its icon, its name, and under it how things stand there now */
static lv_obj_t *home_card(lv_obj_t *s, lv_obj_t **fill, const char *sym, const char *name, const char *now, uint32_t color, int target) {
    lv_obj_t *r = *fill;   /* the row being filled: its cards share the width, the rows share the height there is */
    const int cols = W > H ? 4 : 2;
    if (!r || (int)lv_obj_get_child_count(r) >= cols) {
        r = *fill = row(s, 14);
        lv_obj_set_flex_grow(r, 1);
        lv_obj_set_style_min_height(r, 154, 0);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    }
    lv_obj_t *c = column(box(r, C_CARD, R_CARD), 0);
    lv_obj_set_size(c, 1, LV_PCT(100));
    lv_obj_set_flex_grow(c, 1);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_hor(c, 26, 0);
    lv_obj_set_style_pad_ver(c, 10, 0);
    lv_obj_t *ic = text(c, sym, F_HEAD, color);
    if (home_low) {   /* low cards: the icon beside the name, not over it */
        lv_obj_set_floating(ic, true);
        lv_obj_align(ic, LV_ALIGN_TOP_RIGHT, 0, 12);
    }
    lv_obj_t *nl = text(c, name, F_HEAD, C_TEXT);
    lv_point_t sz;
    const int room = (W - 2 * PAD - 14 * (cols - 1)) / cols - 2 * 26 - (home_low ? 50 : 0);
    lv_text_get_size(&sz, name, F_HEAD, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (sz.x > room) {   /* a long name (an add-on's own): smaller and below the icon; dots when even that is too long */
        lv_obj_set_style_text_font(nl, F_ROW, 0);
        if (home_low) lv_obj_set_style_pad_top(nl, 46, 0);
        lv_obj_set_size(nl, LV_PCT(100), lv_font_get_line_height(F_ROW) + (home_low ? 46 : 0));
        lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
    }
    lv_obj_t *l = text(c, now, F_SMALL, C_MUTED);
    lv_obj_set_size(l, LV_PCT(100), lv_font_get_line_height(F_SMALL));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    on_tap(c, target);
    mark_control(c);
    return c;
}

/* Tools used now and then: a slim strip under the list */
static void tool_button(lv_obj_t *strip, const char *sym, const char *label, int target) {
    lv_obj_t *b = column(box(strip, C_CARD, R_TILE), 6);
    lv_obj_set_size(b, 1, 116);   /* the strip's buttons share its width */
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    text(b, sym, F_BIG, C_ACCENT);
    text(b, label, F_SMALL, C_TEXT);
    on_tap(b, target);
    mark_control(b);
}

static void modules_summary(char *out, int len);
static int load_boots(void);
static int default_boot(void);
typedef struct { char id[24], name[48], kind[24], kernel[64], where[96], flags[32]; } boot_entry;
static const char *boot_image_of(const boot_entry *b);
static boot_entry BOOTS[8];
static int nboots;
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
    snprintf(out, len, "USB %s, %s", ADB.usb_adb ? "on" : "OFF", wifi);
}

static bool watch_unlock(int scr);
static const char *files_locked(void);
/* The cores: a bar each with how busy it was since the last look, dimmed when switched off (rb-cores.sh leaves one on while
 * nothing works). Looked at every two seconds, and only while Home is shown. */
#define MAX_CPU 16
static lv_obj_t *cpu_bar[MAX_CPU], *cpu_txt, *cpu_sub, *cpu_deg, *cpu_ma;
static lv_timer_t *cpu_timer;
static unsigned long long cpu_was[MAX_CPU][2];   /* all, idle */
static int ncpu;
static void cpu_gone(lv_event_t *e) { (void)e; cpu_txt = cpu_sub = cpu_deg = cpu_ma = NULL; if (cpu_timer) { lv_timer_delete(cpu_timer); cpu_timer = NULL; } }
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
    snprintf(b, sizeof b, "%d%%", pc);
    label_to(cpu_txt, b);
    snprintf(b, sizeof b, "%d of %d cores", non, ncpu);
    label_to(cpu_sub, b);
    if (cpu_deg) {
        int c = cpu_temp();
        snprintf(b, sizeof b, "%d\xC2\xB0", c);
        label_to(cpu_deg, b);
        lv_obj_set_style_text_color(cpu_deg, lv_color_hex(th_ink(c >= 80 ? C_RED : c >= 70 ? C_AMBER : C_TEXT)), 0);
    }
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
    lv_obj_set_style_text_color(cpu_ma, lv_color_hex(th_ink(ma < 0 ? C_TEXT : C_GREEN)), 0);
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
        lv_obj_set_style_bg_color(b, lv_color_hex(th_mix(C_CARD, C_TEXT, 18)), 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
        lv_obj_set_clickable(b, false);
    }
    return ncpu > 0;
}
/* the phone's state in one card: the cores, how busy, how warm, what the battery gives or takes */
static lv_obj_t *figure(lv_obj_t *r, const char *what, lv_obj_t **sub) {
    lv_obj_t *c = column(box(r, C_CARD, 0), 0);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_t *l = text(c, "", F_BIG, C_TEXT), *w = text(c, what, F_TINY, C_MUTED);
    if (sub) *sub = w;
    return l;
}
static void cpu_card(lv_obj_t *s) {
    lv_obj_t *r = row_box(s, C_CARD, R_CARD, 7);
    lv_obj_set_style_pad_hor(r, 26, 0);
    lv_obj_set_style_pad_ver(r, 16, 0);
    if (!cpu_bars(r, 14, 58)) { lv_obj_delete(r); return; }
    lv_obj_t *f = row(r, 0);
    lv_obj_set_width(f, 1);
    lv_obj_set_flex_grow(f, 1);
    lv_obj_set_flex_align(f, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(f, 24, 0);
    cpu_txt = figure(f, "cores", &cpu_sub);
    if (cpu_temp()) cpu_deg = figure(f, "temperature", NULL);
    if (!live || rb_get("battery_current", NULL)) cpu_ma = figure(f, "battery", NULL);
    lv_obj_add_event_cb(cpu_txt, cpu_gone, LV_EVENT_DELETE, NULL);
    cpu_tick(NULL);
    if (live && !cpu_timer) cpu_timer = lv_timer_create(cpu_tick, 2000, NULL);
}
/* RobustBoot in the boot partition: not there, or another build than this one */
static void boot_note(lv_obj_t *s, uint32_t color, const char *what, const char *more, const char *act, int target) {
    lv_obj_t *r = row_box(s, C_CARD, R_CARD, 16);
    lv_obj_set_style_border_color(r, lv_color_hex(color), 0);
    lv_obj_set_style_pad_all(r, 12, 0);
    lv_obj_set_style_pad_left(r, 26, 0);
    lv_obj_t *c = column(box(r, C_CARD, 0), 0);
    lv_obj_set_size(c, 1, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    wrap_text_as_is(c, what, F_ROW, C_TEXT);
    wrap_text_as_is(c, more, F_TINY, C_MUTED);
    on_tap(small_button(r, act, C_TEXT), target);
}
static lv_obj_t *build_home(void) {
    if (live && access("/tmp/rb-home", F_OK)) {   /* the menu was left: remembered Wi-Fi may start (rb-ui-start.sh) */
        FILE *f = fopen("/tmp/rb-home", "w");
        if (f) fclose(f);
    }
    lv_obj_t *s = screen_base();
    column(s, 14);
    lv_obj_set_style_pad_bottom(s, 14, 0);
    status_row(s, NULL, -1);
    text(s, rb_get("device_name", "Unknown device"), F_HEAD, C_TEXT);

    char line[200];
    const char *from = rb_get("booted_from", "boot partition");
    snprintf(line, sizeof line, "%s, kernel %s, running %s", rb_get("codename", "?"), rb_get("kernel", "?"),
             !strcmp(from, "recovery") ? "in recovery mode" : from);
    lv_obj_t *kl = text(s, line, F_SMALL, C_MUTED);
    lv_obj_set_size(kl, LV_PCT(100), lv_font_get_line_height(F_SMALL));
    lv_obj_set_style_margin_top(kl, -14, 0);
    lv_label_set_long_mode(kl, LV_LABEL_LONG_DOT);

    lv_obj_t *chips = row(s, 10);   /* only what is not as usual */
    lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(chips, 10, 0);
    const char *dst = rb_get("devstatus", "");
    if (!strcmp(dst, "wrong")) chip(chips, LV_SYMBOL_WARNING " Built for another phone: read-only", C_RED);
    else if (!strcmp(dst, "unverified")) chip(chips, LV_SYMBOL_WARNING " Unconfirmed phone: no partition table changes", C_AMBER);
    /* partitions the profile and the built-in rules do not explain (left alone), or profile names this phone
     * lacks: the profile may be for another layout (rb-part-class.sh) */
    if (rb_get("parts_unknown", NULL) || rb_get("parts_missing", NULL))
        chip(chips, LV_SYMBOL_WARNING " unknown partitions: left alone", C_AMBER);
    if (strcmp(rb_get("guard", "on"), "on")) chip(chips, LV_SYMBOL_WARNING " Write guard OFF", C_RED);
    if (watch_unlock(SCR_HOME)) chip(chips, LV_SYMBOL_REFRESH " unlocking /data", C_ACCENT);
    else if (files_locked()) chip(chips, LV_SYMBOL_EYE_CLOSE " files locked by Android", C_AMBER);
    if (!lv_obj_get_child_count(chips)) lv_obj_delete(chips);

    cpu_card(s);

    char bl[24], rl[24];
    if (!rb_in_boot())   /* started from recovery, and the boot partition still holds the system's own image */
        boot_note(s, C_ACCENT, "RobustBoot is not in boot yet", "needed for the boot menu", "install", SCR_RB_INSTALL);
    else if (rb_boot_differs(bl, sizeof bl, rl, sizeof rl)) {   /* recovery was updated, or boot was */
        char bs[24], rs[24];
        rb_label_short(bl, bs, sizeof bs);
        rb_label_short(rl, rs, sizeof rs);
        snprintf(line, sizeof line, "boot: %s, recovery: %s", bs, rs);
        boot_note(s, C_AMBER, "boot holds another RobustBoot", line, "update", SCR_RB_UPDATE);
    }

    char br[128], adb[96], parts[96];
    if (nsnaps) snprintf(br, sizeof br, "restore, %d snapshot%s", nsnaps, nsnaps == 1 ? "" : "s");
    else snprintf(br, sizeof br, "and restore");
    adb_summary(adb, sizeof adb);
    snprintf(parts, sizeof parts, "files, partitions");
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++)
        if (STOR[k].mounted && !strcmp(STOR[k].kind, "sd")) {
            char fr[32];
            rb_human_size(STOR[k].avail, fr, sizeof fr);
            snprintf(parts, sizeof parts, "SD card %s free", fr);
            break;
        }

    char boots[96], mods[96];
    load_boots();
    if (!rb_in_boot()) snprintf(boots, sizeof boots, "%s", data_os());
    else snprintf(boots, sizeof boots, "%d installed", nboots);
    lv_obj_t *fill = NULL;
    home_low = W > H || magisk_installed() || addons_there();
    home_card(s, &fill, RB_SYMBOL_SYSTEMS, "systems", boots, C_ACCENT, SCR_BOOT);
    home_card(s, &fill, LV_SYMBOL_DOWNLOAD, "install", "zip, image, sideload", C_ACCENT, SCR_INSTALL_FROM);
    home_card(s, &fill, LV_SYMBOL_SAVE, "backup", br, C_ACCENT, SCR_BACKUP);
    home_card(s, &fill, LV_SYMBOL_DRIVE, "storage", parts, C_ACCENT, SCR_STORAGE);
    if (magisk_installed()) {   /* Magisk's modules, once it is installed */
        modules_summary(mods, sizeof mods);
        home_card(s, &fill, LV_SYMBOL_GPS, "modules", mods, C_ACCENT, SCR_MODULES);
    }
    home_card(s, &fill, LV_SYMBOL_USB, "ADB", adb, C_ACCENT, SCR_ADB);
    home_card(s, &fill, LV_SYMBOL_TRASH, "wipe", "reset, cache, data", C_RED, SCR_WIPE);
    addon_tiles(s, &fill);
    lv_obj_t *strip = row(s, 14);
    tool_button(strip, LV_SYMBOL_WIFI, "Wi-Fi", SCR_WIFI);
    tool_button(strip, LV_SYMBOL_FILE, "logs", SCR_LOGS);
    tool_button(strip, RB_SYMBOL_TERMINAL, "terminal", SCR_TERMINAL);
    tool_button(strip, LV_SYMBOL_SETTINGS, "settings", SCR_SETTINGS);
    tool_button(strip, LV_SYMBOL_POWER, "reboot", SCR_REBOOT);

    lv_obj_t *hint = text(s, "touch, or volume keys + power", F_SMALL, C_MUTED);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(hint, LV_PCT(100));
    return s;
}
