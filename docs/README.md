# RobustBoot's documents

New here? Read [the README](../README.md), then the row that fits.

| I want to | Read |
|---|---|
| **workflow/: how we work** | |
| know which branch a change goes on, merge, tag | [workflow/GIT-FLOW.md](workflow/GIT-FLOW.md) |
| make a release | [workflow/RELEASING.md](workflow/RELEASING.md) |
| add a phone | [workflow/PORTING.md](workflow/PORTING.md) |
| build or update the tools in the image | [workflow/RB-TOOLS.md](workflow/RB-TOOLS.md) |
| **design/: how it works** | |
| understand how it is built up, what is in the image, what may be written | [design/ARCHITECTURE.md](design/ARCHITECTURE.md) |
| know what the phone shows from power-up, and the lock screen | [design/BOOT-FLOW.md](design/BOOT-FLOW.md) |
| start, install and place several systems; change partitions | [design/BOOT-MENU.md](design/BOOT-MENU.md) |
| know how an encrypted /data is opened | [design/UNLOCK.md](design/UNLOCK.md) |
| read or write a backup's files | [design/BACKUP-FORMAT.md](design/BACKUP-FORMAT.md) |
| write a plugin | [design/ADDONS.md](design/ADDONS.md) |
| draw a screen that fits the others | [design/DESIGN.md](design/DESIGN.md) |
| **kernel/** | |
| work on RobustBoot's Linux 7.4 | [kernel/MAINLINE.md](kernel/MAINLINE.md) |

Facts about one phone are in `devices/<vendor>/<codename>/NOTES.md`; what changed in each version in [changelog.txt](../changelog.txt).

## Rules for documents
- One subject, one place: other documents link to it and do not repeat it.
- A new document goes into one of these folders and into this list (`tools/check-devices.sh` checks both, and every link).
- Something that is no longer true is corrected or removed, in the same change that made it untrue. Git keeps the old text.
- Say what was tried, on which phone and when. What was not tried is called that.
