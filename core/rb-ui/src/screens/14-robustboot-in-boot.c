/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Installing RobustBoot into the boot partition, and taking it out again ----------
 * The system's boot image is never changed: it is copied, byte for byte, into the boot menu before boot is written,
 * and it is what goes back on uninstall. Every write is read back and compared. docs/design/BOOT-MENU.md has the details. */
static uint64_t part_bytes(const char *name) {
    for (int i = 0; i < M->nparts; i++) if (!strcmp(M->parts[i].name, name)) return M->parts[i].bytes;
    return 0;
}

static void step_row(lv_obj_t *parent, int n, const char *what, const char *detail) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    char k[8];
    snprintf(k, sizeof k, "%d", n);
    lv_obj_t *num = box(r, C_CARD2, R_IN);
    lv_obj_set_size(num, 36, 36);
    lv_obj_center(text(num, k, &lv_font_montserrat_20, C_ACCENT));
    lv_obj_t *col = column(box(r, C_CARD, 0), 2);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_width(col, 1);
    text(col, what, &lv_font_montserrat_24, C_TEXT);
    wrap_text(col, detail, &lv_font_montserrat_20, C_MUTED);
}

static lv_obj_t *safe_card(lv_obj_t *s, const char *title, const char *body) {
    lv_obj_t *g = card(s);
    lv_obj_set_style_border_width(g, 2, 0);
    lv_obj_set_style_border_color(g, lv_color_hex(C_GREEN), 0);
    lv_obj_t *r = row(g, 12);
    text(r, LV_SYMBOL_OK, &lv_font_montserrat_28, C_GREEN);
    lv_obj_t *tt = wrap_text(r, title, &lv_font_montserrat_24, C_TEXT);
    lv_obj_set_flex_grow(tt, 1);
    lv_obj_set_width(tt, 1);
    wrap_text(g, body, &lv_font_montserrat_20, C_MUTED);
    return g;
}

static void rb_install_go(void) { op_run(SCR_BOOT, "rb-install-boot", NULL); }
static bool un_keep_items = true;
static void rb_uninstall_go(void) {
    op_start(SCR_BOOT, un_keep_items ? "sh /system/bin/rb-do.sh rb-uninstall-boot"
                                     : "RB_DROP_ITEMS=1 sh /system/bin/rb-do.sh rb-uninstall-boot");
}

static void rb_update_go(void) { op_run(SCR_HOME, "rb-update-boot", NULL); }
static lv_obj_t *build_rb_update(void) {
    lv_obj_t *s = scroll_screen("Update RobustBoot", SCR_HOME);
    char bl[24] = "", rl[24] = "", b[64], r[64], t[200];
    rb_boot_differs(bl, sizeof bl, rl, sizeof rl);
    rb_label_text(bl, b, sizeof b);
    rb_label_text(rl, r, sizeof r);

    lv_obj_t *c = card(s);
    text(c, "Two different RobustBoots", &lv_font_montserrat_28, C_TEXT);
    check_row(c, "In boot (starts at power-up)", b);
    check_row(c, "In recovery (Volume Up + Power)", r);
    /* labels end in yymmddHHMM: the later build sorts last */
    const char *bt = strrchr(bl, ' '), *rt = strrchr(rl, ' ');
    if (bt && rt && strcmp(bt, rt) > 0)
        wrap_text(c, "The one in boot is newer: this puts the older one back.", &lv_font_montserrat_20, C_AMBER);

    snprintf(t, sizeof t, "%s and every system stay as they are.", data_os());
    lv_obj_t *g = safe_card(s, "The boot menu is not changed", "");
    lv_label_set_text(lv_obj_get_child(g, -1), t);

    lv_obj_t *w = card(s);
    text(w, "What happens", &lv_font_montserrat_28, C_TEXT);
    step_row(w, 1, "Copy RobustBoot from recovery", "Marked to start from boot");
    step_row(w, 2, "Write boot", "Read back and compared");
    slide_do(slide_to(s, "Slide to update"), rb_update_go);
    return s;
}

