# RobustBoot's logo files

The rules for using them: [DESIGN.md](../DESIGN.md), "The brand".

| File (`.svg`, and `png/….png`) | For |
|---|---|
| `robustboot-logo-white`, `-black` | mark and name: head of a page, a splash |
| `robustboot-mark-white`, `-black` | the mark alone, transparent |
| `robustboot-icon` | black chip with the mark: a channel's or project's picture, an app icon |
| `robustboot-watermark-white`, `-black` | the name at 40 %, over a picture: white on dark ones, black on light ones |
| `robustboot-cover-black`, `-white` | 1600 x 900: a release's picture, a link's preview |

SVG where it is possible, PNG for the rest (Telegram, GitHub's preview picture). None is changed by hand: `tools/ui/make-brand.py` makes them;
RobustBoot's own fonts take the mark from `robustboot-mark-white.svg` (`tools/ui/make-assets.py`).
