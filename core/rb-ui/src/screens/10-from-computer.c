/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- From a computer ----------
 * The computer sends the zip with adb push into a folder in RAM (/tmp/rb-sideload, the model's "pc" storage). This
 * screen watches the folder: once a zip has stopped growing it opens in Install, like a zip on the SD card. */

static lv_timer_t *side_timer;
static long long side_last = -1;
static int pc_storage(void) {
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "pc")) return k;
    return -1;
}
static void side_tick(lv_timer_t *t) {
    if (current != SCR_SIDELOAD) { lv_timer_delete(t); side_timer = NULL; return; }
    int k = pc_storage();
    if (k < 0) return;
    static rb_entry e[16];
    int n = rb_dir_list(STOR[k].path, e, 16);
    long long sz = -1;
    for (int i = 0; i < n; i++) if (!e[i].dir && !strcmp(rb_file_kind(e[i].name), "zip")) { sz = (long long)e[i].size; break; }
    if (sz > 0 && sz == side_last) {   /* the same size twice in a row: it has arrived */
        side_last = -1;
        open_stor = k;
        sel_entry = -1;
        lv_async_call(go_now, (void *)(intptr_t)SCR_INSTALL);
        return;
    }
    side_last = sz;
}

static lv_obj_t *build_sideload(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "From a computer", SCR_INSTALL_FROM);
    lv_obj_t *c = card(s);
    text(c, "Waiting for a zip", &lv_font_montserrat_28, C_TEXT);
    wrap_text(c, "On the computer:", &lv_font_montserrat_20,
              C_MUTED);
    lv_obj_t *code = box(c, C_BG, 12);
    lv_obj_set_size(code, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(code, 16, 0);
    int k = pc_storage();
    char t[200];
    snprintf(t, sizeof t, "adb push file.zip %s/", k >= 0 ? STOR[k].path : "/tmp/rb-sideload");
    wrap_text(code, t, &lv_font_montserrat_24, C_ACCENT);
    wrap_text(c, "It opens here when it arrives.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *sc = column(box(s, C_BG, 0), 0);
    lv_obj_set_size(sc, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_align(sc, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(sc, 40, 0);
    lv_obj_t *sp = lv_spinner_create(sc);
    lv_obj_set_size(sp, 90, 90);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_CARD2), LV_PART_MAIN);
    if (k >= 0 && live) {
        mkdir(STOR[k].path, 0777);
        if (!side_timer) side_timer = lv_timer_create(side_tick, 1000, NULL);
    }
    return s;
}
