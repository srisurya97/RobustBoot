/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Settings ---------- */

/* The panel's backlight: /sys/class/backlight/<first>/brightness, else the lcd-backlight LED */
static char bl_path[128];
static int bl_max = 255;
static bool bl_find(void) {
    if (bl_path[0]) return true;
    if (!live) return false;
    static const char *const LED = "/sys/class/leds/lcd-backlight";
    char base[96] = "", mx[140], v[16];
    DIR *d = opendir("/sys/class/backlight");
    struct dirent *de;
    while (d && (de = readdir(d))) if (de->d_name[0] != '.') { snprintf(base, sizeof base, "/sys/class/backlight/%s", de->d_name); break; }
    if (d) closedir(d);
    if (!base[0] && access(LED, F_OK) == 0) snprintf(base, sizeof base, "%s", LED);
    if (!base[0]) return false;
    snprintf(bl_path, sizeof bl_path, "%s/brightness", base);
    snprintf(mx, sizeof mx, "%s/max_brightness", base);
    if (rb_read_line(mx, v, sizeof v) == 0 && atoi(v) > 0) bl_max = atoi(v);
    return true;
}
static void bl_set(int pct) {   /* 0 = off */
    /* The LED that really lights the panel (device.env DISPLAY_BACKLIGHT_LED). It follows lcd-backlight through a
     * trigger that the panel driver can break ("Panel has gone bad after setting LiveDisplay mode"): the broken link
     * then copies a 0 over it after every lcd-backlight write, and the screen goes black. So the link is cut first,
     * and this LED is set directly, on its own scale; lcd-backlight is left alone. */
    const char *led = rb_get("backlight_led", NULL);
    if (led && *led) {
        char tp[160], mx[16];
        static bool unlinked;
        if (!unlinked) {
            snprintf(tp, sizeof tp, "%s/trigger", led);
            FILE *tf = fopen(tp, "w");
            if (tf) { fputs("none", tf); fclose(tf); unlinked = true; }
        }
        snprintf(tp, sizeof tp, "%s/max_brightness", led);
        int m = rb_read_line(tp, mx, sizeof mx) == 0 && atoi(mx) > 0 ? atoi(mx) : 255;
        snprintf(tp, sizeof tp, "%s/brightness", led);
        FILE *w = fopen(tp, "w");
        if (w) { fprintf(w, "%d", pct <= 0 ? 0 : pct * m / 100 > 0 ? pct * m / 100 : 1); fclose(w); }
        if (unlinked) return;
    }
    if (!bl_find()) return;
    FILE *f = fopen(bl_path, "w");
    if (f) { fprintf(f, "%d", pct <= 0 ? 0 : pct * bl_max / 100 > 0 ? pct * bl_max / 100 : 1); fclose(f); }
}
static lv_obj_t *bright_lbl;
static void brightness_cb(lv_event_t *e) {
    int v = lv_slider_get_value(lv_event_get_target(e));
    if (bright_lbl) lv_label_set_text_fmt(bright_lbl, "%d%%", v);
    bl_set(v);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) rb_setting_set_int("brightness", v);
}
/* Screen off after a while without a touch: the backlight goes off and a touch anywhere only wakes it */
static const char *const SO_V[5] = {"30", "60", "120", "300", "0"};
static const char *const SO_L[5] = {"30 s", "1 min", "2 min", "5 min", "never"};
static const cycle_def SCREEN_OFF = {"screen_off", SO_V, SO_L, 5, 2};
static lv_obj_t *wake_layer;
static void wake_cb(lv_event_t *e) {
    (void)e;
    if (wake_layer) { lv_obj_delete_async(wake_layer); wake_layer = NULL; }
    bl_set(rb_setting_int("brightness", 70));
}
bool rb_ui_key_wake(void) {
    if (!wake_layer) return false;
    wake_cb(NULL);
    lv_display_trigger_activity(NULL);   /* the swallowed key is activity too, or the screen goes off again */
    return true;
}
static void screen_off_tick(lv_timer_t *t) {
    (void)t;
    int secs = atoi(cfg("screen_off", "120"));
    if (wake_layer || secs <= 0 || current == SCR_BOOTMENU || current == SCR_BOOTING) return;
    if (lv_display_get_inactive_time(NULL) < (uint32_t)secs * 1000) return;
    wake_layer = lv_obj_create(lv_layer_top());   /* catches the waking touch so it presses nothing */
    lv_obj_remove_style_all(wake_layer);
    lv_obj_set_size(wake_layer, LV_PCT(100), LV_PCT(100));
    lv_obj_set_clickable(wake_layer, true);
    lv_obj_add_event_cb(wake_layer, wake_cb, LV_EVENT_PRESSED, NULL);
    bl_set(0);
}
static const char *const REVERT_KEYS[] = {"accent", "ground", "orientation", "brightness", "screen_off",
                                           "install_wipe_cache", "install_reboot", "bootmenu_show", "bootmenu_wait",
                                           "bootmenu_remember", "vibrate", "vibrate_strength"};
