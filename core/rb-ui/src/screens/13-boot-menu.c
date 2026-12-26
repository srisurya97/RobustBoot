/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Boot menu (multi-boot) ----------
 * RobustBoot lives in the boot partition, so the bootloader always starts it first. At power-up it shows the
 * boot menu (when more than one system is set up), then starts the chosen system's kernel directly (kexec).
 * Each system is a boot entry: a stored boot image and its name. The model lists them:
 *   bootentry=<id>|<name>|<kind: android|linux>|<kernel version>|<where it is stored>|<flags: default>
 *     (any field but the first two may be empty)
 *   bootmenu_show=multi|always|key   bootmenu_wait=<s>   bootmenu_remember=0|1   booted_from=<where RobustBoot came from> */

static int sel_boot = -1, menu_left;
static lv_obj_t *menu_count_label, *menu_bar;
static int menu_wait;
static lv_timer_t *menu_timer;

/* one field of a line cut by '|', which may be empty (sscanf's %[^|] stops there, and the entry was gone); past it */
static const char *boot_field(const char *v, char *to, size_t n) {
    size_t l = strcspn(v, "|");
    snprintf(to, n, "%.*s", (int)l, v);
    return v[l] ? v + l + 1 : v + l;
}

static int load_boots(void) {
    nboots = 0;
    const char *v;
    for (int k = 0; (v = rb_get_n("bootentry", k)) && nboots < 8; k++) {
        boot_entry *b = &BOOTS[nboots];
        memset(b, 0, sizeof *b);
        v = boot_field(v, b->id, sizeof b->id);
        v = boot_field(v, b->name, sizeof b->name);
        v = boot_field(v, b->kind, sizeof b->kind);
        v = boot_field(v, b->kernel, sizeof b->kernel);
        v = boot_field(v, b->where, sizeof b->where);
        boot_field(v, b->flags, sizeof b->flags);
        if (b->id[0] && b->name[0]) nboots++;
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

/* what an item is, as the system says it (its os-release, read at installation), else its kind's name */
static const char *item_os(const boot_entry *b) {
    const char *v;
    size_t n = strlen(b->id);
    for (int k = 0; (v = rb_get_n("bootos", k)); k++) if (!strncmp(v, b->id, n) && v[n] == '|') return v + n + 1;
    const rb_ostype *T;
    int nt = rb_ostypes(&T);
    for (int i = 0; i < nt; i++) if (!strcmp(T[i].id, b->kind)) return T[i].name;
    return "";
}
static int default_boot(void) {
    const char *d = rb_setting_str("boot_default", NULL);   /* changed since the model was read */
    for (int i = 0; d && i < nboots; i++) if (!strcmp(BOOTS[i].id, d)) return i;
    for (int i = 0; i < nboots; i++) if (strstr(BOOTS[i].flags, "default")) return i;
    return nboots ? 0 : -1;
}

/* At power-up: when the menu shows, and how long it waits */
static const char *const BM_SHOW_V[3] = {"always", "multi", "key"};   /* the first is the default */
static const char *const BM_SHOW_L[3] = {"every power-up", "more than one system", "only with Volume Up"};
static const cycle_def BM_SHOW = {"bootmenu_show", BM_SHOW_V, BM_SHOW_L, 3, 0};
static const char *const BM_WAIT_V[5] = {"1", "3", "5", "10", "30"};
static const char *const BM_WAIT_L[5] = {"1 s", "3 s", "5 s", "10 s", "30 s"};
static const cycle_def BM_WAIT = {"bootmenu_wait", BM_WAIT_V, BM_WAIT_L, 5, 4};

/* what a system is and where: under its name */
static void boot_words(lv_obj_t *c, const boot_entry *b, const lv_font_t *f) {
    char t[240];
    const char *os = item_os(b);
    wrap_text(c, b->name, f, C_TEXT);
    if (os[0] && strcmp(os, b->name)) snprintf(t, sizeof t, "%s, %s%s", os, b->kernel[0] ? "kernel " : "nothing installed yet", b->kernel);
    else snprintf(t, sizeof t, "%s%s", b->kernel[0] ? "kernel " : "nothing installed yet", b->kernel);   /* the name is the user's; this is what it is */
    wrap_text(c, t, F_SMALL, C_MUTED);
    wrap_text(c, b->where, F_SMALL, C_MUTED);
}
/* the boot menu's: a card each, the chosen one in the accent's edge. Returns its column */
static lv_obj_t *boot_card(lv_obj_t *parent, int i, int target) {
    lv_obj_t *c = card(parent);
    lv_obj_set_style_pad_row(c, 4, 0);
    if (i == sel_boot) {
        lv_obj_set_style_border_width(c, 4, 0);
        lv_obj_set_style_border_color(c, lv_color_hex(C_ACCENT), 0);
    }
    boot_words(c, &BOOTS[i], F_HEAD);
    on_pick(c, target, &sel_boot, i);
    return c;
}
/* its name and its end, beside it */
static void boot_edit(lv_obj_t *r, int i) {
    on_pick(small_button(r, LV_SYMBOL_EDIT, C_TEXT), SCR_ITEM_NAME, &sel_boot, i);
    on_pick(small_button(r, LV_SYMBOL_TRASH, C_RED), SCR_BI_DELETE, &sel_boot, i);
}

/* Running from recovery means RobustBoot is what recovery holds */
static void op_run(int back, ...);
static void rb_install_rec_cb(lv_event_t *e) { (void)e; op_run(SCR_BOOT, "rb-install-recovery", NULL); }
static void recovery_card(lv_obj_t *s) {
    lv_obj_t *rc = card(s);
    text(rc, "recovery partition", F_BIG, C_TEXT);
    const char *mine = rb_get("rb_label", ""), *rec = rb_get("recovery_label", "");
    if (strstr(rb_get("booted_from", ""), "recovery") && (!mine[0] || !strcmp(mine, rec))) {
        text(rc, "now: RobustBoot (running from it)", F_SMALL, C_MUTED);
        return;
    }
    if (rb_get("recovery_label", NULL)) {   /* RobustBoot, another build: this one was started from RAM */
        char t2[200];
        snprintf(t2, sizeof t2, "Now: RobustBoot %s. Running now: %s, started from a computer (RAM only).",
                 rec[0] ? rec : "(older build, no label)", mine[0] ? mine : "another build");
        wrap_text(rc, t2, F_SMALL, C_MUTED);
        return;
    }
    char t[96];
    snprintf(t, sizeof t, "now: %s", rb_get("recovery_name", "?"));
    text(rc, t, F_SMALL, C_MUTED);
    lv_obj_add_event_cb(button(rc, LV_SYMBOL_DOWNLOAD "  install RobustBoot as recovery", C_CARD2, C_TEXT, 72),
                        rb_install_rec_cb, LV_EVENT_CLICKED, NULL);
}

static lv_obj_t *build_boot(void) {
    lv_obj_t *s = scroll_screen("systems", SCR_HOME);
    load_boots();
    /* What is running right now, and where it came from */
    lv_obj_t *c = card(s);
    text(c, "running now", F_SMALL, C_MUTED);
    char t[200];
    lv_obj_set_style_pad_row(c, 4, 0);
    snprintf(t, sizeof t, "RobustBoot %s", rb_version());
    text(c, t, F_ROW, C_TEXT);
    const char *bf = rb_get("booted_from", "boot partition");
    snprintf(t, sizeof t, "%s%s, kernel %s",
             strcmp(bf, "recovery") ? "started from the " : "", strcmp(bf, "recovery") ? bf : "in recovery mode",
             rb_get("kernel", "?"));
    wrap_text(c, t, F_SMALL, C_MUTED);

    if (!rb_in_boot()) {
        char n[48], k[64];
        uint64_t b;
        boot_os(n, sizeof n, k, sizeof k, &b);
        lv_obj_t *bp = card(s);
        text(bp, "boot partition", F_BIG, C_TEXT);
        lv_obj_t *r = row(bp, 12);
        text(r, LV_SYMBOL_PLAY, F_ROW, C_GREEN);
        lv_obj_t *nm = wrap_text(r, n, F_ROW, C_TEXT);
        lv_obj_set_flex_grow(nm, 1);
        lv_obj_set_width(nm, 1);
        snprintf(t, sizeof t, "Kernel %s. Starts directly, no menu.", k);
        wrap_text(bp, t, F_SMALL, C_MUTED);
        /* start it now, from here: the boot menu's kexec, with its boot image read from the boot partition */
        load_boots();
        if (nboots && boot_image_of(&BOOTS[0])) {
            lv_obj_t *go = button(bp, LV_SYMBOL_PLAY "  start it now", C_CARD2, C_GREEN, 64);
            on_pick(go, SCR_BOOTING, &sel_boot, 0);
            wrap_text(bp, "Starts it now, without a reboot. Nothing is written.", F_SMALL, C_MUTED);
        }
        multiboot_gate(s);
        recovery_card(s);
        return s;
    }

    int def = default_boot();
    if (def >= 0) {   /* the default: what one starts most */
        lv_obj_t *dc = card(s), *h = row(dc, 12), *w = column(box(h, C_CARD, 0), 4);
        lv_obj_set_style_border_width(dc, 4, 0);
        lv_obj_set_style_border_color(dc, lv_color_hex(C_ACCENT), 0);
        lv_obj_set_flex_align(h, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_size(w, 1, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(w, 1);
        boot_words(w, &BOOTS[def], F_HEAD);
        chip(h, "default", C_GREEN);
        lv_obj_t *r = row(dc, 14), *go = button(r, "start", C_ACCENT, 0xffffff, 88);
        lv_obj_set_width(go, 1);
        lv_obj_set_flex_grow(go, 1);
        on_pick(go, SCR_BOOTING, &sel_boot, def);
        boot_edit(r, def);
    }
    if (nboots > 1) {
        lv_obj_t *m = card(s);   /* a tap starts it */
        for (int i = 0; i < nboots; i++) {
            if (i == def) continue;
            lv_obj_t *r = list_row(row(m, 14)), *w = column(box(r, C_CARD, 0), 2);
            lv_obj_set_size(w, 1, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(w, 1);
            boot_words(w, &BOOTS[i], F_BIG);
            boot_edit(r, i);
            on_pick(r, SCR_BOOTING, &sel_boot, i);
        }
    }
    if (!nboots) wrap_text(card(s), "No system yet: add one.", F_ROW, C_MUTED);
    lv_obj_t *ar = row(s, 16);
    lv_obj_t *add = button(ar, LV_SYMBOL_PLUS "  add a system", C_CARD, C_TEXT, 88);
    lv_obj_set_flex_grow(add, 1);
    lv_obj_set_width(add, 1);
    on_pick(add, SCR_ADD, &add_back, SCR_BOOT);
    lv_obj_t *show = button(ar, "show boot menu", C_CARD, C_TEXT, 88);
    lv_obj_set_flex_grow(show, 1);
    lv_obj_set_width(show, 1);
    on_tap(show, SCR_BOOTMENU);

    lv_obj_t *p = card(s);
    section(p, "at power-up");
    cycle_row(p, "boot menu", &BM_SHOW);
    cycle_row(p, "then start the default after", &BM_WAIT);
    setting_switch(p, "remember the last choice", NULL, "bootmenu_remember", 1);
    wrap_text(s, "Just after power-up, hold Volume Up for the boot menu or Volume Down for RobustBoot. A system "
              "starts from memory: RobustBoot in boot and in recovery stays as it is.", F_SMALL, C_MUTED);

    lv_obj_t *uc = card(s);
    section(uc, "RobustBoot in the boot partition");
    char bl[24], rl[24];
    if (rb_boot_differs(bl, sizeof bl, rl, sizeof rl))
        on_tap(button(uc, LV_SYMBOL_REFRESH "  update it: another build", C_CARD2, C_AMBER, 72), SCR_RB_UPDATE);
    on_tap(button(uc, LV_SYMBOL_TRASH "  uninstall from boot", C_CARD2, C_RED, 72), SCR_RB_UNINSTALL);
    return s;
}
