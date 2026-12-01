# Aqua Window Decorations and Buttons

`theme.json` is the authoritative source for the Aqua Light and Aqua Dark
variants. `Aqua.msstyles` is the resource-only PE profile generated from that
source; it contains the `BUTTON` and `WINDOW` classes, typed properties, and
the referenced PNG resources.

Build the WhiteSur traffic light PNGs from the pinned upstream SVG and compile
the style with:

```sh
python3 tools/msstylec/build_aqua_assets.py
python3 tools/msstylec/build_aqua_push_buttons.py
python3 tools/msstylec/build_aqua_control_assets.py
python3 tools/msstylec/msstylec.py validate themes/aqua/theme.json
python3 tools/msstylec/msstylec.py build themes/aqua/theme.json -o themes/aqua/Aqua.msstyles
```

The WINDOW extension properties are version 1 LuceOS metrics: `0x7f01` is a
RECT `[caption height, button width, button height, button gap]`; `0x7f02` is
a POSITION `[button inset, side]` (`0` right, `1` left); `0x7f03` is the
DPI-scaled corner radius; and `0x7f04` is title alignment (`0` left, `1`
center). The Ring 3 compositor reads them from `WINDOW/WP_CAPTION` and sends
them through `NOVA_WM_FRAME_METRICS_APPLY`. The kernel uses the same metrics
for frame layout and hit testing, so traffic light actions target their
painted locations. Themes without these properties retain the existing
32-pixel, right-button frame metrics.

WhiteSur artwork and the upstream MIT license are retained under
`assets/source`, `assets/generated`, and `LICENSES`. Attribution and the
pinned upstream revision are recorded in `references/whitesur.md`.

Standard push buttons use stretchable PNGs with fixed corners for the normal,
hover, pressed, disabled, and defaulted states. The default button uses Aqua's
blue accent background with centered white text. Checkbox and radio state
sprites include checked, mixed, hover, pressed, and disabled artwork. The other
control classes include Aqua light and dark state palettes for edit fields,
combo boxes, lists and selections, tabs, scrollbars, progress and track bars,
tooltips, headers, toolbars, tree views, and status bars.

Shadows and compositor translucency are not encoded into fixed bitmap
backgrounds; controls draw their borders, states, and selected colors through
the MSStyles renderer.