static const char *const REVERT_VALS[] = {"lime", "black", "0", "70", "120", "0", "0", "multi", "30", "1", "1", "medium"};
static void defaults_cb(lv_event_t *e) {
    (void)e;
    for (size_t i = 0; i < sizeof REVERT_KEYS / sizeof REVERT_KEYS[0]; i++) rb_setting_set_str(REVERT_KEYS[i], REVERT_VALS[i]);
    theme_load();
    bl_set(70);
    rb_orient_apply();
    lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
}

/* A strength chosen is felt */
static const char *const VIB_V[3] = {"light", "medium", "strong"};
static const char *const VIB_L[3] = {"light", "medium", "strong"};
static const cycle_def VIB_LEVEL = {"vibrate_strength", VIB_V, VIB_L, 3, 1};
static void vib_felt(void) { rb_buzz(RB_BUZZ_DONE); }
static void lock_settings(lv_obj_t *s);
static void orientation_cb(lv_event_t *e) {
    rb_setting_set_int("orientation", (int)(intptr_t)lv_event_get_user_data(e));
    rb_orient_apply();
    lv_async_call(go_now, (void *)(intptr_t)current);
}

/* The look: the ground, and the accent on a screen of its own */
static const char *const GR_V[2] = {"black", "white"}, *const GR_L[2] = {"black", "white"};
static const cycle_def GROUND = {"ground", GR_V, GR_L, 2, 0};
static void accent_cb(lv_event_t *e) {
    rb_setting_set_str("accent", ACCENTS[(intptr_t)lv_event_get_user_data(e)].name);
    theme_load();
    lv_async_call(go_now, (void *)(intptr_t)current);
}
static lv_obj_t *build_accent(void) {
    lv_obj_t *s = scroll_screen("accent", SCR_SETTINGS), *g = row(card(s), 0);
    const int now = accent_now(), n = W > H ? 10 : 6, w = (W - 2 * PAD - 2 * 26 - 4) / n;
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(g, 18, 0);
    for (int i = 0; i < NACCENTS; i++) {
        lv_obj_t *b = column(box(g, C_CARD, 0), 8);
        lv_obj_set_size(b, w, LV_SIZE_CONTENT);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_clickable(b, true);
        mark_control(b);
        lv_obj_t *d = box(b, ACCENTS[i].c, LV_RADIUS_CIRCLE);
        lv_obj_set_size(d, 72, 72);
        if (i == now) {
            lv_obj_set_style_border_width(d, 5, 0);
            lv_obj_set_style_border_color(d, lv_color_hex(C_TEXT), 0);
            lv_obj_center(text(d, LV_SYMBOL_OK, F_BIG, th_on(ACCENTS[i].c)));
        }
        text(b, ACCENTS[i].name, F_TINY, i == now ? C_TEXT : C_MUTED);
        lv_obj_add_event_cb(b, accent_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_t *p = card(s), *r = row(p, 14);   /* how it looks at work; these only show */
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = button(r, i ? "other" : "chosen", i ? C_CARD2 : C_ACCENT, i ? C_TEXT : 0xffffff, 88);
        lv_obj_set_width(b, 1);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_clickable(b, false);
    }
    bar(p, 60, C_ACCENT, 10);
    return s;
}

/* The clock: kept in minutes from UTC, half an hour a tap. rb-do.sh and the logs get it as TZ too */
void rb_tz_apply(void) {
    int m = rb_setting_int("time_zone", 0), a = abs(m);
    char z[48];
    snprintf(z, sizeof z, "<%c%02d%02d>%c%d:%02d", m < 0 ? '-' : '+', a / 60, a % 60, m < 0 ? '+' : '-', a / 60, a % 60);
    setenv("TZ", m ? z : "UTC0", 1);
    tzset();
}
static lv_obj_t *tz_label;
static void tz_show(void) {
    int m = rb_setting_int("time_zone", 0), a = abs(m);
    char t[64], n[32];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(n, sizeof n, "%d %b %Y  %H:%M", &tm);
    if (live) snprintf(t, sizeof t, "%s, UTC%c%d:%02d", n, m < 0 ? '-' : '+', a / 60, a % 60);
    else snprintf(t, sizeof t, "UTC%c%d:%02d", m < 0 ? '-' : '+', a / 60, a % 60);
    lv_label_set_text(tz_label, t);
}
static void tz_cb(lv_event_t *e) {
    int m = rb_setting_int("time_zone", 0) + (int)(intptr_t)lv_event_get_user_data(e);
    if (m > 14 * 60 || m < -12 * 60) return;
    rb_setting_set_int("time_zone", m);
    rb_tz_apply();
    tz_show();
}
static void clock_settings(lv_obj_t *s) {
    lv_obj_t *c = card(s);
    section(c, "CLOCK");
    lv_obj_t *r = list_row(row(c, 12)), *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    text(col, "time zone", F_ROW, C_TEXT);
    tz_label = text(col, "", F_SMALL, C_MUTED);
    static const int STEP[2] = {-30, 30};
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = button(r, i ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS, C_CARD2, C_TEXT, 72);
        lv_obj_set_width(b, 88);
        lv_obj_add_event_cb(b, tz_cb, LV_EVENT_CLICKED, (void *)(intptr_t)STEP[i]);
        lv_obj_add_event_cb(b, tz_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)STEP[i]);
    }
    wrap_text(s, "Wi-Fi sets the date and time by itself; they are kept for starts without it.", F_SMALL, C_MUTED);
    tz_show();
}

