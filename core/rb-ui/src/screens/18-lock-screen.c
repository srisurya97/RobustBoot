/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Lock screen ----------
 * A PIN keeps people at the phone out of RobustBoot. The boot menu stays usable (each system has its own lock).
 * Settings: lock=0|1, lock_timeout=<s>, lock_salt, lock_hash (the PIN is never stored, only a salted hash).
 * Previews: the model's lock_pin_demo=<digits>. */
static int lock_on, lock_secs = 60, lock_mode;   /* lock_mode 0: unlock, 1: set a new PIN */
static bool locked;
static int lock_return = SCR_HOME, lock_fails;
static char lock_pin[9], lock_entry[9];
static lv_obj_t *lock_dots, *lock_msg;
static const int lock_choices[4] = {15, 60, 300, 900};

static void lock_show(void) {
    if (!lock_dots) return;
    lv_obj_clean(lock_dots);
    int n = (int)strlen(lock_entry);
    for (int i = 0; i < (n > 4 ? n : 4); i++) {   /* four rings, more as they are needed; filled as digits come */
        lv_obj_t *o = box(lock_dots, C_ACCENT, LV_RADIUS_CIRCLE);
        lv_obj_set_size(o, 32, 32);
        lv_obj_set_style_border_width(o, 4, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(i < n ? C_ACCENT : C_MUTED), 0);
        if (i >= n) lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    }
}

/* FNV-1a 64 over salt+PIN, 200000 rounds: not stored in clear, and slow to try every PIN */
static void pin_hash(const char *salt, const char *pin, char out[17]) {
    uint64_t h = 1469598103934665603ULL;
    for (int r = 0; r < 200000; r++) {
        for (const char *p = salt; *p; p++) { h ^= (uint8_t)*p; h *= 1099511628211ULL; }
        for (const char *p = pin; *p; p++) { h ^= (uint8_t)*p; h *= 1099511628211ULL; }
        h ^= (uint64_t)r;
    }
    snprintf(out, 17, "%016llx", (unsigned long long)h);
}
static bool lock_demo;   /* previews: lock_pin holds the demo PIN itself */
static void lock_save(void) {
    if (!live) return;
    rb_setting_set_int("lock", lock_on);
    rb_setting_set_int("lock_timeout", lock_secs);
}
static void lock_toggle_cb(lv_event_t *e) {
    (void)e;
    if (!lock_on && !lock_pin[0]) { lock_mode = 1; lv_async_call(go_now, (void *)(intptr_t)SCR_LOCK); return; }
    lock_on = !lock_on;
    lock_save();
    lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
}
static void lock_after_cb(lv_event_t *e) {
    (void)e;
    int next = lock_choices[0];
    for (int i = 0; i < 4; i++) if (lock_choices[i] == lock_secs) next = lock_choices[(i + 1) % 4];
    lock_secs = next;
    lock_save();
    lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
}
static uint32_t lock_wait_until;   /* after 5 wrong PINs: no tries for 30 s */

