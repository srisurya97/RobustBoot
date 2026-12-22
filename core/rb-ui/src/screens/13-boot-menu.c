/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Boot menu (multi-boot) ----------
 * RobustBoot lives in the boot partition, so the bootloader always starts it first. At power-up it shows the
 * boot menu (when more than one system is set up), then starts the chosen system's kernel directly (kexec).
 * Each system is a boot entry: a stored boot image and its name. The model lists them:
 *   bootentry=<id>|<name>|<kind: android|linux>|<kernel version>|<where it is stored>|<flags: default>
 *   bootmenu_show=multi|always|key   bootmenu_wait=<s>   bootmenu_remember=0|1   booted_from=<where RobustBoot came from> */

static int sel_boot = -1, menu_left;
static lv_obj_t *menu_count_label, *menu_bar;
static int menu_wait;
static lv_timer_t *menu_timer;

static int load_boots(void) {
    nboots = 0;
    const char *v;
    for (int k = 0; (v = rb_get_n("bootentry", k)) && nboots < 8; k++) {
        boot_entry *b = &BOOTS[nboots];
        memset(b, 0, sizeof *b);
        if (sscanf(v, "%23[^|]|%47[^|]|%23[^|]|%63[^|]|%95[^|]|%31[^|]", b->id, b->name, b->kind, b->kernel, b->where,
                   b->flags) >= 5) nboots++;
    }
    /* Not installed yet: the system in boot is still a boot item (it starts directly, without the menu) */
    char held[48], kern[64], uid[24] = "";
    unsigned long long hb;
    const char *u = rb_get_n("bootuses", 0);
    if (!nboots && sscanf(rb_get("boot_holds", ""), "os|%47[^|]|%63[^|]|%llu", held, kern, &hb) >= 2) {
        if (u) sscanf(u, "%23[^|]", uid);
        boot_entry *b = &BOOTS[nboots++];
        memset(b, 0, sizeof *b);
        snprintf(b->id, sizeof b->id, "%s", uid[0] ? uid : "current");
        snprintf(b->name, sizeof b->name, "%s", held);
        snprintf(b->kind, sizeof b->kind, "android");
        snprintf(b->kernel, sizeof b->kernel, "%s", kern);
        snprintf(b->where, sizeof b->where, "boot partition (starts directly)");
        snprintf(b->flags, sizeof b->flags, "default");
    }
    return nboots;
}

static int default_boot(void) {
    const char *d = rb_setting_str("boot_default", NULL);   /* changed since the model was read */
    for (int i = 0; d && i < nboots; i++) if (!strcmp(BOOTS[i].id, d)) return i;
    for (int i = 0; i < nboots; i++) if (strstr(BOOTS[i].flags, "default")) return i;
    return nboots ? 0 : -1;
}

/* At power-up: when the menu shows, and how long it waits */
static const char *const BM_SHOW_V[3] = {"always", "multi", "key"};   /* the first is the default */
static const char *const BM_SHOW_L[3] = {"Every power-up", "More than one system", "Only with Volume Up"};
static const cycle_def BM_SHOW = {"bootmenu_show", BM_SHOW_V, BM_SHOW_L, 3};
static const char *const BM_WAIT_V[5] = {"5", "10", "30", "3", "1"};
static const char *const BM_WAIT_L[5] = {"5 s", "10 s", "30 s", "3 s", "1 s"};
static const cycle_def BM_WAIT = {"bootmenu_wait", BM_WAIT_V, BM_WAIT_L, 5};

static void boot_row(lv_obj_t *parent, int i, bool big, int target) {
    const boot_entry *b = &BOOTS[i];
    bool def = i == default_boot();
    lv_obj_t *r = row_box(parent, big ? C_CARD : C_CARD, 18, R_IN);
    lv_obj_set_style_pad_all(r, big ? 22 : 12, 0);
    if (big && i == sel_boot) {
        lv_obj_set_style_border_width(r, 3, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(C_ACCENT), 0);
    }
    text(r, !strcmp(b->kind, "android") ? LV_SYMBOL_HOME : LV_SYMBOL_PLAY, big ? &lv_font_montserrat_36 : &lv_font_montserrat_28,
         def ? C_GREEN : C_ACCENT);
    lv_obj_t *c = column(box(r, C_CARD, 0), 4);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    lv_obj_set_width(c, 1);
    text(c, b->name, big ? &lv_font_montserrat_28 : &lv_font_montserrat_24, C_TEXT);
    char t[200];
    snprintf(t, sizeof t, LV_SYMBOL_DRIVE "  %s", b->where);
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    if (b->kernel[0]) snprintf(t, sizeof t, "kernel %s", b->kernel);
    else snprintf(t, sizeof t, "Nothing installed yet");
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);
    if (def) chip(r, "default", C_GREEN);
    if (target >= 0) on_pick(r, target, &sel_boot, i);
}

