# Git flow

RobustBoot lives in this repository. Its kernel lives in another one,
[RobustBoot-linux](https://github.com/srisurya97/RobustBoot-linux), whose front page has that repository's own flow.

`<ver>` below is the Linux version, 7.4 today.

## The flow
```
RobustBoot         robustboot-mainline-<ver> ──► main ──► tag

RobustBoot-linux   robustboot-mainline-<ver> ──► robustboot-mainline ──► tag
```

| Branch here | For | Gets merges from |
|---|---|---|
| `robustboot-mainline-<ver>` | the daily work; the code is one for all kernels, Android's 4.19 too | nothing, commits go here |
| `main` | tested and released; the web page is published from it | `robustboot-mainline-<ver>` |

The work branch has the same name in both repositories. The tested one is `main` here and `robustboot-mainline` there.

## Rules
1. **Merges go in the direction of the arrows, never back.**
2. **A change is made once**, on the work branch. Nothing is copied or cherry-picked to a second branch.
3. **Merge with `--no-ff`**, so that each merge can be seen; fetch the target branch first.
4. **`main` gets only what was built and tried** ([RELEASING.md](RELEASING.md)).
5. **Tags never move.** A mistake in a release is repaired by a new version.
6. Any other branch is a short trial and is deleted once merged.
7. **`changelog.txt`**, in every repository but the web pages', gets a line with each change a user or developer notices, under "Next version". A
   release gives that section its number and date.

## Where does my change go?
| Change | Repository |
|---|---|
| a screen, a script, a tool, a document, a phone's profile | here |
| the configuration of RobustBoot's own kernel (`families/.../kernel-mainline/`) | here |
| a driver, a device tree, a phone's full kernel configuration | RobustBoot-linux |
| Android's 4.19 kernel | neither: its source and our patches are named in `families/xiaomi/mi8937/kernel/` |

Always on `robustboot-mainline-<ver>`.

## A kernel change, step by step
```sh
# 1. In RobustBoot-linux
git switch robustboot-mainline-7.4
git commit -a && git push

# 2. Here: name that commit. The image build refuses a kernel that is not the one named
git switch robustboot-mainline-7.4
#    families/xiaomi/mi8937/kernel-mainline/source.env: MAINLINE_REV=<the commit>
families/xiaomi/mi8937/kernel-mainline/build.sh
tools/host/build.sh mainline
#    try it on a phone, then commit source.env
```

## Merging
```sh
git switch main && git pull --ff-only
git merge --no-ff robustboot-mainline-7.4 && git push
git switch robustboot-mainline-7.4
```

## A new Linux version
1. In RobustBoot-linux: the new version's branch, as its front page says.
2. Here: `robustboot-mainline-<new>` from the last version's branch; version, tag, branch and commit in `source.env`.
3. Build and test as for a release. Read again what [../kernel/MAINLINE.md](../kernel/MAINLINE.md) says about f2fs and fscrypt:
   that code guards people's files.
4. From then on the new branch is the one for daily work. The old one stays as it is.

## Commits
- The first line says what changed. Then why, and on which phone it was tried. "Not tried" is written too.
- Never in a commit: backups, logs from a phone, serial numbers, Wi-Fi names, keys, a maker's firmware ([CONTRIBUTING](../../CONTRIBUTING.md)).
