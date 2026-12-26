#!/usr/bin/env python3
"""Offline compiler and semantic inverse for schema-5 GNP5 encoding 3 / ABI 3."""
import argparse
import hashlib
import json
import re
import struct
from pathlib import Path

import glyph_profile_context as vocabulary

AXES = ('lsHorizontal', 'lsVertical', 'rsHorizontal', 'rsVertical')
POLICIES = ('off', 'neutral', 'preferNegative', 'preferPositive', 'last', 'lastNoReactivation')
STICKS = ('leftStick', 'rightStick')
TRIGGERS = ('triggerL', 'triggerR')
X_SOURCES = ('neutralX', 'lsX', 'rsX')
Y_SOURCES = ('neutralY', 'lsY', 'rsY')
CLAUSES = ('all', 'any', 'none')
GATES = ('leftStickDigital', 'rightStickDigital', 'dpad')
DPAD = ('routeToDpad', 'bypassLeftStick', 'suppressLeftStickDigital')
DOMAIN = b'Glyph.Native.Program.v3\0'
MAX_BODY = 3336


def require(condition, message):
    if not condition:
        raise ValueError(message)


def keys(value, required, optional=()):
    require(type(value) is dict and set(required) <= value.keys() <= set(required) | set(optional),
            f'expected fields {required} (optional {optional})')


def array(value, maximum, label):
    require(type(value) is list and len(value) <= maximum, 'invalid ' + label)
    return value


def uint(value, maximum, label):
    require(type(value) is int and 0 <= value <= maximum, 'invalid ' + label)
    return value


def index(value, values, label):
    require(value in values, f'unknown {label}: {value!r}')
    return values.index(value)


def name(value):
    require(type(value) is str and re.fullmatch(vocabulary.NAME_PATTERN, value), 'invalid authored name')
    return value


def mask(values, vocabulary):
    array(values, len(vocabulary), 'mask')
    result = 0
    for value in values:
        bit = 1 << index(value, vocabulary, 'mask symbol')
        require(not result & bit, 'duplicate mask symbol')
        result |= bit
    return result


def unmask(bits, vocabulary):
    return [v for i, v in enumerate(vocabulary) if bits & 1 << i]


def context_info(context):
    context = vocabulary._context(context)
    require(not context['socd'], 'ABI3 requires empty Config socd_pairs')
    menu_target = next((r['activates'] for r in context['remaps'] if r['physical'] == 'MB1'), 'MB1')
    return hashlib.sha256(vocabulary.context_bytes(context)).digest(), menu_target


def token(value, predicates, menu_target):
    if value == 'false':
        return 0
    if value == 'true':
        return 65535
    require(type(value) is str and ':' in value, 'expected typed upstream signal')
    kind, ref = value.split(':', 1)
    if kind == 'condition':
        return 0x3001 + index(ref, predicates, 'earlier predicate')
    require(kind in ('original', 'preSocd') and ref != 'MB1' and
            (kind != 'preSocd' or ref != menu_target), 'forbidden token or menu input')
    return (0 if kind == 'original' else 0x1000) + index(ref, vocabulary.INPUTS, 'input') + 1


def untoken(code, predicates):
    if code in (0, 65535):
        return 'true' if code else 'false'
    kind, ident = divmod(code, 4096)
    if kind == 3 and 1 <= ident <= len(predicates):
        return 'condition:' + predicates[ident-1]
    require(kind in (0, 1) and 1 <= ident <= len(vocabulary.INPUTS), 'invalid predicate token')
    return ('original:' if kind == 0 else 'preSocd:') + vocabulary.INPUTS[ident-1]


def directions_mask(values):
    bits = mask(values, vocabulary.DIRECTIONS)
    require(not (bits & (bits >> 1) & 0x55), 'opposite directions in one bundle')
    return bits


def encode_bundle(bundle, modifiers):
    keys(bundle, ('directions', 'digital', 'modifier'))
    role = 0 if bundle['modifier'] is None else index(bundle['modifier'], modifiers, 'modifier') + 1
    return struct.pack('<BHB', directions_mask(bundle['directions']), mask(bundle['digital'], vocabulary.OUTPUTS), role)


def digest(body):
    return hashlib.sha256(DOMAIN + body[:60] + body[92:]).digest()


