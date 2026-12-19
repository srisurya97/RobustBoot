/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Wipe (TWRP: Wipe, Advanced Wipe, Format Data, Wipe Encryption) ---------- */

static void wipe_cache_cb(lv_event_t *e) { (void)e; op_run(SCR_WIPE, "wipe", "cache", NULL); }
static void wipe_dalvik_cb(lv_event_t *e) { (void)e; op_run(SCR_WIPE, "wipe", "dalvik", NULL); }
static void wipe_data_go(void) { op_run(SCR_WIPE, "wipe", "data", NULL); }

static lv_obj_t *build_wipe(void) {
    lv_obj_t *s = scroll_screen("Wipe", SCR_HOME);
    lv_obj_t *f = card(s);
    lv_obj_set_style_border_width(f, 2, 0);
    lv_obj_set_style_border_color(f, lv_color_hex(C_RED), 0);
    text(f, "Factory reset", &lv_font_montserrat_28, C_TEXT);
    wrap_text(f, "Apps, accounts, settings and internal storage. The SD card is kept.", &lv_font_montserrat_20, C_MUTED);
    on_tap(button(f, LV_SYMBOL_TRASH "  Factory reset", C_RED, 0xffffff, 80), SCR_WIPE_CONFIRM);

    lv_obj_t *c = card(s);
    text(c, "Caches", &lv_font_montserrat_28, C_TEXT);
    lv_obj_add_event_cb(action_row(c, LV_SYMBOL_REFRESH, C_ACCENT, "Cache partition",
                                   "RobustBoot's own files are kept",
                                   "Wipe", C_RED, -1), wipe_cache_cb, LV_EVENT_CLICKED, NULL);
    bool data_on = false;
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "internal")) data_on = STOR[k].mounted;
    lv_obj_t *ab = action_row(c, LV_SYMBOL_REFRESH, data_on ? C_ACCENT : C_MUTED, "ART cache",
                              data_on ? "Rebuilt at the next start" : "Needs /data unlocked", "Wipe", data_on ? C_RED : C_MUTED, -1);
    if (data_on) lv_obj_add_event_cb(ab, wipe_dalvik_cb, LV_EVENT_CLICKED, NULL);
    else lv_obj_add_state(ab, LV_STATE_DISABLED);

    lv_obj_t *d = card(s);
    text(d, "Everything in /data", &lv_font_montserrat_28, C_TEXT);
    int internal = -1;
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "internal")) internal = k;
    action_row(d, LV_SYMBOL_WARNING, C_RED, "Format data",
               "Erases everything, internal storage too",
               "Format", C_RED, -1);
    if (internal >= 0) on_pick(lv_obj_get_child(lv_obj_get_child(d, 1), 2), SCR_FORMAT, &sel_stor, internal);

    lv_obj_t *a = card(s);
    action_row(a, LV_SYMBOL_LIST, C_ACCENT, "Choose partitions", "Wipe or repair one partition",
               "Open", C_TEXT, SCR_PARTS);
    return s;
}

static lv_obj_t *build_wipe_confirm(void) {
    lv_obj_t *s = build_wipe();
    lv_obj_t *d = sheet_over(s, SCR_WIPE);
    lv_obj_t *h = row(d, 14);
    text(h, LV_SYMBOL_WARNING, &lv_font_montserrat_36, C_RED);
    text(h, "Factory reset?", &lv_font_montserrat_36, C_TEXT);
    section(d, "Erased");
    wrap_text(d, "Apps, accounts, settings, internal storage, /cache", &lv_font_montserrat_24, C_TEXT);
    section(d, "Kept");
    wrap_text(d, "The SD card, the system, RobustBoot's settings",
              &lv_font_montserrat_24, C_TEXT);
    char t[160];
    snprintf(t, sizeof t, LV_SYMBOL_SAVE "  Latest snapshot: %s", nsnaps ? SNAPS[0].id : "none: make one first");
    text(d, t, &lv_font_montserrat_20, nsnaps ? C_GREEN : C_AMBER);
    slide_do(slide_to(d, "Slide to factory reset"), wipe_data_go);
    on_tap(button(d, "Cancel", C_CARD, C_MUTED, 72), SCR_WIPE);
    return s;
}
