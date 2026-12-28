/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Sideload ----------
 * Started here, then `adb sideload file.zip` on the computer: the zip opens like any other: where it goes is asked,
 * and the options are chosen, and is read over adb while it installs (core/rb-sideload: nothing is stored on the phone).
 * adb asks for no key, so nothing comes in unless this screen is waiting (/tmp/rb-sideload.on, taken by the first zip).
 * The other way stays: adb push into the same folder, in RAM (/tmp/rb-sideload, the model's "pc" storage). */

static lv_timer_t *side_timer;
static long long side_last = -1;
#define SIDE_ON "/tmp/rb-sideload.on"
#define SIDE_ZIP "/tmp/rb-side.zip"   /* its path, while a zip on the computer is open here */
static int pc_storage(void) {
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "pc")) return k;
    return -1;
}
static bool side_waiting(void) { return live && access(SIDE_ON, F_OK) == 0; }
static bool side_chosen(void) {   /* the zip chosen now is the one on the computer */
    char a[600], b[600] = "";
    if (!live || sel_entry < 0 || sel_entry >= nent) return false;
    FILE *f = fopen(SIDE_ZIP, "r");
    if (!f) return false;
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    fclose(f);
    b[strcspn(b, "\n")] = 0;
    snprintf(a, sizeof a, "%s/%s", cwd, ENT[sel_entry].name);
    return !strcmp(a, b);
}
static void side_cancel_cb(lv_event_t *e) {
    (void)e;
    FILE *f = fopen("/tmp/rb-side.end", "w");
    if (f) { fputs("1\n", f); fclose(f); }
    sel_entry = -1;
    lv_async_call(go_now, (void *)(intptr_t)SCR_HOME);
}
static bool side_kind(const char *name) { const char *k = rb_file_kind(name); return !strcmp(k, "zip") || !strcmp(k, "img"); }
static void side_open(int k) {   /* the first zip in that folder: where it goes is asked; an image: which partition */
    side_last = -1;
    open_stor = k;
    files_enter();
    for (int i = 0; i < nent && sel_entry < 0; i++) if (!ENT[i].dir && side_kind(ENT[i].name)) sel_entry = i;
    flash_part = -1;
    bool img = sel_entry >= 0 && !strcmp(rb_file_kind(ENT[sel_entry].name), "img");
    lv_async_call(go_now, (void *)(intptr_t)(img ? SCR_FLASH : SCR_WHERE));
}
static void side_tick(lv_timer_t *t) {
    static bool was;
    bool on = side_waiting();
    if (was && !on && !op_busy() && !access(SIDE_ZIP, F_OK)) {   /* it came, whatever screen is open */
        int k = pc_storage();
        was = false;
        if (k >= 0) { side_open(k); return; }
    }
    was = on;
    static bool here;   /* a zip on the computer is open: when it goes, Install must not go on showing it */
    bool h = !access(SIDE_ZIP, F_OK);
    if (here && !h && (current == SCR_INSTALL || current == SCR_WHERE || current == SCR_FLASH) && cwd_stor >= 0 && cwd_stor < nstor && !strcmp(STOR[cwd_stor].kind, "pc")) {
        here = false;
        sel_entry = -1;
        lv_async_call(go_now, (void *)(intptr_t)SCR_SIDELOAD);
        return;
    }
    here = h;
    if (current != SCR_SIDELOAD) { if (!on && !h) { lv_timer_delete(t); side_timer = NULL; } return; }
    int k = pc_storage();
    if (k < 0) return;
    static rb_entry e[16];
    int n = rb_dir_list(STOR[k].path, e, 16);
    long long sz = -1;
    for (int i = 0; i < n; i++) if (!e[i].dir && side_kind(e[i].name)) { sz = (long long)e[i].size; break; }
    if (sz > 0 && sz == side_last) {   /* the same size twice in a row: it has arrived */
        side_open(k);
        return;
    }
    side_last = sz;
}
static void side_start_cb(lv_event_t *e) {
    (void)e;
    FILE *f = live ? fopen(SIDE_ON, "w") : NULL;
    if (f) fclose(f);
    lv_async_call(go_now, (void *)(intptr_t)SCR_SIDELOAD);
}
static void side_stop_cb(lv_event_t *e) {
    (void)e;
    unlink(SIDE_ON);
    lv_async_call(go_now, (void *)(intptr_t)SCR_SIDELOAD);
}

static lv_obj_t *build_sideload(void) {
    lv_obj_t *s = scroll_screen("sideload", SCR_INSTALL_FROM);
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
        lv_obj_set_style_arc_color(sp, lv_color_hex(C_LINE), LV_PART_MAIN);
        text(r, "waiting for the computer", F_BIG, C_TEXT);
        lv_obj_t *code = code_box(c);
        text_as_is(code, "adb sideload file.zip", F_CODE, C_ACCENT);
        wrap_text(c, "A zip or an .img file. Then RobustBoot asks where it goes. Nothing is written before you slide. Keep the cable in until it is done.", F_SMALL, C_MUTED);
        lv_obj_add_event_cb(button(s, LV_SYMBOL_CLOSE "  cancel", C_CARD, C_TEXT, 76), side_stop_cb, LV_EVENT_CLICKED, NULL);
    } else {
        lv_obj_t *c = card(s);
        text(c, "install from the computer", F_BIG, C_TEXT);
        wrap_text(c, "A zip or an .img file. It is read over adb while it installs, so its size does not matter. "
                  "RobustBoot asks where it goes.", F_SMALL, C_MUTED);
        lv_obj_add_event_cb(button(c, LV_SYMBOL_PLAY "  start sideload", C_ACCENT, 0xffffff, 80), side_start_cb, LV_EVENT_CLICKED, NULL);
        c = card(s);
        text(c, "or send it first, then choose", F_ROW, C_TEXT);
        lv_obj_t *code = code_box(c);
        snprintf(t, sizeof t, "adb push file.zip %s/", k >= 0 ? STOR[k].path : "/tmp/rb-sideload");
        wrap_text_as_is(code, t, F_CODE, C_ACCENT);
        wrap_text(c, "RobustBoot asks where it goes. The file has to fit in memory.", F_SMALL, C_MUTED);
    }
    if (k >= 0 && live) {
        mkdir(STOR[k].path, 0777);
        if (!side_timer) side_timer = lv_timer_create(side_tick, 500, NULL);
    }
    return s;
}
