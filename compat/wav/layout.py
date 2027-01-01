# SPDX-License-Identifier: GPL-3.0-only
"""Read-only checks for the C3.11 card WAV image and Clang record layouts."""
from __future__ import annotations

import re
import struct

BASE = 0x40160000
TRAILER = 0x44F64950
TAIL_BYTES = 13
STOCK_END = TRAILER + TAIL_BYTES

# The native zero-fill count precedes a 16 KiB aligned translation table.
BSS_BASE = 0xA02AFB000
BSS_SIZE_SITE = 0x401680E8
STATE = 0xA04B89000
PICKER = STATE + 1536
STATE_END = STATE + 8192
PROBED = STATE_END - 4
RX_MAP = 0x44F16050
RO_MAP = 0x44F16110
RO_START = 0x44F20000

MENU = 0x44D36040
ROWS = 0x43D64D94
EVENTS = 0x43D64E70
CLASSES = 0x4320A3CC
CLASS_SITE = 0x403EE460
ROW_BYTES = 44
NATIVE_ROWS = 5
FILE_ROWS = 20
CLASS_BYTES = 0xC40
LOAD_LABEL = 0xC54
# The Load command and the 20 file labels must fit the expanded classifier.
CLASS_EXTENSION = LOAD_LABEL + 1 + FILE_ROWS - CLASS_BYTES


def _align(n: int, alignment: int) -> int:
    return (n + alignment - 1) & -alignment


def _expect(actual, expected, what: str) -> None:
    if actual != expected:
        raise ValueError(f'Unexpected card-WAV {what}')


def _record(text: str, name: str, capacity: int) -> tuple[int, str]:
    # One complete top-level definition, not a nested field of another struct.
    header = re.compile(rf'^[ \t]*0\s*\| struct {name}[ \t]*$', re.M)
    matches = [part for part in text.split('*** Dumping AST Record Layout') if header.search(part)]
    if len(matches) != 1 or len(header.findall(matches[0])) != 1:
        raise ValueError(f'Expected exactly one card-WAV struct {name} layout')
    body = matches[0]
    result = re.findall(r'\|\s*\[sizeof=(\d+),\s*align=(\d+)\]', body)
    if len(result) != 1:
        raise ValueError(f'Missing or ambiguous sizeof(struct {name})')
    size, alignment = map(int, result[0])
    if alignment != 8 or size % alignment or not 0 < size <= capacity:
        raise ValueError(f'Invalid card-WAV struct {name} size or alignment')
    return size, body


def _records(text: str, live: bool, receipt: dict) -> None:
    if not isinstance(text, str) or not isinstance(live, bool):
        raise ValueError('Expected Clang record layouts and the Live Photo selection')
    text = text.replace('\r\n', '\n')
    size, body = _record(text, 'state', PICKER - STATE)
    picker, pick_body = _record(text, 'picker', PROBED - PICKER)
    # Assembly and the publication protocol rely on exact field offsets.
    # A change in either upstream structure needs a fresh ABI review.
    _expect((size, picker), (1536, 6448), 'guarded structure sizes')
    fields = re.findall(r'^\s*(\d+)\s*\|\s+uint32_t(\[2\])? '
                        r'(used|selected|cxx_tail_requests|reserved_live|reserved_regular|'
                        r'selection_seq|selected_epoch|io_busy|io_epoch)\s*$', body, re.M)
    expected = [('92', '', 'used'), ('1476', '', 'selected'), ('1508', '', 'cxx_tail_requests'),
                ('1512', '[2]', 'reserved_live' if live else 'reserved_regular'),
                ('1520', '', 'selection_seq'), ('1524', '', 'selected_epoch'),
                ('1528', '', 'io_busy'), ('1532', '', 'io_epoch')]
    _expect(fields, expected, 'Live Photo state fields')
    epochs = re.findall(r'^\s*(\d+)\s*\|\s+uint32_t card_epoch\s*$', pick_body, re.M)
    _expect(epochs, ['6444'], 'picker generation')
    # The native menu publishes 6 permanent entries and at most 20 filenames.
    rows = re.findall(r'^\s*(\d+)\s*\|\s+uint8_t\[26\]\[44\] rows\s*$', pick_body, re.M)
    if len(rows) != 1 or int(rows[0]) + (NATIVE_ROWS + 1 + FILE_ROWS) * ROW_BYTES > picker:
        raise ValueError('Invalid card-WAV picker rows')
    labels = re.findall(r'^\s*(\d+)\s*\|\s+uint16_t\[20\] diagnostic_label\s*$', pick_body, re.M)
    if len(labels) != 1 or int(labels[0]) < int(rows[0]) + 26 * ROW_BYTES or int(labels[0]) + 40 > int(epochs[0]):
        raise ValueError('Invalid card-WAV picker diagnostic labels')
    receipt.update(live=live, state_bytes=size, picker_bytes=picker,
                   state_free_bytes=PICKER - STATE - size, picker_free_bytes=PROBED - PICKER - picker,
                   probed_epoch=hex(PROBED))


def _maps(image, entry: int, rx_end: int, stock: bool) -> None:
    rx = (1, 15, 0xA02AB5000, 0xA02AB5000, 0) if stock else (2, 15, entry, rx_end, entry)
    ro = (2, 13, RO_START, TRAILER if stock else entry, RO_START)
    _expect(struct.unpack_from('<IIQQQ', image, RX_MAP - BASE), rx, 'RX descriptor')
    _expect(struct.unpack_from('<IIQQQ', image, RO_MAP - BASE), ro, 'RO descriptor')
    size, = struct.unpack_from('<Q', image, BSS_SIZE_SITE - BASE)
    _expect(BSS_BASE + size, STATE if stock else STATE_END, 'startup BSS end')
    _expect(_align(BSS_BASE + size, 16384), _align(STATE, 16384), 'translation table alignment')


