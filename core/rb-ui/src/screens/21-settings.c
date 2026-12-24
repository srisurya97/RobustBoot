/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Settings (TWRP: Settings, Screen, Vibration, Time zone, Language, backup options) ---------- */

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
static void brightness_cb(lv_event_t *e) {
    int v = lv_slider_get_value(lv_event_get_target(e));
    bl_set(v);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) rb_setting_set_int("brightness", v);
}
/* Screen off after a while without a touch: the backlight goes off and a touch anywhere only wakes it */
static const char *const SO_V[5] = {"120", "300", "0", "30", "60"};
static const char *const SO_L[5] = {"2 min", "5 min", "Never", "30 s", "1 min"};
static const cycle_def SCREEN_OFF = {"screen_off", SO_V, SO_L, 5};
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
static const char *const REVERT_KEYS[] = {"accent", "orientation", "brightness", "screen_off",
                                           "install_wipe_cache", "install_reboot", "bootmenu_show", "bootmenu_wait",
                                           "bootmenu_remember", "vibrate", "vibrate_strength"};
static const char *const REVERT_VALS[] = {"lime", "0", "70", "120", "0", "0", "multi", "30", "1", "1", "medium"};
static void defaults_cb(lv_event_t *e) {
    (void)e;
    for (size_t i = 0; i < sizeof REVERT_KEYS / sizeof REVERT_KEYS[0]; i++) rb_setting_set_str(REVERT_KEYS[i], REVERT_VALS[i]);
    theme_load();
    bl_set(70);
    rb_orient_apply();
    lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
}

/* Each tap steps to the next strength, and is felt with it */
static const char *const VIB_V[3] = {"medium", "strong", "light"};   /* the first is the default */
static const char *const VIB_L[3] = {"Medium", "Strong", "Light"};
static const cycle_def VIB_LEVEL = {"vibrate_strength", VIB_V, VIB_L, 3};
static void vib_level_cb(lv_event_t *e) {
    (void)e;
    rb_setting_set_str(VIB_LEVEL.key, VIB_LEVEL.vals[(cycle_index(&VIB_LEVEL) + 1) % VIB_LEVEL.n]);
    rb_buzz(RB_BUZZ_DONE);
    lv_async_call(go_now, (void *)(intptr_t)current);
}
static void lock_settings(lv_obj_t *s);
static void orientation_cb(lv_event_t *e) {
    rb_setting_set_int("orientation", (int)(intptr_t)lv_event_get_user_data(e));
    rb_orient_apply();
    lv_async_call(go_now, (void *)(intptr_t)current);
}

static int settings_scroll = -1;   /* where the screen was: a colour tapped down the page keeps its place */
static void accent_cb(lv_event_t *e) {
    rb_setting_set_str("accent", ACCENTS[(intptr_t)lv_event_get_user_data(e)].name);
    theme_load();
    settings_scroll = lv_obj_get_scroll_y(lv_screen_active());
    lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
}
static void accent_picker(lv_obj_t *c) {
    int now = accent_now();
    lv_obj_t *r = row(c, 12);
    text(r, "accent", &lv_font_montserrat_24, C_TEXT);
    spacer(r);
    text(r, ACCENTS[now].name, &lv_font_montserrat_20, C_ACCENT);
    const int n = 6, gap = 12, w = (W - 2 * PAD - 48 - (n - 1) * gap) / n;
    lv_obj_t *g = row(c, gap);
    lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(g, gap, 0);
    for (int i = 0; i < NACCENTS; i++) {
        lv_obj_t *b = box(g, ACCENTS[i].c, R_IN);
        lv_obj_set_size(b, w, 88);   /* 44 dp */
        lv_obj_set_clickable(b, true);
        mark_control(b);
        if (i == now) {
            lv_obj_set_style_border_width(b, 4, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(C_TEXT), 0);
            lv_obj_center(text(b, LV_SYMBOL_OK, &lv_font_montserrat_28, th_on(ACCENTS[i].c)));
        }
        lv_obj_add_event_cb(b, accent_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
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
    if (live) snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  UTC%c%d:%02d", n, m < 0 ? '-' : '+', a / 60, a % 60);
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
    lv_obj_t *r = row(c, 12), *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    text(col, "Time zone", &lv_font_montserrat_24, C_TEXT);
    tz_label = text(col, "", &lv_font_montserrat_20, C_MUTED);
    static const int STEP[2] = {-30, 30};
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = button(r, i ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS, C_CARD2, C_TEXT, 72);
        lv_obj_set_width(b, 88);
        lv_obj_add_event_cb(b, tz_cb, LV_EVENT_CLICKED, (void *)(intptr_t)STEP[i]);
        lv_obj_add_event_cb(b, tz_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)STEP[i]);
    }
    wrap_text(c, "Wi-Fi sets the date and time by itself; they are kept for starts without it.", &lv_font_montserrat_20, C_MUTED);
    tz_show();
}

