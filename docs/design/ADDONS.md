# Add-ons: the standard, version 1

**State, 2026-12-26:** the screen, the background and the talking are built and tried on a Redmi 4X with the browser. The zip, its
install, the signature, the rights and the add-ons list are not built: until then RobustBoot only looks into `/tmp/addons`, which
is empty after every start. The browser is the first add-on; the standard is made for any.

An add-on gives RobustBoot itself something it does not have, such as a browser. It is one zip, installed like any other.
A Magisk module changes the installed Android ([MODULES.md](MODULES.md)); an add-on never does.

## Three rules
1. **No partition is changed.** An add-on is files in a folder. Deleting the folder removes it completely.
2. **An add-on is locked in.** It gets what it asks for in its list of rights and nothing else, signed or not.
3. **RobustBoot works without it.** A broken add-on is switched off; it never stops the start, a backup or an install.

## Kinds
| `type` | What it is | How it is used | Examples |
|---|---|---|---|
| `app` | a program with a screen | a tile on Home; may also open kinds of files | browser, PDF or video viewer |
| `service` | a program without a screen | a switch in "add-ons"; off after every restart unless the user says otherwise | SSH server, sharing files with a computer |
| `tools` | commands | in the Terminal, by name; not in RobustBoot's own scripts | `nano`, `rsync`, `htop` |
| `data` | files, no program | RobustBoot reads them in the one form it knows for each `provides` | languages, keyboard layouts, fonts |

Every kind has the same zip, signature, rights, place and screen. A new kind is a new row here, not a new format.

**Tried on paper** with add-ons that are not the browser:

| Add-on | type | rights | Fits |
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
| Android's APEX | one read-only image in a zip, mounted as it is, checked by the kernel at every read |
| systemd's portable services | the image brings its own libraries and runs separated from the system |
| Ubuntu Touch's updates | a detached GPG signature, checked by `gpgv`, which the image already has |

## The zip
```
RobustBoot-Browser-1.0.zip
├── addon.prop          what it is
├── addon.prop.asc      the signature of addon.prop
├── addon.img           its files: one EROFS image, LZ4 or LZMA
├── addon.verity        the check values of addon.img (dm-verity)
├── icon.png            96 x 96, white on transparent (optional)
├── LICENSES/           the licences of everything in the image
└── META-INF/com/google/android/update-binary    says "open this in RobustBoot 0.7.1 or newer", and stops
```
Only `addon.prop` is signed. It holds the root value of `addon.verity`, and that covers every block of `addon.img`: one small
signature protects all of it, also after somebody changed the file on the SD card.

