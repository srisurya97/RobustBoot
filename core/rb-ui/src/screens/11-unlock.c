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
    else if (open && access("/tmp/rb-data-saved", F_OK) == 0) snprintf(t, sizeof t, "Your files from a deleted system. They open without "
                            "a lock, for whoever holds this phone, until a new system is installed.");
    else if (open) snprintf(t, sizeof t, "%s", access("/tmp/rb-data-plain", F_OK) == 0 ? "The installed system does not encrypt /data: its "
                            "screen lock does not protect your files from anyone who starts a recovery."
                            : access("/tmp/rb-data-locked", F_OK) ? "Internal storage is available."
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
            lv_obj_t *f = button(br, LV_SYMBOL_TRASH "  Wipe", C_CARD, C_RED, 76);
            lv_obj_set_flex_grow(f, 1);
            on_tap(f, SCR_WIPE_ADV);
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
static void cred_send(const char *v) {
    if (strlen(v) < 4) { lv_label_set_text(cred_msg, "At least 4"); return; }
    if (!live) return;
    /* a file only root reads, deleted by rb-do.sh before it uses it: never on a command line or in a log */
    unlink("/tmp/.rb-cred");
    int fd = open("/tmp/.rb-cred", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    bool ok = fd >= 0 && write(fd, v, strlen(v)) == (ssize_t)strlen(v);
    if (fd >= 0) close(fd);
    if (!ok) { lv_label_set_text(cred_msg, "Could not write it"); return; }
    op_run(SCR_STORAGE, "unlock-files", cred_part[0] ? cred_part : NULL, NULL);
}
static void cred_ok_cb(lv_event_t *e) {
    (void)e;
    if (!cred_ta) return;
    cred_send(lv_textarea_get_text(cred_ta));
    lv_textarea_set_text(cred_ta, "");
}

/* A pattern, drawn as on Android's lock screen: nine dots, joined by one stroke. Lifting the finger sends it (as the
 * digits 1 to 9, which is what Android keeps). As there, a dot that lies between two joined ones is taken along. */
static struct {
    lv_obj_t *pad, *dot[9], *line;
    lv_point_precise_t pt[10];
    char seq[10];
    int n, cell;
} pat;
static bool pat_has(int d) { return memchr(pat.seq, '1' + d, (size_t)pat.n) != NULL; }
static void pat_centre(int d, lv_point_precise_t *p) {
    p->x = (d % 3) * pat.cell + pat.cell / 2;
    p->y = (d / 3) * pat.cell + pat.cell / 2;
}
static void pat_clear(void) {
    memset(pat.seq, 0, sizeof pat.seq);
    pat.n = 0;
    for (int d = 0; d < 9; d++) lv_obj_set_style_bg_color(pat.dot[d], lv_color_hex(C_MUTED), 0);
    lv_obj_set_hidden(pat.line, true);
}
static void pat_add(int d) {
    if (pat_has(d) || pat.n >= 9) return;
    if (pat.n) {
        int l = pat.seq[pat.n - 1] - '1', c = l % 3 + d % 3, r = l / 3 + d / 3, m = r / 2 * 3 + c / 2;
        if (!(c & 1) && !(r & 1) && m != l && m != d && !pat_has(m)) pat_add(m);
    }
    pat_centre(d, &pat.pt[pat.n]);
    pat.seq[pat.n++] = (char)('1' + d);
    lv_obj_set_style_bg_color(pat.dot[d], lv_color_hex(C_ACCENT), 0);
}
static void pat_cb(lv_event_t *e) {
    lv_event_code_t k = lv_event_get_code(e);
    if (k == LV_EVENT_RELEASED || k == LV_EVENT_PRESS_LOST) {
        char v[10];
        memcpy(v, pat.seq, sizeof v);
        bool any = pat.n > 0;
        pat_clear();
        if (any) cred_send(v);
        memset(v, 0, sizeof v);
        return;
    }
    if (k == LV_EVENT_PRESSED) { pat_clear(); lv_label_set_text(cred_msg, ""); }
    lv_point_t p;
    lv_area_t a;
    lv_indev_get_point(lv_indev_active(), &p);
    lv_obj_get_coords(pat.pad, &a);
    p.x -= a.x1;
    p.y -= a.y1;
    for (int d = 0; d < 9; d++) {   /* near a dot, not just in its square: a stroke to a far dot passes others' corners */
        lv_point_precise_t c;
        pat_centre(d, &c);
        int dx = p.x - (int)c.x, dy = p.y - (int)c.y, rr = pat.cell * 32 / 100;
        if (dx * dx + dy * dy <= rr * rr) pat_add(d);
    }
    if (!pat.n) return;
    int n = pat.n;
    if (n < 9) { pat.pt[n].x = p.x; pat.pt[n].y = p.y; n++; }   /* the loose end follows the finger */
    lv_line_set_points(pat.line, pat.pt, (uint32_t)n);
    lv_obj_set_hidden(pat.line, false);
    lv_obj_invalidate(pat.pad);
}
static void pattern_pad(lv_obj_t *s) {
    lv_obj_t *mid = box(s, C_BG, 0);
    lv_obj_set_width(mid, LV_PCT(100));
    lv_obj_set_flex_grow(mid, 1);
    int side = W - 2 * PAD - 60;
    if (side > H - 620) side = H - 620;   /* sideways the screen is low */
    if (side < 300) side = 300;
    pat.cell = side / 3;
    pat.pad = lv_obj_create(mid);
    lv_obj_remove_style_all(pat.pad);
    lv_obj_set_size(pat.pad, pat.cell * 3, pat.cell * 3);
    lv_obj_center(pat.pad);
    lv_obj_set_clickable(pat.pad, true);
    lv_obj_set_press_lock(pat.pad, true);
    lv_obj_set_scrollable(pat.pad, false);
    pat.line = lv_line_create(pat.pad);
    lv_obj_set_style_line_width(pat.line, 10, 0);
    lv_obj_set_style_line_rounded(pat.line, true, 0);
    lv_obj_set_style_line_color(pat.line, lv_color_hex(C_ACCENT), 0);
    for (int d = 0; d < 9; d++) {
        lv_point_precise_t c;
        pat_centre(d, &c);
        pat.dot[d] = box(pat.pad, C_MUTED, LV_RADIUS_CIRCLE);
        lv_obj_set_style_pad_all(pat.dot[d], 0, 0);
        lv_obj_set_size(pat.dot[d], 32, 32);
        lv_obj_set_pos(pat.dot[d], (int)c.x - 16, (int)c.y - 16);
        lv_obj_set_clickable(pat.dot[d], false);
    }
    pat_clear();
    lv_obj_add_event_cb(pat.pad, pat_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(pat.pad, pat_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(pat.pad, pat_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(pat.pad, pat_cb, LV_EVENT_PRESS_LOST, NULL);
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
    cred_ta = NULL;
    if (pattern) {
        wrap_text(c, "Draw it as you do to open your phone. The phone's security chip checks it: after several wrong tries it "
                     "makes everyone wait.", &lv_font_montserrat_20, C_MUTED);
        cred_msg = text(c, "", &lv_font_montserrat_20, C_RED);
        pattern_pad(s);
        return s;
    }
    cred_ta = lv_textarea_create(c);
    lv_obj_set_size(cred_ta, LV_PCT(100), 70);
    lv_textarea_set_one_line(cred_ta, true);
    lv_textarea_set_password_mode(cred_ta, true);
    lv_textarea_set_max_length(cred_ta, 63);
    if (!word) lv_textarea_set_accepted_chars(cred_ta, "0123456789");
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
    wrap_text(c, "The one that opens your phone, not RobustBoot's own PIN. The phone's security chip checks it: "
                           "after several wrong tries it makes everyone wait.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_add_event_cb(button(s, LV_SYMBOL_OK "  Unlock", C_ACCENT, 0xffffff, 80), cred_ok_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *kb = keyboard(s, cred_ta);
    if (!word) {
        lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_NUMBER, PIN_MAP, PIN_CTRL);
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_NUMBER);
    }
    return s;
}
