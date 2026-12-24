"""Public synthetic ABI3 inputs."""
from pathlib import Path
import copy
import json

ROOT = Path(__file__).resolve().parents[3]
GRID = [[x, y] for y in (28, 128, 228) for x in (28, 128, 228)]
MIX = [[x, y] for y in (91, 128, 165) for x in (95, 128, 161)]
AXES = ('lsHorizontal', 'lsVertical', 'rsHorizontal', 'rsVertical')
LS = ('leftStickLeft', 'leftStickRight', 'leftStickDown', 'leftStickUp')
RS = ('rightStickLeft', 'rightStickRight', 'rightStickDown', 'rightStickUp')


def bundle(directions=(), digital=(), modifier=None):
    return {'directions': list(directions), 'digital': list(digital), 'modifier': modifier}


def group(physical, base, *overrides):
    return {'physical': physical, 'base': base, 'overrides': list(overrides)}


def override(predicate, selection, priority=1):
    return {'predicate': predicate, 'priority': priority, 'bundle': selection}


def predicate(name, all_=(), any_=(), none=()):
    return {'name': name, 'all': list(all_), 'any': list(any_), 'none': list(none)}


def effect(target, priority, asset, *, modifiers=(), when='true', x=None, y=None):
    right = target == 'rightStick'
    return {'target': target, 'priority': priority, 'asset': asset, 'when': when,
            'modifiers': list(modifiers), 'xSource': x or ('rsX' if right else 'lsX'),
            'ySource': y or ('rsY' if right else 'lsY')}


def base():
    return {'formatVersion': 3, 'preprocessing': {'mode': 'MODE_ULTIMATE', 'remaps': [], 'socd': []},
            'axisPolicies': dict.fromkeys(AXES, 'neutral'), 'predicates': [], 'groups': [],
            'modifiers': [], 'assets': {'Grid': GRID}, 'effects': [
                effect('leftStick', 255, 'Grid'), effect('rightStick', 255, 'Grid')],
            'triggers': [], 'gates': {'leftStickDigital':'true','rightStickDigital':'true','dpad':'false'},
            'dpad': {'routeToDpad':False,'bypassLeftStick':False,'suppressLeftStickDigital':False}}


def fixtures():
    multi = base()
    multi['groups'] = [
        group('RF1', bundle([LS[1], LS[3], RS[0], RS[2]], ['buttonA', 'buttonB', 'buttonR'], 'Dual')),
        group('LF1', bundle([LS[0]])), group('LF2', bundle([LS[2]])),
        group('RF2', bundle([RS[1]])), group('RF3', bundle([RS[3]]))]
    multi['modifiers'] = ['Dual']
    multi['assets']['Tilt'] = [[x, y] for y in (94, 127, 175) for x in (72, 131, 165)]
    multi['effects'] += [effect('leftStick', 20, 'Tilt', modifiers=['Dual']),
                         effect('rightStick', 20, 'Grid', modifiers=['Dual'])]

    last = base()
    last['axisPolicies']['lsHorizontal'] = 'last'
    last['predicates'] = [predicate('Layer', ['original:LT3'])]
    last['groups'] = [
        group('LF3', bundle([LS[0]])),
        group('RF1', bundle(digital=['buttonA']), override('Layer', bundle([LS[1]]))),
        group('RF2', bundle(), override('Layer', bundle([LS[1]])))]
    nr = copy.deepcopy(last)
    nr['axisPolicies']['lsHorizontal'] = 'lastNoReactivation'

    sparse = base()
    sparse['modifiers'] = ['Low', 'Mix', 'Dual', 'Empty']
    sparse['assets'].update(Mixed=MIX, Low=multi['assets']['Tilt'])
    sparse['effects'] += [
        effect('leftStick', 10, 'Low', modifiers=['Low']),
        effect('rightStick', 15, 'Mixed', modifiers=['Mix'], x='lsX'),
        effect('leftStick', 20, 'Low', modifiers=['Dual']),
        effect('rightStick', 5, 'Mixed', modifiers=['Dual'], x='lsX'),
        effect('leftStick', 1, 'Mixed', modifiers=['Low', 'Dual'])]
    sparse['groups'] = [group(source, bundle([direction])) for source, direction in
                        zip(('LF3', 'LF1', 'LF5', 'LF2', 'RT3', 'RT4', 'RT2', 'RT5'), (*LS, *RS))]
    sparse['groups'] += [group(source, bundle(modifier=role)) for source, role in
                         zip(('RF1', 'RF3', 'RF4', 'RF2'), sparse['modifiers'])]

    fixed = copy.deepcopy(last)
    fixed['modifiers'] = ['LockPoint']
    fixed['groups'].append(group('RF4', bundle(digital=['buttonB'], modifier='LockPoint')))
    fixed['assets']['Fixed'] = [[213, 71]]
    fixed['effects'].append(effect('leftStick', 1, 'Fixed', modifiers=['LockPoint'],
                                   x='neutralX', y='neutralY'))
    return {'multi': multi, 'last': last, 'nr': nr, 'sparse': sparse, 'fixed': fixed}