## addon.prop
```
addon=1
type=app
id=browser
name=browser
version=1.0
versionCode=1
author=srisurya
description=Browse the web and download files
arch=arm64
minRobustBoot=0.7.1
start=/usr/bin/rb-browser
rights=screen,network,downloads,background
memory=800
verity=<64 hex digits>
updateJson=https://.../browser.json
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
| `start` | `app` and `service`: the program in the image |
| `opens` | `app`, optional: endings of files it can open, such as `pdf,epub`; Files then offers it |
| `commands` | `tools`: the programs' paths in the image |
| `provides` | `data`: what it holds, `language`, `keyboard` or `font` |
| `rights` | from the table below; an unknown one: not installed |
| `needs` | optional: what the phone must have, such as `kernel>=7.4` or `gpu`; missing: said before the install |
| `memory` | MiB it may use at most; with less free, RobustBoot says so before it starts |
| `verity` | the root value of `addon.verity`, SHA-256 |
| `updateJson` | optional: a file with `version`, `versionCode`, `zipUrl`, `changelog`, read only when the user looks for updates |

## Rights
| Right | What it opens |
|---|---|
| `screen` | its picture inside RobustBoot's frame ("The screen", below), and the touches and keys on it |
| `network` | going out to the network, not to RobustBoot's own ports (adb, the remote screen) |
| `listen:<port>` | being reached from the network at this port; the screen shows it while it is on |
| `downloads` | one folder on the storage the user chose, for what the user agreed to save; no other folder |
| `background` | going on while another screen of RobustBoot is shown (below); without it the program pauses |
| `pick` | files or a folder the user chooses each time in RobustBoot's own list, to read; writing back asks again |
| `storage` | a folder of its own that stays; without it everything it writes is gone when it ends |
| `gpu` | the graphics unit (`/dev/dri/renderD*`), no other device |
| `sound` | playing sound; reserved until RobustBoot has it |

**There is no right for:** partitions and disks, files the user did not pick, the key and PIN of `/data`, saved Wi-Fi passwords, adb,
flashing, restarting, other add-ons. They are not in its view at all.

How: its own user id, its own mount, process, IPC and network view, `no_new_privs`, a system call filter, a memory limit, and a
`/dev` with nothing but `null`, `zero`, `random`, `urandom` and `shm`.

## Signature
| Found | What happens |
|---|---|
| signed with a key in RobustBoot | installed; "signed by ..." |
| signed with another key, or not signed | a warning that says so; the user decides. The rights stay the same |
| the signature or a check value does not fit | not installed: the file is damaged or was changed |
| an update with another key than the installed one | a warning |

The private key is never in a repository.

## So that add-ons last
- **An add-on made for standard 1 keeps working** in every later RobustBoot that knows standard 1. Fields and rights are added, never
  given another meaning.
- An unknown **field** is ignored. An unknown **type, right or need** stops the install, with the RobustBoot version to get.
- Nothing in it names a phone or an Android version; what the hardware must have stands in `needs`.
- Add-ons do not depend on each other: each brings what it uses. (Sharing one engine between several would save room, but one
  update could then break the others.)
- The lines below only gain new ones; `addon=` in addon.prop says which standard they are from.
- Making one needs no RobustBoot source: a folder, `addon.prop` and one script (`tools/addon/pack.sh`, to be written) that packs,
  checks and signs, and an example for each kind.

## On the phone
```
RobustBoot/addons/<id>/     on the SD card or the internal storage: the zip's files, unpacked
RobustBoot/addons/<id>/disable    switched off (an empty file)
RobustBoot/addons/<id>/data/      only with the right "storage"
```
- **Install**: room, `addon.prop`, signature, every check value; into `<id>.new`, then renamed. An update keeps `data/`.
- **Start**: signature again, the image through `dm-verity`, then the program. Nothing starts by itself at power-up.
- **It ends or hangs**: RobustBoot takes the screen back. After three failed starts in a row the add-on is switched off, with a note.
- **Screens**: installing an `app` puts its tile on Home, removing it or switching it off takes it away. RobustBoot has no list of
  known add-ons and no kept place for one: tiles stand after its own, by name, with the add-on's `name` and `description`; "add-ons" lists name, version, size, signature, rights;
  on/off, update, remove. Without any add-on nothing of this is on Home.

## The screen
The same for every `app`, drawn by RobustBoot, so that all of them look and work alike and none can pass for RobustBoot:

| From top to bottom | What |
|---|---|
| title row | the add-on's `name`, then download, Wi-Fi, USB, temperature, battery and clock, as on every screen |
| frame | a line with round corners; inside it the add-on's own picture, in the size it is told at its start |
| bar | back and home. Back goes to the add-on first; when it has nowhere to go back to, it says "home" |
| keyboard | RobustBoot's own, over the lower part, when the add-on asks for text |

The add-on draws no title, frame, bar or keyboard of its own.

## In the background
Leaving an add-on's screen does not end it.

| Moment | What happens |
|---|---|
| the user goes to another screen | the add-on hears "hide": it draws nothing. With `background` it goes on, otherwise it is paused |
| it is busy, such as with a download | it reports name and percent; RobustBoot shows a small line on every screen, a tap leads back |
| the user comes back | "show": the screen as it is by then |
| a storage is to be unmounted, formatted or restored, or the phone is to restart | RobustBoot says what is running and asks; then "release": the add-on closes all files and answers within 5 s, or is ended. Downloads can go on later |
| a backup or an install runs | it has priority: the add-on runs lower, and ends first if memory runs out |

## Talking to RobustBoot
Lines of text: to the add-on on its standard input, from it on its standard output. Its pictures lie in one file in memory
(two of them, 32-bit XRGB, one after the other), not in the lines.

| To the add-on | Meaning |
|---|---|
| `--frame <file> --size <w>x<h> --accent <rrggbb> [--white] [--downloads <folder>] --paced --framed` | what it is started with |
| `touch <x> <y> <0 or 1>` | a finger, in the picture's own points |
| `go <words>`, `type <field> <words>` | what was written on the keyboard, after `ask` or `edit` |
| `back` | the bar's Back |
| `shown` | the picture last named is on the screen: the other one is free to draw into |
| `hide`, `show` | another screen is open, this one again |
| `release`, `downloads <folder>` | close every file; the folder is there again |

| To RobustBoot | Meaning |
|---|---|
| `frame <0 or 1>` | this picture is finished |
| `ask <words>`, `edit <field> <1: hidden> <words>` | open the keyboard, with these words in it |
| `loads <n> <percent> <name>` | busy with n things; `loads 0`: no longer |
| `saved <right, wrong or unknown> <path>` | a file is complete, and how its checksum was |
| `released`, `home` | all files are closed; leave this screen |

Unknown lines are ignored, on both sides.

## Open
| Point | Why |
|---|---|
| WebKit's own sandbox inside ours | it makes namespaces of its own; our filter must allow just that |
| the switch "start with RobustBoot" for a service | the only case where something runs before it is tapped; asks separately, never before the boot menu |
| 4.19 | whether that kernel has all of it is not checked |
