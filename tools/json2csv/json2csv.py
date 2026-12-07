#!/usr/bin/env python3
"""Convert an array of JSON row objects into the CSV layout a csv2bin manifest declares.

Usage: json2csv.py MANIFEST IN.json OUT.csv

Column names and order come from the manifest (first field of each line). Every
JSON object must carry exactly the manifest's columns; values are strings or
integers. The JSON file is either the array itself or an object with a "rows"
array. Row order becomes NARC member order, so rows must stay in place.
"""
import json
import sys


def columns(manifest_path):
    cols = []
    for line in open(manifest_path, encoding="utf-8"):
        line = line.strip()
        if not line:
            raise SystemExit(f"{manifest_path}: blank line (csv2bin cannot read this manifest)")
        cols.append(line.split(":")[0])
    return cols


def cell(value):
    if isinstance(value, bool):
        return "1" if value else "0"
    if isinstance(value, int) or isinstance(value, str):
        return str(value)
    raise SystemExit(f"unsupported cell value: {value!r}")


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    manifest_path, in_path, out_path = sys.argv[1:4]
    cols = columns(manifest_path)
    data = json.load(open(in_path, encoding="utf-8"))
    rows = data["rows"] if isinstance(data, dict) else data
    with open(out_path, "w", newline="\n") as out:
        out.write(",".join(cols) + "\n")
        for i, row in enumerate(rows, 1):
            missing = [c for c in cols if c not in row]
            extra = sorted(set(row) - set(cols))
            if missing or extra:
                raise SystemExit(f"{in_path}: row {i}: missing columns {missing}, unknown columns {extra}")
            out.write(",".join(cell(row[c]) for c in cols) + "\n")


main()
