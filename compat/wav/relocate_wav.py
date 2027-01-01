#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""External adapter for PIPA12344/z8-card-wav (card CUSTOM_SOUND WAV shutter).

Use an unmodified external checkout at build time (``--with-wav <path>``).
Register the menu tables, code, hook targets and optional Live Photo wrapper
with the normal build. The upstream code starts at 0x44F6C000. Shared menu
text at 0x4032E130 continues to the handler installed by this build.
"""
from __future__ import annotations

import binascii
import hashlib
import shutil
import struct
import sys
import tempfile
from pathlib import Path

from core.pipeline.ownership import Hook, SpanMap, WriteLedger
from core.pipeline.registry import load_registry
from core.pipeline.resources import load_resources

from .layout import EVENTS, ROWS, check_layout

BASE = 0x40160000
TEXT_HEAD_VA = 0x4032E130
TEXT_RESUME_VA = 0x4032E134
_banks = {b['name']: (int(b['lo'], 16), int(b['hi'], 16))
          for b in load_registry()['compat_adapters']['wav']['relocated_banks']}
WAV_TABLES, TABLES_LIMIT = _banks['wav_tables']
WAV_ENTRY, WAV_LIMIT = _banks['wav_adapter']


def _u32(buf: bytes | bytearray, off: int) -> int:
    return struct.unpack_from('<I', buf, off)[0]


def _branch_target(word: int, pc: int) -> int | None:
    if (word >> 26) not in (0x05, 0x25):
        return None
    imm = word & 0x03FFFFFF
    if imm & 0x02000000:
        imm -= 0x04000000
    return pc + imm * 4


def _encode_b(pc: int, target: int, link: bool = False) -> int:
    delta = target - pc
    if delta % 4 or not -(1 << 27) <= delta < (1 << 27):
        raise ValueError(f'branch out of range: {pc:#x} -> {target:#x}')
    return (0x94000000 if link else 0x14000000) | ((delta >> 2) & 0x03FFFFFF)


def _state() -> dict:
    state, = [d for d in load_resources()['dram'] if d['owner'] == 'compat:wav']
    return state


def check_live_disabled(main: bytes | bytearray) -> None:
    from . import livefix
    if (_u32(main, livefix.DONE_VA - BASE) != livefix.DONE_PROLOGUE
            or _u32(main, livefix.LIVE_BUFFER_SITE - BASE) !=
            _encode_b(livefix.LIVE_BUFFER_SITE, livefix.STOCK_BUFFER_TARGET, link=True)):
        raise ValueError('Inconsistent Live Photo hooks')


def live_functions(functions: list[tuple[str, int]], origins: SpanMap) -> dict[str, int]:
    """Select functions from the Live shutter source, even with same-name locals elsewhere."""
    result = {}
    for name, addr in functions:
        if name not in ('runtime', 'wanted', 'live_shutter_buffer'):
            continue
        parts = origins.overlapping(addr, addr + 4)
        if len(parts) != 1 or not (parts[0][0] <= addr and addr + 4 <= parts[0][1]):
            continue
        if parts[0][2] != 'modules/live-photo/src/audio/live_shutter_z8.c':
            continue
        if name in result:
            raise ValueError(f'Ambiguous Live Photo function {name}')
        result[name] = addr
    return result


def live_targets(symbols: dict[str, int], placed: SpanMap) -> dict[str, int]:
    """Resolve this build's Live helpers, including the two local functions."""
    targets = {}
    for name in ('runtime', 'wanted', 'live_shutter_buffer'):
        va = symbols.get(name, 0)
        parts = placed.overlapping(va, va + 4)
        if (va % 4 or not BASE <= va < WAV_TABLES or len(parts) != 1
                or not (parts[0][0] <= va and va + 4 <= parts[0][1])
                or parts[0][2] != 'module:live-photo' or va in targets.values()):
            raise ValueError(f'Expected a linked Live Photo function for {name}')
        targets[name] = va
    return targets


