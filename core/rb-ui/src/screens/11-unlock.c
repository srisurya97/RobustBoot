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
    bool open = internal >= 0 && STOR[internal].mounted, busy = watch_unlock(SCR_UNLOCK);
    const char *lk = open ? files_locked() : NULL;
    lv_obj_t *c = card(s);
    lv_obj_t *r = row(c, 12);
    text(r, busy ? LV_SYMBOL_REFRESH : open && !lk ? LV_SYMBOL_OK : LV_SYMBOL_EYE_CLOSE, &lv_font_montserrat_28,
         busy ? C_ACCENT : open && !lk ? C_GREEN : C_AMBER);
    text(r, busy ? "Unlocking /data ..." : lk ? "Files are locked" : open ? "/data is unlocked" : "/data is locked", &lv_font_montserrat_28, C_TEXT);
    char t[400], fs[16] = "", enc[16] = "";
    sscanf(rb_get("fsinfo", ""), "userdata|%15[^|]|%15[^|]", fs, enc);
    bool plain = fs[0] && !strcmp(enc, "none");   /* not encrypted: nothing to unlock, it only needs mounting */
    if (busy) snprintf(t, sizeof t, "With Android's own Keymaster; about 20 seconds.");
    else if (lk) snprintf(t, sizeof t, "/data is mounted. Internal storage and app data are behind Android's screen lock.");
    else if (open) snprintf(t, sizeof t, "%s", access("/tmp/rb-data-locked", F_OK) ? "Internal storage is available."
                            : "Its files stay encrypted: the log (Logs, Operation) says why.");
    else if (plain)
        snprintf(t, sizeof t, "userdata is not encrypted (%s): it only needs mounting. A new system's first start "
                 "makes its own folders (and encrypts it, if it does that).", fs);
    else
        snprintf(t, sizeof t, "Unlock now opens /data with %s's own Keymaster (about 20 seconds). Recovery does it by itself "
                 "at its start. Files behind Android's screen lock stay encrypted.", data_os());
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    if (busy) return s;
    if (lk) {
        snprintf(t, sizeof t, LV_SYMBOL_EYE_OPEN "  Enter %s", lk);
        cred_part[0] = 0;
        on_tap(button(s, t, C_ACCENT, 0xffffff, 76), SCR_UNLOCK_FILES);
    }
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

/* ---------- the files' screen lock: Android's PIN, password or pattern ---------- */
static lv_obj_t *cred_ta, *cred_msg;
static const char *const PIN_MAP[] = {"1", "2", "3", "\n", "4", "5", "6", "\n", "7", "8", "9", "\n",
                                      LV_SYMBOL_BACKSPACE, "0", LV_SYMBOL_OK, ""};
static const lv_buttonmatrix_ctrl_t PIN_CTRL[12] = {0};
static void cred_show_cb(lv_event_t *e) {
    if (cred_ta) lv_textarea_set_password_mode(cred_ta, !lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
static void cred_ok_cb(lv_event_t *e) {
    (void)e;
    const char *v = cred_ta ? lv_textarea_get_text(cred_ta) : "";
    if (strlen(v) < 4) { lv_label_set_text(cred_msg, "At least 4"); return; }
    if (!live) return;
    /* a file only root reads, deleted by rb-do.sh before it uses it: never on a command line or in a log */
    unlink("/tmp/.rb-cred");
    int fd = open("/tmp/.rb-cred", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    bool ok = fd >= 0 && write(fd, v, strlen(v)) == (ssize_t)strlen(v);
    if (fd >= 0) close(fd);
    lv_textarea_set_text(cred_ta, "");
    if (!ok) { lv_label_set_text(cred_msg, "Could not write it"); return; }
    op_run(SCR_STORAGE, "unlock-files", cred_part[0] ? cred_part : NULL, NULL);
}
static lv_obj_t *keyboard(lv_obj_t *s, lv_obj_t *ta);
static lv_obj_t *build_unlock_files(void) {
    lv_obj_t *s = screen_base();
    const char *k = files_locked_in(cred_part[0] ? cred_part : NULL);
    if (!k) k = "PIN";
    bool word = !strcmp(k, "password"), pattern = !strcmp(k, "pattern");
    char t[200];
    status_bar(s, "Unlock files", SCR_STORAGE);
    lv_obj_t *c = card(s);
    snprintf(t, sizeof t, "Android's %s", k);
    text(c, t, &lv_font_montserrat_24, C_TEXT);
    cred_ta = lv_textarea_create(c);
    lv_obj_set_size(cred_ta, LV_PCT(100), 70);
    lv_textarea_set_one_line(cred_ta, true);
    lv_textarea_set_password_mode(cred_ta, true);
    lv_textarea_set_max_length(cred_ta, pattern ? 9 : 63);
    if (!word) lv_textarea_set_accepted_chars(cred_ta, pattern ? "123456789" : "0123456789");
    lv_obj_set_style_text_font(cred_ta, &lv_font_montserrat_24, 0);
    lv_obj_add_event_cb(cred_ta, cred_ok_cb, LV_EVENT_READY, NULL);
    lv_obj_t *sr = row(c, 12);
    lv_obj_t *cb = lv_checkbox_create(sr);
    lv_checkbox_set_text(cb, "Show");
    lv_obj_set_style_text_font(cb, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(cb, lv_color_hex(C_MUTED), 0);
    lv_obj_add_event_cb(cb, cred_show_cb, LV_EVENT_VALUE_CHANGED, NULL);
    spacer(sr);
    cred_msg = text(sr, "", &lv_font_montserrat_20, C_RED);
    wrap_text(c, pattern ? "The dots are numbered 1 to 9, row by row from the top left: enter them in the order you draw."
                         : "The one that opens your phone, not RobustBoot's own PIN. The phone's security chip checks it: "
                           "after several wrong tries it makes everyone wait.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_add_event_cb(button(s, LV_SYMBOL_OK "  Unlock", C_ACCENT, 0xffffff, 80), cred_ok_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *kb = keyboard(s, cred_ta);
    if (!word) {
        lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_NUMBER, PIN_MAP, PIN_CTRL);
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_NUMBER);
    }
    return s;
}
