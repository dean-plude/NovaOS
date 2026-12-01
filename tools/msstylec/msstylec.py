#!/usr/bin/env python3
"""Build the LuceOS resource-only PACKTHEM_VERSION=4 MSStyles profile."""
import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path


def align(n, a):
    return (n + a - 1) & ~(a - 1)


def u16s(s):
    return s.encode("utf-16le") + b"\0\0"


def prop_record(p):
    kind = p["type"]
    types = {"enum": 200, "string": 201, "int": 202, "bool": 203,
             "color": 204, "margins": 205, "filename": 206, "size": 207,
             "position": 208, "rect": 209, "font": 210, "intlist": 211,
             "diskstream": 213, "stream": 214}
    if kind not in types:
        raise ValueError(f"unsupported property type: {kind}")
    value = p["value"]
    rid = 0
    if kind in ("int", "bool", "enum", "color", "size"):
        payload = struct.pack("<I", int(value, 0) if isinstance(value, str) else int(value))
    elif kind in ("margins", "rect"):
        payload = struct.pack("<4i", *value)
    elif kind == "position":
        payload = struct.pack("<2i", *value)
    elif kind in ("string", "filename"):
        payload = u16s(value)
    elif kind in ("stream", "diskstream"):
        rid, payload = int(value["resource"]), b""
    else:
        raise ValueError(f"{kind} payload encoding is not implemented")
    return struct.pack("<8I", int(p["property"]), types[kind], int(p["class"]),
                       int(p.get("part", 0)), int(p.get("state", 0)), rid, 0,
                       len(payload)) + payload + bytes(-len(payload) % 8)


ACCENT_NAMES = ("default", "blue", "purple", "pink", "red", "orange", "yellow", "green", "graphite")


def encode_source(src, mode=None, accent="default", source_dir=Path(".")):
    if src.get("format") != "luceos-msstyles-source-v1":
        raise ValueError("format must be luceos-msstyles-source-v1")
    classes = src["classes"]
    accent_tokens = src.get("tokens", {}).get("accent", {})
    if accent_tokens and accent not in accent_tokens:
        raise ValueError(f"missing accent token {accent!r}")
    accent_value = None
    if accent_tokens:
        hexcolor = accent_tokens[accent].lstrip("#")
        if len(hexcolor) != 6:
            raise ValueError("accent tokens must use #RRGGBB")
        r, g, b = (int(hexcolor[i:i + 2], 16) for i in (0, 2, 4))
        accent_value = f"0x00{b:02x}{g:02x}{r:02x}"
    if len(classes) < 2 or classes[0].lower() != "documentation" or classes[1].lower() != "globals":
        raise ValueError("classes must begin with documentation and globals")
    cmap = b"".join((c.encode("utf-16le") + b"\0\0").ljust(align(len(c.encode("utf-16le") + b"\0\0"), 8), b"\0") for c in classes)
    bases = src.get("bases", [-1] * (len(classes) - 2))
    if len(bases) != len(classes) - 2:
        raise ValueError("bases must cover classes after documentation/globals")
    bcmap = struct.pack("<I", len(bases)) + b"".join(struct.pack("<i", int(b)) for b in bases)
    variants = src["variants"]
    vmap, resources, variant_names = bytearray(), {}, set()
    for v in variants:
        if mode and mode.lower() not in v["name"].lower():
            continue
        name, size, color = v["name"], v.get("size", "NormalSize"), v.get("color", "NormalColor")
        if name in variant_names: raise ValueError("duplicate variant name")
        variant_names.add(name)
        for s in (name, size, color):
            data = struct.pack("<I", len(s) + 1) + u16s(s)
            vmap.extend(data + bytes(-len(data) % 4))
        properties = json.loads(json.dumps(v.get("properties", [])))
        for p in properties:
            if p.get("value") == "$accent":
                if accent_value is None: raise ValueError("$accent used without a source accent token palette")
                p["value"] = accent_value
        records = [prop_record(p) for p in properties]
        keys = [(int(p["class"]), int(p.get("part", 0)), int(p.get("state", 0)), int(p["property"])) for p in properties]
        if keys != sorted(keys) or len(keys) != len(set(keys)):
            raise ValueError(f"{name}: properties must be unique and sorted by class/part/state/property")
        resources.setdefault("VARIANT", {})[name] = b"".join(records)
    if not variant_names:
        raise ValueError(f"no source variant matched {mode!r}")
    resources.update({"CMAP": {"CMAP": cmap}, "BCMAP": {"BCMAP": bcmap},
                      "VMAP": {"VMAP": bytes(vmap)},
                      "PACKTHEM_VERSION": {1: struct.pack("<H", 4)}})
    for asset in src.get("assets", []):
        asset_path = Path(asset["path"])
        data = (asset_path if asset_path.is_absolute() else source_dir / asset_path).read_bytes()
        resources.setdefault(asset.get("kind", "IMAGE"), {})[int(asset["id"])] = data
    # Named resources are emitted in the PE's resource directory; numeric asset IDs remain numeric.
    tree = bytearray()
    def append(data, a=4):
        tree.extend(bytes(-len(tree) % a)); off = len(tree); tree.extend(data); return off
    def directory(entries, depth):
        keys = sorted(entries, key=lambda x: (not isinstance(x, str), x.casefold() if isinstance(x, str) else x))
        named = sum(isinstance(k, str) for k in keys)
        off = append(struct.pack("<IIHHHH", 0, 0, 0, 0, named, len(keys)-named)+bytes(8*len(keys)))
        for i,k in enumerate(keys):
            key = 0x80000000 | append(struct.pack("<H", len(k))+k.encode("utf-16le"), 2) if isinstance(k,str) else k
            child = 0x80000000 | directory(entries[k], depth+1) if depth < 2 else append(struct.pack("<4I", 0, len(entries[k]), 0, 0))
            if depth == 2:
                payload_off = append(entries[k]); struct.pack_into("<I", tree, child, 0x1000 + payload_off)
            struct.pack_into("<II", tree, off+16+8*i, key, child)
        return off
    # Resource type IDs are sorted before named resource types by PE convention.
    root = {name: {rid: {0: payload} for rid, payload in entries.items()}
            for name, entries in resources.items()}
    directory(root, 0)
    headers = bytearray(0x200)
    headers[:2] = b"MZ"; struct.pack_into("<I", headers, 0x3c, 0x80)
    optional_size, section_start = 240, 0x200
    struct.pack_into("<4sHHIIIHH", headers, 0x80, b"PE\0\0", 0x8664, 1, 0, 0, 0, optional_size, 0x2022)
    opt=0x98; struct.pack_into("<H", headers, opt, 0x20b)
    struct.pack_into("<I", headers, opt+108, 16); struct.pack_into("<II", headers, opt+112+16, 0x1000, len(tree))
    sec=opt+optional_size; struct.pack_into("<8sIIII", headers, sec, b".rsrc", len(tree), 0x1000, align(len(tree),0x200), section_start)
    headers.extend(tree); headers.extend(bytes(-len(headers)%0x200))
    struct.pack_into("<I", headers, opt+56, 0x1000+align(len(tree),0x1000))
    struct.pack_into("<I", headers, sec+16, len(headers)-section_start)
    return bytes(headers)


