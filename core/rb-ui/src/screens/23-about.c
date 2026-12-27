/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- About ---------- */
#ifndef RB_VERSION
#define RB_VERSION "dev"
#endif
#ifndef RB_BUILD
#define RB_BUILD "local build"
#endif
/* RobustBoot's brand: the mark and the name in Roboto light, white on black or black on white, never in the accent
 * (docs/design/brand, tools/ui/make-assets.py). About and the splash share it. */
#define B_NAME C_TEXT
static lv_obj_t *brand_base(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);   /* plain: no picture behind */
    lv_obj_set_scrollable(s, false);
    return s;
}
static lv_obj_t *btext(lv_obj_t *p, const char *t, const lv_font_t *f, uint32_t color, bool right) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    if (right) { lv_obj_set_width(l, LV_PCT(100)); lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0); }
    return l;
}
static lv_obj_t *bcol(lv_obj_t *p, int gap) {
    lv_obj_t *c = lv_obj_create(p);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, gap, 0);
    return c;
}

/* About: the same frame as every other screen (status bar, cards). The splash keeps the brand look above. */
static void about_row(lv_obj_t *c, const char *k, const char *v) {
    lv_obj_t *r = list_row(row(c, 16));
    text(r, k, F_ROW, C_MUTED);
    spacer(r);
    lv_obj_t *l = text(r, v, F_ROW, C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_max_width(l, W * 3 / 5, 0);
}
/* the people and the projects behind it: the CREDITS file ("# section", "who | what"), in the image as /rb/CREDITS */
static void credit(lv_obj_t *c, const char *who, const char *what) {
    lv_obj_t *l = column(box(c, C_CARD, 0), 2);
    lv_obj_set_size(l, LV_PCT(100), LV_SIZE_CONTENT);
    list_row(l);
    wrap_text_as_is(l, who, F_ROW, C_TEXT);
    wrap_text_as_is(l, what, F_SMALL, C_MUTED);
}
static lv_obj_t *build_credits(void) {
    lv_obj_t *s = scroll_screen("credits", SCR_ABOUT);
    lv_obj_t *c = NULL;
    char l[256];
    FILE *f = fopen("/rb/CREDITS", "r");
    while (f && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        char *bar = strstr(l, " | ");
        if (l[0] == '#' && l[1]) { c = card(s); section(c, l + 2); }
        else if (bar && c) { *bar = 0; credit(c, l, bar + 3); }
    }
    if (f) fclose(f);
    lv_obj_t *n = wrap_text(s, "The kernel and BusyBox are free software under the GPL, version 2.", F_SMALL, C_MUTED);
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    return s;
}

static lv_obj_t *build_about(void) {
    lv_obj_t *s = scroll_screen("about", SCR_SETTINGS);
    lv_obj_t *hc = row(s, 28);
    lv_obj_set_style_pad_ver(hc, 28, 0);
    text(hc, RB_SYMBOL_MARK, &rb_font_mark_72, B_NAME);
    lv_obj_set_style_text_letter_space(text_as_is(hc, "RobustBoot", &rb_font_light_88, B_NAME), 3, 0);

    lv_obj_t *c = card(s);
    section(c, "THIS BUILD");
    about_row(c, "version", rb_version());
    about_row(c, "built by", "srisurya");
    about_row(c, "build", rb_build());
    char t[64];
    snprintf(t, sizeof t, "%d.%d.%d", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
    about_row(c, "LVGL", t);

    c = card(s);
    section(c, "THIS PHONE");
    about_row(c, "device", rb_get("device_name", "Unknown device"));
    about_row(c, "code name", rb_get("codename", "?"));
    about_row(c, "kernel", rb_get("kernel", "?"));

    on_tap(button(s, "credits", C_CARD2, C_TEXT, 76), SCR_CREDITS);

    lv_obj_t *cp = wrap_text(s, "Copyright 2026 srisurya. Free software: GNU GPL version 2.", F_SMALL, C_MUTED);
    (void)cp;
    return s;
}

/* The splash: RobustBoot starting (rb-ui --splash, until the model is built), and as a picture in the recovery's first picture
 * (made from this screen's preview), so the first thing on the screen is RobustBoot. Status: /tmp/rb-start.status */
static lv_obj_t *splash_status, *splash_bar, *splash_pct, *splash_log;
static char splash_seen[160];
static void splash_tick(lv_timer_t *t) {
    (void)t;
    char l[160];
    /* "<percent> <what>" (rb-ui-start.sh, rb-model.sh at start) */
    if (splash_status && !rb_read_line("/tmp/rb-start.status", l, sizeof l) && l[0] && strcmp(l, splash_seen)) {
        snprintf(splash_seen, sizeof splash_seen, "%s", l);
        char *sp = strchr(l, ' ');
        int pct = atoi(l);
        if (sp && pct > 0) {
            lv_label_set_text(splash_status, sp + 1);
            lv_bar_set_value(splash_bar, pct, LV_ANIM_ON);
            lv_label_set_text_fmt(splash_pct, "%d%%", pct);
        } else lv_label_set_text(splash_status, l);
    }
    if (splash_log) {
        static char buf[1200];
        log_tail("/tmp/rb-start.log", 0, 6, buf, sizeof buf);
        if (strcmp(buf, lv_label_get_text(splash_log))) lv_label_set_text(splash_log, buf);
    }
}
static lv_obj_t *build_splash(void) {
    lv_obj_t *s = brand_base();
    lv_obj_t *mid = bcol(s, 26);
    lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(mid, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *lo = lv_obj_create(mid);   /* the logo: the mark, then the name */
    lv_obj_remove_style_all(lo);
    lv_obj_set_size(lo, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(lo, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(lo, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(lo, 28, 0);
    btext(lo, RB_SYMBOL_MARK, &rb_font_mark_72, B_NAME, false);
    lv_obj_set_style_text_letter_space(btext(lo, "RobustBoot", &rb_font_light_88, B_NAME, false), 3, 0);
    lv_obj_t *st = lv_obj_create(mid);
    lv_obj_remove_style_all(st);
    lv_obj_set_size(st, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(st, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(st, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(st, 16, 0);
    splash_status = btext(st, "starting", F_SMALL, th_mix(C_BG, C_TEXT, 75), false);
    lv_obj_t *br = lv_obj_create(mid);   /* the progress: a thin bar and the percent */
    lv_obj_remove_style_all(br);
    lv_obj_set_size(br, W * 7 / 10, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(br, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(br, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(br, 16, 0);
    lv_obj_set_style_pad_left(br, 72, 0);   /* as wide as the percent and its gap: the bar is in the middle */
    splash_bar = lv_bar_create(br);
    lv_obj_set_height(splash_bar, 8);
    lv_obj_set_flex_grow(splash_bar, 1);
    lv_obj_set_style_bg_color(splash_bar, lv_color_hex(C_CARD2), 0);
    lv_obj_set_style_bg_opa(splash_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(splash_bar, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_radius(splash_bar, 4, 0);
    lv_obj_set_style_radius(splash_bar, 4, LV_PART_INDICATOR);
    lv_obj_set_style_anim_duration(splash_bar, 280, 0);
    lv_bar_set_value(splash_bar, 5, LV_ANIM_OFF);
    splash_pct = btext(br, "5%", &rb_font_mono_18, C_MUTED, false);
    lv_obj_set_width(splash_pct, 56);
    lv_obj_set_style_text_align(splash_pct, LV_TEXT_ALIGN_RIGHT, 0);

    lv_obj_t *foot = bcol(s, 8);
    lv_obj_set_style_pad_hor(foot, 26, 0);
    lv_obj_align(foot, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_t *vb = lv_obj_create(foot);
    lv_obj_remove_style_all(vb);
    lv_obj_set_size(vb, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(vb, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(vb, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    struct utsname u;   /* the running kernel, its number only; in the preview the model's */
    char kv[48]; snprintf(kv, sizeof kv, "%s", live && !uname(&u) ? u.release : rb_get("kernel", "")); kv[strspn(kv, "0123456789.")] = 0;
    char ver[96]; snprintf(ver, sizeof ver, kv[0] ? "version %s, Linux %s" : "version %s", rb_version(), kv);
    btext(vb, ver, F_SMALL, th_mix(C_BG, C_TEXT, 40), false);
    btext(vb, "built by srisurya", F_SMALL, th_mix(C_BG, C_TEXT, 40), false);
    /* the start log: what is being done, the newest lines (above the footer) */
    /* empty in the preview: its picture is the first picture, shown before anything has been logged */
    splash_log = btext(foot, "", &rb_font_mono_18, th_mix(C_BG, C_TEXT, 40), false);
    lv_obj_set_width(splash_log, LV_PCT(100));
    lv_obj_move_to_index(splash_log, 0);
    lv_obj_set_style_pad_bottom(splash_log, 22, 0);
    if (live) lv_timer_create(splash_tick, 200, NULL);
    return s;
}
