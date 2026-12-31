"""Build the Mk6 UF2 pair offline. Never access a controller or a mount point."""
import argparse
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
UPSTREAM = ROOT / 'third_party/glyph-nuker'
FLASH, START, END = 0x10000000, 0x1017f000, 0x101ff000
RESET = (END - START) // 256
PAGES_PER_SECTOR = 4096 // 256
SOURCES = {
    ".gitignore": "2a0acd760ffd6bef0a5dd77c9f1b600c52407ed5f67022c7a59200e46a3a57be",
    "build.zig": "a859ac30418ed7648983d97892c5f8d488ecee1c2a34a40c11ab6caa6ccf3e0a",
    "build.zig.zon": "5b277172c92caa913e5cd0f16d0c2e41c6b535cd8ca626c795c90fe5803fbaa3",
    "src/main.zig": "ba3484e09885c64fba88505016f99f37ab0461672b52890324012783e3cc0ec7",
    "src/root.zig": "af72817e78c91a9e6f3a9a77be3aba581b3ec2efa6a2a3ab57616ddd6f63e99c"
}


def demand(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verify_layout(link):
    # A missing extension, shifted bank or scratch data invalidates the scan.
    for name, value in (('__StackBottom', 0x20041000), ('__StackTop', 0x20042000),
                        ('__StackOneBottom', 0x20040800), ('__StackOneTop', 0x20041000),
                        ('__scratch_y_end__', 0x20041000), ('__StackLimit', 0x20040000)):
        matches = re.findall(r'^\s*(0x[0-9a-fA-F]+)\s+' + name + r' =', link, re.M)
        demand(len(matches) == 1 and int(matches[0], 16) == value, 'stack layout mismatch ' + name)
    for name, value in (('_FS_start', START), ('_FS_end', END), ('_EEPROM_start', END)):
        found = re.findall(r'PROVIDE\s*\(' + name + r'\s*=\s*(0x[0-9a-fA-F]+)\)', link)
        demand(len(found) == 1 and int(found[0], 16) == value, 'linker layout mismatch ' + name)


def verify(image, binary, fresh):
    count = (len(binary) + 255) // 256
    # Fresh alone completes the last program sector before the address jump.
    program = ((len(binary) + 4095) // 4096) * PAGES_PER_SECTOR if fresh else count
    total = program + (RESET if fresh else 0)
    demand(count > 0 and FLASH + 256 * program <= START, 'empty or overlapping program')
    demand(len(image) == 512 * total, 'wrong UF2 length')
    for index in range(total):
        pos = index * 512
        addr = FLASH + index * 256 if index < program else START + (index-program)*256
        expected = (0x0A324655, 0x9E5D5157, 0x2000, addr, 256, index, total, 0xE48BFF56)
        demand(struct.unpack_from('<8I', image, pos) == expected, f'bad header {index}')
        payload = binary[256*index:256*(index+1)]
        if count <= index < program:
            payload = b'\xff' * 256
        demand(image[pos+32:pos+508] == payload.ljust(476, b'\0'), f'bad payload {index}')
        demand(image[pos+508:pos+512] == bytes.fromhex('306fb10a'), f'bad trailer {index}')
    return total


def reset_input(update):
    """Pad only the verified input to the upstream Fresh postprocessor."""
    # RP2040 B2 bootrom/virtual_disk.c tracks erases by blockNo / 16,
    # but erases the physical sector containing the first page in that group.
    # A sparse jump mid-group can erase pages that were just programmed.
    count = len(update) // 512
    total = count + (-count % PAGES_PER_SECTOR)
    demand(total * 512 <= 2_000_000, 'upstream input limit')
    result = bytearray(update)
    for i in range(count, total):
        page = bytearray(update[:512])
        struct.pack_into('<I', page, 12, FLASH + i * 256)
        struct.pack_into('<I', page, 20, i)
        page[32:288] = b'\xff' * 256
        result.extend(page)
    for i in range(total):
        struct.pack_into('<I', result, i * 512 + 24, total)
    return result


def compile_tool(work):
    for path, sha in SOURCES.items():
        demand(digest((UPSTREAM / path).read_bytes()) == sha, 'postprocessor source changed')
    zig = shutil.which('zig')
    demand(zig and subprocess.check_output([zig, 'version']).strip() == b'0.15.2', 'need Zig 0.15.2')
    caches = ['--cache-dir', str(work/'cache'), '--global-cache-dir', str(work/'global')]
    if sys.platform == 'darwin':
        # Use the local SDK linker for the native host executable.
        obj = work/'host.o'
        subprocess.run([zig, 'build-obj', '-O', 'ReleaseSmall', '--dep', 'glyph_nuker',
                        '-Mroot=src/main.zig', '-Mglyph_nuker=src/root.zig', '-lc',
                        '-fcompiler-rt', '-femit-bin='+str(obj), *caches], cwd=UPSTREAM, check=True)
        subprocess.run(['cc', str(obj), '-o', str(work/'nuker')], check=True)
        return work/'nuker'
    subprocess.run([zig, 'build', '-Doptimize=ReleaseSmall', '--prefix', str(work),
                    *caches], cwd=UPSTREAM, check=True)
    return work/'bin/glyph_nuker'


def package(build, out):
    version = (ROOT/'VERSION').read_text().strip()
    demand(re.fullmatch(r'v\d+\.\d+\.\d+(?:-beta\.\d+(?:\.\d+)?)?', version), 'wrong version')
    verify_layout((build/'firmware.map').read_text())
    binary = (build/'firmware.bin').read_bytes()
    update = (build/'firmware.uf2').read_bytes()
    verify(update, binary, False)
    padded = reset_input(update)
    with tempfile.TemporaryDirectory() as scratch:
        tmp = Path(scratch)
        (tmp/'input.uf2').write_bytes(padded)
        subprocess.run([compile_tool(tmp), 'input.uf2'], cwd=tmp, check=True)
        fresh = (tmp/'input_with_config_reset.uf2').read_bytes()
    verify(fresh, binary, True)
    out.mkdir(mode=0o700)
    sums = []
    for name, data in [('update', update), ('fresh', fresh)]:
        file = out / f'glyph-expanded-{version}-{name}.uf2'
        with file.open('xb') as f:
            f.write(data)
        sums.append(f"{digest(data)}  {file.name}\n")
        print(digest(data), file.name, len(data), 'bytes')
    (out / 'SHA256SUMS').write_text(''.join(sums), encoding='ascii')


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('new_output_directory', type=Path)
    package(ROOT/'.pio/build/glyph_mk6', cli.parse_args().new_output_directory)
