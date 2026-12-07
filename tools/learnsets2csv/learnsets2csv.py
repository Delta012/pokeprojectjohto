#!/usr/bin/env python3
"""Convert learnsets.json into the CSV layout a csv2bin manifest declares.

Usage: learnsets2csv.py MANIFEST learnsets.json OUT.csv INCLUDE_DIR

Input shape:
    {"learnsets": [{"species": "SPECIES_BULBASAUR", "moves": [["MOVE_TACKLE", 1], ...]}, ...]}

The manifest must declare a "species" skip column followed by an even number of
waza/level pair columns. The species constant names its NARC member index
(resolved from the header file the manifest's species column names, under
INCLUDE_DIR); species absent from the JSON become empty learnsets. Each entry
pair is emitted in order, then the 511,127 sentinel pair, then zero pairs.
"""
import json
import re
import sys


def read_manifest(path):
    cols = []
    specs = {}
    for line in open(path, encoding="utf-8"):
        line = line.strip()
        if not line:
            raise SystemExit(f"{path}: blank line (csv2bin cannot read this manifest)")
        parts = line.split(":")
        cols.append(parts[0])
        specs[parts[0]] = parts
    return cols, specs


def main():
    if len(sys.argv) != 5:
        raise SystemExit(__doc__)
    manifest_path, in_path, out_path, include_dir = sys.argv[1:5]
    cols, specs = read_manifest(manifest_path)
    if cols[0] != "species" or (len(cols) - 1) % 2 != 0:
        raise SystemExit(f"{manifest_path}: expected 'species' first and whole u16 pair columns after it")
    header = specs["species"][2]
    prefix = specs["species"][3] if len(specs["species"]) > 3 else ""
    if specs["species"][1] != "skip" or not header or not prefix:
        raise SystemExit(f"{manifest_path}: species column must be skip:<header>:<PREFIX> ")
    species = {}
    for line in open(f"{include_dir}/{header}", encoding="utf-8"):
        m = re.match(r"#define\s+(\w+)\s+(\d+)\s*$", line)
        if m and m.group(1).startswith(prefix):
            species.setdefault(int(m.group(2)), m.group(1))
    index = {name: idx for idx, name in species.items()}

    data = json.load(open(in_path, encoding="utf-8"))
    entries = data["learnsets"] if isinstance(data, dict) else data
    max_moves = (len(cols) - 1) // 2 - 1
    learnsets = {}
    for entry in entries:
        name = entry["species"]
        if name not in index:
            raise SystemExit(f"{in_path}: unknown species constant {name!r}")
        idx = index[name]
        if idx in learnsets:
            raise SystemExit(f"{in_path}: duplicate species {name}")
        moves = [tuple(m) for m in entry["moves"]]
        if len(moves) > max_moves:
            raise SystemExit(f"{in_path}: {name} has {len(moves)} moves, capacity is {max_moves}")
        for move, level in moves:
            if not isinstance(move, str) or not isinstance(level, int) or not 0 <= level <= 127:
                raise SystemExit(f"{in_path}: {name} entry {(move, level)!r}: expected [MOVE_NAME, 0..127]")
        learnsets[idx] = moves

    with open(out_path, "w", newline="\n") as out:
        out.write(",".join(cols) + "\n")
        for idx in range(len(species)):
            moves = learnsets.get(idx, [])
            cells = [species[idx]]
            for k in range(max_moves + 1):
                if k < len(moves):
                    cells.extend([moves[k][0], str(moves[k][1])])
                elif k == len(moves):
                    cells.extend(["511", "127"])
                else:
                    cells.extend(["0", "0"])
            out.write(",".join(cells) + "\n")


main()
