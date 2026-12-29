# Plugins: the standard, version 1

**What RobustBoot has of it (0.7.1 and newer):** `type=app` with the rights `screen`, `network`, `downloads`, `background` and (0.7.4) `report`: packing, signature,
install, list, switching off, removing, and the sandbox it runs in. Everything marked *reserved* belongs to the standard but is
not built: a plugin that asks for it is told "it needs a newer RobustBoot" and is not installed. The browser is the first plugin; the
standard is made for any.

## For the one who uses it
| | How |
|---|---|
| get it in | copy the zip to the SD card, send it from a computer, or download it with the browser |
| add it | **install**, choose the zip. RobustBoot sees that it is a plugin and shows what it is, who signed it, what it may do and where it will be kept; one button adds it |
| open it | Home, **plugins**: its button says open, or stop while it runs |
| its page | tap its name in that list: open or stop, on or off, where its downloads go, remove |
| update it | add the newer zip the same way; it stays where it is, and so does the chosen folder |
| remove it | its page, **remove**, tapped twice. What was downloaded stays |

A plugin gives RobustBoot itself something it does not have, such as a browser. It is one zip, installed like any other.
It never changes an installed system.

## Three rules
1. **No partition is changed.** A plugin is files in a folder. Deleting the folder removes it completely.
2. **A plugin runs in a sandbox.** It gets what it asks for in its list of rights and nothing else, signed or not.
3. **RobustBoot works without it.** A broken plugin is switched off; it never stops the start, a backup or an install.

## Kinds
| `type` | What it is | How it is used | Examples |
|---|---|---|---|
| `app` | a program with a screen | a line in plugins on Home; may also open kinds of files | browser, PDF or video viewer |
| `service` (*reserved*) | a program without a screen | a switch in "plugins"; off after every restart unless the user says otherwise | SSH server, sharing files with a computer |
| `tools` (*reserved*) | commands | in the Terminal, by name; not in RobustBoot's own scripts | `nano`, `rsync`, `htop` |
| `data` (*reserved*) | files, no program | RobustBoot reads them in the one form it knows for each `provides` | languages, keyboard layouts, fonts |

Every kind has the same zip, signature, rights, place and screen. A new kind is a new row here, not a new format.

**Tried on paper** with plugins that are not the browser:

| Plugin | type | rights | Fits |
|---|---|---|---|
| SSH server | service | `listen:22` `storage` | a shell in its own locked view, not RobustBoot's root shell |
| backups to a home server | app | `screen` `network` `pick` | sends a snapshot the user picked |
| video viewer | app | `screen` `sound` `pick` | from the 7.4 kernel's sound, which RobustBoot does not have yet |
| Tamil and Hindi | data | none | `provides=language` |
| `rsync` | tools | `network` `pick` | works on the folder the user opened for it |
| a driver, a new file system | | | **does not fit, on purpose**: it would run in the kernel, outside every lock. That belongs into RobustBoot |

## What is taken from where
| From | What |
|---|---|
| Magisk's modules | `key=value` text file with the same six fields, the `disable` file, the update file's fields |
| Android's APEX | one read-only image in a zip, mounted as it is |
| systemd's portable services | the image brings its own libraries and runs separated from the system |
| Ubuntu Touch's updates | a detached GPG signature, checked by `gpgv`, which the image already has |

## The zip
```
RobustBrowserLite-0.1.2.zip
├── addon.prop          what it is, and the check value of addon.img
├── addon.prop.asc      the signature of addon.prop
├── addon.img           its files: one EROFS image, LZ4 or LZMA
├── LICENSES/           the licences of everything in the image
└── META-INF/com/google/android/update-binary    says "open it in RobustBoot 0.7.1 or newer", and stops
```
Only `addon.prop` is signed. It holds the SHA-256 of `addon.img`, so one small signature protects all of it, also after somebody changed
the file on the SD card: the image is copied into memory and checked there at every start, and runs from that copy. (Checking each
block when it is read, dm-verity, would save the copy. A plugin of a few MB does not need it, and the copy lets the SD card go while
it runs.)

