# RobustBoot's design language

How RobustBoot looks, moves and speaks, and how its logo is used. For its screens, its web page, its plugins and its pictures.

It is the design language of the Robust family (RobustUI is where it began) for a program that draws with the CPU, before any system runs, and that can erase a phone.
**`core/rb-ui/src/theme.h` is the one source of its values**: a screen names a role (`C_CARD`, `R_CARD`, `F_ROW`), never a number.

## 1 Principles
1. **Calm.** Black ground, muted colours, thin lines, one accent. Nothing glares, nothing blinks.
2. **The words lead.** Large light titles, short plain words. A picture or an icon only helps.
3. **It says what will happen**, before it happens: what is written, what is erased, what stays.
4. **Warn, do not forbid.** Only partitions that would kill the phone are refused; everything else is explained and allowed.
5. **Every control does the real thing.** No button for later, no setting without effect.
6. **Fast before pretty.** 60 pictures a second with one CPU core; what costs more is left out: blur, glass, shadows.

## 2 Colour
| Role | On black (default) | On white | For |
|---|---|---|---|
| `C_BG` ground | `#000000` | `#FFFFFF` | behind everything |
| `C_CARD` surface | `#121213` | `#FFFFFF` | cards |
| `C_CARD2` raised | `#1E1E21` | `#EBEBEF` | sheets, keys, a button on a card |
| `C_LINE` edge | text, 24 % over the card | 16 % | the line around a card, 2 px |
| `C_HAIR` hairline | text, 12 % | 12 % | between rows |
| `C_TEXT` | `#FFFFFF` | `#000000` | words |
| `C_MUTED` | text, 70 % | 70 % | what stands under a name |
| `C_ACCENT` | `#A6B85C` lime | the same; as ink 35 % darker | active, chosen, the main action |
| `C_GREEN` | `#6DA85A` | as ink `#3F7A2C` | done, connected |
| `C_AMBER` | `#D9A657` | as ink `#8A5A00` | writes over something |
| `C_RED` | `#CC3333`, as ink `#FF6B61` | as ink `#C62828` | erases, failed |

- **Ink and fill are two things**: a colour that is good for a button can be unreadable as words. `th_ink()` gives the ink, `th_on()` black or white for words on a fill.
- **26 accents**, all muted, in Settings: lime, green, emerald, teal, cyan, cobalt, indigo, violet, pink, rose, magenta, crimson, red, orange, amber, yellow, mint, coral, peach, sky,
  brown, terracotta, sand, sage, slate, lavender.
- The accent never colours the logo, plain information, or danger. Red and amber mean the same under every accent.
- **Partitions** keep one colour each, in the map, on their tile, in lists and on their sheet (`PART_COL`).

## 3 Type
| Role | Font | Size | For |
|---|---|---|---|
| `F_TITLE` | Roboto Light | 68 | what a screen is about: a clock, a percent |
| `F_HEAD` | Roboto Light | 46 | titles, Home's cards |
| `F_BIG` | Roboto | 32 | buttons |
| `F_ROW` | Roboto | 30 | rows |
| `F_SMALL` | Roboto | 26 | explanations |
| `F_TINY` | Roboto | 22 | the status at the top |
| `F_CODE`, `F_LOG` | Roboto Mono | 24, 18 | commands; logs |

Sizes are pixels at 720 across: 2 px are 1 dp. Weight and size make the order, not colour; no bold, no italics.

## 4 Shape and space
| | px |
|---|---|
| Corners: cards and sheets `R_CARD`; buttons and tiles `R_TILE`; anything inside a card `R_IN` | 36; 28; 12 |
| Screen's margin; between cards | 32; 18 |
| Inside a card: sides, top and bottom, between its parts | 26, 22, 12 |
| Row at the top; bar at the bottom | 76; 116 |
| Lowest button; slide | 88 (68 where several stand side by side); 112 |

No shadows. A surface is told from the next by its tone and its thin edge.

## 5 Icons
Thin lines, 1.7 wide in a field of 24, round ends, no filled areas. All are drawn from one list, `ICONS` in `tools/ui/make-assets.py`. An icon stands beside its word; alone only where everybody
knows it (close, more, back).

