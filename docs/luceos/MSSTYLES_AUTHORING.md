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
python3 tools/msstylec/msstylec.py build themes/aqua/theme.json --variant dark --accent blue -o build/aqua-dark-blue.msstyles
python3 tools/msstylec/msstylec.py inspect build/aqua.msstyles
python3 tools/msstylec/msstylec.py coverage build/aqua.msstyles -o build/aqua-coverage.csv
python3 tools/msstylec/msstylec.py extract build/aqua.msstyles -o build/aqua-extracted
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

The compiler deliberately errors on unimplemented source constructs. `inspect`
delegates to the existing `msstyleinfo` reader (building it temporarily with
the host C compiler when needed). `coverage` emits in-file property rows only;
it does not claim renderer or test support. `extract` writes deterministic
resource leaf files and a manifest for format analysis. `preview` still needs
the runtime gallery.
Image decoding, SVG rasterization,
expression evaluation, generated accent variants, nine-slice validation, and
the extension metrics for window decorations are not implemented in this
initial compiler.

## Aqua status and attribution

`themes/aqua/theme.json` is a small compiler fixture, not a complete WhiteSur
port. The current theme model can read its minimal button text-color
properties. It does not yet contain WhiteSur upstream source assets or claim
visual fidelity. WhiteSur is MIT-licensed; see the pinned-source notes in
`themes/aqua/references/whitesur.md`. No Apple or Microsoft artwork is included.

Current scope is intentionally explicit: there is no complete USER32/COMCTL32
class inventory, control gallery, GTK comparison, compositor titlebar/hit-test
integration, system installation, DPI matrix, performance measurement, or
QEMU visual run in this deliverable. These require additional engine and app
work; this compiler is the first narrow end-to-end serialization step.
