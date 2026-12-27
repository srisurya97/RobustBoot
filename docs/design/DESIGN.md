# RobustBoot's look

RobustBoot follows the RobustUI design language, shared by every Robust app. `core/rb-ui/src/theme.h` is its one source:
screens name a role (`C_CARD`, `C_ACCENT`, `R_CARD`), never a colour or a radius.

- **Mono surface on a black ground**, a thin edge, no shadows. Frost and clear glass are left out on purpose: they blur
  what is behind them on every frame, and a recovery draws with the CPU.
- **Two grounds**: black (default) or white, chosen in Settings. On white the accent, green, amber and red are darkened
  where they are ink on the ground (`th_ink`) and stay as they are where they fill a button (`th_on` gives its ink).
- **Accent**: 26 muted colours in Settings, lime by default. Active, selected and primary things only; never the
  RobustBoot mark or name, which are white on black or black on white. Danger is always red, a risky write amber.
- **Corners**: cards and sheets 36 px (`R_CARD`), buttons and tiles 28 (`R_TILE`), anything inside a card 12 (`R_IN`).
- **Type**: Roboto, light for titles (46 px, 68 for what a screen is about), regular for the rest (32, 30, 26, 22), Roboto Mono for commands
  and logs. Icons are thin lines, drawn from one list in `tools/ui/make-assets.py`; it makes every font file.
- **Every screen**: one row at the top, the title at its left and the status (Wi-Fi, USB, temperature, battery, clock) at
  its right; cards; `back` and `home` at the bottom. Home, the boot menu and the lock have the logo instead of a title.
- **Home**: a card for each job, two in a row, its name large and how things stand under it.
- **Lists** are one card with a thin line between the rows; tick boxes, switches and radio rings at a row's end. A
  choice of a few is a segmented control. What cannot be undone is a slide: red when it erases, amber when it writes over.
- **Logs** take all the height left, scroll inside and follow the newest line until a finger moves up.
- **Partitions** keep one colour each, in the map, on their tile, in lists and on their sheet.
- **Lowercase voice**: names, titles and short lines go through `th_lower()`; sentences keep their capitals, and so do
  names (RobustBoot, Wi-Fi, ADB), files, paths and networks.
- **Press**: 0.97 of the size in 120 ms, no ripple.
- **One CPU core** is enough: 60 frames a second on santoni (`tools/device/bench-ui.sh`). `rb-cores.sh` keeps the other
  cores off while nothing works; `rb-do.sh` turns them on for an operation.

**Orientation** (Settings > Display): 0°, 90°, 180° or 270°, clockwise, kept over a restart. LVGL turns the picture, touches are turned to match, and
every screen is laid out again for the new width and height. It does not turn by itself: many phones, santoni too, have their accelerometer behind
a sensor processor that only a full system starts.

Not done: motion settings, spoken names. The brand's own files are in `docs/design/brand/`.

To compare two versions of the screens control by control: `RB_UI_CONTROLS=1 tools/ui/preview.sh ...` lists each one as
`CTL <screen>|<words>`.
