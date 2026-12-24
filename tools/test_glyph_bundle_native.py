#!/usr/bin/env python3
"""Independent source, semantic, structural and artifact checks for native ABI3."""
import copy
import hashlib
import itertools
import json
import subprocess
from pathlib import Path
import tempfile
import unittest
import sys

import glyph_bundle_native as abi
import glyph_profile_context as vocabulary

FIXTURES = Path(__file__).resolve().parent / 'fixtures/ultimate_abi3'
sys.path.insert(0,str(FIXTURES))
import fixtures as fx
import matrix
from oracle import trace


class SourceContract(unittest.TestCase):
    def assert_rejected(self, profile):
        with self.assertRaises(ValueError):
            abi.compile_body(profile)

    def test_artifacts_match_fresh_compilation(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)
            fx.write(path)
            for artifact in path.iterdir():
                self.assertEqual(artifact.read_bytes(), (FIXTURES/artifact.name).read_bytes(), artifact.name)

    def test_compile_report_binds_original_source_bytes(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'source.json'
            source = (FIXTURES/'fixed.json').read_text()
            observed = []
            for name in ('LockPoint', 'FixedButton'):
                data = source.replace('LockPoint', name).encode()
                path.write_bytes(data)
                result = json.loads(subprocess.check_output([sys.executable, abi.__file__, 'compile', path]))
                self.assertEqual(result['sourceSha256'], hashlib.sha256(data).hexdigest())
                observed.append(result)
            self.assertNotEqual(observed[0]['sourceSha256'], observed[1]['sourceSha256'])
            self.assertEqual(observed[0]['bodySha256'], observed[1]['bodySha256'])

    def test_structural_corpus(self):
        ctx = fx.base()['preprocessing']
        for label, body in matrix.bad_bodies():
            with self.subTest(label=label), self.assertRaises(ValueError):
                abi.decode_body(body,ctx)

    def test_boundaries(self):
        for label,p in matrix.limits():
            with self.subTest(label=label):
                b = abi.compile_body(p)
                self.assertEqual(abi.compile_body(abi.decode_body(b,p['preprocessing'])),b)
        self.assertEqual(len(abi.compile_body(fx.maximum())),3336)
        self.assertEqual(len(abi.wrap(abi.compile_body(fx.maximum()))),3341)
        p = fx.maximum()
        p['assets']['Extra'] = [[0,0]]
        self.assert_rejected(p)

    def test_context_digest_and_menu_owner(self):
        p = fx.fixtures()['last']
        p['preprocessing']['remaps'] = [dict(physical='MB1',activates='LT3')]
        self.assertIsInstance(abi.compile_body(p),bytes)
        p['predicates'][0]['all'] = ['preSocd:LT3']
        self.assert_rejected(p)
        p['preprocessing']['remaps'].insert(0,dict(physical='MB1',activates='none'))
        good = abi.compile_body(p)
        self.assertEqual(abi.compile_body(abi.decode_body(good,p['preprocessing'])),good)
        with self.assertRaises(ValueError):
            abi.decode_body(good,fx.base()['preprocessing'])
        p['preprocessing']['socd'] = [dict(first='RF1',second='RF2',policy='secondInputPriority')]
        self.assert_rejected(p)

    def test_source_stage_and_priorities(self):
        for value in ('direction:leftStickLeft','winner:last','modifier:Tilt','finalDigital:buttonA','postSocd:RF1',
                      'condition:Layer','condition:Later','original:MB1','preSocd:MB1','original:RF17'):
            p = fx.fixtures()['last']
            p['predicates'][0]['all'] = [value]
            p['predicates'].append(fx.predicate('Later',['condition:Layer']))
            self.assert_rejected(p)
        p = fx.fixtures()['last']
        p['groups'].append(p['groups'][0])
        self.assert_rejected(p)
        for priority,pred in [(1,'Layer2'),(2,'Layer')]:
            p = fx.fixtures()['last']
            p['predicates'].append(fx.predicate('Layer2',['original:LT4']))
            p['groups'][1]['overrides'].append(fx.override(pred,fx.bundle(),priority))
            self.assert_rejected(p)

    def test_bundle_vocabulary(self):
        p = fx.fixtures()['multi']
        for i in range(4):
            q = copy.deepcopy(p)
            q['groups'][0]['base']['directions'] = list(vocabulary.DIRECTIONS[2*i:2*i+2])
            self.assert_rejected(q)
        for attr,value in [('digital',['delay']),('digital',['buttonA']*2),('modifier','Unknown')]:
            q = copy.deepcopy(p)
            q['groups'][0]['base'][attr] = value
            self.assert_rejected(q)
        p['groups'].reverse()
        self.assertEqual(abi.compile_body(p),abi.compile_body(fx.fixtures()['multi']))
        for dirs,outs,mod in itertools.product(([],[fx.LS[1]],[fx.LS[1],fx.LS[3]],[fx.RS[0],fx.RS[2]],
                                                [fx.LS[1],fx.LS[3],fx.RS[0],fx.RS[2]]),
                                              ([],['buttonA'],list(vocabulary.OUTPUTS)), (None,'Dual')):
            q = fx.base()
            q['modifiers'] = ['Dual']
            q['groups'] = [fx.group('RF1',fx.bundle(dirs,outs,mod))]
            body = abi.compile_body(q)
            decoded = abi.decode_body(body,q['preprocessing'])
            self.assertEqual(abi.compile_body(decoded),body)
            self.assertEqual(trace(q,[['RF1']])[0]['digital'],sum(1<<vocabulary.OUTPUTS.index(d) for d in outs))

    def test_sparse_storage_and_mixed_axis(self):
        p = fx.base()
        plain = abi.compile_body(p)
        p['modifiers'] = ['Tilt','Empty']
        self.assertEqual(len(abi.compile_body(p)),len(plain))
        p['assets']['Different'] = fx.MIX
        p['effects'].append(fx.effect('leftStick',5,'Different',modifiers=['Tilt']))
        left = abi.compile_body(p)
        self.assertEqual(len(left)-len(plain),18+12)
        p['effects'].append(fx.effect('rightStick',3,'Different',modifiers=['Tilt'],x='lsX'))
        self.assertEqual(len(abi.compile_body(p))-len(left),12)
        p['assets']['Duplicate'] = fx.MIX
        self.assertEqual(len(abi.compile_body(p))-len(left),12)
        sparse = fx.fixtures()['sparse']
        poses = ('LF1 LF5 RT5 RF3','LF3 RT5 RF3','RT5 RF3','LF1 LF3 RT5 RF3','LF1 RT2 RT5 RF3')
        frames = trace(sparse,[p.split() for p in poses])
        self.assertEqual(frames[0]['ls'],[228,28])
        self.assertEqual([f['rs'] for f in frames],[[161,165],[95,165],[128,165],[128,165],[161,128]])
        # Independent target domains; the LS combo and dual RS can both win.
        self.assertEqual(trace(sparse,[['LF1','RF1','RF4']])[0]['ls'],[161,128])
        for attr,value in [('xSource','lsY'),('ySource','rsX'),('skipWhenDpadBypass',True),('asset','Missing')]:
            q = copy.deepcopy(sparse)
            q['effects'][3][attr] = value
            self.assert_rejected(q)
        q = copy.deepcopy(sparse)
        q['effects'] += [dict(q['effects'][3])]
        self.assert_rejected(q)

    def test_digital_survives_all_four_conflicts(self):
        p = fx.fixtures()['multi']
        sequence = ['RF1','RF1 LF1 RF2','RF1 LF1 LF2 RF2 RF3']
        frames = trace(p,[h.split() for h in sequence])
        self.assertEqual([f['cardinals'] for f in frames],[0x5a,0x48,0])
        self.assertEqual([f['digital'] for f in frames],[35]*3)
        self.assertEqual(frames[1]['ls'],[131,175]) # Tilt uses slot 8 after LS X is neutral.
        self.assertEqual(frames[2]['ls'],[131,127]) # Non-center neutral in independent modifier map.

    def test_fixed_coordinate_preserves_history(self):
        p = fx.fixtures()['fixed']
        held = [s.split() for s in fx.examples()['fixed'][:5]]
        observed = trace(p, held)
        self.assertEqual([(v['ls'], v['digital']) for v in observed],
                         [([28,128],0), ([228,128],0), ([213,71],2), ([228,128],0), ([28,128],0)])
        frames = trace(p,[s.split() for s in ('RF1 LT3','RF1 LT3 LF3','RF1 LT3 LF3 RF4','RF1 LT3 RF4','RF1 LT3')])
        self.assertEqual([f['ls'] for f in frames],[[228,128],[28,128],[213,71],[213,71],[228,128]])
        self.assertEqual([f['cardinals'] for f in frames],[2,1,1,2,2])
        self.assertEqual([f['digital'] for f in frames],[0,0,2,2,0])



if __name__ == '__main__':
    unittest.main()
