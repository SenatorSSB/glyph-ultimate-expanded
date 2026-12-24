#!/usr/bin/env python3
"""Regenerate the current Config validator tables from schema/haybox using grpcio-tools.

Run in the source root. Default compares the complete include. --emit writes
only to standard output. The three historical header lines identify the original
snapshot, not the current files. No device, firmware, or schema writes.
"""
import argparse
from pathlib import Path
import re
import sys
import tempfile

from google.protobuf import descriptor_pb2 as pb
from grpc_tools import protoc


HEADER = """// Generated from the exact frozen Config schema/options. No mutable storage.
// config.proto SHA256 1b781f97e8a93c8840d26698e8c802b366feb812afb7ad45f06c5d3d9ad5ee33
// config.options SHA256 d2f886060b40a9d61810904990f40ea252bb60c4b6d0717d3d145ffcb7855db1
"""
F = pb.FieldDescriptorProto


def demand(condition, message):
    if not condition:
        raise ValueError(message)


def options(path):
    result = {}
    for number, line in enumerate(path.read_text().splitlines(), 1):
        line = line.partition('#')[0].strip()
        if not line:
            continue
        match = re.fullmatch(r'(\w+(?:\.\w+)?)\s+(\w+):\s*(\w+)', line)
        demand(match, f'unrecognized option on line {number}')
        name, key, value = match.groups()
        record = result.setdefault(name, {})
        demand(key not in record, f'duplicate option on line {number}')
        record[key] = value
    return result


def compile_schema(folder):
    with tempfile.TemporaryDirectory() as work:
        dest = Path(work) / 'config.pb'
        status = protoc.main(['protoc', '-I' + str(folder),
                              '--descriptor_set_out=' + str(dest), 'config.proto'])
        demand(status == 0, 'schema compilation failed')
        schema, = pb.FileDescriptorSet.FromString(dest.read_bytes()).file
    demand(schema.syntax == 'proto3' and not schema.package and not schema.dependency,
           'expected a standalone proto3 schema')
    return schema


def generate(folder):
    schema = compile_schema(folder)
    opts = options(folder / 'config.options')
    messages = {m.name: m for m in schema.message_type}
    enums = {e.name: e for e in schema.enum_type}
    selected = set()

    def visit(name, path):
        demand(name not in path and len(path) < 4, 'Config exceeds the validator stack')
        msg = messages[name]
        demand(not msg.oneof_decl and not msg.nested_type, 'unsupported message form')
        selected.add(name)
        for field in msg.field:
            if field.type == F.TYPE_MESSAGE:
                visit(field.type_name.removeprefix('.'), path + (name,))

    visit('Config', ())
    names = sorted(selected)
    demand(len(names) < 255, 'message index overflow')
    fields, rows, masks = [], [], []
    count = 0
    for name in names:
        msg = messages[name]
        demand(0 < len(msg.field) <= 32, 'unsupported field count')
        expected = {name + '.' + field.name for field in msg.field}
        demand(all(k in expected for k in opts if k.startswith(name + '.')), 'unused field option')
        fields.append('    // ' + name)
        first, required = count, 0
        for i, f in enumerate(sorted(msg.field, key=lambda x: x.number)):
            demand(f.type in (2, 4, 8, 9, 11, 12, 13, 14), 'unsupported wire type')
            spec = opts.get(name + '.' + f.name, {})
            demand(spec.keys() <= {'int_size', 'type', 'fixed_length', 'max_length',
                                  'max_count', 'max_size'}, 'unknown field option')
            repeated = f.label == F.LABEL_REPEATED
            fixed = f.type == F.TYPE_BYTES and spec.get('fixed_length') == 'true'
            callback = spec.get('type') == 'FT_CALLBACK'
            demand('type' not in spec or callback, 'unsupported callback')
            demand(not callback or f.type == F.TYPE_BYTES, 'unsupported callback kind')
            demand('fixed_length' not in spec or fixed or repeated, 'unsupported fixed length')
            # The unused secondary backend list has no static Nanopb bound.
            if repeated and 'max_count' not in spec:
                demand((name, f.name) == ('CommunicationBackendConfig', 'secondary_backends'),
                       'unexpected unbounded repeated field')
                callback = True
            flags = int(repeated) + 2 * callback + 4 * fixed
            if fixed:
                required |= 1 << i
            bound_key = 'max_count' if repeated else {9: 'max_length', 12: 'max_size'}.get(f.type)
            bound = int(spec.get(bound_key, 0))
            demand({k for k in spec if k.startswith('max_')} <= {bound_key}, 'unexpected bound')
            demand(not bound_key or callback or bound > 0, 'unbounded field')
            demand(bound <= 65535 and f.number <= 65535, 'field size overflow')
            default = 32 if f.type in (F.TYPE_ENUM, F.TYPE_UINT32) else 64
            bits = int(spec.get('int_size', 'IS_' + str(default)).removeprefix('IS_'))
            demand(bits in (8, 16, 32, 64), 'unsupported field width')
            child = enum = 255
            target = f.type_name.removeprefix('.')
            if f.type == F.TYPE_MESSAGE:
                child = names.index(target)
            if f.type == F.TYPE_ENUM:
                values = {v.number for v in enums[target].value}
                demand(all(0 <= v < 64 for v in values), 'enum mask overflow')
                mask = sum(1 << v for v in values)
                if mask not in masks:
                    masks.append(mask)
                enum = masks.index(mask)
                demand(enum < 255, 'enum index overflow')
            values = f.number, bound, f.type, flags, bits, child, enum
            fields.append('    {' + ', '.join(map(str, values)) + '},')
            count += 1
        rows.append(f'    {{{first}, {count - first}, {required}}}, // {name}')
    # Historical decoding has two message indices compiled into the validator.
    demand(names[10] == 'GameModeConfig' and names[16] == 'UltimateProfile',
           'historical message offsets changed')
    return HEADER + '\n'.join([
        'constexpr Field fields[] = {', *fields, '};',
        'constexpr Message messages[] = {', *rows, '};',
        'constexpr uint64_t enum_sets[] = {',
        *(f'    UINT64_C(0x{mask:016x}),' for mask in masks), '};',
        f'constexpr uint8_t config_message = {names.index("Config")};', ''
    ])


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--emit', action='store_true')
    result = generate(Path('schema/haybox')).encode()
    if cli.parse_args().emit:
        sys.stdout.buffer.write(result)
    else:
        demand(result == Path('src/core/ConfigWireMetadata.inc').read_bytes(),
               'Config metadata mismatch')
        print('Config metadata reproduced', len(result), 'bytes')