def _menu(image, classes: int) -> None:
    # Only a successful, current card probe may publish extra rows at runtime.
    rows, events, n, height = ROWS, EVENTS, 5, 480
    _expect(struct.unpack_from('<QQH6xH6xH', image, MENU - BASE),
            (rows, events, n, height, height), 'menu descriptor')
    # Four wide-immediate instructions load the classifier pointer into x0.
    # Check the destination register, opcode and shift as well as the address.
    for i, opcode in enumerate((0xD2800000, 0xF2A00000, 0xF2C00000, 0xF2E00000)):
        word, = struct.unpack_from('<I', image, CLASS_SITE - BASE + 4 * i)
        _expect(word, opcode | (((classes >> (16 * i)) & 0xFFFF) << 5), 'label classifier address')


def _tables(image, before, rows: int, limit: int, entry: int) -> int:
    rows_end = rows + (NATIVE_ROWS + 1) * ROW_BYTES
    events = _align(rows_end, 16)
    classes = events + (NATIVE_ROWS + 1 + FILE_ROWS) * 8
    classes_end = classes + CLASS_BYTES + CLASS_EXTENSION
    _expect(rows, _align(STOCK_END, 16), 'table start')
    _expect(limit, _align(classes_end, 4), 'table bound')
    _menu(image, classes)
    for lo, hi in ((STOCK_END, rows), (rows_end, events), (classes_end, entry)):
        if any(image[lo - BASE:hi - BASE]):
            raise ValueError(f'Nonzero card-WAV padding at {lo:#x}..{hi:#x}')

    def native(va: int, length: int) -> bytes:
        data = bytes(image[va - BASE:va - BASE + length])
        if before is not None:
            _expect(data, before[va - BASE:va - BASE + length], 'native table preimage')
        return data

    original = native(ROWS, NATIVE_ROWS * ROW_BYTES)
    extra = bytearray(original[-ROW_BYTES:])
    struct.pack_into('<H', extra, 0, LOAD_LABEL)
    struct.pack_into('<I', extra, 24, 0x7E20)
    _expect(image[rows - BASE:rows_end - BASE], original + extra, 'sound rows')
    bindings = native(EVENTS, NATIVE_ROWS * 8)
    _expect(image[events - BASE:classes - BASE], bindings + bindings[:8] * (FILE_ROWS + 1), 'event bindings')
    labels = native(CLASSES, CLASS_BYTES)
    expanded = labels + labels[0x925:0x926] * CLASS_EXTENSION
    _expect(image[classes - BASE:classes_end - BASE], expanded, 'label classifier')
    return classes_end


def check_layout(image, *, banks, state, before=None, record_layouts=None, live=None) -> dict:
    """Validate a grown MAIN without the EG CRC. Return a JSON-safe receipt.

    Supply the two registered (lo, hi) bank pairs and the compat:wav DRAM
    record. During a build, pass the original MAIN, Clang record-layouts.txt
    contents and the Live selection. A package-only reader cannot attest to
    compiler layout or preimages and leaves those checks marked as absent.
    """
    try:
        rows, table_limit = banks['wav_tables']
        entry, limit = banks['wav_adapter']
        lo, hi = int(state['lo'], 16), int(state['hi'], 16)
        fields = [int(field, 16) for field in state['fields']]
        owner = state['owner']
    except (KeyError, ValueError, TypeError) as exc:
        raise ValueError('Invalid card-WAV registry records') from exc
    _expect((owner, lo, hi, fields), ('compat:wav', STATE, STATE_END, [PICKER, PROBED]), 'state reservation')
    if (not all(type(address) is int for address in (rows, table_limit, entry, limit))
            or not RO_START < rows < table_limit <= entry < limit
            or entry != 0x44F6C000 or limit != entry + 6 * 4096):
        raise ValueError('Invalid card-WAV bank boundaries')
    end = BASE + len(image)
    code_end = end - TAIL_BYTES
    rx_end = _align(code_end, 4096)
    if code_end % 4 or code_end < entry + 4 or end > limit or rx_end > limit:
        raise ValueError('Invalid card-WAV executable extent')
    if before is not None:
        _expect(BASE + len(before), STOCK_END, 'input MAIN size')
        _maps(before, entry, rx_end, True)
        _menu(before, CLASSES)
        # The stock five-row descriptor and all of its padding are unchanged.
        for start, stop in ((18, 24), (26, 32), (34, 36)):
            part = slice(MENU - BASE + start, MENU - BASE + stop)
            _expect(image[part], before[part], 'menu descriptor neighbors')
    _maps(image, entry, rx_end, False)
    tail = bytes(image[-TAIL_BYTES:])
    if not tail.startswith(b'Ver.') or tail[-1] != 0:
        raise ValueError('Invalid card-WAV version trailer')
    _expect(tail, image[TRAILER - BASE:STOCK_END - BASE], 'version trailer')
    classes_end = _tables(image, before, rows, table_limit, entry)
    receipt = dict(preimage_checked=before is not None, records_checked=record_layouts is not None,
                   bss_bytes=hi - lo, ttbr=hex(_align(hi, 16384)), ro_end=hex(entry),
                   rx_end=hex(rx_end), code_end=hex(code_end), tables_end=hex(classes_end))
    if record_layouts is not None or live is not None or before is not None:
        _records(record_layouts, live, receipt)
    return receipt
