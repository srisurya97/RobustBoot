/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Wipe ---------- */

/* Factory reset: which Android. Each one with data of its own: the phone's (userdata), and those on partitions of their own */
typedef struct { char part[40], name[48]; } wipe_target;
static wipe_target WT[8];
static int wt_sel;
static int wipe_targets(void) {
    int n = 0;
    const char *v, *b;
    for (int k = 0; (v = rb_get_n("bootuses", k)) && n < 7; k++) {   /* id|part:role,part:role... */
        size_t l = strcspn(v, "|");
        char kind[24] = "", name[48] = "", part[40] = "";
        for (int i = 0; (b = rb_get_n("bootentry", i)); i++)   /* id|name|kind|... */
            if (!strncmp(b, v, l + 1)) sscanf(b + l + 1, "%47[^|]|%23[^|]", name, kind);
        if (!v[l] || strcmp(kind, "android")) continue;
        for (const char *q = v + l + 1; *q; q += strcspn(q, ","), q += *q == ',') {
            const char *c = strchr(q, ':');
            if (c && !strncmp(c + 1, "data", 4) && (!c[5] || c[5] == ',') && c - q < (int)sizeof part)
                snprintf(part, sizeof part, "%.*s", (int)(c - q), q);
        }
        if (!part[0]) continue;
        snprintf(WT[n].part, sizeof WT[n].part, "%s", part);
        snprintf(WT[n++].name, sizeof WT[n].name, "%s", name);
    }
    bool own = false;
    for (int i = 0; i < n; i++) own |= !strcmp(WT[i].part, "userdata");
    if (!own && has_userdata() && !sys_on_data()) {   /* the phone's own, whatever is in it */
        snprintf(WT[n].part, sizeof WT[n].part, "userdata");
        snprintf(WT[n++].name, sizeof WT[n].name, "Android in userdata");
    }
    if (wt_sel >= n) wt_sel = 0;
    return n;
}
static void wipe_data_go(void) { if (wt_sel < wipe_targets()) op_run(SCR_WIPE, "wipe", "data", WT[wt_sel].part, NULL); }

static lv_obj_t *build_wipe(void) {
    lv_obj_t *s = scroll_screen("wipe", SCR_HOME);
    lv_obj_t *f = card(s);
    text(f, "factory reset", F_BIG, C_TEXT);
    wrap_text(f, "Android's data and cache: apps, accounts, settings. Your files (internal storage), the SD card and the screen lock are kept.",
              F_SMALL, C_MUTED);
    int nt = wipe_targets();
    if (nt > 1) for (int i = 0; i < nt; i++) choice_row(f, i == wt_sel, WT[i].name, WT[i].part, &wt_sel, i, SCR_WIPE);
    if (!nt && !sys_on_data()) wrap_text(f, "No Android is installed: there is nothing to reset.", F_SMALL, C_AMBER);
    else if (!nt) {   /* no Android data to reset */
        char t[220];
        snprintf(t, sizeof t, LV_SYMBOL_WARNING "  %s lives in userdata, where Android's data would be: there is nothing to "
                 "reset. To remove it, delete it in Systems.", sys_on_data());
        wrap_text(f, t, F_SMALL, C_AMBER);
        on_tap(button(f, LV_SYMBOL_LIST "  systems", C_CARD2, C_TEXT, 76), SCR_BOOT);
    } else {
        if (nt == 1) wrap_text(f, WT[0].name, F_ROW, C_TEXT);
        on_tap(button(f, LV_SYMBOL_TRASH "  factory reset", C_RED, 0xffffff, 80), SCR_WIPE_CONFIRM);
    }

    lv_obj_t *c = card(s);
    text(c, "advanced wipe", F_BIG, C_TEXT);
    wrap_text(c, "Choose what goes: ART cache, cache, data, internal storage, SD card, USB drive.", F_SMALL, C_MUTED);
    on_tap(button(c, "choose", C_CARD2, C_TEXT, 76), SCR_WIPE_ADV);

    return s;
}

/* Advanced wipe: TWRP's list. Data leaves the user's files (rb-do.sh op_wipe_android); internal storage is everything in
 * /data, those files, apps and settings, and works on a /data that does not open */
