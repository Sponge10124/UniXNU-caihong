#!/usr/bin/env python3
"""Check the release store in the linked 22G100 kernel and the final fileset."""
from pathlib import Path
import json
import re
import subprocess
import sys

if not __debug__:
    raise SystemExit('Assertions required')


def check(out):
    exe = out / 'work/mach.development.bcm2837.unstripped'
    layout = json.loads((out / 'kernel.json').read_text())
    seg = layout['statistics']['segment_layout']['__TEXT_EXEC']
    shift = int(seg['new'], 16) - int(seg['old'], 16)
    base = int(layout['collection_base'], 16)
    tools = Path(subprocess.check_output(['brew', '--prefix', 'llvm'], text=True).strip()) / 'bin'
    symbols = subprocess.check_output([tools / 'llvm-nm', '-n', exe], text=True)
    addresses = {sym: int(addr, 16) for addr, sym in
                 re.findall(r'^([\da-f]+) [SsTt] (_\w+)$', symbols, re.M)}
    start = addresses['_pset_init']
    end = min(a for a in addresses.values() if a > start)
    dis = subprocess.check_output([tools / 'llvm-objdump', '-d', '--start-address=' + hex(start),
                                   '--stop-address=' + hex(end), exe], text=True)
    code = [(int(pc, 16), bytes.fromhex(word)[::-1], insn.strip()) for pc, word, insn in
            re.findall(r'^([\da-f]+):\s+([\da-f]{8})\s+([^\n]+)', dis, re.M)]
    def find(pattern):
        slots = [i for i, (_, _, op) in enumerate(code) if re.match(pattern, op)]
        assert len(slots) == 1, (pattern, slots)
        return slots[0]

    lock = find(r'bl\s+.*<_lck_spin_lock>')
    init = find(r'str\s+x(\d+), \[x\d+, #0x3d28\]')
    node, pset = re.findall(r'x\d+', code[init][2])[:2]
    publish = find(r'stlr\s+' + pset + r', \[x\d+\]')
    bitmap = find(r'str\s+x\d+, \[' + node + r', #0x20\]')
    unlock = find(r'b[l]?\s+.*<_lck_spin_unlock>')
    assert lock < init < publish < bitmap < unlock, (lock, init, publish, bitmap, unlock)
    assert not any(op.startswith(('b.', 'b\t', 'cb', 'tb', 'ret')) for _, _, op in code[lock+1:init])
    image = subprocess.check_output(['mtype', '-i', out / 'payload.img',
                                     '::/EFI/UniXNU/Payloads/kernel.macho'])
    result = {}
    for label, idx in [('node', init), ('publish', publish), ('map', bitmap)]:
        addr, raw, op = code[idx]
        off = addr + shift - base
        assert off >= 0 and image[off:off+4] == raw, (label, hex(off))
        result[label] = [hex(addr+shift), op]
    print('PASS pset_init node, release, map in packed 22G100 kernel', json.dumps(result))


if __name__ == '__main__':
    check(Path(sys.argv[1]))
