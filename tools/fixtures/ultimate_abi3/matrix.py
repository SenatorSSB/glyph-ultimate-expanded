"""Semantic vectors and independently re-signed malformed ABI3 native bodies."""
import copy
from itertools import product
import struct
from fixtures import AXES, LS, RS, base, bundle, effect, fixtures, group, maximum, minimal, override, predicate
from glyph_bundle_native import POLICIES, compile_body, digest
from glyph_profile_context import INPUTS, OUTPUTS
from oracle import trace


def programs():
    """Yield (label, authored profile, chronological expected receiver frames)."""
    clicks = base()
    clicks['predicates'] = [predicate('Layer',['original:LT3'])]
    clicks['gates']['dpad'] = 'true'
    clicks['dpad']['routeToDpad'] = True
    clicks['groups'] = [
        group('RF1',bundle(digital=['leftStickClick']),
              override('Layer',bundle(digital=['rightStickClick']))),
        group('RF2',bundle(digital=['rightStickClick','buttonA'])),
        group('LF3',bundle([LS[0],LS[3]]))]
    sequence = ['', 'RF1', 'RF1 RF2', 'RF1 RF2 LF3', 'RF1 LT3 RF2 LF3',
                'RF1 LT3', 'RF2', 'LF3', '']
    yield 'stick-clicks', clicks, trace(clicks,[s.split() for s in sequence])
    physicals = ('LF3','LF1','LF5','LF2','RT3','RT4','RT2','RT5')
    for policy in POLICIES:
        p = base()
        p['axisPolicies'] = dict.fromkeys(AXES, policy)
        p['groups'] = [group(source, bundle([d])) for source,d in zip(physicals, (*LS,*RS))]
        p['groups'] += [group('RF13',bundle(digital=OUTPUTS)),group('RF14',bundle(digital=OUTPUTS))]
        steps = []
        # Every 4-frame axis path from cold; all four axes move together with different hold order.
        for path in product(range(4), repeat=4):
            steps.extend([[],[]])
            for i,held in enumerate(path):
                sample = [physicals[axis*2+side] for axis in range(4) for side in range(2)
                          if ((held ^ axis) & (1<<side))]
                steps.append(sample + (['RF13','RF14'] if i%2 else ['RF14']))
        yield 'all-axes-'+policy, p, trace(p,steps)
        # Layer-created R→R, R→L, same-sample aliases and final logical release, for each axis.
        for axis in range(4):
            n,pos = (*LS,*RS)[2*axis:2*axis+2]
            r = base()
            r['axisPolicies'][AXES[axis]] = policy
            r['modifiers'] = ['Tilt']
            r['predicates'] = [predicate('Layer',['original:LT3']), predicate('Layer2',['original:LT4']),
                               predicate('Reverse',['original:LT5'])]
            r['groups'] = [group('RF1',bundle(digital=['buttonA']),
                                 override('Reverse',bundle([n],['buttonY']),0),
                                 override('Layer',bundle([pos],['buttonB'],'Tilt'),1),
                                 override('Layer2',bundle([pos],['buttonX'],'Tilt'),2)),
                           group('RF2',bundle(),override('Layer',bundle([pos]))),
                           group('LF3',bundle([n]))]
            seq = ['RF1','RF1 LT3','RF1 LT3 LF3','RF1 LT4 LF3','RF1 LT5 LF3','RF1 LT3 LF3',
                   'RF1 LT3 RF2 LF3','RF2 LT3 LF3','RF2 LT3','RF1 RF2 LT3','RF1 LT3','RF1','RF1 LT3',
                   '','RF1 LT3 LF3','RF2 LT3 LF3','RF2 LT3']
            yield f'alias-{axis}-{policy}',r,trace(r,[s.split() for s in seq])
    for target, x, y in product(('leftStick','rightStick'),('neutralX','lsX','rsX'),('neutralY','lsY','rsY')):
        p = base()
        p['groups'] = [group(s,bundle([d])) for s,d in zip(physicals,(*LS,*RS))]
        p['assets']['Asymmetric'] = [[13+i, 232-3*i] for i in range(9)]
        p['effects'].append(effect(target,1,'Asymmetric',x=x,y=y))
        seq = [[s for i,s in enumerate(physicals) if bits & 1<<i] for bits in range(256)]
        yield f'axes-{target}-{x}-{y}',p,trace(p,seq)

    p = fixtures()['sparse']
    seq = [[s for i,s in enumerate(('RF1','RF3','RF4','RF2','LF1','LF5','RT5')) if bits & 1<<i] for bits in range(128)]
    yield 'modifier-combinations',p,trace(p,seq)

    p = base()
    p['gates'].update(dpad='original:RF13',leftStickDigital='true',rightStickDigital='original:RT1')
    p['dpad'] = dict(routeToDpad=True,bypassLeftStick=True,suppressLeftStickDigital=True)
    p['groups'] = [group('LF3',bundle([LS[0],RS[3]],['buttonA'])),group('RF13',bundle(digital=['buttonB']))]
    p['assets']['Fixed'] = [[10,250]]
    p['effects'].append(dict(effect('leftStick',5,'Fixed',x='neutralX',y='neutralY'),skipWhenDpadBypass=True))
    p['triggers'] = [dict(target=target,priority=priority,when='original:'+signal,value=value) for
                     target,priority,signal,value in [('triggerL',0,'LF3',7),('triggerL',255,'RT1',55),
                                                       ('triggerR',255,'RT1',77),('triggerR',7,'RF13',250)]]
    yield 'projections-triggers',p,trace(p,[[s for i,s in enumerate(('LF3','RF13','RT1')) if bits&1<<i] for bits in range(8)])


