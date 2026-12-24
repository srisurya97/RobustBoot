/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- building blocks ---------- */

static int accent_now(void) {   /* saved by name, so a longer list later keeps the choice */
    const char *n = rb_setting_str("accent", "lime");
    for (int i = 0; i < NACCENTS; i++) if (!strcmp(ACCENTS[i].name, n)) return i;
    return 0;
}
static void theme_load(void) { theme_set(false, ACCENTS[accent_now()].c); }
static void theme_widgets(void) {   /* LVGL's own widgets (tick boxes, switches, keys) in the accent too; before a screen is built */
    static uint32_t have = 1;
    lv_display_t *d = lv_display_get_default();
    if (!d || have == C_ACCENT) return;
    have = C_ACCENT;
    lv_display_set_theme(d, lv_theme_default_init(d, lv_color_hex(C_ACCENT), lv_color_hex(C_RED), true, LV_FONT_DEFAULT));
}

static lv_obj_t *box(lv_obj_t *parent, uint32_t bg, int radius) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    /* Plain LVGL objects are clickable by default, so a decorative box would swallow taps meant for the
     * tile or button around it. Layout objects never take taps; on_tap() makes the real targets clickable. */
    lv_obj_set_clickable(o, false);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_radius(o, radius, 0);
    if (bg == C_CARD && radius >= R_IN && radius <= R_CARD) {   /* a surface of its own: the thin edge */
        lv_obj_set_style_border_width(o, 2, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(C_LINE), 0);
    }
    lv_obj_set_scrollable(o, false);
    return o;
}

/* A pane that scrolls: it takes the finger itself. box() makes layout untouchable, so a drag that did not start on one of
 * its buttons or tick boxes used to go past the pane and scroll nothing. */
static void scrolls_here(lv_obj_t *o) {
    lv_obj_set_scrollable(o, true);
    lv_obj_set_clickable(o, true);
}

/* A row with a tick box or a switch: a tap anywhere on it is a tap on the box */
static bool stray_tap(void);
static void row_box_cb(lv_event_t *e) {
    lv_obj_t *b = lv_event_get_user_data(e);
    if (stray_tap() || lv_obj_has_state(b, LV_STATE_DISABLED)) return;
    lv_obj_set_checked(b, !lv_obj_has_state(b, LV_STATE_CHECKED));
    lv_obj_send_event(b, LV_EVENT_VALUE_CHANGED, NULL);
}
static void row_taps(lv_obj_t *r, lv_obj_t *box_) {
    lv_obj_set_clickable(r, true);
    lv_obj_add_event_cb(r, row_box_cb, LV_EVENT_CLICKED, box_);
}

static lv_obj_t *column(lv_obj_t *o, int gap) {
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(o, gap, 0);
    return o;
}

