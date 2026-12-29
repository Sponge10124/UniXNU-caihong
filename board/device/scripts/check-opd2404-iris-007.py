#!/usr/bin/env python3
"""ASan/UBSan checks on the exact staged 22G100 Iris33 sources. No device I/O."""
from pathlib import Path
import hashlib
import json
import re
import subprocess as sp
import sys
import tempfile

root = Path(__file__).resolve().parents[3]
work = (Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else root/'build/investigate-007') / 'work'
kit = work / 'tree/kits/ArmSmmu4K'
src = work / 'tree/build/native-legacy-display/iris33'
board = root / 'board/device/drivers/QcomIris'
linux = board / 'linux-iris'
ref = root / 'upstream/breezeczz-caihong/package'
flags = ['-O1', '-g', '-fno-sanitize-recover=all', '-fsanitize=address,undefined',
         '-I', src/'shim', '-I', src/'include', '-I', linux, '-I', ref, '-I', ref/'iris33',
         '-I', kit, '-I', src/'src']


def target(x):
    if x.startswith('kit:'):
        return kit / x[4:]
    if x.startswith('deps/'):
        return linux / Path(x).name
    return src / x


def decoder_model(tmp):
    # The old decoder fixture has stack-allocated session state. The new
    # driver allocates a ring at attach and heap-backed sessions at open.
    stub = tmp / 'alloc.h'
    stub.write_text("""
#include <cstdlib>
extern "C" bool cai_iris_prepare_notes();
static inline void *IOMallocZero(size_t n){return calloc(1,n);}
static inline void IOFree(void *p,size_t){free(p);}
""")
    fixture = (src / 'tests/media_host.cpp').read_text()
    for old, new in [
        ('int main(void) {', 'int main(void) { CHECK(cai_iris_prepare_notes()); CHECK(cai_iris_prepare_notes());'),
        ('iris_media_devices() == 1', 'iris_media_devices() == 2 && iris_media_is_up(IrisMediaEncoder) && !strcmp(iris_media_card(IrisMediaEncoder), "iris encoder")'),
        # Only capture slot 1 was returned during the pause. Slot 0 still
        # belongs to firmware and must never be enqueued a second time.
        ('asked.queuedOut == 5);   /* both held buffers again */',
         'asked.queuedOut == 4 && lastOut.index == 1);'),
    ]:
        assert fixture.count(old) == 1, old
        fixture = fixture.replace(old, new)
    # No encoder command is allowed in the decoder model. The independent
    # session_host test exercises the real encoder implementation.
    header = (src / 'include/QcomIrisSession.h').read_text()
    for decl in re.findall(r'(?:int|void) qcom_iris_encoder_[^;]+;', header):
        fixture += '\nextern "C" ' + decl[:-1] + ' {abort();}\n'
    f = tmp / 'media_host.cpp'
    f.write_text(fixture)
    sp.run(['xcrun', '--sdk', 'macosx', 'clang++', '-std=gnu++20', '-I', src/'tests/kernel-stub',
            '-I', src/'kernel', *flags, '-include', stub, src/'kernel/IrisMedia.cpp', f,
            '-o', tmp/'media_host'], check=True)
    sp.run([tmp/'media_host'], cwd=tmp, check=True)


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('Assertions required')
    pins = json.loads((board/'tools/source-lock.json').read_text())['linux']['files']
    assert len(pins) == 4
    for rel, sha in pins.items():
        name = Path(rel).name
        path = (linux if name.startswith('iris_vpu_buffer.') else ref/'iris33') / name
        assert hashlib.sha256(path.read_bytes()).hexdigest() == sha, name
    print('PASS all four pinned Iris buffer and HFI sources')
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        tests = sorted((src/'tests').glob('*_host.c'))
        assert len(tests) == 8
        for test in tests:
            dst = tmp / test.stem
            if test.stem == 'buffers_host':
                sources = [linux/'iris_vpu_buffer.c', src/'src/IrisBuffers.c']
            else:
                extra = re.search(r'/\* sources: (.*?) \*/', test.read_text())[1]
                sources = [target(x) for x in extra.split()]
            sp.run(['xcrun', '--sdk', 'macosx', 'clang', '-std=gnu11', *flags,
                    *sources, test, '-o', dst], check=True)
            sp.run([dst], cwd=tmp, check=True)
        decoder_model(tmp)
        print('PASS Iris33 eight driver models and decoder device replay')
