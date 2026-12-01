#!/usr/bin/env python3
"""Generate Aqua checkbox and radio state sprites used by the BUTTON class."""
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "themes/aqua/assets/generated"
PALETTES = {
    "light": {"face":"#ffffff", "line":"#aeb4bd", "hot":"#0860f2", "disabled":"#e9ebef", "mark":"#0860f2"},
    "dark": {"face":"#292a2d", "line":"#777b82", "hot":"#5b9aff", "disabled":"#383a3f", "mark":"#5b9aff"},
}

def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for palette, c in PALETTES.items():
        for control in ("checkbox", "radio"):
            for state in range(1, 13):
                disabled = state in (4, 8, 12)
                pressed = state in (3, 7, 11)
                checked = state in (5, 6, 7, 8, 9, 10, 11, 12)
                hot = state in (2, 6, 10)
                face = c["disabled"] if disabled else "#e8f1ff" if pressed else c["face"]
                line = c["hot"] if hot or pressed or (checked and not disabled) else c["line"]
                if control == "checkbox":
                    shape = f'<rect x="1.5" y="1.5" width="13" height="13" rx="3" fill="{face}" stroke="{line}"/>'
                    mark = (f'<path d="M4 8l2.4 2.4L12 5" fill="none" stroke="{c["line"] if disabled else c["mark"]}" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"/>' if checked and state not in (9,10,11,12) else
                            f'<rect x="4" y="6.4" width="8" height="3.2" rx="1" fill="{c["line"] if disabled else c["mark"]}"/>' if checked else "")
                else:
                    shape = f'<circle cx="8" cy="8" r="6.5" fill="{face}" stroke="{line}"/>'
                    mark = f'<circle cx="8" cy="8" r="3.2" fill="{c["line"] if disabled else c["mark"]}"/>' if checked else ""
                svg = f'<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16">{shape}{mark}</svg>'
                subprocess.run(["rsvg-convert", "-o", str(OUT / f"{control}-{palette}-{state}.png")], input=svg.encode(), check=True)

if __name__ == "__main__": main()
