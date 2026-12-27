# How to add something

Each recipe ends the same way: `tools/check-devices.sh`, build, simulate, try on a phone, a line in `changelog.txt` ([WORKFLOW.md](WORKFLOW.md)).

## A new phone
[PORTING.md](PORTING.md), step by step. In short: `tools/device/collect-facts.sh`, copy `devices/_template/`, a kernel that has the phone's device tree, `fastboot boot`.

## A new plugin
A plugin is a repository of its own; RobustBoot needs no change for it. All fields, rights and lines: [design/ADDONS.md](design/ADDONS.md). A whole example:
[RobustBrowserLite](https://github.com/srisurya97/RobustBrowserLite).

1. **The program.** Static for arm64 (musl), drawing with the processor. It is started with `--frame <file> --size <w>x<h> ...`, draws into that file
   (32-bit XRGB, two pictures one after the other), prints `frame 0` or `frame 1` when one is finished, and waits for `shown` before it uses the other. Touches come as
   `touch <x> <y> <0 or 1>` on standard input. It must answer `release` with `released`.
2. **`addon.prop`**, beside the program:
   ```
   addon=1
   type=app
   id=myplugin
   name=My plugin
   version=0.1
   versionCode=1
   author=me
   description=what it does
   arch=arm64
   minRobustBoot=0.7.1
   start=myplugin
   rights=screen
   ```
   Ask for as few rights as possible: `screen`, `network`, `downloads`, `background` exist today. `id` never changes; `versionCode` grows with each release.
3. **The licences** of everything in it into `LICENSES/`.
4. **Pack**: `tools/addon/pack.sh <folder> MyPlugin-0.1.zip [key folder]`. Without a key RobustBoot warns that it is not signed, and the user decides.
5. **A key**, once: `tools/addon/pack.sh --new-key <key folder> <name>`. The folder never goes into a public repository; ours are backed up in the private repository
   RobustBoot-keys. For "signed by ..." the public part must be in `core/scripts/keys/addons.gpg`: that needs a new RobustBoot. Add to that file, never replace it.
6. **Test**: `SIM_ADDON=MyPlugin-0.1.zip tools/sim/run.sh <image> xiaomi/santoni addons`, then on the phone: install, add, open, home and back, a restart while it works, remove.

## A new screen
1. `core/rb-ui/src/screens/NN-name.c` with `static lv_obj_t *build_<name>(void)`, and its `#include` in `ui.c`, in order.
2. `SCR_<NAME>` in the list of `01-navigation.c`, and `{"<name>", build_<name>}` **at the same place** in `SCREENS[]` of `28-registry.c`.
3. Colours, sizes and widgets only from `theme.h` and `02-widgets.c` ([design/DESIGN.md](design/DESIGN.md)). Every button does the real thing.
4. `tools/ui/preview.sh` makes its picture.

## A new operation (something that writes)
1. `op_<name>()` in the fitting file of `core/scripts/rb-do.d/`; its line in the `case $cmd` of `rb-do.sh`. The lock, the log and the write guard are there already.
2. Refuse before anything is written, with one plain sentence: `fail "..."`. Read back what was written.
3. Decide in the list "not confirmed / another phone" of `rb-do.sh` whether it may run there.
4. A test in `tools/sim/ops.sh`.

## A new kind of system
A Linux as a zip needs no change: [design/BOOT-MENU.md](design/BOOT-MENU.md), "A Linux zip", says what must be in it. Another kind of package: a line in
`core/scripts/os-types.conf`, and an installer only if it installs in another way.

## A new tool in the image
Its line in `tools/rb-tools/versions.lock` (`-` as checksum until it is known), a recipe `r_<name>` in `tools/rb-tools/build.sh`, build with `ONLY="<name>"`, and a row in the
README's list. Rules: [RB-TOOLS.md](RB-TOOLS.md). A new BusyBox also changes the unlock's pinned one ([BRINGUP.md](BRINGUP.md), "Build").

## Something that differs between kernels
One function in `core/scripts/rb-kernel.sh` that looks at what the kernel offers, never at its version.
