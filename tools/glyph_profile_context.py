"""JSON and preprocessing helpers for the ABI3 bundle compiler."""
import copy
import json
from pathlib import Path
import re
import struct

INPUTS=tuple(f'{p}{i}' for p,n in [('LF',16),('RF',16),('LT',8),('RT',8),('MB',12)] for i in range(1,n+1))
# Bundle bits 0..11 match OutputState. L3/R3 use wire bits 12/13 and
# OutputState bits 16/17. buttonR (bit 5) differs from triggerRDigital (bit 7).
OUTPUTS=('buttonA','buttonB','buttonX','buttonY','buttonL','buttonR','triggerLDigital','triggerRDigital','start','select','home','capture',
         'leftStickClick','rightStickClick')
DIRECTIONS=('leftStickLeft','leftStickRight','leftStickDown','leftStickUp','rightStickLeft','rightStickRight','rightStickDown','rightStickUp')
NAME_PATTERN=r'^[A-Za-z][A-Za-z0-9_-]{0,63}$'

def _require(ok,message):
    if not ok:raise ValueError(message)

def _pairs(pairs):
    result={}
    for key,value in pairs:
        _require(key not in result,'duplicate JSON key: '+key);result[key]=value
    return result

def dump_profile(profile):
    """Readable JSON with each raw coordinate pair kept on one line."""
    text=json.dumps(profile,indent=2,ensure_ascii=False)
    return re.sub(r'\[\n\s+(\d+),\n\s+(\d+)\n\s+\]',r'[\1, \2]',text)+'\n'

def parse_json(text):
    return json.loads(text,object_pairs_hook=_pairs,parse_constant=lambda x:(_ for _ in ()).throw(ValueError('invalid JSON constant '+x)))

def load_json(path):
    return parse_json(Path(path).read_text())

def _context(context):
    """Normalize human context or strict preprocessing-only protobuf JSON."""
    _require(type(context) is dict,'preprocessing must be object')
    if 'mode' in context:result=copy.deepcopy(context)
    else:
        _require(context.keys()<={'modeId','buttonRemapping','socdPairs','mode_id','button_remapping','socd_pairs'},'unknown preprocessing context fields')
        def field(o,a,b,default=None):
            _require(not(a in o and b in o),'duplicate preprocessing aliases');return o.get(a,o.get(b,default))
        mode=field(context,'modeId','mode_id')
        _require(type(mode) is int and mode==3 or mode=='MODE_ULTIMATE','context must be MODE_ULTIMATE')
        def button(v):
            if type(v) is int:
                _require(0<=v<=60,'input ID out of range');return INPUTS[v-1] if v else 'none'
            _require(type(v) is str,'invalid input symbol')
            return 'none' if v=='BTN_UNSPECIFIED' else v.removeprefix('BTN_')
        result={'mode':'MODE_ULTIMATE','remaps':[],'socd':[]}
        remaps=field(context,'buttonRemapping','button_remapping',[]);pairs=field(context,'socdPairs','socd_pairs',[])
        _require(type(remaps) is list and type(pairs) is list,'preprocessing entries must be arrays')
        for r in remaps:
            _require(type(r) is dict and r.keys()<={'physicalButton','physical_button','activates'},'invalid remap fields')
            result['remaps'].append({'physical':button(field(r,'physicalButton','physical_button')),'activates':button(r.get('activates',0))})

        _require(not pairs, 'ABI3 requires empty Config socd_pairs')
    _require(result.keys() == {'mode','remaps','socd'} and result['mode'] == 'MODE_ULTIMATE', 'invalid preprocessing context')
    _require(result['socd'] == [], 'ABI3 requires empty Config socd_pairs')
    _require(type(result['remaps']) is list and len(result['remaps']) <= 60, 'invalid remap count')
    for item in result['remaps']:
        _require(type(item) is dict and item.keys() == {'physical','activates'}, 'invalid remap')
        _require(item['physical'] in INPUTS and item['activates'] in ('none', *INPUTS), 'invalid remap input')
    return result


def context_bytes(context):
    remaps = _context(context)['remaps']
    data = bytearray(b'Glyph.Native.Preprocess.v1\0')
    data += struct.pack('<HB', 3, len(remaps))
    for item in remaps:
        data.extend((INPUTS.index(item['physical']) + 1,
                     0 if item['activates'] == 'none' else INPUTS.index(item['activates']) + 1))
    data.append(0)  # No Config SOCD pairs
    return bytes(data)
