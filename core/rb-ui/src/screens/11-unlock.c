/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Unlock /data (TWRP: Decrypt Data, Decrypt Users) ---------- */

static void reboot_cb(lv_event_t *e);
static void mount_data_cb(lv_event_t *e) { (void)e; op_run(SCR_STORAGE, "mount", "userdata", NULL); }
static void unlock_now_cb(lv_event_t *e) { (void)e; op_run(SCR_STORAGE, "unlock-data", NULL); }
static lv_obj_t *build_unlock(void) {
    lv_obj_t *s = scroll_screen("Unlock data", SCR_STORAGE);
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    int internal = -1;
    for (int k = 0; k < nstor; k++) if (!strcmp(STOR[k].kind, "internal")) internal = k;
    bool open = internal >= 0 && STOR[internal].mounted;
    lv_obj_t *c = card(s);
    lv_obj_t *r = row(c, 12);
    text(r, open ? LV_SYMBOL_OK : LV_SYMBOL_EYE_CLOSE, &lv_font_montserrat_28, open ? C_GREEN : C_AMBER);
    text(r, open ? "/data is unlocked" : "/data is locked", &lv_font_montserrat_28, C_TEXT);
    char t[400], fs[16] = "", enc[16] = "";
    sscanf(rb_get("fsinfo", ""), "userdata|%15[^|]|%15[^|]", fs, enc);
    bool plain = fs[0] && !strcmp(enc, "none");   /* not encrypted: nothing to unlock, it only needs mounting */
    if (open)
        snprintf(t, sizeof t, "%s", access("/tmp/rb-data-locked", F_OK) ? "Internal storage is available." :
                 "The system's part of /data can be read. Internal storage and app data are protected by the screen "
                 "lock: they stay encrypted, and their names look scrambled.");
    else if (plain)
        snprintf(t, sizeof t, "userdata is not encrypted (%s): it only needs mounting. A new system's first start "
                 "makes its own folders (and encrypts it, if it does that).", fs);
    else
        snprintf(t, sizeof t, "Unlock now opens /data with %s's own Keymaster (about 20 seconds). Recovery does it by itself "
                 "at its start. Files behind Android's screen lock stay encrypted.", data_os());
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    if (!open && plain)
        lv_obj_add_event_cb(button(s, LV_SYMBOL_DRIVE "  Mount /data", C_ACCENT, 0xffffff, 76), mount_data_cb,
                            LV_EVENT_CLICKED, NULL);
    if (!open && !plain) {
        lv_obj_t *br = row(s, 12);
        lv_obj_t *rs = button(br, LV_SYMBOL_EYE_OPEN "  Unlock now", C_ACCENT, 0xffffff, 76);
        lv_obj_set_flex_grow(rs, 1);
        lv_obj_add_event_cb(rs, unlock_now_cb, LV_EVENT_CLICKED, NULL);   /* rb-do.sh unlock-data */
        if (internal >= 0) {
            lv_obj_t *f = button(br, LV_SYMBOL_TRASH "  Format data", C_CARD, C_RED, 76);
            lv_obj_set_flex_grow(f, 1);
            on_pick(f, SCR_FORMAT, &sel_stor, internal);
        }
    }
    return s;
}