def limits():
    proto = base()
    proto['gates']['leftStickDigital'] = 'false'
    for k in ('predicates','groups','overrides','bundles','modifiers','maps','fixed','effects','triggers','tokens'):
        p = copy.deepcopy(proto)
        if k in ('predicates','tokens'):
            p['predicates'] = [predicate(f'p{i}',any_=['true']*4,none=['false']*4) for i in range(96)]
        elif k in ('groups','overrides'):
            p['predicates'] = [predicate(f'p{i}') for i in range(8)]
            p['groups'] = [group(s,bundle(),*(override(f'p{i}',bundle(),i) for i in range(8 if n<16 else 0)))
                           for n,s in enumerate(i for i in INPUTS if i!='MB1')]
        elif k == 'bundles':
            p['bundleAssets'] = [bundle(digital=[o for bit,o in enumerate(OUTPUTS) if i&1<<bit]) for i in range(187)]
        elif k == 'modifiers':
            p['modifiers'] = [f'm{i}' for i in range(16)]
        elif k == 'maps':
            p['assets'].update({f'm{i}':[[i,j] for j in range(9)] for i in range(127)})
        elif k == 'fixed':
            p['assets'].update({f'f{i}':[[i,i]] for i in range(128)})
        elif k == 'effects':
            p['effects'] += [effect(t,i,'Grid') for i in range(63) for t in ('leftStick','rightStick')]
        elif k == 'triggers':
            p['triggers'] = [dict(target='triggerL',priority=i,when='true',value=i) for i in range(32)]
        yield k, p


def bad_bodies():
    """Yield (label, bytes) without requiring a target compiler or parser."""
    p = fixtures()['fixed']
    p['assets']['SecondMap'] = [[i,j] for i,j in zip(range(9),range(9))]
    p['assets']['SecondPoint'] = [[77,77]]
    p['triggers'] = [dict(target='triggerL',priority=i,when='true',value=i) for i in (0,1)]
    body = compile_body(p)
    np,ng,no,nb,nm,nn,nf,ne,nt = body[10:19]
    shape = 104
    term = shape + np*2
    b = term + struct.unpack_from('<H',body,24)[0]*2
    g = b + nb*4
    o = g + ng*3
    nine = o + no*2
    fix = nine + nn*18
    e = fix + nf*2
    t = e + ne*12

    def change(at, data):
        out = bytearray(body)
        out[at:at+len(data)] = data
        out[60:92] = digest(out)
        return bytes(out)
    for n in range(len(body)):
        yield f'truncate-{n}',body[:n]
    yield 'trailing',body+b'x'
    yield 'digest',body[:62]+bytes((body[62]^1,))+body[63:]
    for label,at,data in [
        ('magic',0,b'XXXX'),('encoding',4,b'\x04'),('abi',6,b'\x04'),('encoded-size',8,b'\x00\x00'),
        ('zero-effects',17,b'\x00'),('dpad',19,b'\x08'),('policy',22,b'\x06'),('reserved',26,b'\x01'),
        ('tail-reserved',98,b'\x01'),('context',28,b'\x00'),('bad-gate',92,b'\x01\x40'),
        ('descriptor',shape,b'\x00\x80'),('all-count',shape,b'\x03'),('any-count',shape,b'\x14'),
        ('none-count',shape,b'\x40\x01'),('zero-token-input',term,b'\x00\x10'),('original-menu',term,b'\x31\x00'),
        ('remapped-menu',term,b'\x31\x10'),('forward',term,b'\x02\x30'),('self',term,b'\x01\x30'),
        ('downstream',term,b'\x01\x20'),('history',term,b'\x01\x40'),('digital-predicate',term,b'\x01\x50'),
        ('modifier-predicate',term,b'\x01\x60'),('input-id',term,b'\x3d\x00'),('predicate-total',24,b'\x01\x03'),
        ('digital-14',b+2,b'\x40'),('digital-15',b+2,b'\x80'),
        ('role',b+3,b'\xff'),('bundle-duplicate',b+4,body[b:b+4]),
        ('group-source',g,b'\x3d'),('group-menu',g,b'\x31'),('group-order',g+3,body[g:g+1]),
        ('base-ref',g+1,b'\xff'),('ov-count',g+2,b'\x09'),('ov-pred',o,b'\xff'),
        ('ov-bundle',o+1,b'\xff'),('map-duplicate',nine+18,body[nine:nine+18]),
        ('fixed-duplicate',fix+2,body[fix:fix+2]),('effect-target',e,b'\x02'),
        ('effect-gate',e+2,b'\x01\x50'),('required-role',e+4,b'\xff\xff'),
        ('conflicting-role',e+6,body[e+4:e+6]),('asset-ref',e+8,b'\xff'),
        ('x-select',e+9,b'\x03'),('y-select',e+9,b'\x0c'),('unknown-kind',e+9,b'\x40'),
        ('fixed-selector',e+9,b'\x11'),('axis-mask',e+10,b'\x10'),('priority-duplicate',e+13,body[e+1:e+2]),
        ('fallback-missing',e+13,b'\x88'),('fallback-gate',e+14,b'\x00\x00'),
        ('trigger-target',t,b'\x02'),('trigger-gate',t+2,b'\x01\x50'),('trigger-priority',t+6,b'\x00')]:
        yield label,change(at,data)
    for i,limit in enumerate((96,59,128,187,16,128,128,128,32)):
        yield f'count-plus-one-{i}',change(10+i,bytes((limit+1,)))
    for axis in range(4):
        yield f'bundle-opposites-{axis}',change(b,bytes((3<<(2*axis),)))
    out = bytearray(body)
    out[e+10:e+12] = bytes([1,1])
    out[60:92] = digest(out)
    yield 'clean-mask-overlap',bytes(out)
