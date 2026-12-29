# SPDX-License-Identifier: GPL-3.0-only
"""Offline BIRDFIND check: extract the 744 parameters, rebuild from stock, compare.
Inputs stay local. BIRDFIND.BIN and BIRDEXAM.BIN are in YCX81/expeed7-models. Python 3.9+."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def require(value, why):
    if not value:
        raise ValueError(why)


def spans(text, model):
    def numbers(name):
        return [int(x) for x in re.findall(r"\d+", text.split("sp_"+name+"[] SP_DATA = {")[1].split("}")[0])]
    gaps, offsets, groups = map(numbers, ("gaps", "offsets", "groups"))
    row = re.search(r"SP_LAYOUT\(%d, ([^)]+)\)" % model, text).group(1).split(", ")
    header, body, packed, end, first, count = map(int, row[2:8])
    pos = 0
    out = []
    for group in groups[first:first+count]:
        for gap in gaps[offsets[group]:offsets[group+1]]:
            pos += gap
            n = 512 if gap else 32
            out.append((pos, n))
            pos += n
    require(pos == end and sum(n for _, n in out) == packed, "layout")
    return header, body, packed, row[8].strip('"'), out


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("layout", "stock", "finder", "examiner"):
        p.add_argument("--"+key, type=Path, required=True)
    a = p.parse_args()
    sha = lambda d: hashlib.sha256(d).hexdigest()
    header, body, packed, digest, where = spans(a.layout.read_text(encoding="utf-8"), 744)
    whole, finder, examiner = a.stock.read_bytes(), a.finder.read_bytes(), a.examiner.read_bytes()
    require(sha(whole) == digest, "stock 744")
    require(finder[:4] == b"Z8M1" and len(finder) == body+64, "finder container")
    require(examiner[:4] == b"BC2U", "examiner container")
    payload = finder[64:]
    rebuilt = bytearray(whole[header:header+body])
    for at, n in where:
        rebuilt[at:at+n] = payload[at:at+n]
    diff = sum(x != y for x, y in zip(rebuilt, payload))
    require(diff == 0, "finder changes bytes outside the parameters")
    print(json.dumps(dict(
        scope="reference assets, no inference or pairing claim",
        models=[dict(file="BIRDFIND.BIN", bytes=len(finder), format="Z8M1", sha256=sha(finder)),
                dict(file="BIRDEXAM.BIN", bytes=len(examiner), format="BC2U", sha256=sha(examiner))],
        finder_physical_bytes=packed, finder_payload_diff=diff), indent=2))


if __name__ == "__main__":
    main()