static bool wv[6];
enum { W_DALVIK, W_CACHE, W_DATA, W_INTERNAL, W_SD, W_USB };
static void wipe_adv_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    wv[i] = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    if (i == W_INTERNAL) lv_async_call(go_now, (void *)(intptr_t)SCR_WIPE_ADV);   /* the ones it includes */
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
    lv_obj_t *r = list_row(row(c, 16));
    lv_obj_t *cb = tick_box(r);
    lv_checkbox_set_text(cb, "");
    if (wv[i] || in_data) lv_obj_set_checked(cb, true);
    if (!can || in_data) lv_obj_add_state(cb, LV_STATE_DISABLED);
    else lv_obj_add_event_cb(cb, wipe_adv_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)i);
    lv_obj_t *l = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(l, 1, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(l, 1);
    text_as_is(l, name, F_ROW, can ? C_TEXT : C_MUTED);
    wrap_text_as_is(l, sub, F_SMALL, C_MUTED);
    lv_obj_move_to_index(cb, -1);
    row_taps(r, cb);
}
static lv_obj_t *build_wipe_adv(void) {
    lv_obj_t *s = scroll_screen("advanced wipe", SCR_WIPE);
    bool in = false, sd = false, usb = false;
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    for (int k = 0; k < nstor; k++) {
        if (!strcmp(STOR[k].kind, "internal")) in = STOR[k].mounted;
        if (!strcmp(STOR[k].kind, "sd")) sd = STOR[k].mounted;
        if (!strcmp(STOR[k].kind, "usb")) usb = STOR[k].mounted;
    }
    bool all = wv[W_INTERNAL];
    const char *no = has_userdata() ? "needs /data unlocked" : "there is no userdata partition";
    lv_obj_t *c = card(s);
    wipe_adv_row(c, W_DALVIK, "dalvik / ART cache", in ? "rebuilt at the next start" : no, in, all);
    wipe_adv_row(c, W_CACHE, "cache", "RobustBoot's own files are kept", true, all);
    wipe_adv_row(c, W_DATA, "data", in ? "apps, accounts, settings; your files stay" : no, in, all);
    char it[120] = "everything: your files, apps and settings";
    if (sys_on_data()) snprintf(it, sizeof it, LV_SYMBOL_WARNING "  erases %s, which lives there", sys_on_data());
    if (!has_userdata()) snprintf(it, sizeof it, "there is no userdata partition");
    wipe_adv_row(c, W_INTERNAL, "internal storage", it, has_userdata(), false);
    wipe_adv_row(c, W_SD, "SD card", sd ? "everything on it, backups too" : "not there", sd, false);
    wipe_adv_row(c, W_USB, "USB drive", usb ? "everything on it" : "not there", usb, false);
    slide_do(slide_to(s, "slide to wipe", C_RED), wipe_adv_go);
    return s;
}

static lv_obj_t *build_wipe_confirm(void) {
    lv_obj_t *s = build_wipe();
    lv_obj_t *d = sheet_over(s, SCR_WIPE);
    char ft[80];
    snprintf(ft, sizeof ft, "reset %s?", wt_sel < wipe_targets() ? WT[wt_sel].name : "it");
    wrap_text(d, ft, F_HEAD, C_TEXT);
    text(d, "erased", F_SMALL, C_RED);
    wrap_text(d, "apps, accounts, settings, /cache", F_ROW, C_TEXT);
    text(d, "kept", F_SMALL, C_GREEN);
    wrap_text(d, "Your files (internal storage), the screen lock, the SD card, the system, RobustBoot's settings",
              F_ROW, C_TEXT);
    char t[160];
    snprintf(t, sizeof t, LV_SYMBOL_SAVE "  latest snapshot: %s", nsnaps ? SNAPS[0].id : "none: make one first");
    text(d, t, F_SMALL, nsnaps ? C_GREEN : C_AMBER);
    slide_do(slide_to(d, "slide to factory reset", C_RED), wipe_data_go);
    on_tap(button(d, "cancel", C_CARD2, C_TEXT, 88), SCR_WIPE);
    return s;
}
