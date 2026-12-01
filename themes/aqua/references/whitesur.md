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
| Border radius: button / base / window | `6px` / `8px` / `12px` |
| Headerbar | `46px` desktop, `42px` laptop |
| Base padding / spacing | `6px` desktop, `4px` laptop |
| Base font | `11pt` normal, `10pt` compact; M+ 1c, Roboto, Cantarell, Sans-Serif |
| Disabled opacity | `0.45` |

The upstream source also defines distinct semantic warning, error, success,
destructive, suggested, link, selected, and progress colors; translucent
variants derive colors with alpha rather than baking a wallpaper into assets.
Its normal/dark palettes include state opacities and border mixes. The early
Aqua source only reuses the accent palette and text color values. It does not
yet port full button rendering, typography, spacing, shadow, semantic colors,
or window metrics. The theme is therefore a compiler/runtime fixture, not a
completed visual adaptation.
