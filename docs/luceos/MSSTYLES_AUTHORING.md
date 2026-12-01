# LuceOS MSStyles authoring (profile v1)

`tools/msstylec/msstylec.py` is a dependency-free host compiler for the
resource-only `PACKTHEM_VERSION=4` profile currently accepted by
`userland/uxtheme`. It emits a PE32+ resource container, not executable code.
The JSON source is a versioned authoring format and is never renamed to
`.msstyles`.

## Commands

```sh
python3 tools/msstylec/msstylec.py validate themes/aqua/theme.json
python3 tools/msstylec/msstylec.py build themes/aqua/theme.json -o build/aqua.msstyles
make -C tools/msstyleinfo
build/msstyleinfo -v build/aqua.msstyles
python3 tools/msstylec/msstylec.py build themes/sample/theme.json -o build/copper.msstyles
```

The compiler supports class names and inheritance indices, named size/color
variants, and typed inline scalar/string/margin/position/rect properties. The
`class` field is the CMAP index; the source currently requires `documentation`
and `globals` in slots zero and one. Property entries must be sorted by class,
part, state, property, as required by the reader. Each asset entry has `kind`,
`id`, and `path`; binary assets are embedded under IMAGE or STREAM.

The compiler deliberately errors on unimplemented source constructs. In
particular, `preview`, `extract`, and a full class/part/state `coverage` report
need facilities that do not yet exist in the engine/tool. `inspect` delegates
to the existing `msstyleinfo` binary. Image decoding, SVG rasterization,
expression evaluation, generated accent variants, nine-slice validation, and
the extension metrics for window decorations are not implemented in this
initial compiler.

## Aqua status and attribution

`themes/aqua/theme.json` is a small compiler fixture, not a complete WhiteSur
port. The current theme model can read its minimal button properties. It does
not yet contain WhiteSur upstream source assets or claim visual fidelity. The
WhiteSur GTK Theme is GPL-3.0; any ported code/assets need compatible
redistribution and attribution. Before importing upstream material, pin and
record an upstream commit and retain its license/notices. No Apple or Microsoft
artwork is included here.

Current scope is intentionally explicit: there is no complete USER32/COMCTL32
class inventory, control gallery, GTK comparison, compositor titlebar/hit-test
integration, system installation, DPI matrix, performance measurement, or
QEMU visual run in this deliverable. These require additional engine and app
work; this compiler is the first narrow end-to-end serialization step.
