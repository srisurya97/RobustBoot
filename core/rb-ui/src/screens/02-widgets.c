/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- building blocks ---------- */

static lv_obj_t *box(lv_obj_t *parent, uint32_t bg, int radius) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    /* Plain LVGL objects are clickable by default, so a decorative box would swallow taps meant for the
     * tile or button around it. Layout objects never take taps; on_tap() makes the real targets clickable. */
    lv_obj_set_clickable(o, false);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_scrollable(o, false);
    return o;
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

static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static lv_obj_t *wrap_text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color) {
    lv_obj_t *l = text(parent, s, font, color);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

static lv_obj_t *card(lv_obj_t *parent) {
    lv_obj_t *c = column(box(parent, C_CARD, 22), 12);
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
    text(c, s, &lv_font_montserrat_20, color);
    return c;
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
/* A control: the preview's audit (main.c) reports any that nothing listens to */
static void mark_control(lv_obj_t *o) { lv_obj_add_flag(o, LV_OBJ_FLAG_USER_1); }
#pragma GCC diagnostic pop

static lv_obj_t *button(lv_obj_t *parent, const char *s, uint32_t bg, uint32_t fg, int h) {
    lv_obj_t *b = box(parent, bg, 18);
    lv_obj_set_size(b, LV_PCT(100), h);
    lv_obj_set_clickable(b, true);
    mark_control(b);
    lv_obj_t *l = text(b, s, &lv_font_montserrat_28, fg);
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
/* at the bottom of a column screen, typing into ta; Enter sends ta's READY */
static lv_obj_t *keyboard(lv_obj_t *s, lv_obj_t *ta) {
    bool grows = false;   /* something above takes the free height already (the terminal's output) */
    for (uint32_t i = 0; i < lv_obj_get_child_count(s); i++) grows |= lv_obj_get_style_flex_grow(lv_obj_get_child(s, i), 0) > 0;
    if (!grows) spacer(s);
    lv_obj_t *kb = lv_keyboard_create(s);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, KB_LOWER, KB_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, KB_UPPER, KB_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_SPECIAL, KB_SYMBOLS, KB_CTRL_SYM);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(kb, true);
    lv_obj_set_size(kb, LV_PCT(100), 540);
    lv_obj_set_style_pad_all(kb, 6, 0);
    lv_obj_set_style_pad_row(kb, 10, 0);
    lv_obj_set_style_pad_column(kb, 6, 0);
    lv_obj_set_style_radius(kb, 10, LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_28, 0);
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

/* Status bar: title on the left; adb, battery, clock on the right */
static void status_bar(lv_obj_t *s, const char *title, int back) {
    screen_back = back;
    lv_obj_t *r = row(s, 14);
    lv_obj_set_height(r, 64);
    if (back >= 0) {   /* away from the screen's top-left corner, whose touch is unreliable on some panels */
        lv_obj_set_style_pad_top(r, 26, 0);
        lv_obj_set_height(r, 90);
        lv_obj_t *b = box(r, C_CARD, 16);
        lv_obj_set_size(b, 76, 64);
        lv_obj_set_style_pad_left(r, 26, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        text(b, LV_SYMBOL_LEFT, &lv_font_montserrat_28, C_TEXT);
        lv_obj_set_ext_click_area(b, 16);
        on_tap(b, back);
    }
    text(r, title, strlen(title) > 18 ? &lv_font_montserrat_28 : &lv_font_montserrat_36, C_TEXT);
    spacer(r);
    int ws = wifi_state(NULL, 0);
    if (ws > 0) on_tap(text(r, LV_SYMBOL_WIFI, &lv_font_montserrat_24, ws == 3 ? C_GREEN : C_MUTED), SCR_WIFI);
    if (ADB.usb_cable && ADB.usb_adb) text(r, LV_SYMBOL_USB, &lv_font_montserrat_24, C_TEXT);
    int bat = rb_get_int("battery", 0);
    char cap[16];   /* on the phone the kernel's own fuel gauge, the same file the Battery add-on shows */
    if (live && !rb_read_line(rb_get("battery_file", "/sys/class/power_supply/battery/capacity"), cap, sizeof cap))
        bat = atoi(cap);
    char b[48];
    snprintf(b, sizeof b, "%s %d%%", bat > 75 ? LV_SYMBOL_BATTERY_FULL : bat > 50 ? LV_SYMBOL_BATTERY_3
                          : bat > 25 ? LV_SYMBOL_BATTERY_2 : LV_SYMBOL_BATTERY_1, bat);
    text(r, b, &lv_font_montserrat_24, C_TEXT);
    text(r, rb_get("time", ""), &lv_font_montserrat_24, C_TEXT);
}