def minimal():
    p = base()
    p['axisPolicies'] = dict.fromkeys(AXES, 'off')
    p['assets'] = {'Center': [[128,128]]}
    p['effects'] = [effect(t,255,'Center',x='neutralX',y='neutralY') for t in ('leftStick','rightStick')]
    p['gates'] = dict.fromkeys(p['gates'], 'false')
    return p


def maximum():
    """Fill all 3,336 bytes with bounded, valid sections and a worst-case effect scan."""
    from glyph_profile_context import INPUTS
    from glyph_bundle_native import compile_body
    p = base()
    p['predicates'] = [predicate(f'p{i}') for i in range(96)]
    p['groups'] = [group(source, bundle(), *(override(f'p{i}',bundle(),i) for i in range(8 if n<16 else 0)))
                   for n,source in enumerate([i for i in INPUTS if i!='MB1'][:58])]
    for side in ('leftStick','rightStick'):
        p['effects'] += [effect(side,i,'Grid',when='false') for i in range(63)]
    p['triggers'] = [dict(target=target,priority=i,when='false',value=i) for target in ('triggerL','triggerR')
                     for i in range(16)]
    available = 3336 - len(compile_body(p))
    assert available >= 0 and available%2 == 0
    count = available//2
    for pred in p['predicates']:
        for k,limit in zip(('all','any','none'),(2,4,9)):
            n = min(count,limit)
            pred[k] = ['false']*n
            count -= n
    assert count == 0 and len(compile_body(p)) == 3336
    return p


def examples():
    return {
        'multi': ['', 'RF1', 'RF1 LF1 RF2', 'RF1 LF1 LF2 RF2 RF3', 'RF1 LF2 RF3', 'RF1', ''],
        'last': ['','LF3','LF3 RF1','LF3 RF1 LT3','LF3 RF1','RF1 LT3','LF3 RF1 LT3',
                 'LF3 RF1 RF2 LT3','LF3 RF2 LT3','RF2 LT3','','LF3 RF1 LT3','LF3 RF2 LT3','RF2 LT3'],
        'nr': ['RF1 LT3','RF1 LF3 LT3','RF1 LT3','RF1 RF2 LT3','RF2 LT3','RF2','RF2 LT3',
               '','LF3 RF2 LT3','LF3 RF1 LT3','LF3'],
        'sparse':['LF1 LF5 RT5','LF1 LF5 RT5 RF3','LF3 RT5 RF3','RT5 RF3','LF1 LF3 RT5 RF3',
                  'LF1 RT2 RT5 RF3','LF1 RF1','LF1 LF5 RT5 RF4','LF1 LF5 RT5 RF4 RF1','RF2'],
        'fixed':['LF3','LF3 RF1 LT3','LF3 RF1 LT3 RF4','LF3 RF1 LT3','LF3',
                 'LF3 RF1 LT3 RF4','LF3 RF1 RF4','LF3 RF1','RF4','']}


def write(output, root=ROOT):
    from glyph_bundle_native import compile_body, decode_body, report, wrap
    from glyph_profile_context import dump_profile
    from oracle import trace
    output.mkdir(parents=True, exist_ok=True)
    stats = {}
    for key,p in {**fixtures(), 'minimal':minimal(), 'maximum':maximum()}.items():
        body = compile_body(p)
        assert compile_body(decode_body(body, p['preprocessing'])) == body
        (output/(key+'.gnp5')).write_bytes(body)
        stats[key] = report(body)
        if key in examples():
            (output/(key+'.json')).write_text(dump_profile(p))
            (output/(key+'.pb')).write_bytes(wrap(body))
            (output/(key+'.trace.json')).write_text(dump_profile(trace(p, [s.split() for s in examples()[key]])))
    (output/'sizes.json').write_text(json.dumps(stats,indent=2)+'\n')


if __name__ == '__main__':
    import argparse
    import sys
    sys.path.insert(0,str(ROOT/'tools'))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--root',type=Path,default=ROOT)
    args = parser.parse_args()
    write(args.out,args.root)