static void lock_key(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    size_t n = strlen(lock_entry);
    if (k <= 9 && n < 8) { lock_entry[n] = (char)('0' + k); lock_entry[n + 1] = 0; }
    else if (k == 10 && n) lock_entry[n - 1] = 0;
    else if (k == 11) {
        if (lock_mode == 1) {
            if (n < 4) { lv_label_set_text(lock_msg, "at least 4 digits"); return; }
            if (live) {
                char salt[24], hx[17];
                snprintf(salt, sizeof salt, "%lx%x", (unsigned long)time(NULL), (unsigned)getpid());
                pin_hash(salt, lock_entry, hx);
                rb_setting_set_str("lock_salt", salt);
                rb_setting_set_str("lock_hash", hx);
                snprintf(lock_pin, sizeof lock_pin, "set");
            } else snprintf(lock_pin, sizeof lock_pin, "%s", lock_entry);
            lock_entry[0] = 0;
            lock_mode = 0;
            lock_on = 1;
            lock_save();
            lv_async_call(go_now, (void *)(intptr_t)SCR_SETTINGS);
            return;
        }
        if (lv_tick_get() < lock_wait_until) { lock_entry[0] = 0; lv_label_set_text(lock_msg, "wait 30 s"); return; }
        char hx[17] = "";
        if (!lock_demo) pin_hash(rb_setting_str("lock_salt", ""), lock_entry, hx);
        if (lock_demo ? !strcmp(lock_entry, lock_pin) : !strcmp(hx, rb_setting_str("lock_hash", "-"))) {
            locked = false;
            lock_fails = 0;
            lock_entry[0] = 0;
            lv_display_trigger_activity(NULL);
            lv_async_call(go_now, (void *)(intptr_t)lock_return);
            return;
        }
        lock_fails++;
        lock_entry[0] = 0;
        if (lock_fails >= 5) lock_wait_until = lv_tick_get() + 30000;
        char m[64];
        snprintf(m, sizeof m, "wrong PIN (%d)%s", lock_fails, lock_fails >= 5 ? ": wait 30 s" : "");
        lv_label_set_text(lock_msg, m);
    }
    lock_show();
}

