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
    char d[40] = "";
    size_t n = strlen(lock_entry);
    for (size_t i = 0; i < n; i++) strcat(d, LV_SYMBOL_BULLET " ");
    if (lock_dots) lv_label_set_text(lock_dots, n ? d : (lock_mode ? "New PIN" : "Enter PIN"));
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
            if (n < 4) { lv_label_set_text(lock_msg, "At least 4 digits"); return; }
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
        if (lv_tick_get() < lock_wait_until) { lock_entry[0] = 0; lv_label_set_text(lock_msg, "Wait 30 s"); return; }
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
        snprintf(m, sizeof m, "Wrong PIN (%d)%s", lock_fails, lock_fails >= 5 ? ": wait 30 s" : "");
        lv_label_set_text(lock_msg, m);
    }
    lock_show();
}

static lv_obj_t *build_lock(void) {
    lv_obj_t *s = screen_base();
    lock_entry[0] = 0;
    if (lock_mode == 1) status_bar(s, "New PIN", SCR_SETTINGS);
    else status_bar(s, "RobustBoot", -1);
    lv_obj_t *c = card(s);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    text(c, lock_mode ? LV_SYMBOL_EDIT : LV_SYMBOL_EYE_CLOSE, &lv_font_montserrat_36, C_ACCENT);
    text(c, lock_mode ? "Choose a PIN for RobustBoot" : "RobustBoot is locked", &lv_font_montserrat_28, C_TEXT);
    lock_dots = text(c, "", &lv_font_montserrat_36, C_TEXT);
    lock_msg = text(c, lock_mode ? "4 to 8 digits" : "", &lv_font_montserrat_20, C_RED);
    if (!lock_mode && rb_get("lock_pin_demo", NULL)) {
        char d[64];
        snprintf(d, sizeof d, "Demo build: the PIN is %s", rb_get("lock_pin_demo", ""));
        text(c, d, &lv_font_montserrat_20, C_MUTED);
    }
    lock_show();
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
        lv_obj_t *b = button(pad, l, k == 11 ? C_ACCENT : C_CARD, k == 11 ? 0xffffff : C_TEXT, 110);
        lv_obj_set_width(b, (W - 2 * PAD - 32) / 3);
        lv_obj_add_event_cb(b, lock_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    }
    if (!lock_mode) {
        wrap_text(s, "The boot menu works without the PIN.", &lv_font_montserrat_20, C_MUTED);
    }
    return s;
}