static lv_obj_t *build_settings(void) {
    lv_obj_t *s = scroll_screen("Settings", SCR_HOME);
    lv_obj_t *ab = row_box(s, C_CARD, 20, R_IN);
    lv_obj_set_style_pad_all(ab, 20, 0);
    lv_obj_t *lg = box(ab, C_ACCENT, R_IN);
    lv_obj_set_size(lg, 60, 60);
    lv_obj_center(text(lg, "RB", &lv_font_montserrat_24, th_on(C_ACCENT)));
    lv_obj_t *ac = column(box(ab, C_CARD, 0), 2);
    lv_obj_set_size(ac, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(ac, 1);
    text(ac, "About RobustBoot", &lv_font_montserrat_28, C_TEXT);
    char ver[48]; snprintf(ver, sizeof ver, "Version %s", rb_version());
    text(ac, ver, &lv_font_montserrat_20, C_MUTED);
    text(ab, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
    on_tap(ab, SCR_ABOUT);
    mark_control(ab);
    lock_settings(s);

    lv_obj_t *cg = card(s);
    section(cg, "STARTUP");
    setting_switch(cg, "Remember Wi-Fi & ADB",
                   "Turn Wi-Fi and wireless ADB back on automatically after a reboot or power cycle", "remember", 1);

    clock_settings(s);

    lv_obj_t *ci = card(s);
    section(ci, "INSTALL");
    setting_switch(ci, "Wipe caches after an install", NULL, "install_wipe_cache", 0);
    setting_switch(ci, "Restart after an install", NULL, "install_reboot", 0);

    if (!live || rb_buzz_there()) {
        lv_obj_t *cv = card(s);
        section(cv, "VIBRATION");
        setting_switch(cv, "Vibrate", "On touch, and when an operation ends: one long buzz, or three short ones if it "
                       "failed", "vibrate", 1);
        lv_obj_t *vr = value_row(cv, OWN("Strength"), VIB_LEVEL.labels[cycle_index(&VIB_LEVEL)]);
        lv_obj_set_clickable(vr, true);
        mark_control(vr);
        lv_obj_add_event_cb(vr, vib_level_cb, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t *c = card(s);
    section(c, "DISPLAY");
    accent_picker(c);
    wrap_text(c, "Orientation", &lv_font_montserrat_24, C_TEXT);
    lv_obj_t *orr = row(c, 10);
    static const char *const ON[4] = {"0\xc2\xb0", "90\xc2\xb0", "180\xc2\xb0", "270\xc2\xb0"};
    for (int i = 0; i < 4; i++) {
        bool on = (rb_setting_int("orientation", 0) & 3) == i;
        lv_obj_t *b = button(orr, ON[i], on ? C_ACCENT : C_CARD2, on ? 0xffffff : C_TEXT, 60);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_add_event_cb(b, orientation_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    wrap_text(c, "Brightness", &lv_font_montserrat_24, C_TEXT);
    lv_obj_t *br = row(c, 12);
    text(br, LV_SYMBOL_IMAGE, &lv_font_montserrat_24, C_MUTED);
    lv_obj_t *sl = lv_slider_create(br);
    lv_obj_set_flex_grow(sl, 1);
    lv_slider_set_range(sl, 5, 100);
    lv_slider_set_value(sl, rb_setting_int("brightness", 70), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_TEXT), LV_PART_KNOB);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_CARD2), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_add_event_cb(sl, brightness_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(sl, brightness_cb, LV_EVENT_RELEASED, NULL);
    cycle_row(c, "Screen off after", &SCREEN_OFF);
    lv_obj_add_event_cb(button(s, LV_SYMBOL_REFRESH "  Restore defaults", C_CARD, C_TEXT, 76), defaults_cb,
                        LV_EVENT_CLICKED, NULL);
    if (settings_scroll >= 0) { lv_obj_update_layout(s); lv_obj_scroll_to_y(s, settings_scroll, LV_ANIM_OFF); settings_scroll = -1; }
    return s;
}
