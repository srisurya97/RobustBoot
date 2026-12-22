/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Sideload ----------
 * As TWRP's: started here, then `adb sideload file.zip` on the computer installs it while it is read over adb
 * (core/rb-sideload: nothing is stored on the phone). adb asks for no key, so nothing is installed unless this screen is
 * waiting (/tmp/rb-sideload.on, taken by the first zip). The other way stays: adb push into a folder in RAM
 * (/tmp/rb-sideload, the model's "pc" storage), whose zip opens in Install. */

static lv_timer_t *side_timer;
static long long side_last = -1;
static bool side_wipe;
#define SIDE_ON "/tmp/rb-sideload.on"
static int pc_storage(void) {
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "pc")) return k;
    return -1;
}
static bool side_waiting(void) { return live && access(SIDE_ON, F_OK) == 0; }
static int default_boot(void);
static void side_follow(void) {   /* the install started by itself (adbd): shown as if a button had */
    op_back = SCR_HOME;
    op_reloaded = false;
    op_stop = 0;
    op_t0 = 0;
    op_disk[0] = 0;
    load_boots();
    int d = default_boot();
    finish_info(d >= 0 && d < nboots ? BOOTS[d].id : "", d >= 0 && d < nboots ? BOOTS[d].name : "");
    lv_async_call(go_now, (void *)(intptr_t)SCR_OP);
}
static void side_tick(lv_timer_t *t) {
    static bool was;
    bool on = side_waiting();
    if (was && !on && access("/tmp/rb-op.lock", F_OK) == 0) { was = false; side_follow(); return; }
    was = on;
    if (current != SCR_SIDELOAD) { if (!on) { lv_timer_delete(t); side_timer = NULL; } return; }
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
static void side_start_cb(lv_event_t *e) {
    (void)e;
    op_log_from = file_size("/tmp/rb-op.log");
    FILE *f = live ? fopen(SIDE_ON, "w") : NULL;
    if (f) { fprintf(f, "wipe=%d\n", side_wipe); fclose(f); }
    lv_async_call(go_now, (void *)(intptr_t)SCR_SIDELOAD);
}
static void side_stop_cb(lv_event_t *e) {
    (void)e;
    unlink(SIDE_ON);
    lv_async_call(go_now, (void *)(intptr_t)SCR_SIDELOAD);
}

static lv_obj_t *build_sideload(void) {
    lv_obj_t *s = scroll_screen("Sideload", SCR_INSTALL_FROM);
    int k = pc_storage();
    char t[200];
    if (side_waiting()) {
        lv_obj_t *c = card(s);
        lv_obj_t *r = row(c, 16);
        lv_obj_t *sp = lv_spinner_create(r);
        lv_obj_set_size(sp, 44, 44);
        lv_obj_set_style_arc_width(sp, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_width(sp, 6, LV_PART_MAIN);
        lv_obj_set_style_arc_color(sp, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(sp, lv_color_hex(C_CARD2), LV_PART_MAIN);
        text(r, "Waiting for the computer", &lv_font_montserrat_28, C_TEXT);
        lv_obj_t *code = box(c, C_BG, 12);
        lv_obj_set_size(code, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(code, 16, 0);
        text_as_is(code, "adb sideload file.zip", &lv_font_montserrat_28, C_ACCENT);
        wrap_text(c, "The zip installs as soon as it arrives. Keep the cable in until it is done.", &lv_font_montserrat_20, C_MUTED);
        lv_obj_add_event_cb(button(s, LV_SYMBOL_CLOSE "  Cancel", C_CARD, C_TEXT, 76), side_stop_cb, LV_EVENT_CLICKED, NULL);
    } else {
        lv_obj_t *c = card(s);
        text(c, "Install a zip from the computer", &lv_font_montserrat_28, C_TEXT);
        snprintf(t, sizeof t, "It is read over adb while it installs into %s: its size does not matter.", data_os());
        wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
        flag_switch(c, "Wipe the caches afterwards", NULL, &side_wipe);
        lv_obj_add_event_cb(button(c, LV_SYMBOL_PLAY "  Start sideload", C_ACCENT, 0xffffff, 80), side_start_cb, LV_EVENT_CLICKED, NULL);
        c = card(s);
        text(c, "Or send it first, then choose", &lv_font_montserrat_24, C_TEXT);
        lv_obj_t *code = box(c, C_BG, 12);
        lv_obj_set_size(code, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(code, 14, 0);
        snprintf(t, sizeof t, "adb push file.zip %s/", k >= 0 ? STOR[k].path : "/tmp/rb-sideload");
        wrap_text_as_is(code, t, &lv_font_montserrat_20, C_ACCENT);
        wrap_text(c, "It opens in Install, where the system and the options are chosen. It has to fit in memory.", &lv_font_montserrat_20, C_MUTED);
    }
    if (k >= 0 && live) {
        mkdir(STOR[k].path, 0777);
        if (!side_timer) side_timer = lv_timer_create(side_tick, 500, NULL);
    }
    return s;
}
