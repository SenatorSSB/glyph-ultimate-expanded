"""Test the ABI3 axis transitions against the compiled firmware kernel."""
from collections import deque
import ctypes
import os
from itertools import product
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[1]
FIXTURE = ROOT / 'tools/fixtures/routed_stick'
B = ctypes.c_ubyte
PTR = ctypes.POINTER(B)


def load_probe(out):
    nanopb = Path(os.environ.get('NANOPB_DIR', ROOT / '.pio/libdeps/glyph_mk6/Nanopb'))
    schema = ROOT / 'schema/haybox'
    def run(*command):
        subprocess.run(command, check=True, cwd=out)
    run(sys.executable, nanopb/'generator/nanopb_generator.py', '-I', schema, '-f', schema/'config.options',
        '--error-on-unmatched', '--no-timestamp', '-D', out, schema/'config.proto')
    includes = [out, nanopb, ROOT/'tools/fixtures/stage_c_ultimate_profiles_host/include', ROOT/'include',
                ROOT/'HAL/pico/include', ROOT/'config/glyph/common/include', ROOT/'config/glyph/glyph_mk6/include']
    flags = ['-O2', '-fPIC', '-fshort-enums', *[arg for directory in includes for arg in ('-I', directory)]]
    objects = []
    for source in (out/'config.pb.c', nanopb/'pb_common.c', nanopb/'pb_decode.c', nanopb/'pb_encode.c'):
        obj = out / (source.stem+'.o')
        run('cc', '-std=c11', *flags, '-c', source, '-o', obj)
        objects.append(obj)
    library = out / 'routed.so'
    run('c++', '-std=c++17', *flags, '-shared', FIXTURE/'codec_probe.cpp',
        ROOT/'src/modes/UltimateNativeProfile.cpp', ROOT/'src/modes/UltimateNativeEvaluator.cpp',
        ROOT/'src/core/ControllerMode.cpp', ROOT/'src/core/InputMode.cpp', ROOT/'src/core/socd.cpp', *objects, '-o', library)
    probe = ctypes.CDLL(str(library))
    probe.switch_sticks.argtypes = [PTR, PTR]
    probe.switch_sticks.restype = None
    probe.axis_step.argtypes = [B, B, B]
    probe.axis_step.restype = ctypes.c_uint16
    probe.admits.argtypes = [PTR, ctypes.c_uint, PTR, ctypes.c_uint, ctypes.c_uint, PTR]
    probe.admits.restype = ctypes.c_bool
    probe.evaluate_sample.argtypes = [PTR, ctypes.c_uint, PTR, ctypes.c_uint64, ctypes.c_uint64, B,
                                      ctypes.c_int8, ctypes.c_int8, B, ctypes.POINTER(ctypes.c_uint32), PTR]
    probe.evaluate_sample.restype = ctypes.c_bool
    return probe


def cbytes(value):
    return (B * len(value)).from_buffer_copy(value)


def axis(policy, state, held):
    """Reference two Boolean holds, remembered winning side, and logical release locks."""
    previous, winner, locks = state
    newly_held = held - previous
    locks &= held
    if policy < 4:
        out = held if len(held) != 2 else (held, frozenset(), {0}, {1})[policy]
        return (held, None, frozenset()), frozenset(out)
    if len(held) == 2:
        if len(newly_held) == 2:
            winner = None
        elif newly_held:
            winner = next(iter(newly_held))
            if policy == 5:
                locks |= held - {winner}
    else:
        winner = next(iter(held - locks), None)
    return (held, winner, locks), frozenset() if winner is None else frozenset((winner,))


EMPTY = (frozenset(), None, frozenset())
SIDES = [frozenset(i for i in range(2) if mask & (1 << i)) for mask in range(4)]


class RoutedHost(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.probe = load_probe(Path(cls.temp.name))
    def test_switch_report_sticks(self):
        # Reference the original expressions before narrowing. Vary one
        # channel at a time so axis swaps and unintended coupling also fail.
        for channel in range(4):
            observed = []
            for value in range(256):
                inputs = [128] * 4
                inputs[channel] = value
                wire = (B * 8)()
                self.probe.switch_sticks(cbytes(bytes(inputs)), wire)
                analog = (value - 128) * 1.25 + 128
                encoded = int(255 - analog if channel % 2 else analog)
                expected = [128, 127, 128, 127]
                expected[channel] = min(255, max(0, encoded))
                self.assertEqual(bytes(wire), bytes([4, 0, 8, *expected, 0]), (channel, value))
                observed.append(wire[3 + channel])
            self.assertEqual(observed, sorted(observed, reverse=bool(channel % 2)))

    def test_exhaustive_kernel(self):
        transitions = []
        for policy in range(6):
            pending = deque([(EMPTY, 0)])
            visited = set()
            while pending:
                old, firmware = pending.popleft()
                if (old, firmware) in visited:
                    continue
                visited.add((old, firmware))
                for mask, held in enumerate(SIDES):
                    new, out = axis(policy, old, held)
                    result = self.probe.axis_step(policy, firmware, mask)
                    state, cleaned = divmod(result, 256)
                    self.assertEqual(SIDES[cleaned], out)
                    self.assertTrue(out <= held)
                    self.assertFalse(out & new[2])
                    self.assertTrue(policy == 0 or len(out) < 2)
                    self.assertEqual(self.probe.axis_step(policy, state, mask), result)
                    pending.append((new, state))
            transitions.append(4 * len(visited))
        self.assertEqual(transitions, [16,16,16,16,24,32])

    def test_hold_histories(self):
        def check(policy, masks, expected):
            state = 0
            outputs = []
            for mask in masks:
                state, cleaned = divmod(self.probe.axis_step(policy, state, mask), 256)
                outputs.append(cleaned)
            self.assertEqual(outputs, expected)
        # Duplicate aliases / same-sample swaps leave the aggregate unchanged.
        for policy in (4,5):
            check(policy, [2,3,3,3], [2,1,1,1])
            check(policy, [1,0,3,3,2], [1,0,0,0,2])
            check(policy, [2,0,3,3,1], [2,0,0,0,1])
            check(policy, [2,3,1,3,2], [2,1,1,2,2])
            check(policy, [1,3,3,1], [1,2,2,1 if policy==4 else 0])
        check(5,[2,3,2,2,2,0,2],[2,1,0,0,0,0,2])
        check(5,[2,3,1,3,3,2],[2,1,1,2,2,2])

    def test_exact_frame_independence(self):
        policies = (4,5,3,2)
        states = [0]*4
        oracle = [EMPTY]*4
        for masks in product(range(4),repeat=4):
            for i,mask in enumerate(masks):
                states[i],actual = divmod(self.probe.axis_step(policies[i],states[i],mask),256)
                oracle[i],expected = axis(policies[i],oracle[i],SIDES[mask])
                self.assertEqual(SIDES[actual],expected)


if __name__ == '__main__':
    unittest.main()
