/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Install: where from (TWRP: Install, Select Storage, ADB Sideload) ---------- */

static lv_obj_t *build_install_from(void) {
    lv_obj_t *s = scroll_screen("Install", SCR_HOME);
    lv_obj_t *c = card(s);
    text(c, "From storage", &lv_font_montserrat_28, C_TEXT);
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    char t[160], fr[32];
    for (int k = 0; k < nstor; k++) {
        const rb_storage *st = &STOR[k];
        if (!strcmp(st->kind, "pc") || !strcmp(st->kind, "data")) continue;   /* below: From a computer */
        lv_obj_t *r = row(c, 14);
        lv_obj_set_style_pad_ver(r, 8, 0);
        text(r, storage_symbol(st->kind), &lv_font_montserrat_28, st->mounted ? C_ACCENT : C_MUTED);
        lv_obj_t *col = column(box(r, C_CARD, 0), 2);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        text(col, st->name, &lv_font_montserrat_24, st->mounted ? C_TEXT : C_MUTED);
        if (st->mounted) {
            rb_human_size(st->avail, fr, sizeof fr);
            snprintf(t, sizeof t, "%s free", fr);
            text(col, t, &lv_font_montserrat_20, C_MUTED);
            text(r, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
            on_pick(r, SCR_FILES, &open_stor, k);
        } else {
            bool gone = no_data_part(st), locked = !gone && !strcmp(st->kind, "internal");
            text(col, gone ? "No userdata partition" : locked ? "Locked until /data is unlocked" : "Not there",
                 &lv_font_montserrat_20, C_MUTED);
            if (locked) on_tap(small_button(r, "Unlock", C_ACCENT), SCR_UNLOCK);
        }
    }
    lv_obj_t *sd = card(s);
    action_row(sd, LV_SYMBOL_USB, C_GREEN, "From a computer", "adb push the zip: it opens here when it arrives", "Open",
               C_ACCENT, SCR_SIDELOAD);
    lv_obj_t *k = card(s);
    text(k, "What can be installed", &lv_font_montserrat_28, C_TEXT);
    const char *kinds[][2] = {
        {LV_SYMBOL_DOWNLOAD, "ROMs, GApps and other installer zips"},
        {LV_SYMBOL_GPS, "Magisk, and Magisk modules (recognised inside the zip)"},
        {LV_SYMBOL_DRIVE, ".img files, flashed to a partition you choose"},
    };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *r = row(k, 14);
        text(r, kinds[i][0], &lv_font_montserrat_24, C_ACCENT);
        lv_obj_t *l = wrap_text(r, kinds[i][1], &lv_font_montserrat_20, C_MUTED);
        lv_obj_set_flex_grow(l, 1);
        lv_obj_set_width(l, 1);
    }
    return s;
}
