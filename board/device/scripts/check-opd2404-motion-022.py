#!/usr/bin/env python3
"""Host verification for Build 022: J522 product-id (CoreMotion hw_type=199, Chamois/Medusa, no SIL)."""
from pathlib import Path
import struct
import subprocess as sp
import sys

if not __debug__ or len(sys.argv) != 2:
    raise SystemExit('Usage: python3 check-opd2404-motion-022.py <build-out-dir>')

out = Path(sys.argv[1]).resolve()
root = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from opd2404_product import walk, J522_PRODUCT_ID  # noqa: E402

J720_PRODUCT_ID = bytes.fromhex('73fd0a58aac62c06235d178961aadf3732733b43')

adt = sp.check_output(['mtype', '-i', str(out / 'payload.img'), '::/EFI/UniXNU/Payloads/kernel.macho.adt'])
nodes = dict(walk(adt))
prod = nodes['/product'][-1]
pid = prod.get('product-id')
assert pid == J522_PRODUCT_ID and pid != J720_PRODUCT_ID, 'Expected J522 product-id (no SILManager)'
assert int.from_bytes(prod['medusa-overlay-app-capability'], 'little') == 1
assert int.from_bytes(nodes['/chosen'][-1]['display-rotation'], 'little') == 270

cm_path = root / 'build/investigate-006/private/frameworks/CoreMotion'
if cm_path.is_file():
    cm = cm_path.read_bytes()
    assert cm.count(pid) == 1 and cm.find(pid) == 0x36a834, 'CoreMotion hw_type=199 lookup mismatch'
    # Verify CoreMotion accel & orientation HID capability bits for hw_type=199
    bases = [(0x190529f30, 0x19035fac0), (0x19052a530, 0x190371f68)]
    a, b = [pc + struct.unpack_from('<i', cm, table - 0x19035c000 + 4 * 199)[0] for table, pc in bases]
    ins_a = struct.unpack_from('<I', cm, a - 0x19035c000)[0]
    ins_b = struct.unpack_from('<I', cm, b - 0x19035c000)[0]
    acc = (ins_a >> 5) & 0xffff
    direct = (ins_b >> 5) & 0xffff
    assert (acc & 4) and (direct & 64), f'CoreMotion gates off: acc={hex(acc)} direct={hex(direct)}'

mg_path = root / 'build/investigate-011/private/frameworks/libMobileGestalt.dylib'
if mg_path.is_file():
    mg = mg_path.read_bytes()
    off = mg.find(pid)
    assert off == 0x66a90, hex(off)
    pt = struct.unpack_from('<Q', mg, off + 24)[0]
    assert pt == 0xac8a465be16289d9, hex(pt)

print('PASS 022 J522 product-id: CoreMotion hw_type=199 (accel+orientation HID ON), MobileGestalt M1 Pro (Chamois/Medusa ON, no SILManager)')