## addon.prop
```
addon=1
type=app
id=browser
name=RobustBrowserLite
version=0.1.2
versionCode=3
author=srisurya
description=pages and downloads
arch=arm64
minRobustBoot=0.7.1
start=rbl-view
rights=screen,network,downloads,background
memory=1200
sha256=<64 hex digits>
```
| Field | Rule |
|---|---|
| `addon` | the version of this standard. A higher one than RobustBoot knows: not installed |
| `type` | `app`, `service`, `tools` or `data` |
| `id` | `[a-z][a-z0-9-]{1,31}`, never changes; the same id is an update |
| `name`, `version`, `author`, `description` | one line each, shown on the screen as plain text |
| `versionCode` | a whole number, higher with every release |
| `arch` | `arm64` |
| `minRobustBoot` | the oldest RobustBoot it runs on |
| `start` | `app` and `service`: the program, as its path in the image |
| `opens` | *reserved*, `app`: endings of files it can open, such as `pdf,epub`; Files then offers it |
| `commands` | `tools`: the programs' paths in the image |
| `provides` | `data`: what it holds, `language`, `keyboard` or `font` |
| `rights` | from the table below; an unknown one: not installed |
| `needs` | optional: what the phone must have, `kernel>=7.4` so far; missing: said before the install |
| `memory` | MiB it may use at most; missing: half of the phone's |
| `sha256` | of `addon.img`; written by the packing script |
| `updateJson` | *reserved*: a file with `version`, `versionCode`, `zipUrl`, `changelog`, read only when the user looks for updates |

## Rights
| Right | What it opens |
|---|---|
| `screen` | its picture inside RobustBoot's frame ("The screen", below), and the touches and keys on it |
| `network` | going out to the network, not to RobustBoot's own ports (adb, the remote screen) |
| `listen:<port>` (*reserved*) | being reached from the network at this port; the screen shows it while it is on |
| `downloads` | one folder the user chooses, for what the user agreed to save; the plugin knows it as `/downloads` and sees no other |
| `background` | running in the background while another screen of RobustBoot is shown (below); without it the program pauses |
| `report` (0.7.4) | the folder `/report`, read-only: what RobustBoot collected about this phone, its systems and their last starts, with private data left out ([rb-report.sh](../../core/scripts/rb-report.sh)). RobustBoot collects and saves the zip; the plugin only asks for it and reads. Not together with `network` |
| `pick` (*reserved*) | files or a folder the user chooses each time in RobustBoot's own list, to read; writing back asks again |
| `storage` (*reserved*) | a folder of its own that stays; without it everything it writes is gone when it ends |
| `gpu` (*reserved*) | the graphics unit (`/dev/dri/renderD*`), no other device |
| `sound` (*reserved*) | playing sound, once RobustBoot has it |

**There is no right for:** partitions and disks, files the user did not pick, the key and PIN of `/data`, saved Wi-Fi passwords, adb,
flashing, restarting, other plugins. They are not in its view at all.

How ([core/rb-addon](../../core/rb-addon/rb-addon.c)): user ids of its own, its own view of files, processes, IPC and, without `network`,
of the network; no way to gain rights, a list of system calls it may not make, limits for memory and processes, and a `/dev` with
nothing but `null`, `zero`, `random`, `urandom` and `shm`. A plugin with `network` could reach RobustBoot's own ports from inside the
phone, so while one runs the firewall closes adb's port for programs on the phone, and the remote screen refuses their connections.
With RobustBoot 0.7.2 on Linux 7.4 a plugin can lock itself to certain ports besides (Landlock); RobustBrowserLite does.
`tools/sim/addons.sh` starts a plugin that tries to get out, on a simulated phone.

## Signature
| Found | What happens |
|---|---|
| signed with a key in RobustBoot | installed; "signed by ..." |
| signed with another key, or not signed | a warning that says so; the user decides. The rights stay the same |
| the signature or a check value does not fit | not installed: the file is damaged or was changed |

The private key is never in a repository. The public ones RobustBoot knows are in `core/scripts/keys/addons.gpg`.

## So that plugins last
- **A plugin made for standard 1 keeps working** in every later RobustBoot that knows standard 1. Fields and rights are added, never
  given another meaning.
- An unknown **field** is ignored. An unknown **type, right or need** stops the install, with the RobustBoot version to get.
- Nothing in it names a phone or an Android version; what the hardware must have stands in `needs`.
- Plugins do not depend on each other: each brings what it uses. (Sharing one engine between several would save room, but one
  update could then break the others.)
- The lines below only gain new ones; `addon=` in addon.prop says which standard they are from.
- Making one needs no RobustBoot source: a folder, `addon.prop` and one script (`tools/addon/pack.sh`) that packs,
  checks and signs.

