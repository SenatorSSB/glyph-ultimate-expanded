"""Mutation checks against actual output, with synthetic negative controls."""
from firmware_pair import ROOT, RESET, reset_input, verify, verify_layout
import json
import random
import subprocess
import struct
import sys
from pathlib import Path

def rejects(fn, *args):
    try:
        fn(*args)
    except ValueError:
        return
    raise AssertionError('unsafe image or layout accepted')

# Independent model of RP2040 B2 bootrom/virtual_disk.c, _write_uf2_page.
# A first-seen block-number group erases the physical sector of that block.
# Later pages only clear bits. Successful writes, no intervening restart.
def program(image, initial, order):
    flash = bytearray(initial)
    seen, erased = set(), set()
    for pos in order:
        block = image[512*pos:512*(pos+1)]
        addr, size, number = struct.unpack_from('<III', block, 12)
        if number in seen:
            continue
        seen.add(number)
        offset = addr - 0x10000000
        if size != 256 or offset % 256 or not 0 <= offset <= len(flash)-256:
            raise AssertionError('unsafe page')
        group = number // 16
        if group not in erased:
            erased.add(group)
            start = offset & ~4095
            flash[start:start+4096] = b'\xff' * 4096
        flash[offset:offset+256] = bytes(a & b for a, b in
                                       zip(flash[offset:offset+256], block[32:288]))
    return flash


def check_programming(image, binary, fresh):
    # Derive the entire expected chip from BIN and pre-existing media alone.
    # This includes the unused tail of the last sector, gap and reserved sector.
    pages = (len(binary)+255)//256
    end = (len(binary)+4095) & ~4095
    initial = bytes(range(256))*8192
    expected = bytearray(initial)
    expected[:end] = binary.ljust(pages*256, b'\0').ljust(end, b'\xff')
    if fresh:
        expected[0x17f000:0x1ff000] = bytes(524288)
    indexes = list(range(len(image)//512))
    shuffled = indexes.copy()
    random.Random(42).shuffle(shuffled)
    for order in (indexes, reversed(indexes), shuffled + shuffled[:20]):
        if program(image, initial, order) != expected:
            raise AssertionError('ROM programming differs from required flash contents')


def check_saved_library(folder, fixtures):
    """Program each real image over a populated chip and boot its extracted filesystem."""
    update, = folder.glob('*-update.uf2')
    fresh, = folder.glob('*-fresh.uf2')
    harness = fixtures / 'build/package-fault-harness'
    for name, image, source in (
            ('update-settings', update, 'brightness'),
            ('update-full', update, 'replace-full'),
            ('fresh-full', fresh, 'replace-full')):
        before = (fixtures / source / 'after.nor').read_bytes()
        if len(before) != 0x80000:
            raise AssertionError('wrong fixture size')
        chip = bytearray(0x200000)
        chip[0x17f000:0x1ff000] = before
        data = image.read_bytes()
        flashed = program(data, chip, range(len(data) // 512))[0x17f000:0x1ff000]
        if flashed != (before if image == update else bytes(len(before))):
            raise AssertionError(name + ' unexpected filesystem after programming')
        out = fixtures / name
        out.mkdir()
        volume = out / 'flashed.nor'
        volume.write_bytes(flashed)
        log = subprocess.check_output([harness, 'factory-boot', volume, out, '-1'], text=True, timeout=60)
        boot = json.loads(log.splitlines()[-1])
        if not boot['normal']:
            raise AssertionError(name + ' did not boot')
        if image == update:
            if boot['programs'] or boot['erases'] or (out / 'after.nor').read_bytes() != before:
                raise AssertionError(name + ' changed saved profiles or settings during startup')
        elif (out / 'namespace.bin').read_bytes() != (fixtures / 'fresh/namespace.bin').read_bytes():
            raise AssertionError('Fresh did not restore the four starters')
    print('Update retained settings and 30 profiles byte-for-byte. Fresh restored starters.')


def check_endings(update):
    # Exercise all possible program endings, including an already full sector.
    for pages in range(1, 17):
        raw = bytearray(update[:pages*512])
        for i in range(pages):
            struct.pack_into('<I', raw, i*512+24, pages)
        original = bytes(raw)
        padded = reset_input(raw)
        if len(padded) != 16*512 or raw != original:
            raise AssertionError('unexpected sector size or changed input')
        for i in range(16):
            pos = i*512
            expected = raw[pos+32:pos+288] if i < pages else b'\xff'*256
            if (struct.unpack_from('<4I', padded, pos+12) != (0x10000000+i*256, 256, i, 16)
                    or padded[pos+32:pos+288] != expected):
                raise AssertionError('misaligned program or changed payload')
    rejects(reset_input, bytes(3905*512))


def run(folder, build):
    binary = (build / 'firmware.bin').read_bytes()
    link = (build / 'firmware.map').read_text()
    verify_layout(link)
    rejects(verify_layout, link.replace('0x1017f000', '0x10180000'))
    for symbol in ('__StackBottom', '__StackOneBottom', '__scratch_y_end__'):
        rejects(verify_layout, link.replace(symbol + ' =', 'missing ='))
    rejects(verify_layout, link.replace('0x20041000', '0x20041800'))
    for mode in ('fresh', 'update'):
        image, = folder.glob('*-' + mode + '.uf2')
        data = image.read_bytes()
        fresh = mode == 'fresh'
        check_programming(data, binary, fresh)
        count = verify(data, binary, fresh)
        rejects(verify, data, binary, not fresh)
        rejects(verify, data[:-512], binary, fresh)
        rejects(verify, data+data[:512], binary, fresh)
        blocks = [0, count-1, count-RESET if fresh else 1]
        if fresh:
            blocks.append(count-RESET-1)
        else:
            check_endings(data)
        for block in blocks:
            for field in (0, 4, 8, 12, 16, 20, 24, 28, 32, 287, 288, 507, 508):
                pos = block * 512 + field
                rejects(verify, data[:pos] + bytes([data[pos]^1]) + data[pos+1:], binary, fresh)
    print('Pair, ROM programming, all sector endings, address bounds and tamper refusals passed')

if __name__ == '__main__':
    run(Path(sys.argv[1]), ROOT/'.pio/build/glyph_mk6')
