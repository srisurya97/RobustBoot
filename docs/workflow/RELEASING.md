# Making a release

One version number, one image per kernel. The branches are in [GIT-FLOW.md](GIT-FLOW.md).

| Kernel | Image | Tag | Tagged in |
|---|---|---|---|
| Linux 7.4 | `robustboot-mi8937-<version>-mainline-7.4.img` | `v<version>-mainline-7.4` | both repositories |
| Android's 4.19 | `robustboot-mi8937-<version>-android-4.19.img` | `v<version>-android-4.19` | RobustBoot |

## 1. Build, from committed source
1. `VERSION` holds the new number. `git status` is empty: a label with a `+` was built from something no tag names.
2. Kernel changed? Its commit is in `source.env`, and it was built from there.
3. `tools/check-devices.sh` says `ALL OK`; `tools/host/build.sh mainline`, `tools/host/build.sh 4.19`.

**From here on the image is not built again.** The very file that was tested is the one that is released.

## 2. Test that file
| Check | How | Passed when |
|---|---|---|
| every operation, simulated, for each phone | `tools/sim/run.sh <image> <vendor/codename>` | `0 failed`, twice |
| what the kernel gives, on a phone | `tools/device/smoke.sh` | `0 failed` |
| starting a system | choose an installed Android in the boot menu | it reaches its home screen |
| what is new in this version | by hand, as a user would | seen working |

- Risky images start with `fastboot boot` first. Then the image goes to recovery.
- **Starting a system is tested from recovery, not from memory:** after an unlock RobustBoot restarts itself first, and the
  phone then runs what is flashed, not what was started from memory.
- Nothing may be running before a restart: `/tmp/rb-op.lock` must not be there.

## 3. Merge and tag
1. Merge both repositories, each by its own flow: [GIT-FLOW.md](GIT-FLOW.md) here, the front page of RobustBoot-linux there.
2. Tag the merge commit: `git tag -a v<version>-mainline-7.4`, with the image's sha256 in the tag's text. The tag comes last,
   when the final file exists: it is never moved.

## 4. Publish
1. A GitHub release (pre-release while it is a test version) with the image, its `.sha256` and the notes.
2. Download it again and compare the sha256.
3. `site/index.html` names the new file; it is published from `main`.

## What the notes say
- Which phones, and for each: tried on one or not tried
- What is new, in words a user knows
- How to use it: `fastboot boot` first, then `fastboot flash recovery`
- Known limits, and what was **not** tested. A fix nobody has tried on the phone it is for is called that
- Source tag, credits, sha256; logs are sent privately
