"""Specification model. Operates on source objects and sets, independently of native byte offsets."""
from glyph_bundle_native import AXES, STICKS, TRIGGERS
from glyph_profile_context import OUTPUTS, DIRECTIONS


class Axis:
    def __init__(self):
        self.previous = set()
        self.winner = None
        self.locked = set()

    def sample(self, policy, held):
        rises = held - self.previous
        self.previous = held.copy()
        self.locked.intersection_update(held)
        if policy in ('last', 'lastNoReactivation'):
            if len(held) < 2:
                self.winner = next(iter(held - self.locked), None)
            elif len(rises) == 2:
                self.winner = None
            elif rises:
                self.winner = next(iter(rises))
                if policy == 'lastNoReactivation':
                    self.locked.update(held - rises)
            return set() if self.winner is None else {self.winner}
        if len(held) < 2 or policy == 'off':
            return held
        return {'neutral': set(), 'preferNegative': {-1}, 'preferPositive': {1}}[policy]


def trace(source, samples):
    axes = [Axis() for _ in AXES]
    mapping = {}
    for entry in source['preprocessing']['remaps']:
        mapping.setdefault(entry['physical'], entry['activates'])
    result = []
    for sample in samples:
        held = set(sample)
        remapped = {mapping.get(s, s) for s in held} - {'none'}
        active = {'true', *('original:' + s for s in held), *('preSocd:' + s for s in remapped)}
        for p in source['predicates']:
            if set(p['all']) <= active and (not p['any'] or active.intersection(p['any'])) and not active.intersection(p['none']):
                active.add('condition:' + p['name'])
        directions, digital, roles = set(), set(), set()
        for g in source['groups']:
            if g['physical'] not in held:
                continue
            eligible = [o for o in g['overrides'] if 'condition:' + o['predicate'] in active]
            b = min(eligible, key=lambda o: o['priority'])['bundle'] if eligible else g['base']
            directions.update(b['directions'])
            digital.update(b['digital'])
            if b['modifier'] is not None:
                roles.add(b['modifier'])
        signs, cardinals, nonneutral = [], 0, set()
        for i, (axis_name, machine) in enumerate(zip(AXES, axes)):
            sides = {side for side, d in zip((-1, 1), DIRECTIONS[2*i:2*i+2]) if d in directions}
            cleaned = machine.sample(source['axisPolicies'][axis_name], sides)
            signs.append(min(cleaned, default=0))
            if cleaned:
                nonneutral.add(axis_name)
            cardinals |= sum(1 << (2*i+j) for j,side in enumerate((-1, 1)) if side in cleaned)
        dpad_active = source['gates']['dpad'] in active
        sticks = {}
        for target in STICKS:
            candidates = [e for e in source['effects'] if e['target'] == target and e['when'] in active
                          and set(e['modifiers']) <= roles and not roles.intersection(e.get('excludeModifiers', ()))
                          and set(e.get('requireAxes', ())) <= nonneutral and not nonneutral.intersection(e.get('neutralAxes', ()))
                          and not (dpad_active and source['dpad']['bypassLeftStick'] and e.get('skipWhenDpadBypass'))]
            e = min(candidates, key=lambda r: r['priority'])
            points = source['assets'][e['asset']]
            x = {'neutralX': 0, 'lsX': signs[0], 'rsX': signs[2]}[e['xSource']]
            y = {'neutralY': 0, 'lsY': signs[1], 'rsY': signs[3]}[e['ySource']]
            sticks[target] = points[0 if len(points) == 1 else 4+3*y+x]
        triggers = []
        for target in TRIGGERS:
            candidates = [r for r in source['triggers'] if r['target'] == target and r['when'] in active]
            triggers.append(min(candidates, key=lambda r:r['priority'])['value'] if candidates else 0)
        projected = (15 if source['gates']['leftStickDigital'] in active and
                     not (dpad_active and source['dpad']['suppressLeftStickDigital']) else 0)
        if source['gates']['rightStickDigital'] in active:
            projected |= 240
        result.append(dict(held=list(sample), digital=sum(1 << OUTPUTS.index(d) for d in digital),
                           cardinals=cardinals, digitalCardinals=cardinals & projected,
                           dpad=(cardinals & 15) if dpad_active and source['dpad']['routeToDpad'] else 0,
                           ls=sticks['leftStick'], rs=sticks['rightStick'], triggers=triggers))
    return result