def apply_wav(main: bytes | bytearray, stock_eg: bytes, repo: Path, llvm_bin: str,
              *, live: dict[str, int] | None) -> tuple[bytes, dict]:
    """Run the external card-WAV builder on ``main`` and re-chain menu text.

    Apply card and callback guards to a temporary copy of the external checkout.
    Live descriptor substitution is included only when linked targets are supplied.
    Returns (grown_eg_with_crc, report).  ``main`` must be the current
    z8-extended MAIN (with its 0x4032E130 text hook installed).
    The raw report retains stack.stack's payload and module sizes and hashes.
    The build receipt prefixes these with upstream_ after final composition.
    """
    if not repo.is_dir() or not (repo / 'z8cardwav' / 'stack.py').is_file():
        raise ValueError('Expected the root of an external z8-card-wav checkout')
    llvm_bin = str(Path(llvm_bin).resolve())
    stock_main = stock_eg[:-2]
    live_handler = _branch_target(_u32(main, TEXT_HEAD_VA - BASE), TEXT_HEAD_VA)
    if live_handler is None or _u32(main, TEXT_HEAD_VA - BASE) >> 26 != 0x05:
        raise SystemExit('0x4032E130 is not a branch in this build')

    if live is None:
        check_live_disabled(main)
    base = bytearray(main)
    base[TEXT_HEAD_VA - BASE:TEXT_HEAD_VA - BASE + 4] = \
        stock_main[TEXT_HEAD_VA - BASE:TEXT_HEAD_VA - BASE + 4]
    base_eg = bytes(base) + binascii.crc_hqx(bytes(base), 0).to_bytes(2, 'big')

    work = Path(tempfile.mkdtemp(prefix='z8x-wav-'))
    build_repo = repo.resolve()
    saved_path = sys.path[:]
    def is_external(name):
        return name == 'z8cardwav' or name.startswith('z8cardwav.')
    saved_modules = {name: mod for name, mod in sys.modules.items() if is_external(name)}
    try:
        from . import livefix, safe_gate
        build_repo = work / 'cardwav-src'
        shutil.copytree(repo / 'z8cardwav', build_repo / 'z8cardwav',
                        ignore=shutil.ignore_patterns('__pycache__', '*.pyc'))
        livefix.patch_source(build_repo, live)
        for name in list(sys.modules):
            if is_external(name):
                del sys.modules[name]
        if str(build_repo) in sys.path:
            sys.path.remove(str(build_repo))
        sys.path.insert(0, str(build_repo))
        from z8cardwav import stack  # type: ignore  # external checkout
        keep = work / 'build'
        eg_out, report = stack.stack(stock_eg, base_eg, llvm=llvm_bin, keep=str(keep))
        # find the non-WAV label replay branch (after the disabled label word)
        symbols = {}
        for line in (keep / 'symbols.txt').read_text(encoding='utf-8').splitlines():
            parts = line.split()
            if len(parts) == 3:
                symbols[parts[2]] = int(parts[0], 16)
        label = symbols.get('mark2_discovery_label')
        if not label or not WAV_ENTRY <= label < BASE + len(eg_out) - 15:
            raise SystemExit('card-WAV mark2_discovery_label missing or outside payload')
        if _u32(eg_out, TEXT_HEAD_VA - BASE) != _encode_b(TEXT_HEAD_VA, label):
            raise SystemExit('card-WAV menu text hook does not reach the label')
        if binascii.crc_hqx(eg_out, 0):
            raise SystemExit('upstream card-WAV EG CRC mismatch')
        eg = bytearray(eg_out)
        patched = None
        for off in range(label - BASE, label - BASE + 0x40, 4):
            word = _u32(eg, off)
            if (word >> 26) == 0x05 and _branch_target(word, BASE + off) == TEXT_RESUME_VA:
                eg[off:off + 4] = struct.pack('<I', _encode_b(BASE + off, live_handler))
                patched = BASE + off
                break
        if patched is None:
            raise SystemExit('card-WAV label replay branch not found')

        # identity tail: upstream builder appends the base EG's identity
        expected_tail = base_eg[-2 - 13:-2]
        if bytes(eg[-2 - 13:-2]) != expected_tail:
            raise SystemExit('card-WAV identity tail mismatch')
        report = dict(report or {})
        if live is not None:
            report.update(livefix.apply_main_hooks(eg, symbols, live))
        report.update(safe_gate.install(eg, stock_main, symbols, live_handler, work, Path(llvm_bin), live))
        safe_gate.verify_entries(memoryview(eg)[:-2], live=live is not None)
        report.update({
            'layout': check_layout(memoryview(eg)[:-2], banks=_banks, state=_state(), before=main,
                                   record_layouts=(keep / 'record-layouts.txt').read_text(encoding='utf-8'),
                                   live=live is not None),
            'linked_symbols': symbols,
            'wav_label_va': hex(label),
            'z8x_text_head_restored': True,
            'z8x_text_chain_target': hex(live_handler),
            'z8x_chain_branch_va': hex(patched),
            'eg_before_bytes': len(main) + 2,
            'eg_after_bytes': len(eg),
            'live_fix_enabled': live is not None,
        })
        eg[-2:] = binascii.crc_hqx(memoryview(eg)[:-2], 0).to_bytes(2, 'big')
        return bytes(eg), report
    finally:
        sys.path[:] = saved_path
        for name in list(sys.modules):
            if is_external(name):
                del sys.modules[name]
        sys.modules.update(saved_modules)
        shutil.rmtree(work, ignore_errors=True)