static void addons_word(char *out, size_t n);   /* 27b-addon.c */
static lv_obj_t *build_settings(void) {
    lv_obj_t *s = scroll_screen("settings", SCR_HOME);
    lv_obj_t *ab = row_box(s, C_CARD, R_CARD, 24);
    lv_obj_set_style_pad_all(ab, 24, 0);
    text(ab, RB_SYMBOL_MARK, &rb_font_mark_58, C_TEXT);
    lv_obj_t *ac = column(box(ab, C_CARD, 0), 2);
    lv_obj_set_size(ac, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(ac, 1);
    text(ac, "about RobustBoot", F_BIG, C_TEXT);
    char ver[48]; snprintf(ver, sizeof ver, "version %s", rb_version());
    text(ac, ver, F_SMALL, C_MUTED);
    text(ab, LV_SYMBOL_RIGHT, F_ROW, C_MUTED);
    on_tap(ab, SCR_ABOUT);
    mark_control(ab);

    lv_obj_t *xb = row_box(s, C_CARD, R_CARD, 24);
    lv_obj_set_style_pad_all(xb, 24, 0);
    lv_obj_set_style_pad_left(xb, 34, 0);
    text(xb, RB_SYMBOL_ADDON, F_HEAD, C_ACCENT);
    lv_obj_t *xc = column(box(xb, C_CARD, 0), 2);
    lv_obj_set_size(xc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(xc, 1);
    text(xc, "add-ons", F_BIG, C_TEXT);
    char an[24]; addons_word(an, sizeof an);
    text(xc, an, F_SMALL, C_MUTED);
    text(xb, LV_SYMBOL_RIGHT, F_ROW, C_MUTED);
    on_tap(xb, SCR_ADDONS);
    mark_control(xb);

    lv_obj_t *lk = card(s);
    section(lk, "LOOK");
    lv_obj_t *ar = value_row(lk, "accent", ACCENTS[accent_now()].name);
    lv_obj_t *ad = box(ar, C_ACCENT, LV_RADIUS_CIRCLE);
    lv_obj_set_size(ad, 40, 40);
    lv_obj_move_to_index(ad, -3);   /* before its name */
    on_tap(ar, SCR_ACCENT);
    mark_control(ar);
    lv_obj_t *gr = list_row(row(lk, 14));
    lv_obj_set_flex_grow(text(gr, "ground", F_ROW, C_TEXT), 1);
    lv_obj_set_width(seg_setting(gr, &GROUND, theme_load), LV_PCT(56));
    lock_settings(s);

    lv_obj_t *cg = card(s);
    section(cg, "STARTUP");
    setting_switch(cg, "remember Wi-Fi & ADB",
                   "Turn Wi-Fi and wireless ADB back on automatically after a reboot or power cycle", "remember", 1);

    clock_settings(s);

    lv_obj_t *ci = card(s);
    section(ci, "INSTALL");
    setting_switch(ci, "wipe caches after an install", NULL, "install_wipe_cache", 0);
    setting_switch(ci, "restart after an install", NULL, "install_reboot", 0);

    if (!live || rb_buzz_there()) {
        lv_obj_t *cv = card(s);
        section(cv, "VIBRATION");
        setting_switch(cv, "vibrate", "On touch, and when an operation ends: one long buzz, or three short ones if it "
                       "failed", "vibrate", 1);
        seg_setting(cv, &VIB_LEVEL, vib_felt);
    }

    lv_obj_t *c = card(s);
    section(c, "DISPLAY");
    lv_obj_t *bh = row(c, 12);
    lv_obj_set_flex_grow(text(bh, "brightness", F_ROW, C_TEXT), 1);
    bright_lbl = text(bh, "", F_ROW, C_MUTED);
    lv_label_set_text_fmt(bright_lbl, "%d%%", rb_setting_int("brightness", 70));
    lv_obj_t *br = row(c, 12);
    lv_obj_t *sl = slider(br);
    lv_obj_set_flex_grow(sl, 1);
    lv_slider_set_range(sl, 5, 100);
    lv_slider_set_value(sl, rb_setting_int("brightness", 70), LV_ANIM_OFF);
    lv_obj_add_event_cb(sl, brightness_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sl, brightness_cb, LV_EVENT_RELEASED, NULL);
    wrap_text(c, "orientation", F_ROW, C_TEXT);
    lv_obj_t *orr = seg_box(c);
    static const char *const ON[4] = {"0\xc2\xb0", "90\xc2\xb0", "180\xc2\xb0", "270\xc2\xb0"};
    for (int i = 0; i < 4; i++) {
        bool on = (rb_setting_int("orientation", 0) & 3) == i;
        lv_obj_t *b = seg_item_as_is(orr, ON[i], on);
        lv_obj_add_event_cb(b, orientation_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    wrap_text(c, "screen off after", F_ROW, C_TEXT);
    seg_setting(c, &SCREEN_OFF, NULL);
    lv_obj_add_event_cb(button(s, "restore defaults", C_CARD, C_TEXT, 88), defaults_cb,
                        LV_EVENT_CLICKED, NULL);
    return s;
}
