# SPDX-License-Identifier: GPL-3.0-only
"""Offline V3.3C reference comparison. Inputs stay local. Python 3.9+."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import zlib


def require(value, why):
    if not value:
        raise ValueError(why)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def physical(layout):
    require(sha(layout) == "1673068407a82159cadaffe2ac37eac8636b64341d35c38e8b9698c384b0ed5f", "layout revision")
    text = layout.decode("utf-8")
    def numbers(name):
        table = text.split("sp_" + name + "[] SP_DATA = {")[1].split("}")[0]
        return [int(x) for x in re.findall(r"\d+", table)]
    gaps, offsets, groups = map(numbers, ("gaps", "offsets", "groups"))
    row = re.search(r"SP_LAYOUT\(754, ([^)]+)\)", text).group(1).split(", ")
    header, body, packed, end, first, count = map(int, row[2:8])
    require((header, body, packed) == (176, 1540550, 1506336), "layout dimensions")
    mask = bytearray(body)
    pos = 0
    for group in groups[first:first+count]:
        for gap in gaps[offsets[group]:offsets[group+1]]:
            pos += gap
            n = 512 if gap else 32
            mask[pos:pos+n] = bytes([1 if gap else 2]) * n
            pos += n
    require(pos == end and len(mask) == body and sum(bool(x) for x in mask) == packed, "physical mask")
    return mask


def active(table):
    rows = [tuple(map(int, r)) for r in re.findall(r"\{(\d+),\s*(\d+),\s*(\d+)\}", table)]
    raw = b"".join(struct.pack("<3H", *row) for row in rows)
    require(len(rows) == 1769 and sha(raw) == "7d6a5d53ab4832ce3d9425b9fe5ddbb2acf0d0a75eaeebdbff57d0ea2a8bdf20", "span revision")
    mask = b"".join((b"\1" * (2*a) + bytes(2*b)) * repeats for repeats, a, b in rows)
    require(len(mask) == 1540550 and sum(mask) == 1428744, "active mask")
    return mask, sha(raw)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("layout", "spans", "stock", "v33c", "legacy", "stable"):
        p.add_argument("--"+key, type=Path, required=True)
    args = p.parse_args()
    phys = physical(args.layout.read_bytes())
    live, digest = active(args.spans.read_text(encoding="ascii"))
    whole = args.stock.read_bytes()
    require(len(whole) == 1540736 and sha(whole) == "3962a9c1c2f2e0fb298cde36fa4254805d7d19495af88e732c33417c83db3c44", "stock")
    stock = whole[176:-10]
    source = args.v33c.read_bytes()
    if len(source) == len(stock)+64 and source[:4] == b"Z8M1":
        source = source[64:]
    require(sha(stock) == "66a34f2456804699256b3c9d79da3bb241e2d5b617877b18948c37bdd898d32d", "stock body")
    require(sha(source) == "60467b53e0e0d4c9001206962cb16581cb69cef99ca94d9efbadeea310573134", "V3.3C body")
    matrices = biases = missed = fixed_diff = stock_extra = source_extra = 0
    rebuilt = bytearray(stock)
    weights = bytearray()
    params = bytearray()
    for i, (block, used) in enumerate(zip(phys, live)):
        if block:
            weights.append(source[i])
        if used:
            missed += int(not block)
            rebuilt[i] = source[i]
            params.append(source[i])
        else:
            fixed_diff += int(source[i] != stock[i])
            if block:
                matrices += int(block == 1)
                biases += int(block == 2)
                stock_extra += int(stock[i] != 0)
                source_extra += int(source[i] != 0)
    require((matrices, biases, missed, fixed_diff, stock_extra, source_extra) == (77568, 24, 0, 0, 0, 0), "coverage")
    require(rebuilt == source, "reconstruction")
    require(all((x & 0x7c00) != 0x7c00 and not 0 < (x & 0x7fff) < 0x400
                for x, in struct.iter_unpack("<H", params)), "FP16 values")
    old, new = args.legacy.read_bytes(), args.stable.read_bytes()
    require(sha(old) == "492e51b46e02c2da121887dccc7a0f394f8a7592ec425fd05c826932c697f6fc", "legacy fixture")
    require(old[256:] == weights == new[256:], "physical stream")
    expected = bytearray(old)
    struct.pack_into("<I", expected, 16, zlib.crc32(b"ye602a.furrykon"))
    struct.pack_into("<I", expected, 252, zlib.crc32(expected[:252]))
    require(new == expected, "unexpected migration changes")
    result = dict(template="pcnnp754-v1", scope="offline V3.3C fixture only",
                  spans_le16_sha256=digest, body_bytes=len(live), physical_bytes=len(weights),
                  active_bytes=len(params), fixed_bytes=len(live)-len(params),
                  extra_matrix_bytes=matrices, extra_bias_bytes=biases,
                  active_bytes_missing=missed, stock_extra_nonzero=stock_extra,
                  v33c_extra_nonzero=source_extra, fixed_differences=fixed_diff,
                  active_only_rebuild_matches=True, stock_body_sha256=sha(stock),
                  v33c_body_sha256=sha(source), active_sha256=sha(params),
                  physical_sha256=sha(weights), full_v33c_sha256=sha(whole[:176]+rebuilt+whole[-10:]),
                  legacy_zsp2_sha256=sha(old), stable_zsp2_sha256=sha(new))
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
