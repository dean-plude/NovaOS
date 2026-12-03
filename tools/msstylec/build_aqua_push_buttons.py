#!/usr/bin/env python3
"""Generate nine-slice WhiteSur push-button backgrounds for Aqua."""
import subprocess
from pathlib import Path


PALETTES = {
    "light": {
        "normal": ("#ffffff", "#fafafa", "#cccccc", 0.18),
        "hover": ("#ffffff", "#f0f0f0", "#bcbcbc", 0.22),
        "pressed": ("#e0e0e0", "#eaeaea", "#aaaaaa", 0.05),
        "disabled": ("#f5f5f5", "#f5f5f5", "#dedede", 0),
        "defaulted": ("#3f8df7", "#0860f2", "#0754d1", 0.22),
    },
    "dark": {
        "normal": ("#6b6b6b", "#606060", "#454545", 0.28),
        "hover": ("#7b7b7b", "#707070", "#484848", 0.30),
        "pressed": ("#505050", "#5a5a5a", "#393939", 0.08),
        "disabled": ("#505050", "#505050", "#414141", 0),
        "defaulted": ("#4b91f5", "#1768e8", "#1059ce", 0.24),
    },
}


def main():
    assets = Path(__file__).resolve().parents[2] / "themes/aqua/assets/generated"
    assets.mkdir(parents=True, exist_ok=True)
    for palette, states in PALETTES.items():
        for state, (top, bottom, border, shadow) in states.items():
            # Keep all curved edges and the shadow inside the 8 px slices.
            svg = f"""<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24">
  <defs><linearGradient id="face" x2="0" y2="100%">
    <stop stop-color="{top}"/><stop offset="1" stop-color="{bottom}"/>
  </linearGradient></defs>
  <rect x="1" y="3" width="22" height="20" rx="6" fill="#000" opacity="{shadow}"/>
  <rect x="1.5" y="1.5" width="21" height="20" rx="5.5"
        fill="url(#face)" stroke="{border}"/>
</svg>"""
            output = assets / f"push-{palette}-{state}.png"
            subprocess.run(["rsvg-convert", "-o", str(output)], input=svg.encode(), check=True)


if __name__ == "__main__":
    main()
