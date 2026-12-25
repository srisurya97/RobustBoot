# RobustBoot's look

RobustBoot follows the RobustUI design language, shared by every Robust app. `core/rb-ui/src/theme.h` is its one source:
screens name a role (`C_CARD`, `C_ACCENT`, `R_CARD`), never a colour or a radius.

- **Mono surface on a black ground**, a thin edge, no shadows. Frost and clear glass are left out on purpose: they blur
  what is behind them on every frame, and a recovery draws with the CPU.
- **Accent**: 26 muted colours in Settings, lime by default. Active, selected and primary things only, and the
  RobustBoot name on the startup screen and About. Danger is always red.
- **Lowercase voice**: words written in the code go through `th_lower()`; names (RobustBoot, Wi-Fi, ADB), files, paths
  and networks keep their own case.
- **Press**: 0.97 of the size in 120 ms, no ripple.
- **One CPU core** is enough: 60 frames a second on santoni (`tools/device/bench-ui.sh`). `rb-cores.sh` keeps the other
  cores off while nothing works; `rb-do.sh` turns them on for an operation.

Not done: the white ground, the type scale in sp (text is smaller than the rules ask, the screens hold a lot), motion
settings, spoken names. The startup screen keeps its own font for the RobustBoot name.