static lv_obj_t *build_rb_install(void) {
    lv_obj_t *s = scroll_screen("Install to boot", SCR_HOME);
    char n[48], k[64], t[320], a[32], b2[32];
    uint64_t img;
    boot_os(n, sizeof n, k, sizeof k, &img);
    rb_human_size(part_bytes("boot"), a, sizeof a);
    rb_human_size(img, b2, sizeof b2);

    /* What installing into boot gives */
    lv_obj_t *f = card(s);
    text(f, "What you get", &lv_font_montserrat_28, C_TEXT);
    struct { const char *sym, *what, *detail; } feat[] = {
        {LV_SYMBOL_LIST, "A boot menu at power-up", "With a countdown to the default"},
        {LV_SYMBOL_PLUS, "Multi-boot", "Each system on its own partitions"},
        {LV_SYMBOL_HOME, "Your system stays", "The first system, and the default"},
        {LV_SYMBOL_REFRESH, "Volume Down at power-up", "Opens RobustBoot"},
        {LV_SYMBOL_DOWNLOAD, "Updates keep it", "RobustBoot stays in boot"},
    };
    for (unsigned i = 0; i < sizeof feat / sizeof feat[0]; i++) {
        lv_obj_t *r = row(f, 14);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_t *ic = text(r, feat[i].sym, &lv_font_montserrat_24, C_ACCENT);
        lv_obj_set_width(ic, 32);
        lv_obj_t *col = column(box(r, C_CARD, 0), 2);
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
        lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_width(col, 1);
        text(col, feat[i].what, &lv_font_montserrat_24, C_TEXT);
        wrap_text(col, feat[i].detail, &lv_font_montserrat_20, C_MUTED);
    }

    snprintf(t, sizeof t, "%s will not stop booting", n);
    lv_obj_t *g = safe_card(s, t, "");
    snprintf(t, sizeof t, "Its boot image is kept unchanged. Its partitions and data are not touched.");
    lv_label_set_text(lv_obj_get_child(g, -1), t);

    lv_obj_t *c = card(s);
    text(c, "What happens", &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "%s (%s, kernel %s) is saved to /cache, sha256 checked, and made the default.",
             n, b2, k);
    step_row(c, 1, "Save the current boot image", t);
    snprintf(t, sizeof t, "From recovery into boot (%s), read back and compared.", a);
    step_row(c, 2, "Write RobustBoot to boot", t);
    snprintf(t, sizeof t, "%s starts at once. Hold Volume Up for the menu.", n);
    step_row(c, 3, "Next power-up", t);

    lv_obj_t *ck = card(s);
    text(ck, "Checked before anything is written", &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "Android boot image, %s, kernel %s", b2, k);
    check_row(ck, "Boot holds a system's own image", t);
    snprintf(t, sizeof t, "Boot partition %s", a);
    check_row(ck, "RobustBoot fits in boot", t);
    rb_human_size(part_bytes("cache"), a, sizeof a);
    snprintf(t, sizeof t, "/cache, %s", a);
    check_row(ck, "Room for the saved copy", t);

    lv_obj_t *u = card(s);
    text(u, "Updates later", &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "Install %s's updates from RobustBoot: its new boot image goes into the menu and RobustBoot "
             "stays in boot. If an update from inside %s replaces RobustBoot, %s simply starts on its own; "
             "RobustBoot in recovery then offers this install again, with the new image.", n, n, n);
    wrap_text(u, t, &lv_font_montserrat_20, C_MUTED);
    slide_do(slide_to(s, "Slide to install RobustBoot"), rb_install_go);
    return s;
}

static int un_pick = -1;
static lv_obj_t *build_rb_uninstall(void) {
    lv_obj_t *s = scroll_screen("Uninstall from boot", SCR_BOOT);
    load_boots();
    if (un_pick < 0 || un_pick >= nboots) un_pick = default_boot() >= 0 ? default_boot() : 0;
    char t[320];
    if (!nboots) {
        wrap_text(card(s), "No saved boot image to put back.",
                  &lv_font_montserrat_24, C_RED);
        return s;
    }
    const boot_entry *e = &BOOTS[un_pick];
    snprintf(t, sizeof t, "%s will start normally", e->name);
    lv_obj_t *g = safe_card(s, t, "");
    snprintf(t, sizeof t, "Its saved boot image goes back into boot. %s starts directly again.", e->name);
    lv_label_set_text(lv_obj_get_child(g, -1), t);

    lv_obj_t *c = card(s);
    text(c, "Put back into boot", &lv_font_montserrat_28, C_TEXT);
    for (int i = 0; i < nboots; i++) {
        snprintf(t, sizeof t, "Kernel %s  " LV_SYMBOL_BULLET "  %s", BOOTS[i].kernel, BOOTS[i].where);
        choice_row(c, i == un_pick, BOOTS[i].name, t, &un_pick, i, SCR_RB_UNINSTALL);
    }
    if (nboots > 1) {
        wrap_text(c, "The others stay saved but cannot start until RobustBoot is back.", &lv_font_montserrat_20, C_AMBER);
    }

    lv_obj_t *st = card(s);
    text(st, "What happens", &lv_font_montserrat_28, C_TEXT);
    snprintf(t, sizeof t, "sha256 checked.");
    step_row(st, 1, "Check the copy", t);
    step_row(st, 2, "Write it to boot", "Read back and compared.");
    snprintf(t, sizeof t, "%s starts directly.", e->name);
    step_row(st, 3, "Next power-up", t);

    lv_obj_t *o = card(s);
    flag_switch(o, "Keep the saved boot images", NULL, &un_keep_items);
    slide_do(slide_to(s, "Slide to uninstall"), rb_uninstall_go);
    return s;
}
