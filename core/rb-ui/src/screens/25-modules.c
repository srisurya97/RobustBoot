/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Modules: shown once Magisk is installed ---------- */

static rb_module MODS[RB_MAX_MODULES];
static int nmods;   /* -1: the modules folder cannot be read */
static void load_modules(void) {
    nmods = rb_magisk_list(rb_get("magisk_modules", "/data/adb/modules"), MODS, RB_MAX_MODULES);
}

static bool magisk_installed(void) { return !strncmp(rb_get("magisk", "none"), "installed", 9); }

static void modules_summary(char *out, int len) {
    load_modules();
    if (nmods < 0) snprintf(out, len, "Magisk  " LV_SYMBOL_BULLET "  unlock /data to list");
    else snprintf(out, len, "Magisk  " LV_SYMBOL_BULLET "  %d module%s", nmods, nmods == 1 ? "" : "s");
}

static void module_sw_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= nmods) return;
    op_run(SCR_MODULES, "module", MODS[i].dir, lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED) ? "on" : "off",
           NULL);
}
static void module_rm_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= 0 && i < nmods) op_run(SCR_MODULES, "module", MODS[i].dir, "remove", NULL);
}
static void modules_off_cb(lv_event_t *e) {
    (void)e;
    op_run(SCR_MODULES, "modules-off", rb_get("magisk_modules", "/data/adb/modules"), NULL);
}
static lv_obj_t *build_modules(void) {
    lv_obj_t *s = scroll_screen("Modules", SCR_HOME);
    load_modules();
    /* Magisk itself lives in the boot image (magiskinit in its ramdisk) */
    lv_obj_t *c = card(s);
    char state[16] = "none", detail[160] = "";
    sscanf(rb_get("magisk", "none|"), "%15[^|]|%159[^\n]", state, detail);
    lv_obj_t *r = row(c, 14);
    text(r, LV_SYMBOL_GPS, &lv_font_montserrat_36, magisk_installed() ? C_GREEN : C_MUTED);
    lv_obj_t *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    text(col, magisk_installed() ? "Magisk installed" : "Magisk not installed", &lv_font_montserrat_28, C_TEXT);
    if (detail[0]) wrap_text(col, detail, &lv_font_montserrat_20, C_MUTED);
    if (magisk_installed()) {
        lv_obj_t *br = row(c, 12);
        lv_obj_t *u = button(br, LV_SYMBOL_DOWNLOAD "  Update", C_CARD2, C_TEXT, 68);
        lv_obj_set_flex_grow(u, 1);
        on_tap(u, SCR_INSTALL_FROM);
        lv_obj_t *x = button(br, LV_SYMBOL_TRASH "  Uninstall", C_CARD2, C_RED, 68);
        lv_obj_set_flex_grow(x, 1);
        on_tap(x, SCR_INSTALL_FROM);   /* Magisk is removed by its own uninstall zip */
    } else {
        wrap_text(c, "Install the Magisk zip from Install.", &lv_font_montserrat_20, C_MUTED);
        on_tap(button(c, LV_SYMBOL_DOWNLOAD "  Install Magisk", C_ACCENT, 0xffffff, 72), SCR_INSTALL_FROM);
    }

    lv_obj_t *m = card(s);
    lv_obj_t *mh = row(m, 12);
    text(mh, "Modules", &lv_font_montserrat_28, C_TEXT);
    spacer(mh);
    if (rb_get("magisk_demo", NULL)) chip(mh, "demo modules", C_AMBER);
    if (nmods < 0) {
        wrap_text(m, "Unlock /data to see them.", &lv_font_montserrat_20, C_MUTED);
        on_tap(button(m, LV_SYMBOL_EYE_OPEN "  Unlock data", C_ACCENT, 0xffffff, 68), SCR_UNLOCK);
        return s;
    }
    if (!nmods) wrap_text(m, "No modules installed.", &lv_font_montserrat_20, C_MUTED);
    for (int i = 0; i < nmods; i++) {
        const rb_module *x = &MODS[i];
        lv_obj_t *mr = row(m, 12);
        lv_obj_set_style_pad_top(mr, 10, 0);
        lv_obj_t *mc = column(box(mr, C_CARD, 0), 2);
        lv_obj_set_size(mc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(mc, 1);
        lv_obj_set_width(mc, 1);
        text(mc, x->name, &lv_font_montserrat_24, x->disabled || x->removing ? C_MUTED : C_TEXT);
        char t[200];
        snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", x->version, x->author);
        text(mc, t, &lv_font_montserrat_20, C_MUTED);
        if (x->desc[0]) {
            lv_obj_t *d = wrap_text(mc, x->desc, &lv_font_montserrat_20, C_MUTED);
            lv_label_set_long_mode(d, LV_LABEL_LONG_DOT);
            lv_obj_set_height(d, 52);
        }
        if (x->removing) chip(mc, "removed at the next boot", C_RED);
        else if (x->updating) chip(mc, "update waiting for the next boot", C_ACCENT);
        lv_obj_t *sw = lv_switch_create(mr);
        lv_obj_set_size(sw, 84, 46);
        if (!x->disabled && !x->removing) lv_obj_set_checked(sw, true);
        lv_obj_set_style_bg_color(sw, lv_color_hex(C_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_add_event_cb(sw, module_sw_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(small_button(mr, LV_SYMBOL_TRASH, C_RED), module_rm_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_t *br = row(m, 12);
    lv_obj_t *a = button(br, LV_SYMBOL_PLUS "  Install module", C_CARD2, C_TEXT, 68);
    lv_obj_set_flex_grow(a, 1);
    on_tap(a, SCR_INSTALL_FROM);
    lv_obj_t *off = button(br, LV_SYMBOL_POWER "  Disable all", C_CARD2, C_AMBER, 68);
    lv_obj_set_flex_grow(off, 1);
    lv_obj_add_event_cb(off, modules_off_cb, LV_EVENT_CLICKED, NULL);
    wrap_text(m, "Stuck at the logo? Disable all, then enable one by one.",
              &lv_font_montserrat_20, C_MUTED);
    return s;
}
