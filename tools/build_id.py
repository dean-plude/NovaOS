#!/usr/bin/env python3
"""Generate a patch version and build ID shared by NovaOS boot artifacts."""

import fcntl
from pathlib import Path
import re
import sys
import time


def replace_text(path, contents):
    temp = path.with_name(path.name + ".tmp")
    temp.write_text(contents, encoding="ascii")
    temp.replace(path)


def main():
    header, counter = map(Path, sys.argv[1:])
    lock = counter.with_name(counter.name + ".lock")
    with lock.open("a") as stream:
        fcntl.flock(stream, fcntl.LOCK_EX)
        patch = int(counter.read_text(encoding="ascii")) if counter.exists() else 8
        patch += 1
        version = f"0.1.{patch}"
        previous_id = 0
        if header.exists():
            match = re.search(r'^#define NOVA_BUILD_ID "(\d+)"$', header.read_text(), re.MULTILINE)
            if match:
                previous_id = int(match[1])
        build_id = max(time.time_ns(), previous_id + 1)
        replace_text(counter, f"{patch}\n")
        replace_text(header, f'#define NOVA_BUILD_VERSION "{version}"\n'
                             f'#define NOVA_BUILD_ID "{build_id}"\n')
        print(f"NovaOS boot build v{version} ({build_id})", flush=True)


if __name__ == "__main__":
    main()