def record_writes(ledger: WriteLedger, image: bytearray, report: dict) -> None:
    """Check writes to stock sites, the appended code and both shared callbacks."""
    from . import livefix

    owner = 'compat:wav'
    if not WAV_ENTRY + 13 < BASE + len(image) <= WAV_LIMIT:
        raise ValueError('Unexpected card-WAV payload size')
    resources = load_resources()
    if not report['live_fix_enabled']:
        check_live_disabled(ledger.last)
        check_live_disabled(image)
    state = _state()
    before, = struct.unpack_from('<Q', ledger.last, 0x401680E8 - BASE)
    after, = struct.unpack_from('<Q', image, 0x401680E8 - BASE)
    if (before + 0xA02AFB000, after + 0xA02AFB000) != (int(state['lo'], 16), int(state['hi'], 16)):
        raise ValueError('Startup BSS differs from the registered card-WAV state')
    if struct.unpack_from('<QQH6xH6xH', image, 0x44D36040 - BASE) != (ROWS, EVENTS, 5, 480, 480):
        raise ValueError('Unexpected card-WAV startup menu')
    guard_size = report['safe_guard_bytes']
    if (not 0 < guard_size < BASE + len(image) - 13 - WAV_ENTRY
            or hashlib.sha256(image[-13-guard_size:-13]).hexdigest() != report['safe_guard_sha256']):
        raise ValueError('Changed WAV guards')
    ledger.extend(owner, memoryview(image)[:TABLES_LIMIT - BASE], WAV_TABLES)
    ledger.extend(owner, image, WAV_ENTRY)
    symbols = report['linked_symbols']
    end = BASE + len(image) - 13  # final version trailer is data

    def handler(name: str) -> int:
        va = symbols.get(name, 0)
        if va % 4 or not WAV_ENTRY <= va < end:
            raise ValueError(f'Invalid card-WAV handler {name}')
        return va

    hooks = [Hook(int(h['va'], 16), h['handler'], handler(h['handler']), h['kind'])
             for h in resources['hooks'] if h['owner'] == owner
             and (report['live_fix_enabled'] or int(h['va'], 16) != livefix.DONE_VA)]
    ledger.hook_step(image, hooks, {h.name: owner for h in hooks}, beside=owner)
    label = handler('mark2_discovery_label')
    replay = int(report['z8x_chain_branch_va'], 16)
    if not label <= replay < min(label + 0x40, end - 3):
        raise ValueError('Invalid card-WAV menu continuation')
    ledger.gate(TEXT_HEAD_VA, label, replay + 4, resume=replay)
    jumps = report['safe_jumps']
    ledger.gate(TEXT_HEAD_VA, handler('guard_label'), jumps['wav_label'] + 4,
                resume=jumps['wav_label'])
    if not report['live_fix_enabled']:
        return
    buffer = handler('m2_live_buffer_gate')
    next_symbol = min((va for va in symbols.values() if va > buffer), default=end + 1)
    if next_symbol > end:
        raise ValueError('Missing end of Live buffer wrapper')
    ledger.gate(livefix.LIVE_BUFFER_SITE, buffer, next_symbol, indirect_tail=True)
    resume = jumps['wav_m2_live_buffer_gate']
    ledger.gate(livefix.LIVE_BUFFER_SITE, handler('guard_m2_live_buffer_gate'), resume + 4, resume=resume)