## On the phone
```
/cache/robustboot/addons/<id>/       RobustBoot's own folder: there without an SD card, and it stays when caches are wiped
<storage>/RobustBoot/addons/<id>/    or on the SD card, a USB drive or the internal storage
    addon.prop  addon.prop.asc  addon.img
    disable                          switched off (an empty file)
```
RobustBoot suggests its own folder for a small plugin and a storage for a big one; the user can choose. The same plugin in two
places: the first in this order counts.
- **Install**: `addon.prop`, signature, room, check value; into a folder beside it, then renamed: a failed update leaves the old one.
- **Start**: signature and check value again, from the copy in memory, then the program. Nothing starts by itself at power-up.
- **It ends or hangs**: RobustBoot takes the screen back.
- **Screens**: Home has one tile, "plugins", for all of them. RobustBoot has no list of known ones: a line there comes with a plugin's
  folder and goes with it, with the `name`, `version` and `description` from its `addon.prop`.

## The screen
The same for every `app`, drawn by RobustBoot, so that all of them look and work alike and none can pass for RobustBoot:

| From top to bottom | What |
|---|---|
| title row | the plugin's `name`, then download, Wi-Fi, USB, temperature, battery and clock, as on every screen |
| frame | a line with round corners; inside it the plugin's own picture, in the size it is told at its start |
| bar | back and home. Back goes to the plugin first; when it has nowhere to go back to, it says "home" |
| keyboard | RobustBoot's own, over the lower part, when the plugin asks for text |

The plugin draws no title, frame, bar or keyboard of its own.

## In the background
Leaving a plugin's screen does not end it.

| Moment | What happens |
|---|---|
| the user goes to another screen | the plugin hears "hide": it draws nothing. With `background` it goes on, otherwise it is paused |
| it is busy, such as with a download | it reports name and percent; RobustBoot shows a small line on every screen, a tap leads back |
| the user comes back | "show": the screen as it is by then |
| a storage is to be unmounted, formatted or restored, or the phone is to restart | RobustBoot says what is running and asks; then "release": the plugin closes all files and answers within 5 s, or is ended. Downloads can go on later |
| a backup or an install runs | it has priority: the plugin runs lower, and ends first if memory runs out |

## Talking to RobustBoot
Lines of text: to the plugin on its standard input, from it on its standard output. Its pictures lie in one file in memory
(two of them, 32-bit XRGB, one after the other), not in the lines.

| To the plugin | Meaning |
|---|---|
| `--frame <file> --size <w>x<h> --accent <rrggbb> [--white] [--place <words>] [--downloads <folder>] --paced --framed` | what it is started with |
| `touch <x> <y> <0 or 1>` | a finger, in the picture's own points |
| `go <words>`, `type <field> <words>` | what was written on the keyboard, after `ask` or `edit` |
| `back` | the bar's Back |
| `shown` | the picture last named is on the screen: the other one is free to draw into |
| `hide`, `show` | another screen is open, this one again |
| `release` | close every file |
| `place <words>`, `downloads <folder>` | the folder is there again, or it is another one: what it is called on the screen ("SD card, Download"), then its path |

| To RobustBoot | Meaning |
|---|---|
| `frame <0 or 1>` | this picture is finished |
| `ask <words>`, `edit <field> <1: hidden> <words>` | open the keyboard, with these words in it |
| `loads <n> <percent> <name>` | busy with n things; `loads 0`: no longer |
| `saved <right, wrong or unknown> <path>` | a file is complete, and how its checksum was |
| `where <0 or 1>` | let the user choose the folder for downloads; 1: it was asked for one file, `keep` follows |
| `keep <0 or 1>` | that folder for later files too, or only for this one |
| `report` | collect it (again): `/report/status` says what it is doing, a line each (`steps <how many>`, `step`, `skip <part>\|<why>` for a part that hung or failed, `file`, `saved`, `nosave`, `fail`, `stopped`, `done`), `/report/facts.txt` what was found, as `key=value` |
| `released`, `home` | all files are closed; leave this screen |

Unknown lines are ignored, on both sides.

## Open
| Point | Why |
|---|---|
| the switch "start with RobustBoot" for a service | the only case where something runs before it is tapped; asks separately, never before the boot menu |

## Kernels before Linux 5.12 (4.19)
The room is the same: own files, ids, processes, network rule, memory limit and refused calls. Different is only how the download
folder gets in: such a kernel cannot give a folder ids of its own. RobustBoot then hands over the folder as it is, through a shared
mount that only the room receives. It works for FAT and exFAT (mounted there so that everybody may write: these have no owners) and
for Android's shared storage (one more id, `media_rw`, is added to the room). A folder on an ext4 or f2fs card is refused, and
the plugin is told that it has none. A kernel without namespaces for users and processes gets no plugins at all: no tile on Home,
and install says why.
