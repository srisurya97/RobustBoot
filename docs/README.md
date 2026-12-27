# RobustBoot's documents

| The main ones | |
|---|---|
| [../README.md](../README.md) | what it is, version, parts made by others, folders |
| [../CREDITS.md](../CREDITS.md) | people and projects |
| [BRINGUP.md](BRINGUP.md) | fetch, build, flash, repair, how it was ported |
| [WORKFLOW.md](WORKFLOW.md) | branches, merging, tagging, releasing |
| [ARCHITECTURE.md](ARCHITECTURE.md) | how it is built up |
| [HOW-TO.md](HOW-TO.md) | adding a plugin, a screen, an operation, a system, a tool |
| [PORTING.md](PORTING.md) | adding a phone |
| [TODO.md](TODO.md) | what is pending |
| [templates/RELEASE-FILES.md](templates/RELEASE-FILES.md), [release-notes.md](templates/release-notes.md), [telegram.txt](templates/telegram.txt) | for a release |

| On one subject | |
|---|---|
| [KERNEL.md](KERNEL.md) | RobustBoot's Linux 7.4: rules, what is ours, speed |
| [RB-TOOLS.md](RB-TOOLS.md) | the static tools in the image |
| [design/BOOT-FLOW.md](design/BOOT-FLOW.md) | what the phone shows from power-up; the lock screen |
| [design/BOOT-MENU.md](design/BOOT-MENU.md) | several systems: starting, installing, partitions |
| [design/UNLOCK.md](design/UNLOCK.md) | opening an encrypted /data |
| [design/BACKUP-FORMAT.md](design/BACKUP-FORMAT.md) | the files of a backup |
| [design/ADDONS.md](design/ADDONS.md) | the standard for plugins |
| [design/DESIGN.md](design/DESIGN.md) | the design language: colours, type, controls, words, the brand |
| [design/brand/README.md](design/brand/README.md) | logo, mark, icon, watermark, cover: the files |

Facts about one phone: `devices/<vendor>/<codename>/NOTES.md`.

## Rules for documents
- One subject, one place: other documents link to it and do not repeat it.
- A new document goes into this list (`tools/check-devices.sh` checks that, and every link).
- Something that is no longer true is corrected or removed, in the same change that made it untrue. Git keeps the old text.
- Say what was tried, on which phone and when. What was not tried is called that.