def stamp_grown_build_id(main_img: bytearray) -> int:
    """Recompute z8x Bootguard build id on a grown (card-WAV) MAIN."""
    from core.package.z8_package import BUILD_ID_OFF  # type: ignore
    h = hashlib.sha256()
    mv = memoryview(main_img)
    h.update(mv[:BUILD_ID_OFF])
    h.update(b'\x00\x00\x00\x00')
    h.update(mv[BUILD_ID_OFF + 4:])
    bid = struct.unpack_from('<I', h.digest(), 0)[0] | 0x01000000
    struct.pack_into('<I', main_img, BUILD_ID_OFF, bid)
    return bid


def pack_grown(base_pkg, eg: bytes, eg_name: str) -> bytes:
    """Pack a grown EG (length > 81,807,711) into a Z_8 package."""
    from core.package.z8_package import AUTH_APPEND, EG_NAME_RE, OUTER_FIELD as FIELD, xor_transform
    if not EG_NAME_RE.fullmatch(eg_name):
        raise ValueError('Invalid grown EG name')
    if binascii.crc_hqx(eg, 0) != 0:
        raise SystemExit('grown EG CRC-16 is not zero')
    if len(eg) <= len(base_pkg.eg):
        raise SystemExit('unexpected grown EG length')
    body = bytearray(base_pkg.body[:208])
    eg_idx = next(i for i, m in enumerate(base_pkg.modules) if m.name.startswith('eg2070_'))
    for i, m in enumerate(base_pkg.modules):
        data = eg if i == eg_idx else base_pkg.body[m.offset:m.offset + m.size]
        label = eg_name if i == eg_idx else m.name
        struct.pack_into('>16s4I', body, 48 + i * 32,
                         label.encode('ascii').ljust(16, b'\0'),
                         len(body), len(data), 0, 0)
        body.extend(data)
    body.extend(binascii.crc_hqx(body, 0).to_bytes(2, 'big'))
    body.extend(bytes(14))
    return hashlib.sha1(body + AUTH_APPEND).digest() + FIELD + xor_transform(bytes(body), base_pkg.tables)


def read_grown(base_pkg, packet: bytes, eg_name: str) -> bytes:
    """Independent check of a grown-EG package; returns the EG module."""
    from core.package.z8_package import AUTH_APPEND, OUTER_FIELD as FIELD, xor_transform  # type: ignore
    if packet[20:32] != FIELD:
        raise SystemExit('outer package field differs')
    body = xor_transform(packet[32:], base_pkg.tables)
    if body[:48] != base_pkg.body[:48]:
        raise SystemExit('package header differs')
    at = 208
    eg = None
    for i, m in enumerate(base_pkg.modules):
        label, start, size, r0, r1 = struct.unpack_from('>16s4I', body, 48 + i * 32)
        name = label.rstrip(b'\0').decode('ascii')
        if (start, r0, r1) != (at, 0, 0):
            raise SystemExit('module layout differs')
        data = body[start:start + size]
        if binascii.crc_hqx(data, 0) != 0:
            raise SystemExit('module CRC mismatch')
        if i == 2:
            if name != eg_name or len(data) <= len(base_pkg.eg):
                raise SystemExit('EG name differs')
            eg = data
        elif name != m.name or data != base_pkg.body[m.offset:m.offset + m.size]:
            raise SystemExit('non-EG module changed')
        at = start + size
    if at + 16 != len(body) or eg is None:
        raise SystemExit('package length differs')
    if body[-14:] != bytes(14) or binascii.crc_hqx(body[:-14], 0) != 0:
        raise SystemExit('package CRC mismatch')
    if hashlib.sha1(body + AUTH_APPEND).digest() != packet[:20]:
        raise SystemExit('package SHA-1 mismatch')
    return eg