## 6 Every screen
- One row at the top: the title at its left, Wi-Fi, USB, temperature, battery and clock at its right. Home, the boot menu and the lock have the logo instead of a title.
- Cards under it. `back` and `home` at the bottom.
- **Home**: a card for each job, two in a row, its name large and how things stand under it.
- **Logs** take all the height left, scroll inside, and follow the newest line until a finger moves up.
- **Orientation** 0°, 90°, 180°, 270° (Settings, Display): every screen is laid out again for the new width. It does not turn by itself: many phones have their sensors
  behind a processor that only a full system starts.
- Nothing to show: say so in one line. Never an empty area, never a dead button.

## 7 Controls
| Control | When | Look |
|---|---|---|
| button | an action | accent for the main one, card or raised for others; one main action a screen |
| slide | what cannot be undone | red erases, amber writes over; let go early and it springs back |
| list | things of one kind | one card, a hairline between rows |
| tick box, switch, ring | some of many, on or off, one of many | at the row's end; the whole row can be tapped |
| segments | one of two to four | in one box, the chosen one filled |
| sheet | the actions for one thing | comes up from the bottom edge, raised, the screen behind at 30 % |
| chip | a state in one word | words in a colour on 18 % of it |
| field and keyboard | typing | accent edge; the keyboard has a row of numbers and the shell's signs |

## 8 Motion
Held: 0.97 of its size, in 120 ms. No ripple, no colour change. A progress bar moves in 280 ms. Nothing else moves by itself, except what is really working.

## 9 Words
- **Lowercase** for names, titles, buttons and short lines: `start backup`. `th_lower()` does it. Names keep their capitals (RobustBoot, Wi-Fi, ADB), and so do files, paths, networks.
- **Sentences** are written as sentences, with a capital and a full stop.
- Say the action, not the machinery: "restart", not "execute reboot". No jargon where a word exists, no exclamation marks, no "please", no jokes near data.
- A button names what it does: `erase and install`, never `ok`.
- A failure says what happened, what is unharmed, and what to do now.
- Numbers with their unit: `3.2 GB`, `about 4 minutes`. Dates as `2026-12-27`.

## 10 The brand
Files: [brand/](brand/README.md).

| Part | What it is |
|---|---|
| **mark** | a square of a thin line with the project's initials: RB |
| **name** | Roboto Light, letters a little apart (2 at size 56), capitals as in RobustBoot |
| **logo** | mark, then name |
| **icon** | the mark on a black chip, corners 28 % of its size, a thin white rim |
| **watermark** | the name alone at 40 % |
| **cover** | the name in the middle of a black or white picture |

**Rules**
- White on black or black on white. Never in the accent, never with a gradient, shadow or outline.
- Room around it: at least half the mark's height. Smallest: mark 16 px (24 with three letters), logo 24 px high.
- Never stretched, turned, or set in another font. No other sign beside it as if it were part of it.
- The watermark goes to the lower right corner, a quarter of the picture's width, as far from both edges as its letters are high: white on dark pictures, black on light ones. Not over
  words that somebody must read, not on pictures of other people's work.
- The family: the same square and the same type, other initials. RobustOS has one mark for all its systems; the name says which. The packed system's own logo is never changed or
  built into ours.
- Credit line: "Built by srisurya."

## 11 The web page
The same roles as variables (`--ink`, `--t2`, `--card`, `--raised`, `--edge`, `--accent`). Titles Roboto Light, 40 to 68 px; text 17 px, at most 58 letters wide; buttons 58 px high. Real
screenshots in a thin frame. No camera pictures, no Wi-Fi names or addresses in a picture. A changed picture gets a new file name.

## 12 Before a new screen is done
- [ ] No number for a colour, a corner or a font in it.
- [ ] Black and white ground, all four orientations, a long name, nothing to show.
- [ ] One main action; what erases is a slide.
- [ ] Every word is short, and true after the action too.
- [ ] `tools/ui/preview.sh` reports no control that nothing listens to; `tools/device/bench-ui.sh` still says 60.

To compare two versions control by control: `RB_UI_CONTROLS=1 tools/ui/preview.sh ...` lists each as `CTL <screen>|<words>`. Not done yet: motion settings, spoken names.
