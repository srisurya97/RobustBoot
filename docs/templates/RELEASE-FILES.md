# What a release consists of

Folder `../build/release-<version>/`, kept after the release:

| File | From | On GitHub |
|---|---|---|
| `robustboot-mi8937-<version>-mainline-7.4.img` | the tested image, renamed, then `chmod 444` | attached |
| `robustboot-mi8937-<version>-mainline-7.4.img.sha256` | `shasum -a 256 <image> > <image>.sha256`, made inside the folder so that it holds only the name | attached |
| `robustboot-mi8937-<version>-mainline-7.4-notes.md` | [release-notes.md](release-notes.md) | as the release's text |
| `telegram-<version>-mainline-7.4.txt` | [telegram.txt](telegram.txt) | no: the owner posts it |

With Linux 4.19, only when asked for: the same four files with `-linux-4.19`.

| Name | Pattern |
|---|---|
| tag | `v<version>-mainline-7.4`, in RobustBoot and in RobustBoot-linux |
| release title | `RobustBoot <version> with Linux 7.4`, marked as pre-release |

Changed in the repositories at the same time: `VERSION`, `changelog.txt` (both), README's version table, `site/index.html`, the main page's link.

**The texts:** facts only, in words a user knows. Every phone says "tried" or "not tried". No serial numbers, addresses or pictures of a home.
