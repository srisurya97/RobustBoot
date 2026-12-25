/* theme.h: the one source of RobustBoot's look (docs/design/DESIGN.md, the RobustUI design language). Screens name a role,
 * never a colour or a radius. Mono surface: flat neutrals and a thin edge, the style a recovery without a GPU can
 * draw at full speed (frost and clear glass blur what is behind them on every frame). */
#ifndef RB_THEME_H
#define RB_THEME_H
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint32_t bg, card, raised, edge, text, muted, accent, ok, warn, danger; } rb_theme;
static rb_theme TH;

static uint32_t th_mix(uint32_t under, uint32_t over, int pct) {
    uint32_t r = 0;
    for (int s = 0; s <= 16; s += 8) r |= (((under >> s & 255) * (100 - pct) + (over >> s & 255) * pct) / 100) << s;
    return r;
}
/* The accents to choose from: muted on purpose. The first is the default ("auto" needs a wallpaper; there is none here) */
static const struct { const char *name; uint32_t c; } ACCENTS[] = {
    {"lime", 0xa6b85c}, {"green", 0x6da85a}, {"emerald", 0x3ca47c}, {"teal", 0x4ba9a2}, {"cyan", 0x57a6cc}, {"cobalt", 0x5a7fc0},
    {"indigo", 0x7a79c8}, {"violet", 0x9e77c4}, {"pink", 0xdb93be}, {"rose", 0xde8496}, {"magenta", 0xc26398}, {"crimson", 0xb0596a},
    {"red", 0xd06457}, {"orange", 0xe08a57}, {"amber", 0xd9a657}, {"yellow", 0xcbbf63}, {"mint", 0x57c4a0}, {"coral", 0xe28873},
    {"peach", 0xe4a783}, {"sky", 0x6fb4db}, {"brown", 0x825a2c}, {"terracotta", 0xc0604a}, {"sand", 0xb5965a}, {"sage", 0x7b8f5e},
    {"slate", 0x607d8b}, {"lavender", 0x9f8cb3}};
#define NACCENTS ((int)(sizeof ACCENTS / sizeof *ACCENTS))
/* text on a coloured fill: black above half luminance, else white */
static uint32_t th_on(uint32_t c) {
    return (c >> 16 & 255) * 2126 + (c >> 8 & 255) * 7152 + (c & 255) * 722 > 1275000 ? 0x000000 : 0xffffff;
}
static void theme_set(bool white, uint32_t accent) {
    TH.bg = white ? 0xffffff : 0x000000;
    TH.text = white ? 0x000000 : 0xffffff;
    TH.card = white ? 0xffffff : 0x121213;
    TH.raised = white ? 0xebebef : 0x1e1e21;
    TH.edge = th_mix(TH.card, TH.text, white ? 16 : 24);
    TH.muted = th_mix(TH.card, TH.text, 70);
    TH.accent = accent;
    TH.ok = 0x6da85a; TH.warn = 0xd9a657; TH.danger = 0xcc3333;
}
#define C_BG     TH.bg
#define C_CARD   TH.card
#define C_CARD2  TH.raised
#define C_LINE   TH.edge
#define C_TEXT   TH.text
#define C_MUTED  TH.muted
#define C_ACCENT TH.accent
#define C_GREEN  TH.ok
#define C_AMBER  TH.warn
#define C_RED    TH.danger
/* 720 px across is 360 dp: 2 px each. Cards 18 dp, tiles 14 dp, anything inside a card: 18 - 12 */
#define R_CARD 36
#define R_TILE 28
#define R_IN   12

/* The lowercase voice. Names keep their case: words with a capital or a digit inside them (RobustBoot, EvoX), short
 * all-capital ones (ADB, PIN, SD), and the ones listed. Only for our own labels, never for files, paths or networks. */
static const char *th_lower(const char *s) {
    static const char *const KEEP[] = {"Android", "Magisk", "Wi-Fi", "Sailfish", "Xiaomi", "Redmi", "Linux", "Keymaster", "Ubuntu", "Lineage", "Evolution",
                                       "Gatekeeper", "Samsung", "Google"};
    static char ring[4][1024];
    static int at;
    if (!s) return NULL;
    char *o = ring[at = (at + 1) & 3];
    snprintf(o, sizeof ring[0], "%s", s);
    for (char *w = o; *w;) {
        size_t n = strcspn(w, " \n/(),");
        bool keep = n < 2;
        for (size_t i = 1; i < n; i++) keep |= isupper((unsigned char)w[i]) || isdigit((unsigned char)w[i]);
        for (size_t k = 0; k < sizeof KEEP / sizeof *KEEP; k++) keep |= !strncmp(w, KEEP[k], strlen(KEEP[k]));
        if (n == 1 && *w == 'A') keep = false;
        if (!keep) *w = (char)tolower((unsigned char)*w);
        w += n;
        while (*w && strchr(" \n/(),", *w)) w++;
    }
    return o;
}
#endif
