# RobustBoot's documents

New here? Read [the README](../README.md), then the row that fits.

| I want to | Read |
|---|---|
| know which branch a change goes on | [workflow/GIT-FLOW.md](workflow/GIT-FLOW.md) |
| make a release | [workflow/RELEASING.md](workflow/RELEASING.md) |
| add a phone | [workflow/PORTING.md](workflow/PORTING.md) |
| build or update the tools in the image | [workflow/RB-TOOLS.md](workflow/RB-TOOLS.md) |
| understand how it is built up, and what may be written | [design/ARCHITECTURE.md](design/ARCHITECTURE.md) |
| work on the Linux 7.4 kernel | [kernel/MAINLINE.md](kernel/MAINLINE.md), [kernel/WORK-LIST.md](kernel/WORK-LIST.md) |

## workflow/: how we work
| Document | What it holds |
|---|---|
| [GIT-FLOW.md](workflow/GIT-FLOW.md) | branches, merges, tags; where a change goes |
| [RELEASING.md](workflow/RELEASING.md) | from finished work to a published image, step by step |
| [PORTING.md](workflow/PORTING.md) | adding a device: profile, families, steps |
| [RB-TOOLS.md](workflow/RB-TOOLS.md) | the static tools: compatibility rules, sets, checks |

## design/: how it works
| Document | What it holds |
|---|---|
| [ARCHITECTURE.md](design/ARCHITECTURE.md) | layers, the screens' toolkit, the write guard |
| [BOOT-FLOW.md](design/BOOT-FLOW.md) | what the phone shows, from power-up |
| [BOOT-MENU.md](design/BOOT-MENU.md) | several systems: starting, installing, partitions |
| [RECOVERY-IMAGE.md](design/RECOVERY-IMAGE.md) | what is in the image and where it comes from |
| [UNLOCK.md](design/UNLOCK.md) | opening an encrypted /data |
| [BACKUP-FORMAT.md](design/BACKUP-FORMAT.md) | the files of a backup, the rules of a restore |
| [MODULES.md](design/MODULES.md) | Magisk's modules |
| [ADDONS.md](design/ADDONS.md) | the standard for add-ons: use, zip, rights, the sandbox |
| [LOCK-SCREEN.md](design/LOCK-SCREEN.md) | RobustBoot's own lock |
| [DESIGN.md](design/DESIGN.md) | the look |

## kernel/: Linux 7.4
| Document | What it holds |
|---|---|
| [MAINLINE.md](kernel/MAINLINE.md) | state, rules, what is ours, how the /data unlock works on it |
| [WORK-LIST.md](kernel/WORK-LIST.md) | every open and closed point, with how it was checked |
| [BENCH-IO.md](kernel/BENCH-IO.md) | storage and memory speed against 4.19 |

## Rules for documents
- A new document goes into one of these folders and into this list (`tools/check-devices.sh` checks both, and every link).
- Something that is no longer true is corrected or removed, in the same change that made it untrue. Git keeps the old text.
- Say what was tried, on which phone and when. What was not tried is called that.
