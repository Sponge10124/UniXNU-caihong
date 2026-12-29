#!/usr/bin/env python3
"""Host-only OPD2404 audio queue, composite and image checks for 22G100."""
import hashlib
import re
from pathlib import Path
import runpy
import subprocess as sp
import sys
import tempfile

if not __debug__:
    raise SystemExit("Assertions required")
scripts = Path(__file__).resolve().parent
device = scripts.parent
root = device.parents[1]
pos = [a for a in sys.argv[1:] if not a.startswith('--')]
out = Path(pos[0]).resolve() if len(pos) == 1 else None
if len(pos) > 1:
    raise SystemExit("Expected at most one build directory")
metal = root / 'metal/NativeMetal-fuxi/objc/NativeAdrenoMetalV2'
shader = (metal / 'cai_turn_metallib.h').read_bytes()
assert hashlib.sha256(shader).hexdigest() == 'd6287a63c6c5dcf8034e17971b4aa8afacd5056f8dd14cea0b1aba40d73ab404'

def refill(source):
    return source[source.index('void refillCapture()'):source.index('#endif\n\nvoid startInput()')]

driver = (root/'drivers/opd2404-src/PadAudio.cpp').read_text()
if out:
    staged = (out/'work/tree/build/native-legacy-display/trimmed/PadAudio.cpp').read_text()
    assert refill(driver) == refill(staged)
    driver = staged
assert driver.count("refillCapture();") == 3
with tempfile.TemporaryDirectory() as temp:
    path = Path(temp)
    (path/'refill.inc').write_text(refill(driver))
    sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I',metal,'-I',device/'hal','-I',path,scripts/'check-opd2404-runtime-011.cpp',
            '-o',path/'runtime'],check=True)
    sp.run([path/'runtime'],check=True)

report = runpy.run_path(str(scripts/'report-opd2404-22G100.py'))
result = report['summarize']([
    "opd-audio-profile: j720=-2",
    "cai-audio-flow: asked=5 pending=2 rejects=1 resync=0 signal=1 writes=20 mix=1",
    "nm-opd-turn: turns=1 groups=536 alias=2 fallback=0",
    "SpringBoard[1] Executing request: WindowManagementStyleChangedToSingleApp source: WindowingSettingsChange",
    "SpringBoard[1] stack[Main] assertion preferences changed. windowingMode: Chamois",
    "SpringBoard[1] Donate stage manager enabled: YES",
    "SpringBoard[1] stack[Other] assertion preferences changed. windowingMode: Medusa",
    "SpringBoard[1] UIKeyboardVisualModeManager observedEnhancedWindowingModeEnabledDidChange 1",
    "SpringBoard[1] source: WindowingSettingsChange",
    "Preferences[2] WindowManagementStyleChangedToChamois"])
fields = result["last_driver_fields"]
assert fields['cai-audio-flow']['rejects']=='1' and fields['opd-audio-profile']['j720']=='-2'
assert fields['nm-opd-turn']['groups']=='536'
assert result['observed_line_counts']=={'settings_window_request':1,'single_app_request':1,'keyboard_window_on':1,
                                       'settings_single_app_request':1,'stage_manager_preference_on':1,
                                       'main_display_chamois_preference':1}
print("PASS separate window requests, keyboard state, audio and GPU diagnostics")

if out:
    from opd2404_product import walk
    adt = sp.check_output(['mtype','-i',out/'payload.img','::/EFI/UniXNU/Payloads/kernel.macho.adt'])
    nodes = dict(walk(adt))
    prod = nodes['/product'][-1]
    if '--j522-product-id' in sys.argv:
        from opd2404_product import J522_PRODUCT_ID
        assert prod.get('product-id') == J522_PRODUCT_ID and int.from_bytes(prod['medusa-overlay-app-capability'],'little') == 1
    else:
        assert 'product-id' not in prod and int.from_bytes(prod['medusa-overlay-app-capability'],'little') == 1
    assert 'disable-chamois' not in prod
    assert all(prod[n] == b'' for n in ('ui-overlay-app','ui-pip','ui-pinned-app','ui-floating-live-app'))
    assert int.from_bytes(nodes['/product/audio'][-1]['acoustic-id'],'little') == 2022
    assert int.from_bytes(nodes['/chosen'][-1]['display-rotation'],'little') == 270
    assert b'cai-audio-flow: asked=' in (out/'kernel.macho').read_bytes()
    plugin = (out/'hal/ShengAudio.driver/ShengAudio').read_bytes()
    for needle in (b'opd-audio-profile: j720=',b'ProductIDOverride',b'org.unixnu.sheng.audio.opd2404.j720.22G100',
                   b'_CFPreferencesAddSuitePreferencesToApp',b'_CFPreferencesRemoveSuitePreferencesFromApp'):
        assert needle in plugin, needle
    assert b'_CFPreferencesSetAppValue' not in plugin
    bundle = (out/'work/metal/out/NativeAdrenoMetal.bundle/NativeAdrenoMetal').read_bytes()
    assert b'nm-opd-turn: turns=' in bundle
    print("PASS 011 kernel, Metal, audio HAL, packed multitasking fields and original rotation")

    tree = out/'work/tree'
    iris = tree/'build/native-legacy-display/iris33'
    kit = tree/'kits/ArmSmmu4K'
    probe = (iris/'PadIrisVideoProbe.cpp').read_text()
    fixture = (iris/'tests/mmu_host.c').read_text()
    tables = probe[probe.index("struct DevicePage {"):probe.index("enum Stage {")]
    tables += probe[probe.index("struct TablePages {"):probe.index("struct Video {")]
    registers = fixture[fixture.index("#define MMIO "):fixture.index("/* An independent walk:")]
    assert registers.count('return malloc(bytes);') == 1
    registers = registers.replace('return malloc(bytes);','assert(!restricted); return malloc(bytes);')
    inputs = [kit/f[4:] if f.startswith('kit:') else iris/f
              for f in re.search(r'/\* sources: (.*?) \*/',fixture)[1].split()]
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp)
        (path/'tables.inc').write_text(tables)
        (path/'registers.inc').write_text(registers)
        flags = ['-g','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                 '-I',path,'-I',iris,'-I',iris/'include','-I',iris/'src','-I',kit,
                 '-I',root/'upstream/breezeczz-caihong/package']
        sp.run(['xcrun','--sdk','macosx','clang','-std=gnu11',*flags,'-c',*inputs],cwd=path,check=True)
        sp.run(['xcrun','--sdk','macosx','clang++','-std=c++17',*flags,
                scripts/'check-opd2404-iris-011.cpp',*sorted(path.glob('*.o')),'-o',path/'mmu'],check=True)
        sp.run([path/'mmu'],check=True)
