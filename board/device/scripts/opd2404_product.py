"""Small, verified subset of J720AP product properties for OPD2404 22G100."""
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile


def walk(data):
    """Yield absolute node names with raw property values and ranges."""
    def parse(start, path):
        count, children = struct.unpack_from('<II', data, start)
        pos = start + 8
        props = {}
        for _ in range(count):
            name, size = struct.unpack_from('<32sI', data, pos)
            size &= 0x7fffffff
            pos += 36
            key = name.rstrip(b'\0').decode('ascii')
            if key in props or pos + size > len(data):
                raise ValueError('invalid ADT property')
            props[key] = data[pos:pos+size]
            pos += (size + 3) & ~3
        path = path + '/' + props['name'].rstrip(b'\0').decode('ascii') if start else ''
        yield path, (start, pos, count, children, props)
        for _ in range(children):
            pos = yield from parse(pos, path)
        return pos
    if (yield from parse(0, '')) != len(data):
        raise ValueError('trailing bytes in ADT')


J522_PRODUCT_ID = bytes.fromhex('1e8cde9590626720064ec3ad3ca99379505f6e1b')


def product(*, board_identity=False, j522_product_id=False):
    # Keep board-specific hardware and individual device properties. Do not
    # import controller registers, speaker trims, addresses or calibration.
    _root = Path(__file__).resolve().parents[3]
    raw = _root / 'build/ipsw/22G100/DeviceTree.j720ap.raw'
    if not raw.is_file():
        for _cand in sorted(_root.glob('build/unixnu-out/ipsw/**/DeviceTree.j720ap.raw')):
            raw = _cand; break
    if hashlib.sha256(raw.read_bytes()).hexdigest() != '7896bcc6e0c7a09f9f1be36fe4881d59ffc93acc3383b9f00d3c4798ecf06f90':
        raise ValueError('expected the original 22G100 J720AP product tree')
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp)/'j720.adt'
        subprocess.run(['/usr/bin/compression_tool','-decode','-a','lzfse','-i',raw,'-o',path],check=True)
        nodes = dict(walk(path.read_bytes()))
    p = nodes['/product'][-1]
    audio = nodes['/product/audio'][-1]
    keys = ('product-id','builtin-mics','medusa-overlay-app-capability','ui-floating-live-app',
            'ui-overlay-app','ui-pinned-app','ui-pip')
    if len(p['product-id']) != 20 or audio['acoustic-id'] != struct.pack('<I', 2022):
        raise ValueError('unexpected product profile')
    # Build 009 selected J720's product-id with an ExclaveOS SILManager dependency.
    # Build 022 supplies J522 (iPad13,8 M1 iPad Pro 12.9") product-id: CoreMotion
    # hw_type=199 (accel+orientation HID gates ON), Stage Manager/Chamois & Medusa ON,
    # and zero ExclaveOS SILManager dependency.
    if board_identity and not j522_product_id:
        keys = tuple(k for k in keys if k != 'product-id')
    props = {k: (J522_PRODUCT_ID.hex() if (k == 'product-id' and j522_product_id) else p[k].hex()) for k in keys}
    return {'bytes': props,
            'audio': {'bytes': {'acoustic-id': audio['acoustic-id'].hex()}}}


def expected_adt(original, *, board_identity=False, j522_product_id=False):
    # Reconstruct the only acceptable byte delta independently of the
    # generator. The old product node has no children.
    start, end, count, children, before = dict(walk(original))['/product']
    extra = product(board_identity=board_identity, j522_product_id=j522_product_id)
    if children or set(before).intersection(extra['bytes']):
        raise ValueError('unexpected base ADT')
    def prop(name, data):
        return struct.pack('<32sI', name.encode(), len(data)) + data + bytes(-len(data) % 4)
    header = struct.pack('<II',count + len(extra['bytes']), 1)
    added = b''.join(prop(k,bytes.fromhex(v)) for k,v in extra['bytes'].items())
    child = struct.pack('<II', 2, 0) + prop('name', b'audio\0') + prop('acoustic-id', struct.pack('<I',2022))
    return original[:start] + header + original[start+8:end] + added + child + original[end:]
