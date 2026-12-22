/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Wipe (TWRP: Wipe, Advanced Wipe, Format Data, Wipe Encryption) ---------- */

static const char *files_locked(void);
static void wipe_data_go(void) { op_run(SCR_WIPE, "wipe", "data", NULL); }

static int internal_storage(void) {
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "internal")) return k;
    return -1;
}
static lv_obj_t *build_wipe(void) {
    lv_obj_t *s = scroll_screen("Wipe", SCR_HOME);
    lv_obj_t *f = card(s);
    lv_obj_set_style_border_color(f, lv_color_hex(C_RED), 0);
    text(f, "Factory reset", &lv_font_montserrat_28, C_TEXT);
    wrap_text(f, "Android's data and cache: apps, accounts, settings. Your files (internal storage), the SD card and the screen lock are kept.",
              &lv_font_montserrat_20, C_MUTED);
    on_tap(button(f, LV_SYMBOL_TRASH "  Factory reset", C_RED, 0xffffff, 80), SCR_WIPE_CONFIRM);

    lv_obj_t *c = card(s);
    text(c, "Advanced wipe", &lv_font_montserrat_28, C_TEXT);
    wrap_text(c, "Choose what goes: ART cache, cache, data, internal storage, SD card, USB drive.", &lv_font_montserrat_20, C_MUTED);
    on_tap(button(c, LV_SYMBOL_LIST "  Advanced wipe", C_CARD2, C_TEXT, 76), SCR_WIPE_ADV);

    lv_obj_t *d = card(s);
    text(d, "Format data", &lv_font_montserrat_28, C_TEXT);
    wrap_text(d, "Everything in /data goes, your files too, with a new encryption key. For a /data that does not open, or before another system.",
              &lv_font_montserrat_20, C_MUTED);
    int in = internal_storage();
    lv_obj_t *fb = button(d, LV_SYMBOL_WARNING "  Format data", C_CARD2, C_RED, 76);
    if (in >= 0) on_pick(fb, SCR_FORMAT, &sel_stor, in);
    return s;
}

/* Advanced wipe: TWRP's list. Data leaves internal storage (rb-do.sh op_wipe_android) */
static bool wv[6];
enum { W_DALVIK, W_CACHE, W_DATA, W_INTERNAL, W_SD, W_USB };
static void wipe_adv_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    wv[i] = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    if (i == W_DATA) lv_async_call(go_now, (void *)(intptr_t)SCR_WIPE_ADV);   /* the ones it includes */
}
static void wipe_adv_go(void) {
    static const char *const names[6] = {"dalvik", "cache", "data", "internal", "sd", "usb"};
    const char *argv[8];
    int n = 0;
    argv[n++] = "wipe-list";
    for (int i = 0; i < 6; i++) if (wv[i]) argv[n++] = names[i];
    if (n > 1) op_runv(SCR_WIPE, n, argv);
    memset(wv, 0, sizeof wv);
}
static void wipe_adv_row(lv_obj_t *c, int i, const char *name, const char *sub, bool can, bool in_data) {
    if (!can) wv[i] = false;
    lv_obj_t *r = row(c, 14);
    lv_obj_set_style_pad_ver(r, 6, 0);
    lv_obj_t *cb = lv_checkbox_create(r);
    lv_checkbox_set_text(cb, "");
    lv_obj_set_ext_click_area(cb, 16);
    if (wv[i] || in_data) lv_obj_set_checked(cb, true);
    if (!can || in_data) lv_obj_add_state(cb, LV_STATE_DISABLED);
    else lv_obj_add_event_cb(cb, wipe_adv_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
    lv_obj_t *l = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(l, 1, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(l, 1);
    text_as_is(l, name, &lv_font_montserrat_24, can ? C_TEXT : C_MUTED);
    wrap_text_as_is(l, sub, &lv_font_montserrat_20, C_MUTED);
}
static lv_obj_t *build_wipe_adv(void) {
    lv_obj_t *s = scroll_screen("Advanced wipe", SCR_WIPE);
    bool in = false, sd = false, usb = false;
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) {
        if (!strcmp(STOR[k].kind, "internal")) in = STOR[k].mounted;
        if (!strcmp(STOR[k].kind, "sd")) sd = STOR[k].mounted;
        if (!strcmp(STOR[k].kind, "usb")) usb = STOR[k].mounted;
    }
    bool files = in && !files_locked(), all = wv[W_DATA];
    lv_obj_t *c = card(s);
    wipe_adv_row(c, W_DALVIK, "dalvik / ART cache", in ? "rebuilt at the next start" : "needs /data unlocked", in, all);
    wipe_adv_row(c, W_CACHE, "cache", "RobustBoot's own files are kept", true, false);
    wipe_adv_row(c, W_DATA, "data", in ? "apps, accounts, settings; your files stay" : "needs /data unlocked", in, false);
    wipe_adv_row(c, W_INTERNAL, "internal storage", files ? "your photos, downloads and files" :
                 in ? "behind Android's screen lock: unlock it first" : "needs /data unlocked", files, false);
    wipe_adv_row(c, W_SD, "SD card", sd ? "everything on it, backups too" : "not there", sd, false);
    wipe_adv_row(c, W_USB, "USB drive", usb ? "everything on it" : "not there", usb, false);
    slide_do(slide_to(s, "slide to wipe"), wipe_adv_go);
    return s;
}

static lv_obj_t *build_wipe_confirm(void) {
    lv_obj_t *s = build_wipe();
    lv_obj_t *d = sheet_over(s, SCR_WIPE);
    lv_obj_t *h = row(d, 14);
    text(h, LV_SYMBOL_WARNING, &lv_font_montserrat_36, C_RED);
    text(h, "Factory reset?", &lv_font_montserrat_36, C_TEXT);
    section(d, "Erased");
    wrap_text(d, "Apps, accounts, settings, /cache", &lv_font_montserrat_24, C_TEXT);
    section(d, "Kept");
    wrap_text(d, "Your files (internal storage), the screen lock, the SD card, the system, RobustBoot's settings",
              &lv_font_montserrat_24, C_TEXT);
    char t[160];
    snprintf(t, sizeof t, LV_SYMBOL_SAVE "  Latest snapshot: %s", nsnaps ? SNAPS[0].id : "none: make one first");
    text(d, t, &lv_font_montserrat_20, nsnaps ? C_GREEN : C_AMBER);
    slide_do(slide_to(d, "Slide to factory reset"), wipe_data_go);
    on_tap(button(d, "Cancel", C_CARD, C_MUTED, 72), SCR_WIPE);
    return s;
}
