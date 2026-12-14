# Modules: Magisk modules and RobustBoot add-ons

Home → **Modules** has two tabs.

## Magisk

Magisk itself lives in the boot image (its `magiskinit` replaces the ramdisk's init), so RobustBoot finds out
whether Magisk is installed by looking inside boot's ramdisk. Its modules live on /data, one folder each:

```
/data/adb/modules/<id>/module.prop     id, name, version, versionCode, author, description
                      /disable         flag: off from the next boot
                      /remove          flag: deleted at the next boot
                      /update          flag: a new version is waiting for the next boot
```

RobustBoot reads exactly these files, the same ones Magisk reads. Switching a module off or removing it means
creating the flag file, which works even when Android no longer starts. That's why **Disable all** is the standard fix
for a module that causes a bootloop. /data must be unlocked first (Storage → Unlock); until then the tab says so.

Installing Magisk or a module is an ordinary zip install (Install). The zip's contents tell what it is.

## RobustBoot add-ons

An add-on puts a new feature in RobustBoot without a new RobustBoot build. It's a folder:

```
<id>/addon.prop    id, name, version, author, description, icon, api=1
<id>/screen.txt    what its screen shows
<id>/*.sh          scripts its buttons name (optional)
```

Where add-ons are looked for comes from the model (`addons_dir=<dir>|<shown as>`, may repeat): the built-in ones
in the image (from `core/addons/`), and later `<SD card>/RobustBoot/addons/`.

`icon` is one of: battery power drive settings download list file image wifi usb warning home refresh.

### screen.txt, api 1

One item per line; `#` starts a comment. Fields are separated by `|`.

| Line | Shows |
|---|---|
| `card <title>` | starts a new card |
| `text <words>` | an explanation |
| `value <label>\|file:<path>\|<unit>\|<divide by>` | a value read from a file (first line), re-read every second; unit and divisor optional (`voltage_now` in µV with divisor 1000000 shows V) |
| `value <label>\|<fixed text>` | a fixed value |
| `toggle <label>\|<subtitle>\|file:<path>=<on value>` | a switch, on when the file holds that value |
| `button <label>\|run:<script>\|danger` | a button; `danger` makes it red |

A line rb-ui does not know is shown in red with its line number, so a mistake is visible rather than silently
skipped. An add-on that declares a higher `api` than this RobustBoot knows only shows "needs a newer RobustBoot".

The built-in examples: `battery` and `system-info` read the phone live; `sailfish` shows buttons.

### Safety

rb-ui only **reads** files for an add-on. Its buttons go to rbd, which will:
- run the script in its own mount namespace, where the block devices of protected and identity partitions do
  not exist (the write guard enforced by the kernel, not by trusting the script);
- show the add-on's sha256 and where it came from before the first run;
- log everything it runs to the RobustBoot log.

Until rbd exists, buttons do nothing.