def verify_grown_package(packet: bytes):
    """Validate the card-WAV layout with the existing strict package codec."""
    from core.package.z8_package import (
        BUILD_ID_OFF, CODE_VERSION_OFF, FIXED_MODULES, MAIN_BYTES, PACKAGE_BYTES,
        RUNTIME_ID_OFF, TRAILER_ID_OFF, Z8Package, eg_module_name, encode_public_version_words,
    )
    from . import livefix, safe_gate
    growth = len(packet) - PACKAGE_BYTES
    end = BASE + MAIN_BYTES + growth
    if not WAV_ENTRY + 13 < end <= WAV_LIMIT:
        raise ValueError('Unexpected card-WAV payload size')
    # Only EG can grow. Both following modules move by that exact amount.
    modules = tuple(
        (name, offset + (growth if i > 2 else 0), size + (growth if i == 2 else 0), sha)
        for i, (name, offset, size, sha) in enumerate(FIXED_MODULES)
    )
    pkg = Z8Package(packet, expected_modules=modules)
    main = pkg.main
    check_layout(main, banks=_banks, state=_state())
    safe_gate.verify_entries(main, live=_u32(main, livefix.DONE_VA - BASE) != livefix.DONE_PROLOGUE,
                             allow_legacy=True)
    ident = main[RUNTIME_ID_OFF:RUNTIME_ID_OFF + 8]
    version, tag = ident.decode('ascii').rsplit('.', 1)
    if (pkg.modules[2].name != eg_module_name(version, tag)
            or main[CODE_VERSION_OFF:CODE_VERSION_OFF + 12] != encode_public_version_words(version)
            or main[TRAILER_ID_OFF:TRAILER_ID_OFF + 8] != ident
            or main[-13:] != b'Ver.' + ident + b'\x00'):
        raise ValueError('Inconsistent card-WAV firmware identity')
    if stamp_grown_build_id(bytearray(main)) != _u32(main, BUILD_ID_OFF):
        raise ValueError('Incorrect card-WAV build ID')
    for hook in load_resources()['hooks']:
        if hook['owner'] != 'compat:wav' or int(hook['va'], 16) == livefix.DONE_VA:
            continue
        at = int(hook['va'], 16)
        off = at - BASE
        if hook['kind'] == 'PTR64':
            target = struct.unpack_from('<Q', main, off)[0]
        else:
            word = _u32(main, off)
            expected = {'B': 0x05, 'BL': 0x25}[hook['kind']]
            target = _branch_target(word, at) if word >> 26 == expected else None
        if target is None or target % 4 or not WAV_ENTRY <= target < end - 13:
            raise ValueError(f'Missing card-WAV handler at {at:#x}')
    # A regular-only build keeps both Live sites stock. Partial activation is invalid.
    if _u32(main, livefix.DONE_VA - BASE) == livefix.DONE_PROLOGUE:
        check_live_disabled(main)
        return pkg
    for site, opcode in ((livefix.DONE_VA, 0x05), (livefix.LIVE_BUFFER_SITE, 0x25)):
        word = _u32(main, site - BASE)
        if word >> 26 != opcode or not WAV_ENTRY <= _branch_target(word, site) < end - 13:
            raise ValueError(f'Missing card-WAV hook at {site:#x}')
    return pkg