static void lock_settings(lv_obj_t *s) {
    lv_obj_t *c = card(s);
    section(c, "LOCK SCREEN");
    lv_obj_t *r = toggle_row(c, "Lock RobustBoot", "A PIN to use RobustBoot; the boot menu works without it",
                             lock_on);
    lv_obj_set_clickable(lv_obj_get_child(r, -1), false);   /* the whole row toggles */
    lv_obj_set_clickable(r, true);
    mark_control(r);
    lv_obj_add_event_cb(r, lock_toggle_cb, LV_EVENT_CLICKED, NULL);   /* no PIN yet: choose one first */
    char t[32];
    if (lock_secs < 60) snprintf(t, sizeof t, "%d s", lock_secs);
    else snprintf(t, sizeof t, "%d min", lock_secs / 60);
    lv_obj_t *v = value_row(c, "Lock after", t);
    lv_obj_set_clickable(v, true);
    mark_control(v);
    lv_obj_add_event_cb(v, lock_after_cb, LV_EVENT_CLICKED, NULL);
    if (!lock_on) lv_obj_set_style_opa(v, LV_OPA_50, 0);
    lv_obj_t *cp = value_row(c, "Change PIN", lock_pin[0] ? "set" : "not set");
    on_pick(cp, SCR_LOCK, &lock_mode, 1);
    wrap_text(c, "Keeps people at the phone out. It cannot stop a computer with fastboot.",
              &lv_font_montserrat_20, C_MUTED);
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
    if (menu_count_label) lv_label_set_text(menu_count_label, "Waiting for your choice");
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
    snprintf(t, sizeof t, "Starting %s in %d s  " LV_SYMBOL_BULLET "  touch to wait", BOOTS[default_boot()].name, menu_left);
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
    lv_obj_set_style_pad_top(h, 10, 0);
    text(h, "Multiboot Menu", &lv_font_montserrat_36, C_TEXT);
    spacer(h);
    lv_obj_t *ck = text(h, rb_get("time", ""), &lv_font_montserrat_24, C_MUTED);
    if (live) {
        menu_clock_gone(NULL);
        menu_clock = lv_timer_create(menu_clock_tick, 5000, ck);
        lv_obj_add_event_cb(ck, menu_clock_gone, LV_EVENT_DELETE, NULL);
        menu_clock_tick(menu_clock);
    }

    for (int i = 0; i < nboots; i++) boot_row(s, i, true, SCR_BOOTING);

    lv_obj_t *cd = card(s);
    menu_left = atoi(cfg("bootmenu_wait", "30"));
    if (menu_left < 1) menu_left = 30;
    char t[96];
    int d = default_boot();
    if (d < 0) {   /* nothing installed: nothing counts down */
        menu_count_label = NULL;
        menu_bar = NULL;
        text(cd, nboots ? "Choose a system" : "No OS to boot", &lv_font_montserrat_28, C_TEXT);
        wrap_text(cd, nboots ? "None starts by itself." : "Install one from RobustBoot " LV_SYMBOL_RIGHT " Install.",
                  &lv_font_montserrat_20, C_MUTED);
    } else if (launch_failed(t, sizeof t)) {   /* the last one started never got going: nothing starts by itself */
        menu_count_label = NULL;
        menu_bar = NULL;
        text(cd, LV_SYMBOL_WARNING "  Not started by itself", &lv_font_montserrat_24, C_AMBER);
        char w[200];
        snprintf(w, sizeof w, "%s did not get as far as starting last time. Choose a system.", t[0] ? t : "The last system");
        wrap_text(cd, w, &lv_font_montserrat_20, C_MUTED);
    } else {
        snprintf(t, sizeof t, "Starting %s in %d s  " LV_SYMBOL_BULLET "  touch to wait", BOOTS[d].name, menu_left);
        menu_count_label = text(cd, t, &lv_font_montserrat_24, C_TEXT);
        menu_wait = menu_left;
        menu_bar = bar(cd, 100, C_GREEN, 10);
        setting_switch(cd, "Remember this choice", NULL, "bootmenu_remember", 1);
    }

    spacer(s);
    lv_obj_t *br = row(s, 12);
    lv_obj_t *rb = button(br, LV_SYMBOL_SETTINGS "  RobustBoot", C_CARD, C_TEXT, 84);
    lv_obj_set_flex_grow(rb, 1);
    on_tap(rb, SCR_HOME);
    lv_obj_t *po = button(br, LV_SYMBOL_POWER "  Power off", C_CARD, C_AMBER, 84);
    lv_obj_set_flex_grow(po, 1);
    lv_obj_add_event_cb(po, reboot_cb, LV_EVENT_CLICKED, (void *)"shutdown,");
    lv_obj_t *hint = text(s, "Volume keys move, Power starts", &lv_font_montserrat_20, C_MUTED);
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
    status_bar(s, "Edit", SCR_BOOT);
    load_boots();
    if (sel_boot < 0 || sel_boot >= nboots) sel_boot = default_boot();
    if (sel_boot < 0) { wrap_text(card(s), "No system chosen.", &lv_font_montserrat_24, C_MUTED); return s; }
    lv_obj_t *c = card(s);
    text(c, "Its name in the boot menu", &lv_font_montserrat_24, C_TEXT);
    in_ta = lv_textarea_create(c);
    lv_obj_set_size(in_ta, LV_PCT(100), 70);
    lv_textarea_set_one_line(in_ta, true);
    lv_textarea_set_max_length(in_ta, 40);
    lv_textarea_set_text(in_ta, BOOTS[sel_boot].name);
    lv_obj_set_style_text_font(in_ta, &lv_font_montserrat_24, 0);
    wrap_text(c, "Only the name changes: the system and its partitions stay as they are.", &lv_font_montserrat_20, C_MUTED);
    bool def = sel_boot == default_boot();
    lv_obj_t *dc = card(s);
    lv_obj_t *dr = toggle_row(dc, "Start by default", NULL, def);
    lv_obj_t *dsw = lv_obj_get_child(dr, -1);
    lv_obj_t *dcol = lv_obj_get_child(dr, 0);   /* toggle_row: the title column, then the switch */
    char t[160];
    if (def) snprintf(t, sizeof t, "It starts by itself when the countdown ends. To change it, make another system the default.");
    else snprintf(t, sizeof t, "Now %s starts by default. Only one system can be the default.",
                  default_boot() >= 0 ? BOOTS[default_boot()].name : "none");
    lv_obj_t *dsub = wrap_text(dcol, t, &lv_font_montserrat_20, C_MUTED);
    if (def) lv_obj_add_state(dsw, LV_STATE_DISABLED);
    lv_obj_add_event_cb(dsw, item_default_cb, LV_EVENT_VALUE_CHANGED, dsub);
    lv_obj_t *ok = button(s, LV_SYMBOL_OK "  Save", C_ACCENT, 0xffffff, 76);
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
        snprintf(t, sizeof t, "Start %s?", b->name);
        wrap_text(s, t, &lv_font_montserrat_36, C_TEXT);
        snprintf(t, sizeof t, "from %s", b->where);
        wrap_text(s, t, &lv_font_montserrat_20, C_MUTED);
        lv_obj_t *c = card(s);
        wrap_text(c, "RobustBoot closes and the phone starts this system. To come back to RobustBoot, restart the phone.",
                  &lv_font_montserrat_20, C_MUTED);
        snprintf(t, sizeof t, LV_SYMBOL_PLAY "  Start %s", b->name);
        lv_obj_t *y = button(s, t, C_CARD2, C_GREEN, 76);
        lv_obj_add_event_cb(y, boot_yes_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *n = button(s, LV_SYMBOL_CLOSE "  Cancel", C_CARD, C_TEXT, 64);
        lv_obj_add_event_cb(n, boot_no_cb, LV_EVENT_CLICKED, NULL);
        return s;
    }
    spacer(s);
    lv_obj_t *col = column(box(s, C_BG, 0), 6);
    lv_obj_set_size(col, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *sp = lv_spinner_create(col);
    lv_obj_set_size(sp, 120, 120);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(sp, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(sp, 10, LV_PART_MAIN);
    lv_obj_set_style_arc_color(sp, lv_color_hex(C_CARD2), LV_PART_MAIN);
    lv_obj_set_style_margin_bottom(sp, 24, 0);
    char t[200];
    snprintf(t, sizeof t, "Starting %s", b->name);
    text(col, t, &lv_font_montserrat_36, C_TEXT);
    snprintf(t, sizeof t, "from %s", b->where);
    text(col, t, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *c = card(s);
    const char *img = boot_image_of(b);
    if (live && img) {
        if (boot_run != sel_boot) {   /* start it once; redraws only read the progress */
            boot_run = sel_boot;
            if (rb_setting_int("bootmenu_remember", rb_get_int("bootmenu_remember", 1)))
                rb_setting_set_str("boot_default", b->id);   /* the one picked starts by itself next time */
            unlink("/tmp/rb-boot.status");
            char cmd[300];
            snprintf(cmd, sizeof cmd, "/system/bin/sh /system/bin/rb-kexec-boot.sh '%s' >/dev/null 2>&1 &", img);
            if (system(cmd)) fprintf(stderr, "rb-ui: cannot start %s\n", cmd);
        }
        static const char *names[][2] = {{"fresh", "Phone ready to hand over"}, {"read", "Boot image read"},
                                         {"unpack", "Kernel unpacked"}, {"tree", "Hardware description"},
                                         {"cmdline", "Command line built"}, {"loaded", "Loaded into memory"},
                                         {"go", "Handing over"}};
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
                 &lv_font_montserrat_24, ok ? C_GREEN : now ? (why[0] ? C_RED : C_ACCENT) : C_MUTED);
            lv_obj_t *col2 = column(box(r, C_CARD, 0), 2);
            lv_obj_set_style_bg_opa(col2, LV_OPA_TRANSP, 0);
            lv_obj_set_size(col2, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(col2, 1);
            lv_obj_set_width(col2, 1);
            text(col2, names[i][1], &lv_font_montserrat_24, ok || now ? C_TEXT : C_MUTED);
            if (ok && strcmp(st[i], "done")) wrap_text(col2, st[i], &lv_font_montserrat_20, C_MUTED);
            if (now && why[0]) wrap_text(col2, why, &lv_font_montserrat_20, C_RED);
        }
        spacer(s);
        if (why[0]) {
            lv_obj_t *bk = button(s, "Back", C_CARD, C_TEXT, 72);
            lv_obj_add_event_cb(bk, boot_leave, LV_EVENT_CLICKED, NULL);
        } else {
            lv_obj_t *n = text(s, "The screen goes dark for a moment. When the system restarts, RobustBoot comes back", &lv_font_montserrat_20, C_MUTED);
            lv_obj_set_width(n, LV_PCT(100));
            lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
            if (!boot_poll) boot_poll = lv_timer_create(boot_poll_cb, 400, NULL);
        }
        return s;
    }
    const char *steps[4] = {"Boot image read", "Hardware description", "Loaded into memory", "Handing over"};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *r = row(c, 12);
        text(r, i < 3 ? LV_SYMBOL_OK : LV_SYMBOL_RIGHT, &lv_font_montserrat_24, i < 3 ? C_GREEN : C_ACCENT);
        text(r, steps[i], &lv_font_montserrat_24, C_TEXT);
    }
    if (strstr(b->flags, "default") == NULL && rb_setting_int("bootmenu_remember", rb_get_int("bootmenu_remember", 1)))
        text(c, LV_SYMBOL_SAVE "  Saved as the default", &lv_font_montserrat_20, C_GREEN);
    spacer(s);
    lv_obj_t *n = text(s, live ? "Not installed yet: there is nothing to start" : "Preview: nothing is started",
                       &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_width(n, LV_PCT(100));
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    on_tap(button(s, "Back", C_CARD, C_MUTED, 72), SCR_BOOT);
    return s;
}