def main():
    ap=argparse.ArgumentParser(prog="msstylec"); sub=ap.add_subparsers(dest="cmd",required=True)
    for cmd in ("build","validate","preview"):
        p=sub.add_parser(cmd); p.add_argument("source"); p.add_argument("-o","--output")
        if cmd == "build":
            p.add_argument("--variant", choices=("light", "dark")); p.add_argument("--accent", choices=ACCENT_NAMES, default="default")
    for cmd in ("inspect","coverage","extract"):
        p=sub.add_parser(cmd); p.add_argument("file"); p.add_argument("-o","--output")
    a=ap.parse_args()
    try:
        if a.cmd in ("build","validate","preview"):
            source=Path(a.source); src=json.loads(source.read_text()); binary=encode_source(src, getattr(a,"variant",None), getattr(a,"accent","default"), source.parent)
            if a.cmd=="build":
                if not a.output: raise ValueError("build requires -o output.msstyles")
                Path(a.output).write_bytes(binary); print(f"wrote {a.output} ({len(binary)} bytes, sha256={hashlib.sha256(binary).hexdigest()})")
            elif a.cmd=="preview": raise ValueError("preview requires the LuceOS runtime gallery; not implemented")
            else: print(f"valid source: {len(src['classes'])} classes, {len(src['variants'])} variants; serialized PE size {len(binary)}")
        elif a.cmd=="inspect": raise ValueError("use msstyleinfo for validated inspection: msstyleinfo file.msstyles")
        elif a.cmd=="coverage": raise ValueError("coverage requires the class/part/state support manifest; not implemented")
        else: raise ValueError("extract is not implemented")
    except (OSError, ValueError, KeyError, TypeError, struct.error) as e:
        print(f"msstylec: {e}",file=sys.stderr); return 2
    return 0
if __name__=="__main__": raise SystemExit(main())