/* Running from recovery means RobustBoot is what recovery holds */
static void op_run(int back, ...);
static void rb_install_rec_cb(lv_event_t *e) { (void)e; op_run(SCR_BOOT, "rb-install-recovery", NULL); }
static void recovery_card(lv_obj_t *s) {
    lv_obj_t *rc = card(s);
    text(rc, "Recovery partition", &lv_font_montserrat_28, C_TEXT);
    const char *mine = rb_get("rb_label", ""), *rec = rb_get("recovery_label", "");
    if (strstr(rb_get("booted_from", ""), "recovery") && (!mine[0] || !strcmp(mine, rec))) {
        text(rc, "Now: RobustBoot (running from it)", &lv_font_montserrat_20, C_MUTED);
        return;
    }
    if (rb_get("recovery_label", NULL)) {   /* RobustBoot, another build: this one was started from RAM */
        char t2[200];
        snprintf(t2, sizeof t2, "Now: RobustBoot %s. Running now: %s, started from a computer (RAM only).",
                 rec[0] ? rec : "(older build, no label)", mine[0] ? mine : "another build");
        wrap_text(rc, t2, &lv_font_montserrat_20, C_MUTED);
        return;
    }
    char t[96];
    snprintf(t, sizeof t, "Now: %s", rb_get("recovery_name", "?"));
    text(rc, t, &lv_font_montserrat_20, C_MUTED);
    lv_obj_add_event_cb(button(rc, LV_SYMBOL_DOWNLOAD "  Install RobustBoot as recovery", C_CARD2, C_TEXT, 72),
                        rb_install_rec_cb, LV_EVENT_CLICKED, NULL);
}

