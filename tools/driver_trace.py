#!/usr/bin/env python3
"""Show unfinished and failed native driver operations from a NovaOS boot log."""

import argparse
from pathlib import Path
import re


RECORD = re.compile(
    r"\[DRVTRACE\] id=(\d+) (\S+) (\S+) (\S+) (begin|stage=|end status=)(.*)"
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--driver", help="match a driver image or service name, case insensitive")
    args = parser.parse_args()
    unfinished = {}
    failed = []
    count = 0
    with args.log.open(encoding="utf-8", errors="replace") as log:
        for line_num, line in enumerate(log, 1):
            match = RECORD.search(line)
            if not match:
                continue
            trace_id, component, name, operation, kind, value = match.groups()
            if args.driver and name.lower().removesuffix(".sys") != args.driver.lower().removesuffix(".sys"):
                continue
            count += 1
            label = f"{component} {name} {operation}"
            if kind == "end status=":
                status = re.match(r"0x([0-9a-fA-F]{8})\b", value)
                if status:
                    unfinished.pop(trace_id, None)
                    if int(status[1], 16) & 0x80000000:
                        failed.append((trace_id, label, value, line_num))
            else:
                detail = value.strip() if kind == "begin" else kind + value
                unfinished[trace_id] = (label, detail, line_num)
    if not count:
        print("No matching driver trace records.")
        return
    for trace_id, label, value, line_num in failed:
        print(f"line {line_num}, id {trace_id}: {label} returned {value}")
    for trace_id, (label, detail, line_num) in sorted(unfinished.items(), key=lambda item: item[1][2]):
        print(f"line {line_num}, id {trace_id}: {label} has no recorded end ({detail})")
    if not failed and not unfinished:
        print("All recorded operations completed without an error status.")


if __name__ == "__main__":
    main()
