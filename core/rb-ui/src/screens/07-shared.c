/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- shared pieces for the screens below ---------- */

static lv_obj_t *section(lv_obj_t *parent, const char *t) {
    lv_obj_t *l = text(parent, t, &lv_font_montserrat_20, C_ACCENT);
    lv_obj_set_style_pad_top(l, 6, 0);
    return l;
}

static lv_obj_t *toggle_row(lv_obj_t *parent, const char *title, const char *sub, bool on) {
    lv_obj_t *r = row(parent, 12);
    lv_obj_set_style_pad_ver(r, 6, 0);
    lv_obj_t *c = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_24, C_TEXT);
    if (sub) wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 84, 46);
    lv_obj_set_ext_click_area(sw, 10);
    if (on) lv_obj_set_checked(sw, true);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    return r;
}

static lv_obj_t *value_row(lv_obj_t *parent, const char *title, const char *value) {
    lv_obj_t *r = row(parent, 12);
    lv_obj_set_style_pad_ver(r, 8, 0);
    text(r, title, &lv_font_montserrat_24, C_TEXT);
    spacer(r);
    text(r, value, &lv_font_montserrat_20, C_ACCENT);
    text(r, LV_SYMBOL_RIGHT, &lv_font_montserrat_20, C_MUTED);
    return r;
}

/* A switch kept in the settings file (key=0|1) */
static void set_switch_cb(lv_event_t *e) {
    rb_setting_set_int(lv_event_get_user_data(e), lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
static lv_obj_t *setting_switch(lv_obj_t *p, const char *title, const char *sub, const char *key, int def) {
    lv_obj_t *r = toggle_row(p, title, sub, rb_setting_int(key, rb_get_int(key, def)));
    lv_obj_add_event_cb(lv_obj_get_child(r, -1), set_switch_cb, LV_EVENT_VALUE_CHANGED, (void *)key);
    return r;
}
/* A switch for a choice that lasts while RobustBoot runs (one install's options) */
static void flag_switch_cb(lv_event_t *e) {
    *(bool *)lv_event_get_user_data(e) = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
}
static lv_obj_t *flag_switch(lv_obj_t *p, const char *title, const char *sub, bool *v) {
    lv_obj_t *r = toggle_row(p, title, sub, *v);
    lv_obj_add_event_cb(lv_obj_get_child(r, -1), flag_switch_cb, LV_EVENT_VALUE_CHANGED, v);
    return r;
}
/* A setting with a few values: each tap steps to the next, kept in the settings file */
typedef struct { const char *key; const char *const *vals, *const *labels; int n; } cycle_def;
static const char *cfg(const char *key, const char *def) { return rb_setting_str(key, rb_get(key, def)); }
static int cycle_index(const cycle_def *c) {
    const char *cur = cfg(c->key, c->vals[0]);
    for (int i = 0; i < c->n; i++) if (!strcmp(c->vals[i], cur)) return i;
    return 0;
}
static void cycle_cb(lv_event_t *e) {
    const cycle_def *c = lv_event_get_user_data(e);
    rb_setting_set_str(c->key, c->vals[(cycle_index(c) + 1) % c->n]);
    lv_async_call(go_now, (void *)(intptr_t)current);
}
static lv_obj_t *cycle_row(lv_obj_t *p, const char *title, const cycle_def *c) {
    lv_obj_t *r = value_row(p, title, c->labels[cycle_index(c)]);
    lv_obj_set_clickable(r, true);
    mark_control(r);
    lv_obj_add_event_cb(r, cycle_cb, LV_EVENT_CLICKED, (void *)c);
    return r;
}

/* A long screen scrolls under its title bar: the bar is FLOATING (out of the layout, does not scroll), painted with
 * the background, and kept on top (rb_ui_build raises it once the screen is built), so Back is always reachable. */
static lv_obj_t *pinned_bar;
static lv_obj_t *scroll_screen(const char *title, int back) {
    lv_obj_t *s = screen_base();
    lv_obj_set_scrollable(s, true);
    lv_obj_set_scroll_dir(s, LV_DIR_VER);
    status_bar(s, title, back);
    lv_obj_t *bar = lv_obj_get_child(s, -1);
    lv_obj_set_floating(bar, true);
    /* the back button sits away from the top-left corner, whose touch is unreliable on some panels */
    int top = back >= 0 ? 34 : 12;
    lv_obj_set_style_pad_top(s, top + 64 + 18, 0);          /* room for the bar */
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(C_BG), 0);
    lv_obj_set_style_pad_top(bar, top, 0);
    lv_obj_set_style_pad_hor(bar, PAD, 0);
    if (back >= 0) lv_obj_set_style_pad_left(bar, PAD + 26, 0);
    lv_obj_set_size(bar, W, top + 64);
    lv_obj_set_pos(bar, -PAD, -(top + 64 + 18));
    pinned_bar = bar;
    return s;
}

static lv_obj_t *action_row(lv_obj_t *parent, const char *sym, uint32_t color, const char *title, const char *sub,
                            const char *btn, uint32_t btn_color, int target) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_style_pad_ver(r, 6, 0);
    text(r, sym, &lv_font_montserrat_28, color);
    lv_obj_t *c = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_24, C_TEXT);
    if (sub) wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *b = small_button(r, btn, btn_color);
    if (target >= 0) on_tap(b, target);
    return b;
}

/* A sheet rising from the bottom over a dimmed screen; tapping outside goes to close_to */
static lv_obj_t *sheet_over(lv_obj_t *s, int close_to) {
    lv_obj_t *dim = box(s, 0x000000, 0);
    lv_obj_set_ignore_layout(dim, true);
    lv_obj_set_style_bg_opa(dim, LV_OPA_70, 0);
    lv_obj_set_size(dim, W, H);
    lv_obj_set_pos(dim, -PAD, -12);
    on_tap(dim, close_to);
    lv_obj_t *d = column(box(dim, C_CARD2, 26), 14);
    lv_obj_set_size(d, W, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(d, 28, 0);
    lv_obj_set_style_pad_bottom(d, 40, 0);
    lv_obj_align(d, LV_ALIGN_BOTTOM_MID, 0, 26);
    lv_obj_set_clickable(d, true);
    return d;
}
