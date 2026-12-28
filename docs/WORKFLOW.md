# Workflow: from a change to a release

For whoever continues, person or Claude. Commands are for a Mac or Linux computer.

## 1. Where does the change go?
| Change | Repository | Commit on | Ends in |
|---|---|---|---|
| a screen, a script, a tool, a document, a phone's profile, the web page (`site/`) | RobustBoot | `robustboot-mainline-7.4` | `main` |
| the configuration of RobustBoot's own kernel (`families/.../kernel-mainline/`) | RobustBoot | `robustboot-mainline-7.4` | `main` |
| a driver, a device tree, a phone's full kernel configuration | [RobustBoot-linux](https://github.com/srisurya97/RobustBoot-linux/blob/robustboot-mainline/Documentation/robustboot/WORKFLOW.md) | `robustboot-mainline-7.4` | `robustboot-mainline` |
| the browser plugin | [RobustBrowserLite](https://github.com/srisurya97/RobustBrowserLite) | `main` | `main` |

```
RobustBoot         robustboot-mainline-<ver> ──► main ──► tag        <ver>: the Linux version, 7.4 today
RobustBoot-linux   robustboot-mainline-<ver> ──► robustboot-mainline ──► tag
```

## 2. Git rules
1. **Merges go in the direction of the arrows, never back**, with `--no-ff`; fetch the target first.
2. **A change is made once**, on the work branch. Nothing is cherry-picked to a second branch. No new branch names without need: a
   trial branch is short and is deleted once merged.
3. **`main` gets only what was built and tried.** Documents and the web page may go there at once.
4. **Tags never move, released files never change.** A mistake is repaired by a new version.
5. A commit says what changed, why, and on which phone it was tried. "Not tried" is written too.
6. **Never in a commit:** backups, logs from a phone, serial numbers, IMEI, Wi-Fi names, keys, a maker's firmware. Look at `git diff --cached`.
7. **`changelog.txt`** gets a line with each change a user or developer notices, under "Next version (not released)".

## 3. A usual change
```sh
git switch robustboot-mainline-7.4 && git pull --ff-only
#   change it
tools/check-devices.sh                          # must say ALL OK
tools/host/build.sh mainline                    # -> ../build/family/robustboot-mi8937-mainline-dev.img
tools/sim/run.sh <image> xiaomi/santoni         # 0 failed; also xiaomi/ugg
SIM_ROM=<zip> tools/sim/run.sh <image> xiaomi/santoni rom    # a real Android zip without a super partition
#   try it on a phone (BRINGUP.md, "Flash")
git commit && git push
```
A kernel change is committed and pushed in RobustBoot-linux first. Then `MAINLINE_REV=<that commit>` in
`families/xiaomi/mi8937/kernel-mainline/source.env`, `kernel-mainline/build.sh`, and the steps above. The image build refuses any other kernel.

## 4. Merge
```sh
git switch main && git pull --ff-only
git merge --no-ff robustboot-mainline-7.4 && git push
git switch robustboot-mainline-7.4
```

## 5. Release
Only when the owner says so. Files, names and texts: [templates/RELEASE-FILES.md](templates/RELEASE-FILES.md).

| # | Step | Done when |
|---|---|---|
| 1 | `VERSION` and `changelog.txt` (here and in RobustBoot-linux) have the number and date; committed | `git status` is empty |
| 2 | `families/.../kernel-mainline/build.sh` if the kernel changed, `tools/host/build.sh mainline` | the image's label has no `+` |
| 3 | **From here on the image is not built again**: the tested file is the released one | copied to `../build/release-<version>/` under its final name |
| 4 | `tools/sim/run.sh <image> <phone>` for santoni and ugg, twice | 0 failed |
| 5 | On a phone: flash to recovery, `tools/device/smoke.sh`, start an installed system, try what is new by hand | seen working |
| 6 | A plugin or a system zip belongs to it? Install it with RobustBoot, as a user would | it runs |
| 7 | Write the notes and the Telegram text from the templates, with the sha256 | says what is not tried |
| 8 | Merge both repositories (4.) | pushed |
| 9 | Tag the merge commit in both: `git tag -a v<version>-mainline-7.4 -m "... sha256 ..."`, `git push origin v<version>-mainline-7.4` | last, never moved |
| 10 | `gh release create v<version>-mainline-7.4 --prerelease --title "RobustBoot <version> with Linux 7.4" --notes-file <notes> <img> <img.sha256>` | downloaded again, same sha256 |
| 11 | `site/index.html` and the [main page](https://github.com/srisurya97/srisurya97.github.io) link to it | pages open, links work |
| 12 | README's version table, [TODO.md](TODO.md) | up to date |
| 13 | The owner posts the Telegram text | |

- A build for a tester is tagged too: `v<version>-dev`, then `-dev2` and so on (the first ones were called `-testver`), on a commit of its own that changes only `VERSION`. Its tag tells which source a tester has.
- A started system must also be **fast**, not only up: both `/sys/devices/system/cpu/cpufreq/policy0` and `policy1` exist in it, and it scrolls as when the bootloader starts it. 0.7.3 was finished without this check and left four processors on their slowest clock.
- Starting a system is tested **from recovery**, not from memory: after an unlock RobustBoot restarts, and then runs what is flashed.
- Linux 4.19 is not developed any more. An image with it (`tools/host/build.sh 4.19`, tag `v<version>-linux-4.19`) is released only when asked for.

## 6. A new Linux version
1. In RobustBoot-linux: the new version's branch, as its workflow says.
2. Here: `robustboot-mainline-<new>` from the last version's branch; version, tag, branch and commit in `source.env`.
3. Build and test as for a release. Read again what [KERNEL.md](KERNEL.md) says about f2fs and fscrypt, and run `tools/device/fs-crypt-test`: that code
   guards people's files.
4. From then on the new branch is the one for daily work.

## 7. The web page
`site/` goes live by itself when it changes on `main` (`.github/workflows/pages.yml`). Look at the live page first; a changed picture gets a new file name, because
browsers keep the old one. No pictures that show a person, a home, a Wi-Fi name or an address.

## 8. What must never happen on a phone
| Never | Why |
|---|---|
| write `sbl1`, `rpm`, `tz`, `aboot`, `keymaster` or their copies | the phone does not start any more |
| wipe `modemst1/2`, `fsg`, `persist`, `oem`, `devinfo` | IMEI, calibration and keys are there once |
| leave an empty entry in the middle of the eMMC's partition table | santoni was bricked by it, 2026-12-16 |
| write `recovery` for anything but a new RobustBoot | it is the way back |
| restart or flash while an operation runs (`[ -L /tmp/rb-op.lock ]`) | half-written partitions |
| flash an untried kernel | start it with `fastboot boot` first, with somebody at the phone |
