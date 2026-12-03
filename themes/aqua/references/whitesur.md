# WhiteSur source notes

Reference repository: <https://github.com/vinceliuice/WhiteSur-gtk-theme>
Pinned source revision studied for this port: `d5782652d412137e26fb8ff55b55a5572e4c6995` (master HEAD on 2026-12-01).
The upstream `COPYING` file is the MIT license. This repository currently
contains no copied upstream artwork or Sass; these notes record design values
and attribution. Preserve the MIT copyright and permission notice if source
or substantial portions are later reused.

The primary mode is WhiteSur's standard (non-Nord, non-Monterey) Big Sur-like
design. The relevant source files are `_colors-palette.scss`, `_colors.scss`,
`_variables.scss`, and GTK3/GTK4 source styles. Important source values:

| Token | WhiteSur value |
| --- | --- |
| Accent default | `#0860F2` |
| Accent blue / purple / pink | `#2E7CF7` / `#9A57A3` / `#E55E9C` |
| Accent red / orange / yellow / green / grey | `#ED5F5D` / `#E9873A` / `#F3BA4B` / `#79B757` / `#8C8C8C` |
| Light base / text / background / foreground | `#FFFFFF` / `#363636` / `#F5F5F5` / `#242424` |
| Dark base / text / background / foreground | `#242424` / `#DADADA` / `#333333` / `#DEDEDE` |
| Light/dark button background | `#FFFFFF` / `#656565` |
| Light/dark standard border | `rgba(black, 0.12)` / `rgba(white, 0.12)` |
| Border radius: button / base / window | `6px` / `8px` / `12px` |
| Headerbar | `46px` desktop, `42px` laptop |
| Base padding / spacing | `6px` desktop, `4px` laptop |
| Base font | `11pt` normal, `10pt` compact; M+ 1c, Roboto, Cantarell, Sans-Serif |
| Disabled opacity | `0.45` |

The upstream source also defines distinct semantic warning, error, success,
destructive, suggested, link, selected, and progress colors; translucent
variants derive colors with alpha rather than baking a wallpaper into assets.
Its normal/dark palettes include state opacities and border mixes. Aqua resolves
WhiteSur's 12% border color to `#e0e0e0` on light surfaces and approximately
`#404040` on dark surfaces. The light tab strip uses the neutral `#f5f5f5`
surface. ListView's unselected rows have no outline, avoiding a heavier double
rule where adjacent rows meet. These are resolved opaque colors because
MSStyles does not retain GTK's alpha values.

Aqua also ports common control states, while typography, spacing, shadows,
semantic colors, and some widget-specific behavior remain outside this port.
