# Modules: Magisk

Home → **Modules** appears once Magisk is installed; without Magisk there is nothing to show and the tile is
not there. Magisk itself is installed like any zip (Install).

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
for a module that causes a bootloop. /data must be open first (recovery does that at its start); until then the screen says so.

Installing Magisk or a module is an ordinary zip install (Install). The zip's contents tell what it is.