static lv_obj_t *build_lock(void) {
    lv_obj_t *s = screen_base();
    lock_entry[0] = 0;
    status_row(s, NULL, lock_mode == 1 ? SCR_SETTINGS : -1);
    if (W <= H) lv_obj_set_height(spacer(s), 24);
    lv_obj_t *ti = text_as_is(s, lock_mode ? "new PIN" : "enter PIN", F_TITLE, C_TEXT);
    lv_obj_set_width(ti, LV_PCT(100));
    lv_obj_set_style_text_align(ti, LV_TEXT_ALIGN_CENTER, 0);
    lock_dots = row(s, 28);
    lv_obj_set_height(lock_dots, 44);
    lv_obj_set_flex_align(lock_dots, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lock_msg = text(s, lock_mode ? "4 to 8 digits" : "", F_SMALL, lock_mode ? C_MUTED : C_RED);
    lv_obj_set_width(lock_msg, LV_PCT(100));
    lv_obj_set_style_text_align(lock_msg, LV_TEXT_ALIGN_CENTER, 0);
    if (!lock_mode && rb_get("lock_pin_demo", NULL)) {
        char d[64];
        snprintf(d, sizeof d, "Demo build: the PIN is %s", rb_get("lock_pin_demo", ""));
        lv_label_set_text(lock_msg, d);
    }
    lock_show();
    if (W <= H) spacer(s);
    lv_obj_t *pad = box(s, C_BG, 0);
    lv_obj_set_size(pad, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pad, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_all(pad, 0, 0);
    lv_obj_set_style_pad_column(pad, 16, 0);
    lv_obj_set_style_pad_row(pad, 16, 0);
    const int order[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11};
    for (int i = 0; i < 12; i++) {
        int k = order[i];
        char l[8];
        snprintf(l, sizeof l, "%s", k == 10 ? LV_SYMBOL_BACKSPACE : k == 11 ? LV_SYMBOL_OK : "");
        if (k <= 9) snprintf(l, sizeof l, "%d", k);
        lv_obj_t *b = button(pad, l, k == 11 ? C_ACCENT : C_CARD, k == 11 ? 0xffffff : C_TEXT, W > H ? 76 : 132);
        lv_obj_set_width(b, (W - 2 * PAD - 32) / 3);
        lv_obj_set_style_text_font(lv_obj_get_child(b, 0), F_HEAD, 0);
        lv_obj_add_event_cb(b, lock_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    }
    if (!lock_mode) {
        wrap_text(s, "The boot menu works without the PIN.", F_SMALL, C_MUTED);
    }
    return s;
}

static void lock_settings(lv_obj_t *s) {
    lv_obj_t *c = card(s);
    section(c, "LOCK SCREEN");
    lv_obj_t *r = toggle_row(c, "lock RobustBoot", "a PIN to use RobustBoot; the boot menu works without it",
                             lock_on);
    lv_obj_set_clickable(lv_obj_get_child(r, -1), false);   /* the whole row toggles */
    lv_obj_set_clickable(r, true);
    mark_control(r);
    lv_obj_add_event_cb(r, lock_toggle_cb, LV_EVENT_CLICKED, NULL);   /* no PIN yet: choose one first */
    char t[32];
    if (lock_secs < 60) snprintf(t, sizeof t, "%d s", lock_secs);
    else snprintf(t, sizeof t, "%d min", lock_secs / 60);
    lv_obj_t *v = value_row(c, "lock after", t);
    lv_obj_set_clickable(v, true);
    mark_control(v);
    lv_obj_add_event_cb(v, lock_after_cb, LV_EVENT_CLICKED, NULL);
    if (!lock_on) lv_obj_set_style_opa(v, LV_OPA_50, 0);
    lv_obj_t *cp = value_row(c, "change PIN", lock_pin[0] ? "set" : "not set");
    on_pick(cp, SCR_LOCK, &lock_mode, 1);
    wrap_text(c, "Keeps people at the phone out. It cannot stop a computer with fastboot.",
              F_SMALL, C_MUTED);
}

/* On the phone: lock after the chosen time without a touch */
static void lock_tick(lv_timer_t *timer) {
    (void)timer;
    if (!lock_on || locked || !lock_pin[0] || current == SCR_LOCK || current == SCR_BOOTMENU) return;
    if (lv_display_get_inactive_time(NULL) < (uint32_t)lock_secs * 1000) return;
    locked = true;
    lock_mode = 0;
    lock_return = current;
    lv_async_call(go_now, (void *)(intptr_t)SCR_LOCK);
}

/* The menu at power-up. The countdown starts the default; any touch stops it. */
static void menu_stop(lv_event_t *e) {
    (void)e;
    if (menu_timer) { lv_timer_delete(menu_timer); menu_timer = NULL; }
    if (menu_count_label) lv_label_set_text(menu_count_label, "waiting for your choice");
}

void rb_ui_key_activity(void) { if (menu_timer) menu_stop(NULL); }

static void reboot_cb(lv_event_t *e);
static void menu_gone(lv_event_t *e) {
    (void)e;
    if (menu_timer) { lv_timer_delete(menu_timer); menu_timer = NULL; }
    menu_count_label = NULL;
    menu_bar = NULL;
}

static void menu_tick(lv_timer_t *timer) {
    (void)timer;
    if (!menu_count_label) return;
    if (--menu_left <= 0) {
        lv_timer_delete(menu_timer);
        menu_timer = NULL;
        sel_boot = default_boot();
        lv_async_call(go_now, (void *)(intptr_t)SCR_BOOTING);
        return;
    }
    char t[96];
    snprintf(t, sizeof t, "starts in %d s, touch to wait", menu_left);
    lv_label_set_text(menu_count_label, t);
    if (menu_bar && menu_wait > 0) lv_bar_set_value(menu_bar, menu_left * 100 / menu_wait, LV_ANIM_ON);
}

/* The system started last did not get going (rb-ui-start.sh: the phone was back within two minutes, or it could not be
 * started at all): its name, or "" if not known. Then the menu waits for a choice, unless it is another system than the
 * one that would start by itself now: that one cannot restart the phone for ever. */
static bool launch_failed(char *name, int len) {
    name[0] = 0;
    FILE *f = live ? fopen("/tmp/rb-launch-failed", "r") : NULL;
    if (!f) return false;
    if (fgets(name, len, f)) name[strcspn(name, "\n")] = 0;
    fclose(f);
    int d = default_boot();
    return !name[0] || d < 0 || !strcmp(BOOTS[d].name, name);
}
static lv_timer_t *menu_clock;
static void menu_clock_tick(lv_timer_t *t) {
    char b[16];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(b, sizeof b, "%H:%M", &tm);
    lv_label_set_text(lv_timer_get_user_data(t), b);
}
static void menu_clock_gone(lv_event_t *e) {   /* a redraw makes the new menu first, then the old one goes: only its own */
    if (!menu_clock || (e && lv_event_get_target(e) != lv_timer_get_user_data(menu_clock))) return;
    lv_timer_delete(menu_clock);
    menu_clock = NULL;
}
static lv_obj_t *build_bootmenu(void) {
    lv_obj_t *s = screen_base();
    load_boots();
    if (sel_boot < 0 || sel_boot >= nboots) sel_boot = default_boot();
    lv_obj_t *h = row(s, 12);
    lv_obj_set_height(h, STATUS_H);
    wordmark(h);
    spacer(h);
    lv_obj_t *ck = text(h, rb_get("time", ""), F_SMALL, C_TEXT);
    if (live) {
        menu_clock_gone(NULL);
        menu_clock = lv_timer_create(menu_clock_tick, 5000, ck);
        lv_obj_add_event_cb(ck, menu_clock_gone, LV_EVENT_DELETE, NULL);
        menu_clock_tick(menu_clock);
    }

    lv_obj_t *mt = text(s, "boot menu", F_TITLE, C_TEXT);
    (void)mt;
    lv_obj_t *of[8] = {NULL};
    for (int i = 0; i < nboots; i++) of[i] = boot_card(s, i, SCR_BOOTING);

    lv_obj_t *cd = card(s);
    menu_left = atoi(cfg("bootmenu_wait", "30"));
    if (menu_left < 1) menu_left = 30;
    char t[96];
    int d = default_boot();
    if (d < 0) {   /* nothing installed: nothing counts down */
        menu_count_label = NULL;
        menu_bar = NULL;
        text(cd, "no system yet", F_BIG, C_TEXT);
        wrap_text(cd, "Install one from RobustBoot " LV_SYMBOL_RIGHT " Install.", F_SMALL, C_MUTED);
    } else if (launch_failed(t, sizeof t)) {   /* the last one started never got going: nothing starts by itself */
        menu_count_label = NULL;
        menu_bar = NULL;
        text(cd, LV_SYMBOL_WARNING "  not started by itself", F_ROW, C_AMBER);
        char w[200];
        snprintf(w, sizeof w, "%s did not get as far as starting last time. Choose a system.", t[0] ? t : "the last system");
        wrap_text(cd, w, F_SMALL, C_MUTED);
    } else {
        snprintf(t, sizeof t, "starts in %d s, touch to wait", menu_left);
        /* on the card of the one that starts: how long yet */
        menu_wait = menu_left;
        menu_bar = bar(of[d], 100, C_ACCENT, 8);
        lv_obj_set_style_margin_top(menu_bar, 16, 0);
        menu_count_label = wrap_text(of[d], t, F_SMALL, C_TEXT);
        lv_obj_set_style_margin_top(menu_count_label, 8, 0);
        setting_switch(cd, "remember this choice", NULL, "bootmenu_remember", 1);
    }

    spacer(s);
    lv_obj_t *br = row(s, 12);
    lv_obj_t *rb = button(br, "open RobustBoot", C_CARD, C_TEXT, 96);
    lv_obj_set_flex_grow(rb, 1);
    on_tap(rb, SCR_HOME);
    lv_obj_t *po = button(br, LV_SYMBOL_POWER "  power off", C_CARD, C_TEXT, 96);
    lv_obj_set_flex_grow(po, 1);
    lv_obj_add_event_cb(po, reboot_cb, LV_EVENT_CLICKED, (void *)"shutdown,");
    lv_obj_t *hint = text(s, d < 0 ? "touch, or volume keys + power" : "tap a system to start it, or volume keys + power", F_SMALL, C_MUTED);
    lv_obj_set_width(hint, LV_PCT(100));
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);

    /* previews stay still; the phone counts down only at power-up (opened from recovery, it waits for a tap) */
    char lf[80];
    if (live && d >= 0 && strstr(rb_get("booted_from", ""), "boot partition") && !launch_failed(lf, sizeof lf)) {
        menu_timer = lv_timer_create(menu_tick, 1000, NULL);
        lv_obj_add_event_cb(s, menu_stop, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(s, menu_gone, LV_EVENT_DELETE, NULL);
    }
    return s;
}

static void addon_release(bool end);
/* Handing over to the chosen system. On the phone: rb-kexec-boot.sh, from RAM; no partition is written. It reports its steps in /tmp/rb-boot.status, which this screen
 * polls. Where a boot item's image is: bootimg=<id>|<file or partition> */
static const char *boot_image_of(const boot_entry *b) {
    static char path[160];
    const char *v;
    for (int k = 0; (v = rb_get_n("bootimg", k)); k++) {
        char id[24];
        if (sscanf(v, "%23[^|]|%159s", id, path) == 2 && !strcmp(id, b->id)) return path;
    }
    return NULL;
}
static int boot_run = -1;              /* the entry being started, -1 none */
static lv_timer_t *boot_poll;
/* redraws the booting screen while it is shown; it outlives each redraw and stops itself once the screen is left */
static void boot_poll_cb(lv_timer_t *t) {
    if (current != SCR_BOOTING) {
        lv_timer_delete(t);
        boot_poll = NULL;
        return;
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_BOOTING);
}
static void boot_leave(lv_event_t *e) {
    (void)e;
    boot_run = -1;
    lv_async_call(go_now, (void *)(intptr_t)SCR_BOOT);
}

/* A system's name in the boot menu */
static lv_obj_t *in_ta;
static void in_ok(lv_event_t *e) {
    (void)e;
    static char id[64], nn[64];
    const char *v = in_ta ? lv_textarea_get_text(in_ta) : "";
    if (!v || !v[0] || sel_boot < 0 || sel_boot >= nboots) return;
    snprintf(id, sizeof id, "%s", BOOTS[sel_boot].id);
    snprintf(nn, sizeof nn, "%s", v);
    in_ta = NULL;
    if (!strcmp(nn, BOOTS[sel_boot].name)) { lv_async_call(go_now, (void *)(intptr_t)SCR_BOOT); return; }   /* the default is saved already */
    op_run(SCR_BOOT, "rename-item", id, nn, NULL);
}
/* The default system: one value (setting boot_default, an item id), so there is only ever one. Switching it on for
 * this one takes it off the one before; it cannot be switched off, only moved to another system. */
static void item_default_cb(lv_event_t *e) {
    lv_obj_t *sw = lv_event_get_target(e);
    if (sel_boot < 0 || sel_boot >= nboots) return;
    if (!lv_obj_has_state(sw, LV_STATE_CHECKED)) { lv_obj_set_checked(sw, true); return; }
    rb_setting_set_str("boot_default", BOOTS[sel_boot].id);
    lv_obj_add_state(sw, LV_STATE_DISABLED);
    lv_obj_t *sub = lv_event_get_user_data(e);
    if (sub) lv_label_set_text(sub, "It starts by itself when the countdown ends. To change it, make another system the default.");
}
static lv_obj_t *build_item_name(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "edit", SCR_BOOT);
    load_boots();
    if (sel_boot < 0 || sel_boot >= nboots) sel_boot = default_boot();
    if (sel_boot < 0) { wrap_text(card(s), "No system chosen.", F_ROW, C_MUTED); return s; }
    lv_obj_t *c = card(s);
    text(c, "its name in the boot menu", F_ROW, C_TEXT);
    in_ta = field(c);
    lv_obj_set_size(in_ta, LV_PCT(100), 96);
    lv_textarea_set_one_line(in_ta, true);
    lv_textarea_set_max_length(in_ta, 40);
    lv_textarea_set_text(in_ta, BOOTS[sel_boot].name);
    wrap_text(c, "Only the name changes: the system and its partitions stay as they are.", F_SMALL, C_MUTED);
    bool def = sel_boot == default_boot();
    lv_obj_t *dc = card(s);
    lv_obj_t *dr = toggle_row(dc, "start by default", NULL, def);
    lv_obj_t *dsw = lv_obj_get_child(dr, -1);
    lv_obj_t *dcol = lv_obj_get_child(dr, 0);   /* toggle_row: the title column, then the switch */
    char t[160];
    if (def) snprintf(t, sizeof t, "It starts by itself when the countdown ends. To change it, make another system the default.");
    else snprintf(t, sizeof t, "Now %s starts by default. Only one system can be the default.",
                  default_boot() >= 0 ? BOOTS[default_boot()].name : "none");
    lv_obj_t *dsub = wrap_text(dcol, t, F_SMALL, C_MUTED);
    if (def) lv_obj_add_state(dsw, LV_STATE_DISABLED);
    lv_obj_add_event_cb(dsw, item_default_cb, LV_EVENT_VALUE_CHANGED, dsub);
    lv_obj_t *ok = button(s, LV_SYMBOL_OK "  save", C_ACCENT, 0xffffff, 76);
    lv_obj_add_event_cb(ok, in_ok, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(in_ta, in_ok, LV_EVENT_READY, NULL);
    keyboard(s, in_ta);
    return s;
}

static void boot_yes_cb(lv_event_t *e) {
    (void)e;
    boot_confirmed = true;
    lv_async_call(go_now, (void *)(intptr_t)SCR_BOOTING);
}
static void boot_no_cb(lv_event_t *e) {
    (void)e;
    boot_run = -1;
    lv_async_call(go_now, (void *)(intptr_t)(boot_from == SCR_BOOTING ? SCR_BOOT : boot_from));
}
static lv_obj_t *build_booting(void) {
    lv_obj_t *s = screen_base();
    load_boots();
    if (sel_boot < 0 || sel_boot >= nboots) sel_boot = default_boot();
    if (sel_boot < 0) return build_boot();
    const boot_entry *b = &BOOTS[sel_boot];
    if (boot_from != SCR_BOOTMENU && !boot_confirmed && boot_run != sel_boot) {   /* asked first */
        spacer(s);
        char t[220];
        snprintf(t, sizeof t, "start %s?", b->name);
        wrap_text(s, t, F_TITLE, C_TEXT);
        snprintf(t, sizeof t, "from %s", b->where);
        wrap_text(s, t, F_SMALL, C_MUTED);
        lv_obj_t *c = card(s);
        wrap_text(c, "RobustBoot closes and the phone starts this system. To come back to RobustBoot, restart the phone.",
                  F_SMALL, C_MUTED);
        snprintf(t, sizeof t, LV_SYMBOL_PLAY "  start %s", b->name);
        lv_obj_t *y = button(s, t, C_ACCENT, 0xffffff, 100);
        lv_obj_add_event_cb(y, boot_yes_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *n = button(s, "cancel", C_CARD, C_TEXT, 88);
        lv_obj_add_event_cb(n, boot_no_cb, LV_EVENT_CLICKED, NULL);
        return s;
    }
    spacer(s);
    char t[200];
    lv_obj_t *nm = wrap_text(s, b->name, F_TITLE, C_TEXT);
    lv_obj_set_style_margin_bottom(nm, -14, 0);
    snprintf(t, sizeof t, "starting from %s", b->where);
    wrap_text(s, t, F_SMALL, C_MUTED);
    lv_obj_t *c = card(s);
    const char *img = boot_image_of(b);
    if (live && img) {
        if (boot_run != sel_boot) {   /* start it once; redraws only read the progress */
            boot_run = sel_boot;
            if (rb_setting_int("bootmenu_remember", rb_get_int("bootmenu_remember", 1)))
                rb_setting_set_str("boot_default", b->id);   /* the one picked starts by itself next time */
            addon_release(true);
            unlink("/tmp/rb-boot.status");
            char cmd[300];
            snprintf(cmd, sizeof cmd, "/system/bin/sh /system/bin/rb-kexec-boot.sh '%s' >/dev/null 2>&1 &", img);
            if (system(cmd)) fprintf(stderr, "rb-ui: cannot start %s\n", cmd);
        }
        static const char *names[][2] = {{"fresh", "phone ready to hand over"}, {"read", "boot image read"},
                                         {"unpack", "kernel unpacked"}, {"tree", "hardware description"},
                                         {"cmdline", "command line built"}, {"loaded", "loaded into memory"},
                                         {"go", "handing over"}};
        enum { nn = sizeof names / sizeof names[0] };
        char line[300], st[nn][160] = {{0}}, why[240] = "";
        FILE *f = fopen("/tmp/rb-boot.status", "r");
        while (f && fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = 0;
            if (!strncmp(line, "fail ", 5)) snprintf(why, sizeof why, "%s", line + 5);
            for (int i = 0; i < nn; i++) {
                size_t l = strlen(names[i][0]);
                if (!strncmp(line, "ok ", 3) && !strncmp(line + 3, names[i][0], l))
                    snprintf(st[i], sizeof st[i], "%s", line[3 + l] ? line + 4 + l : "done");
            }
        }
        if (f) fclose(f);
        bool pending = true;
        for (int i = 0; i < nn; i++) {
            lv_obj_t *r = row(c, 12);
            lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
            bool ok = st[i][0], now = !ok && pending;
            if (!ok) pending = false;
            text(r, ok ? LV_SYMBOL_OK : now ? (why[0] ? LV_SYMBOL_CLOSE : LV_SYMBOL_RIGHT) : LV_SYMBOL_DUMMY " ",
                 F_ROW, ok ? C_GREEN : now ? (why[0] ? C_RED : C_ACCENT) : C_MUTED);
            lv_obj_t *col2 = column(box(r, C_CARD, 0), 2);
            lv_obj_set_style_bg_opa(col2, LV_OPA_TRANSP, 0);
            lv_obj_set_size(col2, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(col2, 1);
            lv_obj_set_width(col2, 1);
            text(col2, names[i][1], F_ROW, ok || now ? C_TEXT : C_MUTED);
            if (ok && strcmp(st[i], "done")) wrap_text(col2, st[i], F_SMALL, C_MUTED);
            if (now && why[0]) wrap_text(col2, why, F_SMALL, C_RED);
        }
        spacer(s);
        if (why[0]) {
            lv_obj_t *bk = button(s, "back", C_CARD, C_TEXT, 72);
            lv_obj_add_event_cb(bk, boot_leave, LV_EVENT_CLICKED, NULL);
        } else {
            lv_obj_t *n = text(s, "The screen goes dark for a moment. When the system restarts, RobustBoot comes back", F_SMALL, C_MUTED);
            lv_obj_set_width(n, LV_PCT(100));
            if (!boot_poll) boot_poll = lv_timer_create(boot_poll_cb, 400, NULL);
        }
        return s;
    }
    const char *steps[4] = {"boot image read", "hardware description", "loaded into memory", "handing over"};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *r = row(c, 12);
        text(r, i < 3 ? LV_SYMBOL_OK : LV_SYMBOL_RIGHT, F_ROW, i < 3 ? C_GREEN : C_ACCENT);
        text(r, steps[i], F_ROW, C_TEXT);
    }
    if (strstr(b->flags, "default") == NULL && rb_setting_int("bootmenu_remember", rb_get_int("bootmenu_remember", 1)))
        text(c, LV_SYMBOL_SAVE "  saved as the default", F_SMALL, C_GREEN);
    spacer(s);
    lv_obj_t *n = text(s, live ? "not installed yet: there is nothing to start" : "preview: nothing is started",
                       F_SMALL, C_MUTED);
    lv_obj_set_width(n, LV_PCT(100));

    on_tap(button(s, "back", C_CARD, C_MUTED, 72), SCR_BOOT);
    return s;
}