def compile_body(source):
    keys(source, ('formatVersion', 'preprocessing', 'axisPolicies', 'predicates', 'groups', 'modifiers',
                  'assets', 'effects', 'triggers', 'gates', 'dpad'), ('bundleAssets',))
    require(type(source['formatVersion']) is int and source['formatVersion'] == 3, 'expected formatVersion 3')
    context_digest, menu_target = context_info(source['preprocessing'])
    keys(source['axisPolicies'], AXES)
    policies = bytes(index(source['axisPolicies'][axis], POLICIES, 'SOCD policy') for axis in AXES)
    modifiers = [name(m) for m in array(source['modifiers'], 16, 'modifiers')]
    require(len(set(modifiers)) == len(modifiers), 'duplicate modifier')
    predicates, descriptors, tokens = [], bytearray(), bytearray()
    for item in array(source['predicates'], 96, 'predicates'):
        keys(item, ('name', *CLAUSES))
        pred_name = name(item['name'])
        require(pred_name not in predicates, 'duplicate predicate')
        shape = 0
        for clause, limit, shift in zip(CLAUSES, (2, 4, 9), (0, 2, 5)):
            terms = array(item[clause], limit, clause + ' terms')
            shape |= len(terms) << shift
            for term in terms:
                tokens.extend(struct.pack('<H', token(term, predicates, menu_target)))
        descriptors.extend(struct.pack('<H', shape))
        predicates.append(pred_name)
    require(len(tokens) <= 2 * 768, 'predicate token limit')

    keys(source['gates'], GATES)
    gates = [token(source['gates'][g], predicates, menu_target) for g in GATES]
    keys(source['dpad'], DPAD)
    require(all(type(source['dpad'][g]) is bool for g in DPAD), 'invalid D-pad flag')
    flags = sum(1 << i for i,g in enumerate(DPAD) if source['dpad'][g])

    bundles = {encode_bundle(b, modifiers) for b in array(source.get('bundleAssets', []), 187, 'bundle assets')}
    groups = []
    for group in array(source['groups'], 59, 'groups'):
        keys(group, ('physical', 'base', 'overrides'))
        physical = index(group['physical'], vocabulary.INPUTS, 'physical input') + 1
        require(physical != 49, 'menu-owned group')
        base = encode_bundle(group['base'], modifiers)
        overrides = []
        for o in array(group['overrides'], 8, 'group overrides'):
            keys(o, ('predicate', 'priority', 'bundle'))
            overrides.append((uint(o['priority'], 65535, 'override priority'),
                              index(o['predicate'], predicates, 'predicate'), encode_bundle(o['bundle'], modifiers)))
        require(len(overrides) == len({o[0] for o in overrides}) == len({o[1] for o in overrides}),
                'ambiguous group priority or duplicate predicate')
        bundles.add(base)
        bundles.update(o[2] for o in overrides)
        groups.append((physical, base, sorted(overrides)))
    require(len({g[0] for g in groups}) == len(groups), 'duplicate group input')
    bundle_bank = sorted(bundles)
    require(len(bundle_bank) <= 187, 'bundle limit')
    assignment, overrides = bytearray(), bytearray()
    for physical, base, choices in sorted(groups):
        assignment.extend((physical, bundle_bank.index(base), len(choices)))
        for _, pred, b in choices:
            overrides.extend((pred, bundle_bank.index(b)))
    require(len(overrides) <= 256, 'override limit')

    require(type(source['assets']) is dict, 'expected named assets')
    assets = {}
    for key, points in source['assets'].items():
        name(key)
        require(type(points) is list and len(points) in (1, 9), 'asset needs one or nine points')
        raw = bytearray()
        for point in points:
            require(type(point) is list and len(point) == 2, 'point needs two coordinates')
            raw.extend(uint(n, 255, 'coordinate') for n in point)
        assets[key] = bytes(raw)
    maps = sorted({v for v in assets.values() if len(v) == 18})
    fixed = sorted({v for v in assets.values() if len(v) == 2})
    require(len(maps) <= 128 and len(fixed) <= 128, 'coordinate bank limit')

    effects = {}
    for e in array(source['effects'], 128, 'effects'):
        keys(e, ('target', 'priority', 'asset', 'when', 'modifiers', 'xSource', 'ySource'),
             ('excludeModifiers', 'requireAxes', 'neutralAxes', 'skipWhenDpadBypass'))
        key = (index(e['target'], STICKS, 'target'), uint(e['priority'], 255, 'effect priority'))
        require(key not in effects, 'duplicate target priority')
        require(type(e['asset']) is str and e['asset'] in assets, 'unknown coordinate asset')
        raw = assets[e['asset']]
        selector = index(e['xSource'], X_SOURCES, 'X selector') | index(e['ySource'], Y_SOURCES, 'Y selector') << 2
        if len(raw) == 2:
            require(selector == 0, 'fixed effect must use neutral selectors')
            selector |= 16
        skip = e.get('skipWhenDpadBypass', False)
        require(type(skip) is bool and (not skip or (key[0] == 0 and key[1] < 255)), 'invalid D-pad bypass')
        selector |= int(skip) << 5
        slot = (fixed if len(raw) == 2 else maps).index(raw)
        gate = token(e['when'], predicates, menu_target)
        required = mask(e['modifiers'], modifiers)
        forbidden = mask(e.get('excludeModifiers', []), modifiers)
        nonneutral = mask(e.get('requireAxes', []), AXES)
        neutral = mask(e.get('neutralAxes', []), AXES)
        require(not required & forbidden and not nonneutral & neutral, 'contradictory effect masks')
        if key[1] == 255:
            require(gate == 65535 and not (required or forbidden or nonneutral or neutral), 'conditional fallback')
        effects[key] = struct.pack('<BBHHHBBBB', *key, gate, required, forbidden, slot, selector, nonneutral, neutral)
    require(all((target, 255) in effects for target in range(2)), 'missing stick fallback')

    triggers = {}
    for t in array(source['triggers'], 32, 'triggers'):
        keys(t, ('target', 'priority', 'when', 'value'))
        key = index(t['target'], TRIGGERS, 'trigger'), uint(t['priority'], 255, 'trigger priority')
        require(key not in triggers, 'duplicate trigger priority')
        triggers[key] = struct.pack('<BBHB', *key, token(t['when'], predicates, menu_target), uint(t['value'], 255, 'trigger'))
    data = b''.join([descriptors, tokens, *bundle_bank, assignment, overrides, *maps, *fixed,
                     *(effects[k] for k in sorted(effects)), *(triggers[k] for k in sorted(triggers))])
    size = 104 + len(data)
    require(size <= MAX_BODY, 'body exceeds 3336 bytes')
    header = bytearray(104)
    struct.pack_into('<4sHHH', header, 0, b'GNP5', 3, 3, size)
    header[10:20] = bytes((len(predicates), len(groups), len(overrides)//2, len(bundles), len(modifiers),
                           len(maps), len(fixed), len(effects), len(triggers), flags))
    header[20:24] = policies
    struct.pack_into('<H', header, 24, len(tokens)//2)
    header[28:60] = context_digest
    struct.pack_into('<HHH', header, 92, *gates)
    header[60:92] = digest(header + data)
    return bytes(header) + data


def decode_body(body, context):
    """Reconstruct executable source using stable ordinal labels for anonymous wire objects."""
    require(isinstance(body, bytes) and 104 <= len(body) <= MAX_BODY, 'invalid native body length')
    require(struct.unpack_from('<4sHHH', body) == (b'GNP5', 3, 3, len(body)), 'ABI3 identity or extent')
    require(not any(body[26:28] + body[98:104]) and body[60:92] == digest(body), 'reserved bytes or digest')
    require(body[28:60] == context_info(context)[0], 'Config context mismatch')
    np, ng, no, nb, nm, nn, nf, ne, nt, flags = body[10:20]
    nterms = struct.unpack_from('<H', body, 24)[0]
    require(np <= 96 and ng <= 59 and no <= 128 and nb <= 187 and nm <= 16 and nn <= 128 and nf <= 128
            and 2 <= ne <= 128 and nt <= 32 and flags <= 7 and nterms <= 768 and max(body[20:24]) < 6,
            'header count, flag or policy')
    require(len(body) == 104+2*np+2*nterms+4*nb+3*ng+2*no+18*nn+2*nf+12*ne+5*nt, 'section extents')
    pos = 104

    def records(fmt, count):
        nonlocal pos
        end = pos + struct.calcsize(fmt)*count
        values = list(struct.iter_unpack(fmt, body[pos:end]))
        pos = end
        return values

    shapes = records('<H', np)
    terms = [v for v, in records('<H', nterms)]
    predicates, predicate_names = [], []
    term = 0
    for i, (shape,) in enumerate(shapes):
        counts = (shape & 3, (shape >> 2) & 7, (shape >> 5) & 15)
        require(shape < 512 and all(c <= limit for c,limit in zip(counts,(2,4,9))), 'predicate shape')
        identifier = f'p{i+1}'
        p = {'name': identifier}
        for clause, n in zip(CLAUSES, counts):
            p[clause] = [untoken(c, predicate_names) for c in terms[term:term+n]]
            term += n
        predicates.append(p)
        predicate_names.append(identifier)
    require(term == len(terms), 'predicate token extent')
    modifiers = [f'm{i+1}' for i in range(nm)]
    bundles = []
    for directions, digital, role in records('<BHB', nb):
        require(role <= nm and digital < (1 << len(vocabulary.OUTPUTS)), 'bundle output or modifier')
        bundles.append({'directions': unmask(directions, vocabulary.DIRECTIONS), 'digital': unmask(digital, vocabulary.OUTPUTS),
                        'modifier': modifiers[role-1] if role else None})
    groups0 = records('<BBB', ng)
    choices = records('<BB', no)
    groups = []
    ov = 0
    for physical, base, n in groups0:
        require(1 <= physical <= 60 and base < nb and n <= 8 and ov+n <= no, 'group reference')
        ovs = []
        for priority, (pred, bundle_id) in enumerate(choices[ov:ov+n]):
            require(pred < np and bundle_id < nb, 'override reference')
            ovs.append(dict(predicate=predicate_names[pred], priority=priority, bundle=bundles[bundle_id]))
        groups.append(dict(physical=vocabulary.INPUTS[physical-1], base=bundles[base], overrides=ovs))
        ov += n
    require(ov == no, 'override extent')
    assets = {}
    for typ, n, size in (('map', nn, 18), ('point', nf, 2)):
        for i, (raw,) in enumerate(records(f'<{size}s', n)):
            assets[f'{typ}{i}'] = [list(pair) for pair in struct.iter_unpack('BB',raw)]
    effects = []
    for target, priority, gate, required, forbidden, asset, sels, nonneutral, neutral in records('<BBHHHBBBB', ne):
        fixed = bool(sels & 16)
        x, y = sels & 3, (sels >> 2) & 3
        require(target < 2 and required < 1<<nm and forbidden < 1<<nm and max(nonneutral, neutral) <= 15
                and sels < 64 and x < 3 and y < 3 and asset < (nf if fixed else nn), 'invalid coordinate effect')
        effects.append(dict(target=STICKS[target], priority=priority, when=untoken(gate, predicate_names),
                            modifiers=unmask(required, modifiers), excludeModifiers=unmask(forbidden, modifiers),
                            asset=f'{"point" if fixed else "map"}{asset}', xSource=X_SOURCES[x], ySource=Y_SOURCES[y],
                            requireAxes=unmask(nonneutral, AXES), neutralAxes=unmask(neutral, AXES),
                            skipWhenDpadBypass=bool(sels & 32)))
    triggers = []
    for target, priority, gate, value in records('<BBHB', nt):
        require(target < 2, 'invalid analog trigger target')
        triggers.append(dict(target=TRIGGERS[target], priority=priority, when=untoken(gate, predicate_names), value=value))
    source = dict(formatVersion=3, preprocessing=vocabulary._context(context), modifiers=modifiers, assets=assets,
                  predicates=predicates, groups=groups, effects=effects, triggers=triggers, bundleAssets=bundles,
                  axisPolicies=dict(zip(AXES, (POLICIES[i] for i in body[20:24]))),
                  gates=dict(zip(GATES, (untoken(t,predicate_names) for t in struct.unpack_from('<HHH',body,92)))),
                  dpad={g: bool(flags & 1<<i) for i,g in enumerate(DPAD)})
    # Compilation verifies relational invariants, canonical bank and record ordering and menu provenance.
    require(compile_body(source) == body, 'noncanonical or invalid body')
    return source


def wrap(body):
    require(type(body) is bytes and 128 <= len(body) <= MAX_BODY, 'invalid body extent')
    return b'\x08\x05\x42' + bytes((128 | (len(body)&127), len(body)//128)) + body


def report(body):
    wrapper = wrap(body)
    return dict(bodyBytes=len(body), bodySha256=hashlib.sha256(body).hexdigest(),
                wrapperBytes=len(wrapper), wrapperSha256=hashlib.sha256(wrapper).hexdigest(),
                programSha256=body[60:92].hex(), preprocessingSha256=body[28:60].hex(),
                ninePointAssetBytes=18*body[15], fixedAssetBytes=2*body[16], effectBytes=12*body[17])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    compiler = commands.add_parser('compile')
    compiler.add_argument('source', type=Path)
    compiler.add_argument('--body', type=Path)
    compiler.add_argument('--wrapper', type=Path)
    decoder = commands.add_parser('decode')
    decoder.add_argument('body', type=Path)
    decoder.add_argument('context', type=Path)
    args = parser.parse_args()
    if args.command == 'decode':
        print(vocabulary.dump_profile(decode_body(args.body.read_bytes(), vocabulary.load_json(args.context))), end='')
        return
    authored = args.source.read_bytes()
    src = vocabulary.parse_json(authored.decode("utf-8"))
    body = compile_body(src)
    decode_body(body, src['preprocessing'])
    if args.body:
        args.body.write_bytes(body)
    if args.wrapper:
        args.wrapper.write_bytes(wrap(body))
    print(json.dumps(dict(report(body), sourceSha256=hashlib.sha256(authored).hexdigest()), indent=2))


if __name__ == '__main__':
    main()