static lv_obj_t *row(lv_obj_t *parent, int gap) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_size(o, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

/* A full-width coloured strip that lays its children out in a row */
static lv_obj_t *row_box(lv_obj_t *parent, uint32_t bg, int radius, int gap) {
    lv_obj_t *o = box(parent, bg, radius);
    lv_obj_set_size(o, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

static lv_obj_t *spacer(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_clickable(o, false);
    lv_obj_set_height(o, 1);
    lv_obj_set_flex_grow(o, 1);
    return o;
}

static lv_obj_t *text_as_is(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

/* Words written in the code are RobustBoot's own and speak in lowercase; anything built at run time (files, networks,
 * paths, a system's name) is shown as it is. */
#define OWN(s) (__builtin_constant_p(s) ? th_lower(s) : (s))
#define text(p, s, f, c) text_as_is(p, OWN(s), f, c)
static lv_obj_t *wrap_text_as_is(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color) {
    lv_obj_t *l = text(parent, s, font, color);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}
#define wrap_text(p, s, f, c) wrap_text_as_is(p, OWN(s), f, c)

static lv_obj_t *card(lv_obj_t *parent) {
    lv_obj_t *c = column(box(parent, C_CARD, R_CARD), 12);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c, 22, 0);
    return c;
}

static lv_obj_t *chip(lv_obj_t *parent, const char *s, uint32_t color) {
    lv_obj_t *c = box(parent, color, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(c, LV_OPA_20, 0);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(c, 14, 0);
    lv_obj_set_style_pad_ver(c, 6, 0);
    text(c, th_lower(s), &lv_font_montserrat_20, color);
    return c;
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
/* A control: the preview's audit (main.c) reports any that nothing listens to */
static void mark_control(lv_obj_t *o) {
    lv_obj_add_flag(o, LV_OBJ_FLAG_USER_1);
    /* held: 0.97 of its size, in 120 ms; no ripple, no colour change */
    static const lv_style_prop_t P[] = {LV_STYLE_TRANSFORM_SCALE_X, LV_STYLE_TRANSFORM_SCALE_Y, 0};
    static lv_style_transition_dsc_t T;
    if (!T.props) lv_style_transition_dsc_init(&T, P, lv_anim_path_ease_out, 120, 0, NULL);
    lv_obj_set_style_transform_pivot_x(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_scale(o, 248, LV_STATE_PRESSED);
    lv_obj_set_style_transition(o, &T, 0);
    lv_obj_set_style_transition(o, &T, LV_STATE_PRESSED);
}
#pragma GCC diagnostic pop

static lv_obj_t *button(lv_obj_t *parent, const char *s, uint32_t bg, uint32_t fg, int h) {
    if (bg != C_CARD && bg != C_CARD2 && bg != C_BG && fg == 0xffffff) fg = th_on(bg);
    lv_obj_t *b = box(parent, bg, R_IN);
    lv_obj_set_size(b, LV_PCT(100), h);
    lv_obj_set_clickable(b, true);
    mark_control(b);
    lv_obj_t *l = text(b, th_lower(s), &lv_font_montserrat_28, fg);
    lv_obj_center(l);
    return b;
}

/* ---- the on-screen keyboard: a phone's layout, a numbers row on every page, shell symbols on 1# ---- */
/* every key acts on release: a page key acting on press let the release type the new page's key under the finger */
#define KB_T LV_BUTTONMATRIX_CTRL_CLICK_TRIG
#define KB_K(w) (KB_T | LV_BUTTONMATRIX_CTRL_POPOVER | (w))   /* a character key, w units wide */
#define KB_F(w) (KB_T | LV_BUTTONMATRIX_CTRL_CHECKED | (w))   /* a function key (drawn darker) */
static const char *const KB_LOWER[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", LV_SYMBOL_BACKSPACE, "\n",
    "1#", "/", "-", " ", ".", LV_SYMBOL_NEW_LINE, ""};
static const char *const KB_UPPER[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, "\n",
    "1#", "/", "-", " ", ".", LV_SYMBOL_NEW_LINE, ""};
static const char *const KB_SYMBOLS[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "$", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "\"", "'", ":", ";", "!", "?", "=", "%", "\n",
    "abc", "|", "~", "`", "^", "\\", "<", ">", LV_SYMBOL_BACKSPACE, "\n",
    "[", "]", "{", "}", " ", ",", LV_SYMBOL_NEW_LINE, ""};
static const lv_buttonmatrix_ctrl_t KB_CTRL[] = {   /* the letter pages */
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_F(3), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_F(3),
    KB_F(3), KB_K(2), KB_K(2), KB_T | 8, KB_K(2), KB_F(3)};
static const lv_buttonmatrix_ctrl_t KB_CTRL_SYM[] = {
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_F(3), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_F(3),
    KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_T | 6, KB_K(2), KB_F(3)};
static void kb_shift_once(lv_event_t *e) {   /* Shift is for one letter, as on a phone */
    lv_obj_t *kb = lv_event_get_target(e);
    if (lv_keyboard_get_mode(kb) != LV_KEYBOARD_MODE_TEXT_UPPER) return;
    const char *t = lv_buttonmatrix_get_button_text(kb, lv_buttonmatrix_get_selected_button(kb));
    if (t && t[0] >= 'A' && t[0] <= 'Z' && !t[1]) lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
}
/* the keys, their look and their size; what a key does is up to the caller */
static lv_obj_t *keyboard_bare(lv_obj_t *s, int h, int pad, int rows) {
    lv_obj_t *kb = lv_keyboard_create(s);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, KB_LOWER, KB_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, KB_UPPER, KB_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_SPECIAL, KB_SYMBOLS, KB_CTRL_SYM);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(kb, true);
    lv_obj_set_size(kb, LV_PCT(100), h);
    lv_obj_set_style_pad_all(kb, pad, 0);
    lv_obj_set_style_pad_row(kb, rows, 0);
    lv_obj_set_style_pad_column(kb, 6, 0);
    lv_obj_set_style_radius(kb, 10, LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_28, 0);
    return kb;
}
/* at the bottom of a column screen, typing into ta; Enter sends ta's READY */
static lv_obj_t *keyboard(lv_obj_t *s, lv_obj_t *ta) {
    bool grows = false;   /* something above takes the free height already (the terminal's output) */
    for (uint32_t i = 0; i < lv_obj_get_child_count(s); i++) grows |= lv_obj_get_style_flex_grow(lv_obj_get_child(s, i), 0) > 0;
    if (!grows) spacer(s);
    lv_obj_t *kb = keyboard_bare(s, 540, 6, 10);
    lv_obj_add_event_cb(kb, kb_shift_once, LV_EVENT_VALUE_CHANGED, NULL);
    lv_keyboard_set_textarea(kb, ta);
    return kb;
}

static lv_obj_t *screen_base(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);
    lv_obj_set_style_pad_all(s, PAD, 0);
    lv_obj_set_style_pad_top(s, 12, 0);
    column(s, 18);
    lv_obj_set_scrollbar_mode(s, LV_SCROLLBAR_MODE_OFF);
    return s;
}

/* Wi-Fi as rb-wifi.sh reports it (/tmp/rb-wifi.state; previews: the model's wifi_state).
 * Returns 0 off, 1 starting or on, 2 connecting, 3 connected, -1 failed; detail: the rest of the line. */
static int wifi_state(char *detail, int len) {
    char l[200] = "";
    if (live) { if (rb_read_line("/tmp/rb-wifi.state", l, sizeof l)) snprintf(l, sizeof l, "off"); }
    else snprintf(l, sizeof l, "%s", rb_get("wifi_state", "off"));
    const char *sp = strchr(l, ' ');
    if (detail) snprintf(detail, len, "%s", sp ? sp + 1 : "");
    return !strncmp(l, "connected", 9) ? 3 : !strncmp(l, "connecting", 10) ? 2 : !strncmp(l, "fail", 4) ? -1 : !strncmp(l, "nojoin", 6) ? 4
         : !strncmp(l, "off", 3) ? 0 : 1;
}

/* The hottest CPU sensor in degrees, 0 when the kernel shows none. Their files are looked up once: a kernel lists dozens
 * of zones, and reading some of them (chargers, radios) is slow. */
static int cpu_temp(void) {
    static char zone[12][64];
    static int n = -1;
    char p[64], l[32];
    if (!live) return rb_get_int("cpu_temp", 0);
    if (n < 0) {
        n = 0;
        for (int i = 0; i < 100 && n < 12; i++) {
            snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/type", i);
            if (rb_read_line(p, l, sizeof l)) break;
            if (strstr(l, "cpu")) snprintf(zone[n++], sizeof zone[0], "/sys/class/thermal/thermal_zone%d/temp", i);
        }
    }
    int max = 0;
    for (int i = 0; i < n; i++) {
        if (rb_read_line(zone[i], l, sizeof l)) continue;
        int t = atoi(l);
        if (t > 1000) t /= 1000;   /* thousandths, or whole degrees on older kernels */
        if (t > max && t < 150) max = t;
    }
    return max;
}
/* The status bar's own values, brought up to date every few seconds without redrawing the screen */
static lv_obj_t *sb_temp, *sb_bat, *sb_clock;
static lv_timer_t *sb_timer;
static void label_to(lv_obj_t *l, const char *t) { if (l && strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t); }
static void sb_gone(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    if (o == sb_temp) sb_temp = NULL;
    if (o == sb_bat) sb_bat = NULL;
    if (o == sb_clock) sb_clock = NULL;
}
static void sb_update(lv_timer_t *t) {
    (void)t;
    char b[48], cap[16];
    int c = cpu_temp();
    if (sb_temp) {
        snprintf(b, sizeof b, "%d\xC2\xB0", c);
        label_to(sb_temp, c ? b : "");
        lv_obj_set_style_text_color(sb_temp, lv_color_hex(c >= 80 ? C_RED : c >= 70 ? C_AMBER : C_TEXT), 0);
    }
    int bat = rb_get_int("battery", 0);   /* on the phone the kernel's own fuel gauge, the same file the Battery add-on shows */
    if (live && !rb_read_line(rb_get("battery_file", "/sys/class/power_supply/battery/capacity"), cap, sizeof cap)) bat = atoi(cap);
    snprintf(b, sizeof b, "%s %d%%", bat > 75 ? LV_SYMBOL_BATTERY_FULL : bat > 50 ? LV_SYMBOL_BATTERY_3
                          : bat > 25 ? LV_SYMBOL_BATTERY_2 : LV_SYMBOL_BATTERY_1, bat);
    label_to(sb_bat, b);
    if (live) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(b, sizeof b, "%H:%M", &tm);
        label_to(sb_clock, b);
    }
}
/* Status bar: title on the left; adb, temperature, battery, clock on the right */
static void nav_back_cb(lv_event_t *e);
static lv_obj_t *back_btn;   /* the top-left Back: taken away again where the bar at the bottom has one (add_nav_bar) */
static void status_bar(lv_obj_t *s, const char *title, int back) {
    screen_back = back;
    back_btn = NULL;
    lv_obj_t *r = row(s, 14);
    lv_obj_set_height(r, 64);
    if (back >= 0) {   /* away from the screen's top-left corner, whose touch is unreliable on some panels */
        lv_obj_set_style_pad_top(r, 26, 0);
        lv_obj_set_height(r, 90);
        lv_obj_t *b = box(r, C_CARD, R_IN);
        back_btn = b;
        lv_obj_set_size(b, 76, 64);
        lv_obj_set_style_pad_left(r, 26, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        text(b, LV_SYMBOL_LEFT, &lv_font_montserrat_28, C_TEXT);
        lv_obj_set_ext_click_area(b, 16);
        lv_obj_set_clickable(b, true);
        lv_obj_add_event_cb(b, nav_back_cb, LV_EVENT_CLICKED, NULL);   /* the same as the bar's Back */
    }
    lv_obj_t *tl = text(r, th_lower(title), strlen(title) > 18 ? &lv_font_montserrat_28 : &lv_font_montserrat_36, C_TEXT);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_DOT);   /* a long title gives way to the clock and battery, not they to it */
    lv_obj_set_width(tl, 1);
    lv_obj_set_flex_grow(tl, 1);
    lv_obj_set_height(tl, lv_font_get_line_height(strlen(title) > 18 ? &lv_font_montserrat_28 : &lv_font_montserrat_36));
    int ws = wifi_state(NULL, 0);
    if (ws > 0) on_tap(text(r, LV_SYMBOL_WIFI, &lv_font_montserrat_24, ws == 3 ? C_GREEN : C_MUTED), SCR_WIFI);
    if (ADB.usb_cable && ADB.usb_adb) text(r, LV_SYMBOL_USB, &lv_font_montserrat_24, C_TEXT);
    sb_temp = text(r, "", &lv_font_montserrat_24, C_TEXT);
    sb_bat = text(r, "", &lv_font_montserrat_24, C_TEXT);
    sb_clock = text(r, rb_get("time", ""), &lv_font_montserrat_24, C_TEXT);
    lv_obj_add_event_cb(sb_temp, sb_gone, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(sb_bat, sb_gone, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(sb_clock, sb_gone, LV_EVENT_DELETE, NULL);
    sb_update(NULL);
    if (live && !sb_timer) sb_timer = lv_timer_create(sb_update, 5000, NULL);
}