/* a kernel flashed since does not start: the boot image from before is put back (rb-do.sh previous-kernel) */
static void prev_kernel_cb(lv_event_t *e) { op_run(SCR_BOOT, "previous-kernel", BOOTS[(intptr_t)lv_event_get_user_data(e)].id, NULL); }
static lv_obj_t *build_boot(void) {
    lv_obj_t *s = scroll_screen("Systems", SCR_HOME);
    load_boots();
    /* What is running right now, and where it came from */
    lv_obj_t *c = card(s);
    text(c, "Running now", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *nr = row(c, 12);
    text(nr, LV_SYMBOL_SETTINGS, &lv_font_montserrat_28, C_ACCENT);
    text(nr, "RobustBoot", &lv_font_montserrat_28, C_TEXT);
    char t[200];
    const char *bf = rb_get("booted_from", "boot partition");
    snprintf(t, sizeof t, LV_SYMBOL_DRIVE "  %s%s  " LV_SYMBOL_BULLET "  kernel %s",
             strcmp(bf, "recovery") ? "started from the " : "", strcmp(bf, "recovery") ? bf : "in recovery mode",
             rb_get("kernel", "?"));
    wrap_text(c, t, &lv_font_montserrat_20, C_MUTED);

    if (!rb_in_boot()) {
        char n[48], k[64];
        uint64_t b;
        boot_os(n, sizeof n, k, sizeof k, &b);
        lv_obj_t *bp = card(s);
        text(bp, "Boot partition", &lv_font_montserrat_28, C_TEXT);
        lv_obj_t *r = row(bp, 12);
        text(r, LV_SYMBOL_PLAY, &lv_font_montserrat_24, C_GREEN);
        lv_obj_t *nm = wrap_text(r, n, &lv_font_montserrat_24, C_TEXT);
        lv_obj_set_flex_grow(nm, 1);
        lv_obj_set_width(nm, 1);
        snprintf(t, sizeof t, "Kernel %s. Starts directly, no menu.", k);
        wrap_text(bp, t, &lv_font_montserrat_20, C_MUTED);
        /* start it now, from here: the boot menu's kexec, with its boot image read from the boot partition */
        load_boots();
        if (nboots && boot_image_of(&BOOTS[0])) {
            lv_obj_t *go = button(bp, LV_SYMBOL_PLAY "  Start it now", C_CARD2, C_GREEN, 64);
            on_pick(go, SCR_BOOTING, &sel_boot, 0);
            wrap_text(bp, "Starts it now, without a reboot. Nothing is written.", &lv_font_montserrat_20, C_MUTED);
        }
        multiboot_gate(s);
        recovery_card(s);
        return s;
    }

    lv_obj_t *m = card(s);
    lv_obj_t *mh = row(m, 12);
    text(mh, "In the boot menu", &lv_font_montserrat_28, C_TEXT);
    wrap_text(m, "Tap one to start it. Green = default.", &lv_font_montserrat_20, C_MUTED);
    for (int i = 0; i < nboots; i++) {   /* each with its delete button */
        boot_row(m, i, false, SCR_BOOTING);
        on_pick(small_button(lv_obj_get_child(m, -1), LV_SYMBOL_EDIT, C_TEXT), SCR_ITEM_NAME, &sel_boot, i);
        on_pick(small_button(lv_obj_get_child(m, -1), LV_SYMBOL_TRASH, C_RED), SCR_BI_DELETE, &sel_boot, i);
        char pv[160], pk[80] = "";
        snprintf(pv, sizeof pv, "/cache/robustboot/items/%s/boot.prev.img", BOOTS[i].id);
        if (live && access(pv, F_OK) == 0) {
            snprintf(pv, sizeof pv, "/cache/robustboot/items/%s/item", BOOTS[i].id);
            FILE *pf = fopen(pv, "r");
            while (pf && fgets(pv, sizeof pv, pf)) if (sscanf(pv, "prev_kernel=%79[^\n]", pk) == 1) break;
            if (pf) fclose(pf);
            lv_obj_t *pr = row(m, 12);
            lv_obj_t *pl = text_as_is(pr, pk[0] ? pk : "?", &lv_font_montserrat_20, C_MUTED);
            lv_obj_set_flex_grow(pl, 1);
            lv_obj_set_size(pl, 1, lv_font_get_line_height(&lv_font_montserrat_20));
            lv_label_set_long_mode(pl, LV_LABEL_LONG_DOT);
            lv_obj_add_event_cb(small_button(pr, LV_SYMBOL_REFRESH " previous kernel", C_AMBER), prev_kernel_cb, LV_EVENT_CLICKED,
                                (void *)(intptr_t)i);
        }
    }
    if (!nboots) wrap_text(m, "None yet: add one.", &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *ar = row(m, 12);
    lv_obj_t *add = button(ar, LV_SYMBOL_PLUS "  Add a system", C_CARD2, C_TEXT, 68);
    lv_obj_set_flex_grow(add, 1);
    on_pick(add, SCR_ADD, &add_back, SCR_BOOT);
    lv_obj_t *show = button(ar, LV_SYMBOL_LIST "  Show the menu", C_CARD2, C_TEXT, 68);
    lv_obj_set_flex_grow(show, 1);
    on_tap(show, SCR_BOOTMENU);

    lv_obj_t *p = card(s);
    text(p, "At power-up", &lv_font_montserrat_28, C_TEXT);
    cycle_row(p, "Show the menu", &BM_SHOW);
    cycle_row(p, "Then start the default after", &BM_WAIT);
    setting_switch(p, "Remember the last choice", NULL, "bootmenu_remember", 1);
    setting_switch(p, "Start with kexec (experimental)", "Faster, RAM only; fails on some kernels. Off: the system is "
                   "copied to the recovery partition (the launch slot) and the phone restarts into it", "boot_kexec", 0);
    wrap_text(p, "Just after power-up, hold Volume Up for this menu or Volume Down for RobustBoot. The recovery "
              "partition is the launch slot: it holds the system started last.", &lv_font_montserrat_20, C_MUTED);

    lv_obj_t *uc = card(s);
    text(uc, "RobustBoot in the boot partition", &lv_font_montserrat_28, C_TEXT);
    char bl[24], rl[24];
    if (rb_boot_differs(bl, sizeof bl, rl, sizeof rl))
        on_tap(button(uc, LV_SYMBOL_REFRESH "  Update it (this build is different)", C_CARD2, C_AMBER, 72), SCR_RB_UPDATE);
    on_tap(button(uc, LV_SYMBOL_TRASH "  Uninstall from boot", C_CARD2, C_RED, 72), SCR_RB_UNINSTALL);
    return s;
}
