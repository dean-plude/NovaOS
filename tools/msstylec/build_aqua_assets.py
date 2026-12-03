#!/usr/bin/env python3
"""Rasterize the pinned WhiteSur traffic-light SVG groups for MSStyles."""
import argparse
import copy
import re
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

SVG = "http://www.w3.org/2000/svg"
ET.register_namespace("", SVG)
ET.register_namespace("inkscape", "http://www.inkscape.org/namespaces/inkscape")
ET.register_namespace("sodipodi", "http://sodipodi.sourceforge.net/DTD/sodipodi-0.dtd")


def translation(value):
    match = re.fullmatch(r"\s*translate\(\s*([-+0-9.eE]+)(?:[, ]+([-+0-9.eE]+))?\s*\)\s*", value or "")
    if not match:
        raise ValueError(f"unsupported transform in WhiteSur source: {value!r}")
    return float(match.group(1)), float(match.group(2) or 0)


def render_group(source, layer, group, destination, renderer):
    x0, y0 = translation(layer.get("transform"))
    gx, gy = translation(group.get("transform"))
    rect = next((node for node in group.iter() if node.tag == f"{{{SVG}}}rect"), None)
    if rect is None:
        raise ValueError(f"{group.get('id')} has no export bounds")
    x, y = float(rect.get("x")), float(rect.get("y"))
    width, height = float(rect.get("width")), float(rect.get("height"))
    root = ET.Element(f"{{{SVG}}}svg", {
        "width": str(int(width)), "height": str(int(height)),
        "viewBox": f"{x0 + gx + x:g} {y0 + gy + y:g} {width:g} {height:g}",
        "version": "1.1",
    })
    defs = source.find(f"{{{SVG}}}defs")
    if defs is not None:
        root.append(copy.deepcopy(defs))
    parent = ET.SubElement(root, f"{{{SVG}}}g", {"transform": layer.get("transform", "")})
    parent.append(copy.deepcopy(group))
    cropped = destination.with_suffix(".svg")
    cropped.write_bytes(ET.tostring(root, encoding="utf-8", xml_declaration=True))
    subprocess.run([renderer, str(cropped), "-o", str(destination)], check=True)
    cropped.unlink()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, default=Path("themes/aqua/assets/source/windows-assets.svg"))
    parser.add_argument("--output", type=Path, default=Path("themes/aqua/assets/generated"))
    parser.add_argument("--renderer", default="rsvg-convert")
    args = parser.parse_args()
    tree = ET.parse(args.source)
    root = tree.getroot()
    layer = root.find(f".//{{{SVG}}}g[@id='layer1']")
    if layer is None: raise ValueError("WhiteSur SVG is missing layer1")
    groups = {node.get("id"): node for node in layer if node.get("id")}
    args.output.mkdir(parents=True, exist_ok=True)
    controls = ("close", "minimize", "maximize", "restore")
    states = ("normal", "hover", "pressed", "inactive", "inactive-hover")
    ids = {"normal": "", "hover": "-hover", "pressed": "-active",
           "inactive": "-backdrop", "inactive-hover": "-backdrop-hover"}
    for palette in ("light", "dark"):
        suffix = "-dark" if palette == "dark" else ""
        for control in controls:
            for state in states:
                ident = f"titlebutton-{control}{ids[state]}{suffix}"
                group = groups.get(ident)
                if group is None:
                    # The restore control has no idle-backdrop-hover artwork;
                    # WhiteSur's disabled/backdrop rendering is the closest source state.
                    if control == "restore" and state == "inactive-hover":
                        ident = f"titlebutton-restore-backdrop{suffix}"
                        group = groups.get(ident)
                if group is None:
                    raise ValueError(f"WhiteSur source is missing {ident}")
                out = args.output / f"caption-{palette}-{control}-{state}.png"
                render_group(root, layer, group, out, args.renderer)
    print(f"rendered 40 titlebutton source assets into {args.output}")


if __name__ == "__main__":
    main()
