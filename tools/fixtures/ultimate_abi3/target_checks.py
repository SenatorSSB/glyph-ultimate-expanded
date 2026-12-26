"""Cross-check GNP5/ABI3 source-oracle sequences against the linked target parser and evaluator."""
import ctypes
import hashlib
import json
from pathlib import Path
import tempfile
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
from glyph_profile_context import INPUTS
from test_glyph_axes import B, PTR, cbytes, load_probe
from glyph_bundle_native import compile_body, digest
import matrix


def mask(held):
    return sum(1 << INPUTS.index(name) for name in set(held) - {'none'})


def remaps(context):
    return bytes(number for item in context['remaps']
                 for number in (INPUTS.index(item['physical']) + 1,
                                0 if item['activates'] == 'none' else INPUTS.index(item['activates']) + 1))


def admission(probe, body, context, expected=True):
    pairs = remaps(context)
    digest = (B*32)()
    assert probe.admits(cbytes(body), len(body), cbytes(pairs), len(pairs)//2,
                        len(context['socd']), digest) == expected
    if expected:
        assert bytes(digest) == hashlib.sha256(body).digest()


def projected(value, bits):
    return sum(((value >> i) & 1) << output for i, output in enumerate(bits))


def replay(probe, body, rows, context):
    histories = (B*4)()
    wire = cbytes(body)
    mapping = {}
    for pair in context['remaps']:
        mapping.setdefault(pair['physical'], pair['activates'])
    for row in rows:
        buttons = ctypes.c_uint32()
        coords = (B*6)()
        held = row['held']
        assert probe.evaluate_sample(wire, len(body), histories, mask(held),
                                     mask(mapping.get(s, s) for s in held), 0, 0, 0,
                                     0, ctypes.byref(buttons), coords)
        flags = (0xa0000000 | projected(row['digital'], (*range(12),16,17)) |
                 projected(row['digitalCardinals'],(18,19,21,20,22,23,25,24)) |
                 projected(row['dpad'],(14,15,13,12)))
        expected = [*row['ls'], *row['rs'], *row['triggers']]
        assert buttons.value == flags and list(coords) == expected, (
            row, hex(buttons.value), hex(flags), list(coords), expected)


def invalid_view(probe):
    body = (HERE / 'nr.gnp5').read_bytes()
    # Existing logical Right has already won a first sample. A stale next
    # sample would lock Right under NR. Neither the stale output nor that
    # speculative history may escape the evaluator.
    for fault in (1, 2):
        history = (B*4)(10,0,0,0)
        before = bytes(history)
        buttons = ctypes.c_uint32()
        coords = (B*6)()
        held = mask(('RF1','LT3','LF3'))
        assert not probe.evaluate_sample(cbytes(body), len(body), history, held, held,
                                         0, 0, 0, fault, ctypes.byref(buttons), coords)
        assert not buttons.value and list(coords) == [128,128,128,128,0,0]
        assert bytes(history) == before


def main():
    clean = {'mode': 'MODE_ULTIMATE', 'remaps': [], 'socd': []}
    with tempfile.TemporaryDirectory() as temp:
        probe = load_probe(Path(temp))
        probe.encode_minimum_abi3.argtypes = [PTR, ctypes.c_size_t]
        probe.encode_minimum_abi3.restype = ctypes.c_size_t
        minimum = (B*130)()
        assert probe.encode_minimum_abi3(minimum, 129) == 0
        assert probe.encode_minimum_abi3(minimum, 130) == 130
        assert bytes(minimum) == (HERE / 'minimal.gnp5').read_bytes()
        for encoding, engine in [(1,1), (2,2), (3,1), (1,3), (3,4), (4,3)]:
            invalid = bytearray(minimum)
            invalid[4:8] = bytes([encoding,0,engine,0])
            invalid[60:92] = digest(invalid)
            admission(probe, invalid, clean, expected=False)
        frames = 0
        for path in sorted(HERE.glob('*.gnp5')):
            body = path.read_bytes()
            context = clean
            admission(probe, body, context)
            trace = path.with_suffix('.trace.json')
            if trace.exists():
                rows = json.loads(trace.read_text())
                replay(probe, body, rows, context)
                frames += len(rows)
        programs = 0
        matrix_frames = 0
        for label, source, rows in matrix.programs():
            try:
                body = compile_body(source)
                admission(probe, body, source['preprocessing'])
                replay(probe, body, rows, source['preprocessing'])
            except AssertionError as error:
                raise AssertionError(label) from error
            programs += 1
            matrix_frames += len(rows)
        maxima = negatives = 0
        for label, source in matrix.limits():
            admission(probe, compile_body(source), source['preprocessing'])
            maxima += 1
        for label, malformed in matrix.bad_bodies():
            try:
                admission(probe, malformed, clean, expected=False)
            except AssertionError as error:
                raise AssertionError(label) from error
            negatives += 1
        print(f'PASS {programs} profiles/{matrix_frames} chronological matrix frames, '
              f'{maxima} section maxima, {negatives} malformed body rejections')
        invalid_view(probe)
        print(f'PASS independent minimum bytes, {len(list(HERE.glob("*.gnp5")))} admissions, {frames} fixture frames and 2 stale frames')


if __name__ == '__main__':
    main()
