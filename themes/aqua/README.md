# Aqua Visual Style

This directory is the source of the initial Aqua MSStyles fixture. The binary
`Aqua.msstyles` is generated from `theme.json`; do not edit the binary by hand.

```sh
python3 tools/msstylec/msstylec.py build themes/aqua/theme.json -o themes/aqua/Aqua.msstyles
python3 tools/msstylec/msstylec.py inspect themes/aqua/Aqua.msstyles
```

This artifact proves the compiler output is accepted by the current LuceOS
theme model. It currently defines only the `BUTTON` class with three text-color
states in Light and Dark. It is not installable through Settings and is not a
complete or visually verified WhiteSur adaptation. The pinned upstream design
token notes and license attribution are in `references/whitesur.md`.
