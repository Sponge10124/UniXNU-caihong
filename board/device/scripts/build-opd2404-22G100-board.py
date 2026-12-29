#!/usr/bin/env python3
"""Self-contained OPD2404 (SM8650) board driver builder for iPadOS 18.6.2 (22G100, arm64e).

Compiles and PAC-verifies all closed-source IOKit subclass bindings against the 22G100 kernelcache:
- IOMobileFramebufferLegacy (368 slots, DPU 10.0 + GOP fallback)
- IOHIDDevice (207 slots, Touch + Magnetometer/Motion + Buttons)
- AppleUSBXDCI (273 slots) & AppleUSBXHCI (308 slots)
- IOAESAccelerator (181 slots, FairPlay UID0 + AES-ECB)
Plus OPD2404 peripherals: Adreno 750 GPU probe, ADSP + Battery, Audio, Backlight, Sensors,
FastRPC, CpuFreq + Thermal + Haptics, Touch + Pogo, Wi-Fi + Software AWDL, and BoardServices.
"""
import hashlib
import importlib.util
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

_dev_env = os.environ.get('UNIXNU_DEVICE')
WORKSPACE = (Path(_dev_env).resolve().parents[1] if _dev_env and (Path(_dev_env).resolve().parents[1] / 'drivers/opd2404-src').is_dir() else Path(__file__).resolve().parents[3])
def _find_fw(*candidates):
    for rel in candidates:
        p = WORKSPACE / rel
        if p.exists():
            return p
    return WORKSPACE / candidates[0]
ROOT = Path(os.environ.get('UNIXNU_TREE') or Path(__file__).resolve().parents[1]).resolve()
DEVICE = Path(os.environ.get('UNIXNU_DEVICE') or WORKSPACE / 'board/device').resolve()
SRC_V520 = WORKSPACE / 'drivers/opd2404-src'
PAD_PKG = WORKSPACE / 'upstream/breezeczz-caihong/package'
KITS = ROOT / 'kits/sheng'
OUT = ROOT / 'build/native-legacy-display'
OUT.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(ROOT / 'scripts'))
sys.path.insert(0, str(ROOT / 'kits/XnuPrelink'))
from kernel_target import ARCH, IOS_VERSION, TRIPLE

BUILD = os.environ.get('UNIXNU_IPSW_BUILD') or '22G100'
assert ARCH == 'arm64e' and BUILD == '22G100', (ARCH, IOS_VERSION, BUILD)

SCRIPTS_DIR = DEVICE / 'scripts'
ABI_PATH = SCRIPTS_DIR / f'legacy-display-{BUILD}.json'
abi = json.loads(ABI_PATH.read_text())
BASE = abi.get('base_slots', 168)
slide = int(abi['collection_slide'], 16)
slots = [(int(t, 16), int(d, 16)) for t, d in abi['slots']]
D, R = abi['display'], abi['request']
PURE_TARGET = int(abi['pure_target'], 16)


def run(cmd, **kw):
    return subprocess.check_output([str(x) for x in cmd], timeout=300, **kw)


def require(v, why):
    if not v:
        raise SystemExit(why)


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def discriminator(name):
    mask = (1 << 64) - 1
    rotl = lambda x, b: ((x << b) | (x >> (64 - b))) & mask
    key = bytes([0xb5, 0xd4, 0xc9, 0xeb, 0x79, 0x10, 0x4a, 0x79, 0x6f, 0xec, 0x8b, 0x1b, 0x42, 0x87, 0x81, 0xd4])
    k0, k1 = struct.unpack('<2Q', key)
    v = [0x736f6d6570736575 ^ k0, 0x646f72616e646f6d ^ k1, 0x6c7967656e657261 ^ k0, 0x7465646279746573 ^ k1]
    def rounds(n):
        for _ in range(n):
            v[0] = (v[0] + v[1]) & mask; v[1] = rotl(v[1], 13) ^ v[0]; v[0] = rotl(v[0], 32)
            v[2] = (v[2] + v[3]) & mask; v[3] = rotl(v[3], 16) ^ v[2]
            v[0] = (v[0] + v[3]) & mask; v[3] = rotl(v[3], 21) ^ v[0]
            v[2] = (v[2] + v[1]) & mask; v[1] = rotl(v[1], 17) ^ v[2]; v[2] = rotl(v[2], 32)
    data = name.encode()
    full = len(data) & ~7
    for i in range(0, full, 8):
        m = struct.unpack_from('<Q', data, i)[0]
        v[3] ^= m; rounds(2); v[0] ^= m
    b = len(data) << 56 & mask
    for i, c in enumerate(data[full:]):
        b |= c << (8 * i)
    v[3] ^= b; rounds(2); v[0] ^= b; v[2] ^= 0xff; rounds(4)
    return (v[0] ^ v[1] ^ v[2] ^ v[3]) % 0xffff + 1


def macho(data):
    magic, cpu, _, _, count = struct.unpack_from('<5I', data)
    require(magic == 0xfeedfacf and cpu == 0x100000c, 'arm64 Mach-O object')
    commands, segments, offset = [], [], 32
    for _ in range(count):
        command, size = struct.unpack_from('<2I', data, offset)
        commands.append((command, offset, size))
        if command == 0x19:
            nsects = struct.unpack_from('<I', data, offset + 64)[0]
            sections = []
            for i in range(nsects):
                at = offset + 72 + 80 * i
                va, length, fileoff = struct.unpack_from('<QQI', data, at + 32)
                sections.append({'name': data[at:at + 16].rstrip(b'\0').decode(), 'va': va, 'size': length,
                                 'fileoff': fileoff, 'command_offset': at})
            segments.append({'sections': sections})
        offset += size
    return {'commands': commands, 'segments': segments}


def object_symbols(data):
    commands = macho(data)['commands']
    st = next(p for c, p, _ in commands if c == 2)
    sy, count, strings, _ = struct.unpack_from('<4I', data, st + 8)
    found = []
    for i in range(count):
        ix, kind, _, _, va = struct.unpack_from('<IBBHQ', data, sy + i * 16)
        found.append((data[strings + ix:data.index(b'\0', strings + ix)].decode(), va, kind))
    return found


def object_vtable(data, found, name, count):
    va = next(v for n, v, _ in found if n == name)
    entries = {}
    for segment in macho(data)['segments']:
        for sec in segment['sections']:
            if sec['va'] <= va < sec['va'] + sec['size']:
                ro, rc = struct.unpack_from('<2I', data, sec['command_offset'] + 56)
                for i in range(rc):
                    offset, bits = struct.unpack_from('<2I', data, ro + i * 8)
                    if bits >> 27 & 1 and bits >> 25 & 3 == 3 and bits >> 28 == 11:
                        entries[sec['va'] + offset] = (found[bits & 0xffffff][0],
                                                       struct.unpack_from('<Q', data, sec['fileoff'] + offset)[0])
    return [entries.get(va + 16 + i * 8) for i in range(count)]


r_cpp = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))
sdk = run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
llvm = Path(run(['brew', '--prefix', 'llvm'], text=True).strip()) / 'bin'


def compile_cpp(src, dst, extra=(), werror=True):
    cmd, args, i = [], r_cpp['arguments'], 0
    while i < len(args):
        value = args[i]
        if value == r_cpp['file']:
            cmd.append(str(src))
        elif value == '-o':
            cmd += ['-o', str(dst)]
            i += 1
        elif value in ('-MF', '-MT', '-MJ'):
            i += 1
        elif value == '-Xclang' and args[i + 1].startswith('-W'):
            i += 1
        elif not value.startswith('-W'):
            cmd.append(value)
        i += 1
    cmd += ['-Wall', '-Wextra',
            *(['-Werror'] if werror else []),
            '-Wno-unused-parameter', '-Wno-unnecessary-virtual-specifier', '-Wno-c99-designator',
            '-Wno-reorder-init-list', '-Wno-deprecated-enum-enum-conversion',
            '-I', str(ROOT / '.cache/xnu-work/osfmk'), *extra]
    res = subprocess.run(cmd, cwd=r_cpp['directory'], capture_output=True, text=True)
    if res.returncode:
        raise SystemExit(f'FAILED C++ {src}:\n{res.stdout}\n{res.stderr[-4000:]}')


def compile_c(src, dst, recipe='osfmk/DEVELOPMENT/startup.o.json', extra=(), werror=True):
    rc = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837' / recipe).read_text().strip().rstrip(','))
    cmd, args, i = [], rc['arguments'], 0
    while i < len(args):
        value = args[i]
        if value == rc['file']:
            cmd.append(str(src))
        elif value in ('-o', '-MF', '-MT', '-MJ'):
            if value == '-o':
                cmd += ['-o', str(dst)]
            i += 1
        elif value == '-Xclang' and args[i + 1].startswith('-W'):
            i += 1
        elif not value.startswith('-W'):
            cmd.append(value)
        i += 1
    cmd += ['-Wall', '-Wextra', *(['-Werror'] if werror else []),
            '-mgeneral-regs-only', '-I', str(ROOT / '.cache/xnu-work/osfmk'), '-I', str(KITS), *extra]
    res = subprocess.run(cmd, cwd=rc['directory'], capture_output=True, text=True)
    if res.returncode:
        raise SystemExit(f'FAILED C {src}:\n{res.stdout}\n{res.stderr[-4000:]}')


def make_late(obj_path, source_name, late_path):
    run([llvm / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func',
         f'--globalize-symbol=__GLOBAL__sub_I_{source_name}', obj_path, late_path])


def emit_stubs(prefix, bindings, data_syms, out_dir):
    text, addresses = '.text\n.p2align 2\n', ''
    for name, va in sorted(bindings.items()):
        if name in data_syms or name.endswith('10gMetaClassE') or name.startswith('__ZTV'):
            addresses += f'.globl {name}\n.set {name}, {va:#x}\n'
        else:
            addresses += f'.globl {name}.original\n.set {name}.original, {va:#x}\n'
            text += f'.globl {name}\n{name}:\n bti c\n b {name}.original\n'
    (out_dir / f'{prefix}-bindings.S').write_text(text)
    (out_dir / f'{prefix}-addresses.S').write_text(addresses)
    objs = []
    for st in (f'{prefix}-bindings', f'{prefix}-addresses'):
        o = out_dir / f'{st}.o'
        run(['xcrun', 'clang', '-target', TRIPLE, '-isysroot', sdk, '-c', out_dir / f'{st}.S', '-o', o])
        objs.append(o)
    return objs


# =============================================================================
# 1. IOMobileFramebufferLegacy (22G100, 368 slots) + DPU 10.0 + GOP
# =============================================================================
PROTOTYPES = {
    'isMainDisplay': 'bool isMainDisplay()',
    'getDotPitch': 'IOReturn getDotPitch(uint32_t *)',
    'supportedFrameInfo': 'IOReturn supportedFrameInfo(uint32_t,uint32_t *,char *,uint32_t *)=0',
    'getDisplayDimensions': 'void getDisplayDimensions(uint32_t *,uint32_t *)',
    'startHardware': 'bool startHardware()',
    'kickSwapQueue': 'void kickSwapQueue()',
    'completeCurrentSwap': 'void completeCurrentSwap()',
    'validateSwap': 'bool validateSwap(const OriginalLegacySwapRequest *)',
    'getRefreshAttributes': 'bool getRefreshAttributes(uint64_t *,bool)',
    'collectCompletionReports': 'IOReturn collectCompletionReports(uint32_t,void *,uint32_t *,uint32_t)=0',
    'applyStateRequest': 'int applyStateRequest(OriginalLegacyStateRequest *,bool)',
    'cancelSwapsAfterTimeout': 'bool cancelSwapsAfterTimeout()',
    'create_default_fb_surface': 'void create_default_fb_surface()',
    'setAPIPowerState': 'IOReturn setAPIPowerState(unsigned long,IOService *)',
}
by_slot = {slot: name for name, slot in abi['methods'].items()}
pure = {i for i, (t, _) in enumerate(slots) if t == PURE_TARGET}
renames = []
for base, (name, suffix) in abi['names'].items():
    mangled = f'_ZN25IOMobileFramebufferLegacy{len(name)}{name}{suffix}'
    slot = abi['methods'].get(base) or int(base[len('opaque'):])
    require(discriminator(mangled) == slots[slot][1], f'Reviewed name {name} has diversity of slot {slot}')
    renames.append(f'#define {base} {name}\n')
leaves = ' '.join(f'LEAF({i})' for i in abi['leaves'])

header = f'''// SPDX-License-Identifier: BSD-2-Clause-Patent
// Generated for iPadOS 18.6.2 (22G100) from {ABI_PATH.name}.
#pragma once
#include <IOKit/IOService.h>
#include <libkern/libkern.h>
extern "C" OSObject *native_legacy_default_surface_create(OSObject *,uint32_t,uint32_t);
struct OriginalLegacySwapRequest;
struct OriginalLegacyStateRequest {{uint32_t skipRequested,requested,skipPowered,powered;uint8_t changed;uint8_t pad[11];}};
#define NATIVE_LEGACY_HAS_DISPLAY_LAYOUT 1
#define NATIVE_LEGACY_22G100 1
static constexpr unsigned kLegacyCurrentSwap={D['current']};
static constexpr unsigned kLegacyPmEnabledOffset={D['pm_enabled']};
static constexpr unsigned kLegacyActualCtrlPowerOffset={D['actual_ctrl_power']};
static constexpr unsigned kLegacyActualPanelPowerOffset={D['actual_panel_power']};
static constexpr unsigned kLegacyVsyncClients={D['vsync_clients']};
static constexpr unsigned kRequestRect0={R['rect0']},kRequestRect1={R['rect1']},kRequestMasks={R['masks']},kRequestOptions={R['options']},kRequestDims={R['dims']},kRequestSurfaces={R['surfaces']},kRequestNext={R['next']};
#define NATIVE_LEGACY_LEAVES(LEAF) {leaves}
#define NATIVE_LEGACY_DEFAULT_SURFACE 1
#define NATIVE_LEGACY_CANCEL_SWAPS 1
static constexpr unsigned kLegacyDefaultSurface={D['default_surface']};
{''.join(renames)}class IOMobileFramebufferLegacy : public IOService {{
 OSDeclareAbstractStructors(IOMobileFramebufferLegacy)
 unsigned char originalPrivate[{abi['instance_size']}-sizeof(IOService)];
public:
 bool installDefaultSurface(uint32_t width,uint32_t height) {{
  auto self=reinterpret_cast<unsigned char *>(this);
  OSObject *root=nullptr,*surface=nullptr;
  memcpy(&surface,self+kLegacyDefaultSurface,sizeof(surface));
  if(surface)return true;
  memcpy(&root,self+{D['surface_root']},sizeof(root));
  if(!root)return false;
  surface=native_legacy_default_surface_create(root,width,height);
  if(!surface)return false;
  memcpy(self+kLegacyDefaultSurface,&surface,sizeof(surface));
  return true;
 }}
 void installBootDimensions(uint32_t width,uint32_t height) {{
  memcpy(reinterpret_cast<unsigned char *>(this)+{D['width']},&width,4);memcpy(reinterpret_cast<unsigned char *>(this)+{D['height']},&height,4);
 }}
 const OriginalLegacySwapRequest *pendingSwapRequest() const {{
  const OriginalLegacySwapRequest *request=nullptr;
  memcpy(&request,reinterpret_cast<const unsigned char *>(this)+{D['head']},sizeof(request));return request;
 }}
 const OriginalLegacySwapRequest *queuedAfter(const OriginalLegacySwapRequest *request) const {{
  if(!request)return nullptr;
  const OriginalLegacySwapRequest *next=nullptr;
  memcpy(&next,reinterpret_cast<const unsigned char *>(request)+kRequestNext,sizeof(next));return next;
 }}
 bool activateOnlyPendingSwap(const OriginalLegacySwapRequest *request) {{
  auto self=reinterpret_cast<unsigned char *>(this);
  auto bytes=reinterpret_cast<const unsigned char *>(request);
  const void *current=nullptr,*head=nullptr,*tail=nullptr,*next=nullptr,*previous=nullptr;
  memcpy(&current,self+{D['current']},8);memcpy(&head,self+{D['head']},8);memcpy(&tail,self+{D['tail']},8);
  if(!request || current || head!=request)return false;
  memcpy(&next,bytes+{R['next']},8);memcpy(&previous,bytes+{R['prev']},8);
  if(previous!=self+{D['head']})return false;
  if(next) {{
   const void *link=self+{D['head']};
   memcpy(const_cast<unsigned char *>(reinterpret_cast<const unsigned char *>(next))+{R['prev']},&link,8);
  }} else if(tail!=bytes+{R['next']})return false;
  memcpy(self+{D['current']},&request,8);
  if(next) {{memcpy(self+{D['head']},&next,8);}}
  else {{const void *empty=nullptr,*emptyTail=self+{D['head']};memcpy(self+{D['head']},&empty,8);memcpy(self+{D['tail']},&emptyTail,8);}}
  return true;
 }}
 void free() override;
 bool init(OSDictionary *properties=nullptr) override;
 IOReturn setProperties(OSObject *) override;
 void systemWillShutdown(IOOptionBits) override;
 IOService *probe(IOService *,SInt32 *) override;
 bool start(IOService *) override;
 void stop(IOService *) override;
 IOWorkLoop *getWorkLoop() const override;
 IOReturn newUserClient(task_t,void *,UInt32,IOUserClient **) override;
 IOReturn setPowerState(unsigned long,IOService *) override;
'''
for i in range(BASE, len(slots)):
    if i in by_slot:
        header += f' virtual {PROTOTYPES[by_slot[i]]};\n'
    elif i in pure:
        header += f' virtual __attribute__((noreturn)) void opaque{i}()=0;\n'
    else:
        header += f' virtual __attribute__((deprecated("Unclassified ABI: never call from source"))) void opaque{i}();\n'
header += f'}};\nstatic_assert(sizeof(IOMobileFramebufferLegacy)=={abi["instance_size"]},"Actual original instance extent");\n'
(OUT / 'OriginalLegacyFramebufferABI.h').write_text(header)

# Generate PadDpuPanelData.h from board/pad-info/live.dtb
spec = importlib.util.spec_from_file_location('prep_dpu', WORKSPACE / 'upstream/breezeczz-caihong/scripts/prepare_pad_dpu.py')
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
mod.FDT = _find_fw('firmware/pad-info/live.dtb', 'board/pad-info/live.dtb')
mod.generate(OUT / 'PadDpuPanelData.h')
pd_txt = (OUT / 'PadDpuPanelData.h').read_text()
if 'padQdcmAvailable = false;' in pd_txt:
    pd_txt += '''
static const uint8_t padQdcmDitherMatrix[16] = {};
static const uint16_t padQdcmStdIgcR[257] = {}, padQdcmStdIgcG[257] = {}, padQdcmStdIgcB[257] = {};
static const uint16_t padQdcmHdrIgcR[257] = {}, padQdcmHdrIgcG[257] = {}, padQdcmHdrIgcB[257] = {};
static const uint16_t padQdcmStdGamut[4913][3] = {}, padQdcmHdrGamut[4913][3] = {};
'''
    (OUT / 'PadDpuPanelData.h').write_text(pd_txt)

# Stage NativeLegacyDisplay.cpp (v520 DPU 10.0 + GOP) + PadDpuPanel.inc + iPadOS-safe PadDpuColor.inc
view = OUT / 'caihong'
view.mkdir(exist_ok=True)
shutil.copyfile(SRC_V520 / 'PadDpuPanel.inc', view / 'PadDpuPanel.inc')
pdc_txt = (PAD_PKG / 'PadDpuColor.inc').read_text()
pdc_txt = pdc_txt.replace(
    'bool padPublishColorElements(OSArray *colors, OSArray *timingColors) {',
    'bool padPublishColorElements(OSArray *colors, OSArray *timingColors) {\n#ifndef NATIVE_LEGACY_MACOS\n    (void)colors; (void)timingColors; return false;\n#else',
    1,
).replace(
    '    return true;\n}\n\nIOReturn padSelectColorId(',
    '    return true;\n#endif\n}\n\nIOReturn padSelectColorId(',
    1,
)
pdc_txt = pdc_txt.replace('kDisplayColorID', '100u')
pdc_txt = pdc_txt.replace(' override {', ' {')
(view / 'PadDpuColor.inc').write_text(pdc_txt)
fb_src = (SRC_V520 / 'NativeLegacyDisplay.cpp').read_text()
fb = view / 'NativeLegacyDisplay.cpp'
fb.write_text(fb_src)
runtime_041 = ('-DOPD_RUNTIME_041=1',) if os.environ.get('OPD_RUNTIME_041') == '1' else ()
runtime_039 = ('-DOPD_RUNTIME_039=1',) if os.environ.get('OPD_RUNTIME_039') == '1' else ()
runtime_038 = ('-DOPD_RUNTIME_038=1',) if os.environ.get('OPD_RUNTIME_038') == '1' else ()
runtime_037 = ('-DOPD_RUNTIME_037=1',) if os.environ.get('OPD_RUNTIME_037') == '1' else ()
runtime_036 = ('-DOPD_RUNTIME_036=1',) if os.environ.get('OPD_RUNTIME_036') == '1' else ()
runtime_035 = ('-DOPD_RUNTIME_035=1',) if os.environ.get('OPD_RUNTIME_035') == '1' else ()
runtime_034 = ('-DOPD_RUNTIME_034=1',) if os.environ.get('OPD_RUNTIME_034') == '1' else ()
runtime_033 = ('-DOPD_RUNTIME_033=1',) if os.environ.get('OPD_RUNTIME_033') == '1' else ()
runtime_032 = ('-DOPD_RUNTIME_032=1',) if os.environ.get('OPD_RUNTIME_032') == '1' else ()
runtime_030 = ('-DOPD_RUNTIME_030=1',) if os.environ.get('OPD_RUNTIME_030') == '1' else ()
runtime_029 = ('-DOPD_RUNTIME_029=1',) if os.environ.get('OPD_RUNTIME_029') == '1' else ()
runtime_028 = ('-DOPD_RUNTIME_028=1',) if os.environ.get('OPD_RUNTIME_028') == '1' else ()
runtime_027 = ('-DOPD_RUNTIME_027=1',) if os.environ.get('OPD_RUNTIME_027') == '1' else ()
runtime_025 = ('-DOPD_RUNTIME_025=1',) if os.environ.get('OPD_RUNTIME_025') == '1' else ()
runtime_023 = ('-DOPD_RUNTIME_023=1',) if os.environ.get('OPD_RUNTIME_023') == '1' else ()
runtime_020 = ('-DOPD_RUNTIME_020=1',) if os.environ.get('OPD_RUNTIME_020') == '1' else ()
runtime_019 = ('-DOPD_RUNTIME_019=1',) if os.environ.get('OPD_RUNTIME_019') == '1' else ()
runtime_018 = ('-DOPD_RUNTIME_018=1',) if os.environ.get('OPD_RUNTIME_018') == '1' else ()
compile_cpp(fb, OUT / 'NativeLegacyDisplay.o',
            (*runtime_018, *runtime_019, '-I', str(view), '-I', str(OUT), '-I', str(ROOT / 'drivers/GopFramebuffer'), '-I', str(PAD_PKG), '-Oz', '-mno-outline'),
            werror=False)

raw = (OUT / 'NativeLegacyDisplay.o').read_bytes()
symbols = object_symbols(raw)
compiled = object_vtable(raw, symbols, '__ZTV19NativeLegacyDisplay', len(slots))
require(all(compiled), f'Exact owned {len(slots)}-entry vtable')
for i, (name, word) in enumerate(compiled):
    require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == slots[i][1],
            f'Display slot {i} ({name}) PAC diversity {(word >> 32) & 0xffff:#x} != {slots[i][1]:#x}')

family = range(*(int(x, 16) for x in abi['family_text']))
bindings = {name: int(va, 16) + slide for name, va in abi['bindings'].items()}
owned, native = [], []
for i, (name, _) in enumerate(compiled):
    if name.startswith(('__ZN19NativeLegacyDisplay', '__ZNK19NativeLegacyDisplay')):
        owned.append(i)
        if name == '__ZN19NativeLegacyDisplay13setPropertiesEP8OSObject':
            original = '__ZN25IOMobileFramebufferLegacy13setPropertiesEP8OSObject'
            require(i not in pure, 'setProperties slot not pure')
            bindings[original] = slots[i][0] + slide
    elif '25IOMobileFramebufferLegacy' in name:
        require(i not in pure, f'No unresolved original abstract target at slot {i}')
        require(bindings.get(name, slots[i][0] + slide) == slots[i][0] + slide, 'One original address per name')
        bindings[name] = slots[i][0] + slide
    else:
        require(i < BASE and slots[i][0] not in family, f'Slot {i} ({name}) inherited unchanged')
        native.append(i)
require(pure <= set(owned), f'Unimplemented pure slots: {sorted(pure - set(owned))}')
api_slot = abi['methods']['setAPIPowerState']
require(api_slot in owned, f'Slot {api_slot} must override setAPIPowerState: {compiled[api_slot]}')
undefined = {n for n, _, k in symbols if k == 1 and 'IOMobileFramebufferLegacy' in n}
require(undefined <= set(bindings), 'Unbound IOMFB imports: ' + ', '.join(sorted(undefined - set(bindings))))

disp_stub_objs = emit_stubs('original', bindings, {'__ZN25IOMobileFramebufferLegacy10gMetaClassE', '__ZTV25IOMobileFramebufferLegacy'}, OUT)
disp_late = OUT / 'NativeLegacyDisplay.late.o'
make_late(OUT / 'NativeLegacyDisplay.o', 'NativeLegacyDisplay.cpp', disp_late)
print(f'PASS LegacyDisplay 22G100: {len(slots)} PAC slots verified, {len(owned)} owned, {len(bindings)} bindings')

# LegacyDisplayProbe + Support + CaihongDisplaySupport + PadDpuPower + NativeGOPPresenter + KeyStore
compile_cpp(SRC_V520 / 'LegacyDisplayProbe.cpp', OUT / 'LegacyDisplayProbe.o',
            ('-DNATIVE_LEGACY_22G100=1', '-I', str(ROOT / 'scripts/fbconsole'), '-Oz'))

support = OUT / 'LegacyDisplaySupport27.cpp'
support.write_text('''// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
extern "C" IOMemoryDescriptor *native_legacy_surface_descriptor(OSObject *);
extern "C" OSObject *native_legacy_surface_create(OSObject *,void *,OSDictionary *);
extern "C" IOReturn native_legacy_surface_allocate(OSObject *);
extern "C" uint64_t native_legacy_surface_width(OSObject *),native_legacy_surface_height(OSObject *);
extern "C" uint64_t native_legacy_surface_stride(OSObject *);
extern "C" uint32_t native_legacy_surface_format(OSObject *),native_legacy_surface_planes(OSObject *);
extern "C" OSObject *native_legacy_default_surface_create(OSObject *root,uint32_t width,uint32_t height) {
    if(!root || !width || !height || width>16384 || height>16384)return nullptr;
    const uint64_t stride=(uint64_t(width)*4+127)&~uint64_t(127);
    const uint64_t bytes=(stride*height+4095)&~uint64_t(4095);
    OSDictionary *properties=OSDictionary::withCapacity(6);
    if(!properties)return nullptr;
    const char *keys[]={"IOSurfaceWidth","IOSurfaceHeight","IOSurfaceBytesPerRow",
                        "IOSurfaceBytesPerElement","IOSurfacePixelFormat","IOSurfaceAllocSize"};
    const uint64_t values[]={width,height,stride,4,0x42475241,bytes};
    bool valid=true;
    for(unsigned i=0;i<6 && valid;++i) {
        OSNumber *number=OSNumber::withNumber(values[i],64);
        valid=number && properties->setObject(keys[i],number);
        if(number)number->release();
    }
    OSObject *surface=valid?native_legacy_surface_create(root,nullptr,properties):nullptr;
    properties->release();
    if(!surface){printf("sheng-fb: default surface factory failed\\n");return nullptr;}
    IOReturn status=native_legacy_surface_allocate(surface);
    IOMemoryDescriptor *memory=native_legacy_surface_descriptor(surface);
    valid=status==kIOReturnSuccess && memory && memory->getLength()>=bytes &&
          native_legacy_surface_width(surface)==width && native_legacy_surface_height(surface)==height &&
          native_legacy_surface_stride(surface)==stride && native_legacy_surface_format(surface)==0x42475241 &&
          native_legacy_surface_planes(surface)==0;
    printf("sheng-fb: default surface %p status 0x%x valid %u %ux%u stride %llu bytes %llu\\n",
           surface,status,valid,width,height,stride,bytes);
    if(!valid){surface->release();return nullptr;}
    return surface;
}
extern "C" uint64_t native_legacy_surface_allocation(OSObject *surface) {
    IOMemoryDescriptor *memory=native_legacy_surface_descriptor(surface);return memory?memory->getLength():0;
}
extern "C" {char boot_progress_ext[8][48];}
extern "C" int boot_progress_prepare_scanout(void) {return 1;}
extern "C" void boot_progress_cancel_scanout(void) {}
extern "C" void boot_progress_stage(const char *) {}
extern "C" int boot_progress_pulse_anchor(uintptr_t,uint64_t,unsigned,unsigned,unsigned) {return 0;}
''')
compile_cpp(support, OUT / 'LegacyDisplaySupport27.o', ('-Oz',))

cai_support = OUT / 'CaihongDisplaySupport.cpp'
cai_support.write_text('''// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <stdint.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/pwr_mgt/RootDomain.h>
#include <kern/clock.h>
extern "C" void clean_dcache64(unsigned long long, unsigned int, int);
extern "C" bool native_adreno_fences_detail(uint32_t *, uint32_t *, uint32_t *) __attribute__((weak_import));

extern "C" {
volatile uint32_t opd2404_display_queue_events[3];
uint64_t opd2404_scanout_clean_bytes;
uint32_t opd2404_scanout_clean_frames[3];
uint64_t opd2404_clean_frames[2], opd2404_clean_ns[2], opd2404_clean_worker_chunks;
uint64_t opd2404_clean_total_chunks, opd2404_clean_skipped_gpu, opd2404_clean_skipped_uncached, opd2404_direct_page_attr;
uint32_t opd2404_flip_stats[5], opd2404_pack_workers[2], opd2404_panel_mode[4], opd2404_source_views[4];
uint32_t opd2404_direct_latches, opd2404_display_cadence[11], opd2404_dpu_interrupts[5], opd2404_dpu_detach_stats[52];
uint32_t opd2404_dpu_ubwc_flips, opd2404_vblank_stats[6], opd2404_panel_hz_switches;
uint64_t opd2404_present_us[2];
int opd2404_panel_active_hz = 120, opd2404_panel_auto_hz = 0;
int opd2404_dpu_shared_clean = 1, opd2404_dpu_skip_gpu_clean = 1, opd2404_dpu_ubwc_scanout = 0;
int opd2404_dpu_concurrent_wb = 1, opd2404_dpu_overlap_mode = 1, opd2404_dpu_reuse_layout = 1;
volatile int opd2404_dpu_gc_override = 0, opd2404_dpu_wide_scanout = 0;
extern volatile uint64_t native_legacy_object;
void opd2404_dpu_probe(void) {}
void sheng_dpu_probe(void) { opd2404_dpu_probe(); }
uint32_t opd2404_fence_queries[4];
int opd2404_frame_fences(uint32_t *issued, uint32_t *retired) {
    // NativeAdrenoPublish.cpp: a true result supplies a valid 32-bit snapshot.
    // gpuWrote compares the retired prefix to its original target. A busy lock
    // or failed hardware read must leave that frame waiting for a retry.
    uint32_t a = 0, b = 0, detail[3] = {};
    const bool known = native_adreno_fences_detail && native_adreno_fences_detail(&a, &b, detail);
    if (detail[2] < 4) __atomic_fetch_add(&opd2404_fence_queries[detail[2]], 1u, __ATOMIC_RELAXED);
    if (issued) *issued = known ? a : 0;
    if (retired) *retired = known ? b : 0;
    if (known) return 1;
    // Only an absent or unpublished provider (detail 0) uses CPU-only presentation.
    return detail[2] == 0 ? -1 : 0;
}
extern "C" void cai_display_demand(void) __attribute__((weak_import));
void opd2404_display_fence_wait(void) { if (cai_display_demand) cai_display_demand(); }
}

static bool logicalDisplayAsleep;
static uint32_t logicalDisplayWakeGen;
static uint32_t apiPowerRequests[3];
typedef int (*Opd2404GopPowerFn)(void *, unsigned long);
static Opd2404GopPowerFn gopPowerFn;
static IOLock *sleepReqLock;
static const uintptr_t *packedScanout;
static unsigned packedPitch;
static uintptr_t directScanout;

extern "C" void opd2404_clean_scanout(uintptr_t address, unsigned bytes) {
    clean_dcache64(address, bytes, false);
    __atomic_fetch_add(&opd2404_scanout_clean_bytes, bytes, __ATOMIC_RELAXED);
}
extern "C" void opd2404_scanout_latched(const uintptr_t *base, unsigned pitch, uintptr_t linear) {
    packedScanout = base; packedPitch = pitch; directScanout = linear;
}
extern "C" void opd2404_register_gop_power_fn(Opd2404GopPowerFn fn) {
    __atomic_store_n(&gopPowerFn, fn, __ATOMIC_RELEASE);
}
#if OPD_RUNTIME_019
extern "C" void opd_cpu_display_wake019(void);
#endif
extern "C" void opd2404_gop_set_asleep(bool asleep) {
#if OPD_RUNTIME_018
    const bool wasAsleep = __atomic_exchange_n(&logicalDisplayAsleep, asleep, __ATOMIC_ACQ_REL);
    // Wake the governor after a real transition. Never issue a frequency vote here.
    if (wasAsleep && !asleep && cai_display_demand) cai_display_demand();
#if OPD_RUNTIME_019
    if (wasAsleep && !asleep) opd_cpu_display_wake019();
#endif
#else
    __atomic_store_n(&logicalDisplayAsleep, asleep, __ATOMIC_RELEASE);
#endif
}
extern "C" bool opd2404_gop_asleep(void) {
    return __atomic_load_n(&logicalDisplayAsleep, __ATOMIC_ACQUIRE);
}
extern "C" uint32_t opd2404_gop_wake_gen(void) {
    return __atomic_load_n(&logicalDisplayWakeGen, __ATOMIC_ACQUIRE);
}
extern "C" void opd2404_gop_bump_wake_gen(void) {
    __atomic_fetch_add(&logicalDisplayWakeGen, 1u, __ATOMIC_RELEASE);
}
extern "C" void opd2404_note_gop_power_request(unsigned long ordinal) {
    __atomic_fetch_add(&apiPowerRequests[ordinal < 2 ? ordinal : 2], 1u, __ATOMIC_RELAXED);
}
extern "C" void opd2404_note_gop_power_on(void *framebuffer) {
    // On iPadOS 22G100 sizeof(IOMobileFramebufferLegacy)==0x19c0; do not write macOS 0x21d4 offsets.
    (void)framebuffer;
}
extern "C" void opd2404_display_sleep_request(bool sleep) {
    IOLock *l = __atomic_load_n(&sleepReqLock, __ATOMIC_ACQUIRE);
    if (!l) {
        IOLock *fresh = IOLockAlloc();
        IOLock *empty = nullptr;
        if (fresh && !__atomic_compare_exchange_n(&sleepReqLock, &empty, fresh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            IOLockFree(fresh);
            l = empty;
        } else {
            l = fresh;
        }
    }
    if (l) IOLockLock(l);
    void *display = reinterpret_cast<void *>(native_legacy_object);
    auto fn = __atomic_load_n(&gopPowerFn, __ATOMIC_ACQUIRE);
    if (sleep != opd2404_gop_asleep() && display && fn) (void)fn(display, sleep ? 0UL : 1UL);
    if (l) IOLockUnlock(l);
    if (!sleep) {
        if (auto *root = IOService::getPMRootDomain())
            root->requestUserActive(display ? static_cast<IOService *>(display) : IOService::getPlatform(), "Opd2404Wake");
    }
}
extern "C" void cai_check_services(void) {}
extern "C" { int cai_bt_status; }
''')
compile_cpp(cai_support, OUT / 'CaihongDisplaySupport.o', (*runtime_018, *runtime_019, '-Oz'))
pdp_s = (PAD_PKG / 'PadDpuPower.cpp').read_text()
pdp_s = re.sub(
    r'extern "C" unsigned opd2404_dpu_power_report\(.*$',
    'extern "C" unsigned opd2404_dpu_power_report(char *, size_t) { return 0; }\n'
    'extern "C" unsigned opd2404_dpu_dump_report(char *, size_t) { return 0; }\n',
    pdp_s,
    count=1,
    flags=re.S,
)
(OUT / 'PadDpuPower.trimmed.cpp').write_text(pdp_s)
compile_cpp(OUT / 'PadDpuPower.trimmed.cpp', OUT / 'PadDpuPower.o', ('-I', str(OUT), '-I', str(view), '-I', str(PAD_PKG), '-I', str(KITS), '-Oz'), werror=False)

compile_cpp(KITS / 'KeyStoreProbe.cpp', OUT / 'KeyStoreProbe.o', ('-Oz',))
print(run(['python3', ROOT / 'scripts/build-arm-driver.py', 'NativeKeyStoreEvents'], text=True), end='')
keyevents = ROOT / 'build/apple-key-store-state'
keyevents_late = keyevents / 'NativeKeyStoreEvents.late.o'
make_late(keyevents / 'NativeKeyStoreEvents.o', 'NativeKeyStoreEvents.cpp', keyevents_late)

print(run(['python3', ROOT / 'scripts/build-arm-driver.py', 'NativeGOPPresenter'], text=True), end='')
gop = ROOT / 'build/native-gop-presenter'
gop_late = gop / 'NativeGOPPresenter.late.o'
make_late(gop / 'NativeGOPPresenter.o', 'NativeGOPPresenter.cpp', gop_late)

# =============================================================================
# 2. IOHIDDevice (22G100, 207 slots) + Touch + Pogo + Stubs
# =============================================================================
SRC_HID = OUT / 'hid-src'
hid_inc = SRC_HID / 'include'
_iohid_root = ROOT / 'refer/IOHIDFamily' if (ROOT / 'refer/IOHIDFamily').is_dir() else WORKSPACE / 'build/refer/darwin24/IOHIDFamily'
for _sdir, _rel in ((_iohid_root / 'IOHIDFamily', 'IOKit/hid'),
                    (_iohid_root / 'IOHIDSystem/IOKit/hidsystem', 'IOKit/hidsystem')):
    _dst = hid_inc / _rel
    _dst.mkdir(parents=True, exist_ok=True)
    for _p in sorted(_sdir.glob('*.h')):
        shutil.copyfile(_p, _dst / _p.name)
macos_sdk = Path(run(['xcrun', '--sdk', 'macosx', '--show-sdk-path'], text=True).strip())
sdk_kernel = macos_sdk / 'System/Library/Frameworks/Kernel.framework/Versions/A/Headers'

key_flags = ('-DOPD_KEYS_009=1',) if os.environ.get('OPD_SERVICES_009') == '1' else ()
runtime_flags = ('-DOPD_RUNTIME_014=1',) if os.environ.get('OPD_RUNTIME_014') == '1' else ()
if os.environ.get('OPD_RUNTIME_015') == '1':
    runtime_flags += ('-DOPD_RUNTIME_015=1',)
runtime_016 = ('-DOPD_RUNTIME_016=1',) if os.environ.get('OPD_RUNTIME_016') == '1' else ()
runtime_017 = ('-DOPD_RUNTIME_017=1',) if os.environ.get('OPD_RUNTIME_017') == '1' else ()
runtime_flags += runtime_016 + runtime_017
hid_flags = ('-DCAIHONG_HID_22G100=1', '-I', str(DEVICE / 'package'), '-Oz', *key_flags)
compile_cpp(SRC_V520 / 'NativeHidInput.cpp', SRC_HID / 'NativeHidInput.o',
            (*hid_flags, *runtime_flags, *runtime_019, *runtime_020, *runtime_023, *runtime_027, *runtime_033, *runtime_036, *runtime_038, *runtime_041, '-DNATIVE_HID_SOURCE_API=1', '-I', str(hid_inc), '-idirafter', str(sdk_kernel)), werror=False)

hid_abi = json.loads((SCRIPTS_DIR / f'hid-device-{BUILD}.json').read_text())
require(hid_abi['kernelcache_sha256'] == abi['kernelcache_sha256'] and
        int(hid_abi['instance_size'], 16) == 208 and int(hid_abi['vtable'], 16) == 0xfffffe000804bd00,
        'Expected the J720AP IOHIDDevice base class, not the AppleUserHIDDevice subclass')
hid_slots = [(int(t, 16), int(d, 16)) for t, d in hid_abi['slots']]
hid_pure = {i for i, (t, _) in enumerate(hid_slots) if t == PURE_TARGET}
hid_bindings = {n: int(v, 16) + slide for n, v in hid_abi['bindings'].items()}
by_div = {}
for i, (_, d) in enumerate(hid_slots):
    by_div.setdefault(d, []).append(i)
hid_raw = (SRC_HID / 'NativeHidInput.o').read_bytes()
hid_found = object_symbols(hid_raw)
vtables = [n for n, _, k in hid_found if n.startswith('__ZTV') and k != 1 and '9MetaClassE' not in n]
slot_of = {}
for vt_name in vtables:
    for i, entry in enumerate(object_vtable(hid_raw, hid_found, vt_name, len(hid_slots))):
        if entry and '11IOHIDDevice' in entry[0]:
            require(slot_of.setdefault(entry[0], i) == i, f'{entry[0]}: one slot')
for name in sorted({n for n, _, k in hid_found if k == 1 and '11IOHIDDevice' in n} - set(hid_bindings)):
    if name in slot_of:
        slot = slot_of[name]
    else:
        matches = by_div.get(discriminator(name[1:]), [])
        require(len(matches) == 1, f'{name}: one original IOHIDDevice slot')
        slot = matches[0]
    require(slot not in hid_pure, f'{name}: pure slot')
    hid_bindings[name] = hid_slots[slot][0] + slide
for vt_name in vtables:
    entries = object_vtable(hid_raw, hid_found, vt_name, len(hid_slots))
    require(all(entries), f'{vt_name}: {len(hid_slots)} entries')
    for i, (name, word) in enumerate(entries):
        require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == hid_slots[i][1],
                f'{vt_name} slot {i} ({name}) PAC diversity {(word >> 32) & 0xffff:#x} != {hid_slots[i][1]:#x}')
hid_stub_objs = emit_stubs('hid', hid_bindings, {'__ZN11IOHIDDevice10gMetaClassE', '__ZTV11IOHIDDevice'}, OUT)
hid_late = OUT / 'NativeHidInput.late.o'
make_late(SRC_HID / 'NativeHidInput.o', 'NativeHidInput.cpp', hid_late)
compile_cpp(DEVICE / 'package/HidInputProbe.cpp', OUT / 'HidInputProbe.o', hid_flags)
print(f'PASS IOHIDDevice 22G100: {len(hid_slots)} PAC slots verified across {len(vtables)} vtables, {len(hid_bindings)} bindings')

# Dedicated built-in touch event service. Use the actual Darwin 24 declarations,
# isolated from the 207-entry IOHIDDevice verification above.
hidevent = hid_inc / 'IOKit/hidevent'
hidevent.mkdir(exist_ok=True)
hid_headers = hid_inc / 'IOKit/hid'
shutil.copyfile(hid_headers / 'IOHIDEventService.h', hidevent / 'IOHIDEventService.h')
shutil.copyfile(DEVICE / 'package/OPDTouchEventTypes.h', hid_headers / 'IOHIDEventTypes.h')
event_object = SRC_HID / 'OPDTouchDriver.o'
compile_cpp(DEVICE / 'package/OPDTouchDriver.cpp', event_object,
            (*hid_flags, '-I', str(hid_inc), '-I', str(hid_headers), '-idirafter', str(sdk_kernel)), werror=False)
event_kc = _find_fw('build/ipsw/22G100/kernelcache.decompressed', 'build/unixnu-out/ipsw/ipados-18.6.2-22G100/kernelcache.decompressed').read_bytes()
require(hashlib.sha256(event_kc).hexdigest() == abi['kernelcache_sha256'] ==
        'd17ee95c8785810f0cb1515f194d5480ce9d9d3f73ec4597fecdc66500b988c6', '22G100 J720AP HID event kernel')
event_base = 0xfffffe0007004000
event_vtable = 0xfffffe000804e200
def event_slot(table, index):
    word, = struct.unpack_from('<Q', event_kc, table - event_base + 16 + 8 * index)
    require(word >> 63 and ((word >> 48) & 7) == 1, f'event slot {index} pointer format')
    return event_base + (word & 0x3fffffff), (word >> 32) & 0xffff

event_raw = event_object.read_bytes()
event_symbols = object_symbols(event_raw)
event_slots = object_vtable(event_raw, event_symbols, '__ZTV14OPDTouchDriver', 221)
require(len(event_slots) == 221 and not event_slots[-1] and all(event_slots[:220]), 'OPDTouchDriver size')
event_refs = {
    '__ZN16IOHIDEventDriverC2EPK11OSMetaClass': 0xfffffe000a35cfe0,
    '__ZN16IOHIDEventDriverD2Ev': 0xfffffe000a35d048,
    '__ZN16IOHIDEventDriver10gMetaClassE': 0xfffffe000b2b1428,
    '__ZTV16IOHIDEventDriver': event_vtable,
    '__ZN10IOHIDEvent11getChildrenEv': 0xfffffe000a36c938,
}
overrides = set()
for i, (name, word) in enumerate(event_slots[:220]):
    target, div = event_slot(event_vtable, i)
    require((word >> 63) and ((word >> 48) & 7) == 1 and ((word >> 32) & 0xffff) == div,
            f'OPDTouchDriver type mismatch at slot {i}, {name}')
    if '14OPDTouchDriver' in name:
        overrides.add(i)
    elif '16IOHIDEventDriver' in name or '17IOHIDEventService' in name:
        require(target != PURE_TARGET and event_refs.setdefault(name, target) == target, f'event target {name}')
require(overrides == {0, 1, 7, 168, 198} and '11handleStart' in event_slots[168][0] and
        '13dispatchEvent' in event_slots[198][0], 'event driver overrides')
require(event_slot(event_vtable, 198) == (0xfffffe000a36101c, 0x1134), 'IOHIDEventDriver dispatch')
for i, div in ((18, 0x8758), (23, 0x02c5), (24, 0x130e), (25, 0xf637), (26, 0x6e23)):
    require(event_slot(0xfffffe000804eab0, i)[1] == div, f'IOHIDEvent accessor {i}')
require(event_slot(0xfffffe000804eab0, 16) == (0xfffffe000a361cf0, 0xf7f8), '22G100 getTimeStamp')
require(event_slot(0xfffffe000804eab0, 35) == (0xfffffe000a361d24, 0xb736), '22G100 getTimeStampOfType')
require(event_slot(0xfffffe000804eab0, 26)[0] == 0xfffffe000a369158, '22G100 IOHIDEvent::setFixedValue')
require({n for n, _, k in event_symbols if k == 1 and 'IOHID' in n} == set(event_refs), 'event imports')
event_stubs = emit_stubs('hid-event', {name: va + slide for name, va in event_refs.items()}, set(), OUT)
event_late = OUT / 'OPDTouchDriver.late.o'
make_late(event_object, 'OPDTouchDriver.cpp', event_late)
del event_kc
print(f'PASS OPDTouchDriver 22G100: 220 slots, {len(event_refs)} bindings, 7 IOHIDEvent accessors')

# CaihongDisplayStubs.c (use verified 22G100 OriginalLegacySwapRequest offsets!)
stubs_src = (SRC_V520 / 'CaihongDisplayStubs.c').read_text()
stubs_src = re.sub(
    r'^const unsigned native_legacy_request_layout\[6\]\s*=.*?;$',
    f'const unsigned native_legacy_request_layout[6] = {{ {R["rect0"]}, {R["rect1"]}, {R["masks"]}, {R["options"]}, {R["dims"]}, {R["surfaces"]} }};',
    stubs_src,
    flags=re.M,
)
(OUT / 'CaihongDisplayStubs.c').write_text(stubs_src)
compile_c(OUT / 'CaihongDisplayStubs.c', OUT / 'CaihongDisplayStubs.o', extra=('-DCAIHONG_BUTTONS=1',), werror=False)

# Touch + Pogo
fw_bin = _find_fw('firmware/novatek/caihong_nt36532_csot.bin', 'board/firmware/novatek/caihong_nt36532_csot.bin')
fw_bytes = fw_bin.read_bytes()
fw_c = OUT / 'NvtFirmware.c'
fw_c.write_text('/* caihong NT36532 CSOT touch firmware. */\n#include <stdint.h>\n'
                f'const uint32_t native_touch_firmware_size = {len(fw_bytes)};\n'
                f'const uint8_t native_touch_firmware[{len(fw_bytes)}] __attribute__((section("__DATA,__data"))) = {{'
                + ','.join(str(b) for b in fw_bytes) + '};\n')
touch_objects = []
compile_cpp(DEVICE / 'package/CaihongButtons.cpp', OUT / 'CaihongButtons.o',
            ('-DCAIHONG_BUTTONS_ONLY=1', '-I', str(KITS), '-Oz', *key_flags, *runtime_016, *runtime_039))
touch_objects.append(OUT / 'CaihongButtons.o')
for stem in ('GeniSpi', 'NvtProtocol', 'NvtTouchCore'):
    dst = OUT / f'{stem}.o'
    compile_c(KITS / f'{stem}.c', dst, extra=('-Oz',), werror=False)
    touch_objects.append(dst)
compile_c(fw_c, OUT / 'NvtFirmware.o', werror=False)
touch_objects.append(OUT / 'NvtFirmware.o')
compile_cpp(SRC_V520 / 'TouchProbe.cpp', OUT / 'TouchProbe.o', ('-I', str(SRC_V520), '-I', str(KITS), '-Oz'), werror=False)
touch_objects.append(OUT / 'TouchProbe.o')
compile_cpp(KITS / 'CaiPogo.cpp', OUT / 'CaiPogo.o', ('-I', str(KITS), '-I', str(PAD_PKG), '-Oz'), werror=False)
touch_objects.append(OUT / 'CaiPogo.o')

# =============================================================================
# 3. USB DWC3 (AppleUSBXDCI 273 slots + AppleUSBXHCI 308 slots)
# =============================================================================
USB = DEVICE / 'drivers/QcomDwc3'
USB_OUT = OUT / 'qcom-dwc3'
USB_OUT.mkdir(parents=True, exist_ok=True)
for stem in ('QcomRpmh', 'GeniI2c'):
    compile_c(KITS / f'{stem}.c', USB_OUT / f'{stem}.o', werror=False)

usb_abi = json.loads((SCRIPTS_DIR / f'usb-xdci-{BUILD}.json').read_text())
usb_slots = [(int(t, 16), int(d, 16)) for t, d in usb_abi['slots']]
usb_methods = {int(k): v for k, v in usb_abi['methods'].items()}
usb_pure = {i for i, (t, _) in enumerate(usb_slots) if t == PURE_TARGET}
usb_names = {int(k): v for k, v in usb_abi['macros'].items()}
usb_header = '// Generated from usb-xdci-22G100.json\n#pragma once\n#include <IOKit/IOService.h>\n'
for slot, macro in usb_names.items():
    usb_header += f'#define {macro} {usb_methods[slot]["name"]}\n'
usb_header += f'''class AppleUSBXDCI : public IOService {{
 OSDeclareAbstractStructors(AppleUSBXDCI)
 unsigned char originalPrivate[{usb_abi['instance_size']}-sizeof(IOService)];
public:
 void free() override;
 bool init(OSDictionary *properties=nullptr) override;
 IOReturn setProperties(OSObject *) override;
 bool start(IOService *) override;
 void stop(IOService *) override;
 IOWorkLoop *getWorkLoop() const override;
 IOReturn callPlatformFunction(const OSSymbol *,bool,void *,void *,void *,void *) override;
'''
for i in range(usb_abi.get('base_slots', 168), len(usb_slots)):
    m = usb_methods[i]
    usb_header += f' virtual {m["returns"]} {m["name"]}({m["parameters"]}){"=0" if i in usb_pure else ""};\n'
usb_header += f'}};\nstatic_assert(sizeof(AppleUSBXDCI)=={usb_abi["instance_size"]},"Original controller instance size");\n'
(USB_OUT / 'OriginalUsbXdciABI.h').write_text(usb_header)

xhci_abi = json.loads((SCRIPTS_DIR / f'usb-xhci-{BUILD}.json').read_text())
xhci_slots = [(int(t, 16), int(d, 16)) for t, d in xhci_abi['slots']]
xhci_methods = {int(k): v for k, v in xhci_abi['methods'].items()}
xhci_names = {int(k): v for k, v in xhci_abi['macros'].items()}
xhci_header = '// Generated from usb-xhci-22G100.json\n#pragma once\n#include <IOKit/IOService.h>\n'
for slot, macro in xhci_names.items():
    xhci_header += f'#define {macro} {xhci_methods[slot]["name"]}\n'
xhci_header += f'''class AppleUSBXHCI : public IOService {{
 OSDeclareAbstractStructors(AppleUSBXHCI)
 unsigned char originalPrivate[{xhci_abi['instance_size']}-sizeof(IOService)];
public:
 void free() override;
 bool init(OSDictionary *properties=nullptr) override;
 IOReturn setProperties(OSObject *) override;
 bool didTerminate(IOService *,IOOptionBits,bool *) override;
 void systemWillShutdown(IOOptionBits) override;
 void registerService(IOOptionBits options=0) override;
 bool start(IOService *) override;
 void stop(IOService *) override;
 bool open(IOService *,IOOptionBits options=0,void *arg=nullptr) override;
 void close(IOService *,IOOptionBits options=0) override;
 bool handleOpen(IOService *,IOOptionBits,void *) override;
 void handleClose(IOService *,IOOptionBits) override;
 bool handleIsOpen(const IOService *) const override;
 bool terminate(IOOptionBits options=0) override;
 bool matchPropertyTable(OSDictionary *,SInt32 *) override;
 IOWorkLoop *getWorkLoop() const override;
 IOReturn message(UInt32,IOService *,void *arg=nullptr) override;
 void PMstop() override;
 IOReturn setPowerState(unsigned long,IOService *) override;
 unsigned long maxCapabilityForDomainState(IOPMPowerFlags) override;
 unsigned long initialPowerStateForDomainState(IOPMPowerFlags) override;
 IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
 IOReturn powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
'''
for i in range(xhci_abi.get('base_slots', 168), len(xhci_slots)):
    m = xhci_methods[i]
    xhci_header += f' virtual {m["returns"]} {m["name"]}({m["parameters"]});\n'
xhci_header += f'}};\nstatic_assert(sizeof(AppleUSBXHCI)=={xhci_abi["instance_size"]},"Original controller instance size");\n'
(USB_OUT / 'OriginalUsbXhciABI.h').write_text(xhci_header)

# Use SM8650 OPD2404 PadUsbDwc3.cpp (RPMh ldoi1/ldoi3/ldog3/ldob15/ldob5, TCSR clkref,
# PM8550B SPMI repeater, Apps SMMU SID 0x40 reuse + Stage-1 WB-ISH map, QMP USB3 PHY).
# Fix AppleUSBXDCI private field offsets for iPadOS 18.6.2 (22G100, sizeof == 0x2440):
#   iOS 27 / macOS 27 -> 22G100 (-0x210): 0x448->0x238, 0x450->0x240, 0x58c->0x37c, 0x2628->0x2418.
dwc_src = (PAD_PKG / 'PadUsbDwc3.cpp').read_text()
dwc_src = (
    dwc_src
    .replace('+ 0x448)', '+ 0x238)')
    .replace('+ 0x450)', '+ 0x240)')
    .replace('+ 0x58c)', '+ 0x37c)')
    .replace('+ 0x2628)', '+ 0x2418)')
)
dwc_src = dwc_src.replace(
    '    uint32_t XDCI_DESIRED_POWER() override { return gDeviceStackAllowed ? AppleUSBXDCI::XDCI_DESIRED_POWER() : 0u; }',
    '#ifdef XDCI_DESIRED_POWER\n    uint32_t XDCI_DESIRED_POWER() override { return gDeviceStackAllowed ? AppleUSBXDCI::XDCI_DESIRED_POWER() : 0u; }\n#endif'
)
dwc_src = dwc_src.replace(
    '    __atomic_store_n(&native_usb_stats[0], static_cast<uint32_t>(value), __ATOMIC_RELEASE);',
    '    __atomic_store_n(&native_usb_stats[0], static_cast<uint32_t>(value), __ATOMIC_RELEASE);\n'
    '    if (value < 0 || value == 12) IOLog("usb: st=%d id=%x\\n", value, native_usb_stats[1]);'
)
dwc_src += '''
extern "C" bool cai_radio_owned() { return true; }
extern "C" uintptr_t cai_apps_smmu() {
    if (gSmmu.va) return reinterpret_cast<uintptr_t>(gSmmu.va);
    static uintptr_t lazyVa = 0;
    uintptr_t v = __atomic_load_n(&lazyVa, __ATOMIC_ACQUIRE);
    if (v) return v;
    if (IOMemoryDescriptor *md = IOMemoryDescriptor::withPhysicalAddress(0x15000000ULL, 0xd0000ULL, kIODirectionInOut)) {
        IOMemoryMap *mp = md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache);
        md->release();
        if (mp && mp->getVirtualAddress()) {
            const uintptr_t mapped = static_cast<uintptr_t>(mp->getVirtualAddress());
            uintptr_t expected = 0;
            if (__atomic_compare_exchange_n(&lazyVa, &expected, mapped, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                return mapped;
            }
            mp->release();
            return expected;
        }
        if (mp) mp->release();
    }
    return 0;
}
extern "C" void qcom_dwc3_diag(bool) {}
'''
dwc = USB_OUT / 'QcomDwc3.cpp'
dwc.write_text(dwc_src)
if os.environ.get('OPD_RECOVERY_010') == '1':
    shutil.copyfile(DEVICE/'package/OpdUsbRepeater.h', USB_OUT/'OpdUsbRepeater.h')
    subprocess.run(['patch','--batch','-s','-F','0','-p1','-i',
                    DEVICE/'package/opd2404-22G100-usb.patch'], cwd=USB_OUT, check=True)
usb_flags = ('-I', str(USB_OUT), '-I', str(USB), '-I', str(PAD_PKG), '-I', str(KITS), '-I', str(ROOT / 'kits/ArmSmmu4K'), '-Oz')
compile_cpp(dwc, USB_OUT / 'QcomDwc3.o', usb_flags, werror=False)
compile_cpp(KITS / 'UsbProbe.cpp', USB_OUT / 'UsbProbe.o', usb_flags, werror=False)

usb_raw = (USB_OUT / 'QcomDwc3.o').read_bytes()
usb_found = object_symbols(usb_raw)
usb_bindings = {n: int(v, 16) + slide for n, v in usb_abi['bindings'].items()}
usb_entries = object_vtable(usb_raw, usb_found, '__ZTV12QcomDwc3Xdci', len(usb_slots))
require(all(usb_entries), f'XDCI {len(usb_slots)} entries')
for i, (name, word) in enumerate(usb_entries):
    require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == usb_slots[i][1],
            f'XDCI slot {i} ({name}) PAC mismatch')
    if '12AppleUSBXDCI' in name:
        require(i not in usb_pure, f'XDCI slot {i} pure')
        usb_bindings[name] = usb_slots[i][0] + slide
usb_slot_by_div = {d: i for i, (_, d) in enumerate(usb_slots)}
for name in sorted({n for n, _, k in usb_found if k == 1 and '12AppleUSBXDCI' in n} - set(usb_bindings)):
    slot = usb_slot_by_div.get(discriminator(name[1:]))
    require(slot is not None and slot not in usb_pure, f'XDCI {name}')
    usb_bindings[name] = usb_slots[slot][0] + slide

xhci_bindings = {n: int(v, 16) + slide for n, v in xhci_abi['bindings'].items()}
xhci_entries = object_vtable(usb_raw, usb_found, '__ZTV12QcomDwc3Xhci', len(xhci_slots))
require(all(xhci_entries), f'XHCI {len(xhci_slots)} entries')
for i, (name, word) in enumerate(xhci_entries):
    require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == xhci_slots[i][1],
            f'XHCI slot {i} ({name}) PAC mismatch')
    if '12AppleUSBXHCI' in name:
        xhci_bindings[name] = xhci_slots[i][0] + slide
xhci_slot_by_div = {d: i for i, (_, d) in enumerate(xhci_slots)}
for name in sorted({n for n, _, k in usb_found if k == 1 and '12AppleUSBXHCI' in n} - set(xhci_bindings)):
    slot = xhci_slot_by_div.get(discriminator(name[1:]))
    require(slot is not None, f'XHCI {name}')
    xhci_bindings[name] = xhci_slots[slot][0] + slide
usb_bindings.update(xhci_bindings)
usb_stub_objs = emit_stubs('usb', usb_bindings, {'__ZN12AppleUSBXDCI10gMetaClassE', '__ZTV12AppleUSBXDCI', '__ZN12AppleUSBXHCI10gMetaClassE', '__ZTV12AppleUSBXHCI'}, USB_OUT)
usb_late = USB_OUT / 'QcomDwc3.late.o'
make_late(USB_OUT / 'QcomDwc3.o', 'QcomDwc3.cpp', usb_late)
usb_objects = [USB_OUT / 'QcomRpmh.o', USB_OUT / 'GeniI2c.o', usb_late, *usb_stub_objs, USB_OUT / 'UsbProbe.o']
print(f'PASS USB XDCI ({len(usb_slots)}) + XHCI ({len(xhci_slots)}) 22G100: {len(usb_bindings)} bindings verified')

# =============================================================================
# 4. Adreno 750 GPU Probe + ADSP + Battery
# =============================================================================
gpu_probe_flags = (
    *runtime_flags, *runtime_018, *runtime_019, *runtime_020, *runtime_023, *runtime_027, *runtime_028, *runtime_029, *runtime_030, *runtime_032, *runtime_033, *runtime_034, *runtime_035, *runtime_036,
    '-I', str(ROOT / 'kits/Sm8550Platform'), '-I', str(KITS), '-I', str(KITS / 'board473'),
    '-I', str(PAD_PKG), '-I', str(ROOT / 'kits/ArmSmmu4K'), '-I', str(ROOT / 'kits/AdrenoPM4'),
    '-I', str(ROOT / 'kits/AdrenoFirmware'), '-DNATIVE_ADRENO_SQE_BYTES=0x30000', '-Oz',
)
compile_cpp(SRC_V520 / 'CaihongGpuProbe.cpp', OUT / 'CaihongGpuProbe.o', gpu_probe_flags, werror=False)

batt = OUT / 'batt'
batt.mkdir(exist_ok=True)
batt_objects = []
for stem in ('QcomMdt', 'FatVolume', 'QcomQrtr', 'ShengQrtr', 'QcomSmem', 'QcomSmp2p',
             'QcomGlink', 'QcomQmp', 'ShengBattmgr', 'ShengChargeAuth'):
    dst = batt / f'{stem}.o'
    compile_c(KITS / f'{stem}.c', dst, extra=('-DCAIHONG_BATTMGR', '-Oz'), werror=False)
    batt_objects.append(dst)
compile_c(KITS / 'AdspFirmware.c', batt / 'AdspFirmware.o', 'bsd/DEVELOPMENT/kern_exec.o.json', extra=('-DCAIHONG_ADSP', '-Oz'), werror=False)
batt_objects.append(batt / 'AdspFirmware.o')
for stem, src_path in (('AdspProbe', KITS / 'AdspProbe.cpp'),
                       ('BatteryProbe', KITS / 'BatteryProbe.cpp'),
                       ('ShengBattery', SRC_V520 / 'ShengBattery.cpp')):
    if stem == 'ShengBattery':
        sb_s = src_path.read_text()
        sb_s = sb_s.replace('if (s.cycles > 0) setCycleCount((unsigned)s.cycles);',
                            'setCycleCount(s.cycles > 0 ? (unsigned)s.cycles : 1u);')
        sb_s = sb_s.replace('if (s.cycles>0) putU32("CycleCount",unsigned(s.cycles));',
                            'putU32("CycleCount", s.cycles > 0 ? unsigned(s.cycles) : 1u);')
        src_path = batt / 'ShengBattery.cpp'
        src_path.write_text(sb_s)
    dst = batt / f'{stem}.o'
    compile_cpp(src_path, dst, ('-DCAIHONG_ADSP', '-I', str(KITS), '-Oz'), werror=False)
    if stem == 'ShengBattery':
        late_b = batt / 'ShengBattery.late.o'
        make_late(dst, 'ShengBattery.cpp', late_b)
        dst = late_b
    batt_objects.append(dst)
print('PASS GPU Probe + ADSP + Battery compiled')

# =============================================================================
# 5. NativeAES (FairPlay UID0 + AES-ECB, 22G100 181-slot PAC vtable)
# =============================================================================
AES_OUT = OUT / 'software-aes'
AES_OUT.mkdir(parents=True, exist_ok=True)
aes_abi = json.loads((SCRIPTS_DIR / f'software-aes-{BUILD}.json').read_text())
require(aes_abi['kernelcache_sha256'] == abi['kernelcache_sha256'], 'AES fixture of 22G100')
aes_hdr = WORKSPACE / 'upstream/UniXNU/drivers/SoftwareAES'
compile_cpp(SRC_V520 / 'NativeAES.cpp', AES_OUT / 'NativeAES.o', ('-DNATIVE_AES_DARWIN26=1', '-I', str(aes_hdr), '-Oz'), werror=False)
aes_raw = (AES_OUT / 'NativeAES.o').read_bytes()
aes_found = object_symbols(aes_raw)
aes_slots = [(int(t, 16), int(d, 16)) for t, d in aes_abi['slots']]
aes_pure = int(aes_abi['pure_target'], 16)
aes_bindings = {n: int(val, 16) + slide for n, val in aes_abi['bindings'].items()}
aes_family = ('19IOCryptoAccelerator', '16IOAESAccelerator')
aes_own = ('__ZN9NativeAES', '__ZNK9NativeAES')
aes_entries = object_vtable(aes_raw, aes_found, '__ZTV9NativeAES', len(aes_slots) + 1)
require(all(aes_entries[:len(aes_slots)]) and not aes_entries[len(aes_slots)], f'NativeAES {len(aes_slots)} entries')
for i, (name, word) in enumerate(aes_entries[:len(aes_slots)]):
    require(word >> 63 and (word >> 48) & 1 and ((word >> 49) & 3) == 0 and ((word >> 32) & 0xffff) == aes_slots[i][1],
            f'NativeAES slot {i} ({name}) PAC mismatch')
    if not name.startswith(aes_own) and any(c in name for c in aes_family):
        require(aes_slots[i][0] != aes_pure, f'NativeAES slot {i} pure')
        aes_bindings[name] = aes_slots[i][0] + slide
aes_used = {n for n, _, k in aes_found if k == 1 and any(c in n for c in aes_family)}
require(not (aes_used - set(aes_bindings)), f'AES unresolved: {sorted(aes_used - set(aes_bindings))}')
aes_used |= {e[0] for e in aes_entries[:len(aes_slots)] if not e[0].startswith(aes_own) and any(c in e[0] for c in aes_family)}
aes_stub_objs = emit_stubs('aes', {k: aes_bindings[k] for k in aes_used}, set(), AES_OUT)
aes_late = AES_OUT / 'NativeAES.late.o'
make_late(AES_OUT / 'NativeAES.o', 'NativeAES.cpp', aes_late)
compile_cpp(KITS / 'SoftwareAesProbe.cpp', AES_OUT / 'SoftwareAesProbe.o', ('-Oz',), werror=False)
aes_objects = [aes_late, *aes_stub_objs, AES_OUT / 'SoftwareAesProbe.o']
print(f'PASS NativeAES 22G100: {len(aes_slots)} PAC slots verified, {len(aes_used)} bindings')

# =============================================================================
# 6. BoardServices, Audio, Backlight, Sensors, FastRPC, CpuFreq, Thermal, Haptics, Threads
# =============================================================================
extra_objects = []
pad_flags = ('-I', str(KITS), '-I', str(PAD_PKG), '-I', str(SRC_V520), '-Oz')
compile_c(SRC_V520 / 'CaihongThreads.c', OUT / 'CaihongThreads.o', extra=('-Oz',), werror=False)
extra_objects.append(OUT / 'CaihongThreads.o')

for stem, src_p in (('ShengGpr', KITS / 'ShengGpr.c'),
                    ('PadAudioReach', PAD_PKG / 'PadAudioReach.c'),
                    ('PadAw882xx', SRC_V520 / 'PadAw882xx.c')):
    if stem == 'PadAudioReach':
        fixed = OUT / 'PadAudioReach.c'
        fixed.write_text(src_p.read_text().replace('../sources/UniXNU-sheng/package/ShengGpr.h', 'ShengGpr.h'))
        src_p = fixed
    dst = OUT / f'{stem}.o'
    compile_c(src_p, dst, extra=(*pad_flags, '-Wno-unused-parameter'), werror=False)
    extra_objects.append(dst)

# Extract sensor-registry.bin for PadFastRpc (loaded from ADT /chosen/cai-sensor-registry)
reg_txt = (PAD_PKG / 'PadSensorsRegistryData.h').read_text()
r_start = reg_txt.index('static uint8_t kPadSensorRegBlob')
r_end = reg_txt.index('};', r_start) + 2
reg_blob = bytes(int(h, 16) for h in re.findall(r'0x([a-fA-F0-9]{2})', reg_txt[r_start:r_end]))
assert len(reg_blob) == 152846, len(reg_blob)
(OUT / 'sensor-registry.bin').write_bytes(reg_blob)

fastrpc_s = (PAD_PKG / 'PadFastRpc.cpp').read_text().replace(
    '#include "PadSensorsRegistryData.h"',
    reg_txt[:r_start].replace('#pragma once', '') + '''static const uint8_t *kPadSensorRegBlob;
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOService.h>
''' + reg_txt[r_end:]
)
fastrpc_s = fastrpc_s.replace('    gRpc.stage = 1;', '''    auto chosen=IORegistryEntry::fromPath("/chosen",gIODTPlane);
    auto data=chosen?OSDynamicCast(OSData,chosen->getProperty("cai-sensor-registry")):nullptr;
    if (!data || data->getLength()!=152846) { if(chosen)chosen->release(); gRpc.stage=-98; return; }
    data->retain();
    kPadSensorRegBlob=static_cast<const uint8_t*>(data->getBytesNoCopy());
    chosen->release();
    gRpc.stage = 1;''', 1)
fastrpc_s = fastrpc_s.replace('            roData = kPadSensorRegBlob',
                              '            if(tbl[mid].offset>152846 || tbl[mid].size>152846-tbl[mid].offset) return false;\n            roData = kPadSensorRegBlob')
fastrpc_s, _ = re.subn(r'void (opd2404_(?:adsp_\w+_set_active|adsp_glink_unknown_names|display_sleep_request))\(([^)]*)\) __attribute__\(\(weak_import\)\);',
                       r'constexpr void (*\1)(\2) = nullptr;', fastrpc_s)
fastrpc_s = 'extern "C" bool cai_radio_owned();\nextern "C" __UINTPTR_TYPE__ cai_apps_smmu();\nextern "C" void cai_step(unsigned,int);\n' + fastrpc_s
fastrpc_s = fastrpc_s.replace('if (!mapRegion(kSmmuBase, kSmmuSize, gRpc.smmu))', 'const uintptr_t base=cai_apps_smmu();\n    if (!base)')
fastrpc_s = fastrpc_s.replace('const uintptr_t base = gRpc.smmu.va;', '')
fastrpc_s = fastrpc_s.replace(
    '    if (opd2404_adsp_fastrpc_attach) {\n        opd2404_adsp_fastrpc_attach(onState, onRx, nullptr);\n    }',
    '    // GLINK channel registered early in opd2404_fastrpc_start() before ADSP OPEN'
)
fastrpc_s = fastrpc_s.replace(
    '    gRpc.rxLock = IOSimpleLockAlloc();',
    '    gRpc.rxLock = IOSimpleLockAlloc();\n'
    '    if (opd2404_adsp_fastrpc_attach) opd2404_adsp_fastrpc_attach(onState, onRx, nullptr);'
)
fastrpc_s = fastrpc_s.replace('> kSmmuSize)', '> 0xd0000u)')
fastrpc_s = re.sub(r'^constexpr (?:uint64_t|size_t) kSmmu(?:Base|Size)? = .*?;$', '', fastrpc_s, flags=re.M)
fastrpc_s = '''
static __attribute__((noinline)) void cai_dma_zero(void *ptr, __SIZE_TYPE__ n){
    volatile unsigned char *p=static_cast<volatile unsigned char *>(ptr);
    while(n && (reinterpret_cast<__UINTPTR_TYPE__>(p) & 7u)){*p++=0;--n;}
    volatile __UINT64_TYPE__ *q=reinterpret_cast<volatile __UINT64_TYPE__ *>(p);
    while(n>=8u){*q++=0;n-=8u;}
    p=reinterpret_cast<volatile unsigned char *>(q);
    while(n--)*p++=0;
}
static __attribute__((noinline)) void cai_dma_copy(void *dst,const void *src,__SIZE_TYPE__ n){
    volatile unsigned char *d=static_cast<volatile unsigned char *>(dst);
    const volatile unsigned char *p=static_cast<const volatile unsigned char *>(src);
    while(n--)*d++=*p++;
}
''' + fastrpc_s
for buf in ('slotVa', 'gRpc.dmaVa'):
    fastrpc_s = fastrpc_s.replace(f'memset({buf}, 0,', f'cai_dma_zero({buf},')
fastrpc_s = fastrpc_s.replace('memcpy(slotVa +', 'cai_dma_copy(slotVa +').replace('memcpy(args[i].ptr, slotVa +', 'cai_dma_copy(args[i].ptr, slotVa +')
fastrpc_s = re.sub(r'extern "C" unsigned opd2404_fastrpc_report\(.*?\n\}\s*$',
                   'extern "C" unsigned opd2404_fastrpc_report(char *, size_t) { return 0; }\n',
                   fastrpc_s, flags=re.S)
(OUT / 'PadFastRpc.cpp').write_text(fastrpc_s)

# BoardServices (guard optional iris33/appsync symbols as weak if not built + add live DPU/WiFi diag)
bs_s = (SRC_V520 / 'BoardServices.cpp').read_text()
media_enabled = os.environ.get("OPD_MEDIA_22G100") == "1"
if media_enabled:
    # Validate the board-specific sensor and ISP path against this XNU, in
    # isolation. The macOS virtual USB provider has a different ABI. Keep
    # this object outside the shipping library until a 22G100 bridge exists.
    camera_check = OUT / "camera-compile-only"
    camera_check.mkdir(exist_ok=True)
    compile_cpp(PAD_PKG / "PadCamera.cpp", camera_check / "PadCamera.o",
                ("-I",str(KITS),"-I",str(PAD_PKG),"-Oz"), werror=False)
    print("PASS OPD2404 camera sensor layer, compile only (no iOS UVC binding)")
if not media_enabled:
    bs_s = bs_s.replace('void opd2404_iris33_start(uintptr_t);', 'void opd2404_iris33_start(uintptr_t) __attribute__((weak_import));')
    bs_s = bs_s.replace('if(enabled("opd2404-iris33"))opd2404_iris33_start(0);', 'if(enabled("opd2404-iris33") && opd2404_iris33_start)opd2404_iris33_start(0);')
bs_s = bs_s.replace(
    'extern volatile uint64_t native_adreno_wait_outer[5],native_adreno_fence_wake[8];',
    'extern volatile uint64_t native_adreno_wait_outer[5],native_adreno_fence_wake[8];\n'
    'extern volatile uint32_t native_ufs_dpu_state, native_adreno_owned_coherent, native_adreno_io_coherent, native_legacy_direct[14];\n'
    'extern uint32_t opd2404_flip_stats[5], opd2404_vblank_stats[6], opd2404_direct_latches, opd2404_display_cadence[11], opd2404_dpu_ubwc_flips;\n'
    'extern uint64_t opd2404_present_us[2], opd2404_clean_frames[2], opd2404_clean_skipped_gpu, opd2404_clean_skipped_uncached, opd2404_committed_swaps[3];\n'
    'extern int opd2404_dpu_ubwc_scanout;\n'
    'extern bool native_legacy_phase1_snapshot(uint64_t *, unsigned);\n'
    'extern void opd2404_wifi_diag(uint32_t out[4]) __attribute__((weak_import));\n'
    'extern volatile uint32_t opd2404_wifi_smmu_diag[6] __attribute__((weak_import));\n'
    'extern void opd2404_bt_diag(uint32_t out[4]) __attribute__((weak_import));\n'
    'extern void cai_sensor_status(void) __attribute__((weak_import));\n'
    'extern volatile int32_t opd2404_thermal_now[12] __attribute__((weak_import));\n'
    'extern volatile uint32_t native_board_clock[16] __attribute__((weak_import));\n'
    'unsigned opd2404_wifi_power_report(char *, size_t) __attribute__((weak_import));\n'
    'unsigned opd2404_wifi_report(char *, size_t) __attribute__((weak_import));'
)
bs_s = bs_s.replace(
    '    static bool loggedAppsyncOnce = false;',
    '    uint32_t wd[4]{}, bd[4]{};\n'
    '    if (opd2404_wifi_diag) opd2404_wifi_diag(wd);\n'
    '    if (opd2404_bt_diag) opd2404_bt_diag(bd);\n'
    '    const uint32_t clk0 = &native_board_clock ? native_board_clock[0] : 0u;\n'
    '    const uint32_t clk5 = &native_board_clock ? native_board_clock[5] : 0u;\n'
    '    const uint32_t clk7 = &native_board_clock ? native_board_clock[7] : 0u;\n'
    '    const int32_t tempC = &opd2404_thermal_now ? (opd2404_thermal_now[4] / 1000) : 0;\n'
    '    IOLog("dpu:%u/%u %u/%u/%u/%u %u/%u/%u %llu/%llu %d/%u w:%u/%u/%u/%d bt:%d/%u/%d/%u h:%d/%d clk:%x/%u/%u t:%dC\\n",\n'
    '        opd2404_direct_latches, opd2404_vblank_stats[2],\n'
    '        opd2404_display_cadence[2], opd2404_display_cadence[3], opd2404_display_cadence[6], opd2404_display_cadence[7],\n'
    '        native_legacy_direct[9], native_legacy_direct[10], native_legacy_direct[11],\n'
    '        (unsigned long long)opd2404_committed_swaps[0], (unsigned long long)opd2404_committed_swaps[1],\n'
    '        opd2404_dpu_ubwc_scanout, opd2404_dpu_ubwc_flips,\n'
    '        wd[0], wd[1], wd[2], (int32_t)wd[3],\n'
    '        cai_bt_status, bd[0], (int32_t)bd[1], bd[2],\n'
    '        native_gpu_addon4_stage, native_gpu_addon4_status,\n'
    '        clk0, clk5, clk7, tempC);\n'
    '    if (&native_board_clock) IOLog("cai-clock: boot-rc=%u rtc=%u utc=%u flags=%x sets=%u store-rc=%u\\n",\n'
    '        native_board_clock[4], clk5, clk7, clk0, native_board_clock[8], native_board_clock[12]);\n'
    '    cai_audio_report();\n'
    '    cai_motion_log();\n'
    '    if (cai_sensor_status) cai_sensor_status();\n'
    '    static bool loggedAppsyncOnce = false;'
)
if media_enabled:
    bs_s = bs_s.replace("    cai_motion_log();", """    cai_motion_log();
    char iris[768] = {};
    if (opd2404_iris33_report(iris, sizeof(iris))) IOLog("cai-video: %s", iris);""")
    require("cai-video:" in bs_s, "missing video status reporter")
if key_flags:
    bs_s = bs_s.replace('void cai_motion_log();', '''void cai_motion_log();
extern volatile uint32_t cai_key_stats[4], opd_key_flow[7];''')
    bs_s = bs_s.replace('    cai_motion_log();', r'''    cai_motion_log();
    IOLog("cai-key-flow: state=%u polls=%u errors=%u/%u stable=%u changes=%u sink=%u attempts=%u ok=%u rc=%x\n",
        cai_key_stats[0],opd_key_flow[0],opd_key_flow[1],opd_key_flow[2],cai_key_stats[2],
        cai_key_stats[1],opd_key_flow[3],opd_key_flow[4],opd_key_flow[6],opd_key_flow[5]);''')
    require('cai-key-flow:' in bs_s, 'missing key diagnostics')
(OUT / 'BoardServices.cpp').write_text(bs_s)

# Stage PadCpuFreq.cpp with iPadOS touch boost (native_hid_input_events[6]) so lockscreen swipe-up
# and home-screen drags boost P-cores/L3/DDR immediately on finger-down instead of waking cold.
cf_s = (PAD_PKG / 'PadCpuFreq.cpp').read_text()
cf_s = cf_s.replace(
    'extern volatile uint32_t native_adreno_method_stats[22][4] __attribute__((weak_import));',
    'extern volatile uint32_t native_adreno_method_stats[22][4] __attribute__((weak_import));\n'
    'extern volatile uint32_t native_hid_input_events[8] __attribute__((weak_import));'
)
cf_s = cf_s.replace(
    '    bool fastPoll = false;',
    '    bool fastPoll = false;\n'
    '    uint64_t touchBoostHoldAbs = 0;\n'
    '    nanoseconds_to_absolutetime(750000000ull, &touchBoostHoldAbs);\n'
    '    uint32_t prevTouches = &native_hid_input_events ? __atomic_load_n(&native_hid_input_events[6], __ATOMIC_RELAXED) : 0u;'
)
cf_s = cf_s.replace(
    '        if (!activeGaming && highRefreshUi &&\n'
    '            (beforeMissDelta >= 1u || untilMissDelta >= 1u ||',
    '        const uint32_t curTouches = &native_hid_input_events ? __atomic_load_n(&native_hid_input_events[6], __ATOMIC_RELAXED) : prevTouches;\n'
    '        const bool touchDelta = (curTouches != prevTouches);\n'
    '        prevTouches = curTouches;\n'
    '        if (!activeGaming && highRefreshUi &&\n'
    '            (touchDelta || beforeMissDelta >= 1u || untilMissDelta >= 1u ||'
)
cf_s = cf_s.replace(
    '            uiBoostEnd = t + uiBoostHoldAbs;',
    '            const uint64_t holdUntil = t + (touchDelta ? touchBoostHoldAbs : uiBoostHoldAbs);\n'
    '            if (holdUntil > uiBoostEnd) uiBoostEnd = holdUntil;'
)
require(cf_s.count('if (holdUntil > uiBoostEnd) uiBoostEnd = holdUntil;') == 1,
        'PadCpuFreq deadline update did not match the active source')
cf_s = cf_s.replace(
    '                } else if (uiDeadlineBoost && d > 0 && (busy[d] >= 350u || effBusy >= 300u)) {',
    '                } else if (uiDeadlineBoost && d > 0 && (busy[d] >= 220u || effBusy >= 180u || touchDelta)) {'
)
cf_s = cf_s.replace(
    '                if (uiDeadlineBoost && maxCpuTempMc < 86000) {\n'
    '                    const unsigned uiMinDdr = (maxPBusy >= 400u) ? 5u : 4u;',
    '                if (uiDeadlineBoost && maxCpuTempMc < 86000) {\n'
    '                    const unsigned uiMinDdr = (touchDelta || maxPBusy >= 300u) ? 6u : 4u;'
)
cf_s = cf_s.replace(
    '                if (capPct < 100u) {',
    '                if (dispAsleep) {\n'
    '                    static constexpr uint32_t kSleepMaxKHz[kDomains] = { 1209600u, 1555200u, 1401600u, 1555200u };\n'
    '                    unsigned sMax = 0;\n'
    '                    while (sMax + 1 < l.count && l.khz[sMax + 1] <= kSleepMaxKHz[d]) ++sMax;\n'
    '                    if (sMax < effCapIdx) effCapIdx = sMax;\n'
    '                    if (want > sMax) want = sMax;\n'
    '                } else if (!framing && !uiDeadlineBoost && !activeGaming && d > 0 && maxPBusy < 450u) {\n'
    '                    if (capPct > 68u) capPct = 68u;\n'
    '                }\n'
    '                if (capPct < 100u) {'
)
cf_s = re.sub(r'extern "C" unsigned opd2404_cpufreq_report\(.*?\n\}\s*$',
              'extern "C" unsigned opd2404_cpufreq_report(char *, size_t) { return 0; }\n',
              cf_s, flags=re.S)
if media_enabled:
    # 22G100 rebuilds LaunchServices before the accessibility server is
    # available. Catch short CPU bursts without retaining a stale LS store.
    anchor = '    uint64_t lastT = mach_absolute_time();'
    update = '        const bool touchDelta = (curTouches != prevTouches);'
    floor = '            if (activeGaming && l.count > 1) {'
    for site in (anchor, update, floor):
        require(cf_s.count(site) == 1, 'PadCpuFreq cold-start hook mismatch: ' + site)
    cf_s = cf_s.replace(anchor, anchor + '''
    uint64_t coldSpan = 0;
    nanoseconds_to_absolutetime(60000000000ull, &coldSpan);
    const uint64_t coldStart = lastT;
    bool coldBoot = true;''').replace(update, update + '''
        if (touchDelta || t - coldStart >= coldSpan) coldBoot = false;''')
    cf_s = cf_s.replace(floor, '''
            // Existing limits, thermal policy and idle handling still apply.
            if (coldBoot && !dispAsleep && !activeGaming && d > 0 &&
                busy[d] >= 320u && effBusy >= 120u) {
                const uint32_t startupKHz = static_cast<uint32_t>(
                    (static_cast<uint64_t>(l.khz[l.count - 1]) * 60u) / 100u);
                while (want + 1 < l.count && l.khz[want] < startupKHz) ++want;
            }
''' + floor)
if runtime_flags:
    shutil.copyfile(SRC_V520 / 'OpdUiCadence.h', OUT / 'OpdUiCadence.h')
    cf_s = '#include "OpdUiCadence.h"\n' + cf_s
    # Watch at the active cadence only briefly after display activity.
    # Preserve the existing idle decay, temperature, game and frequency caps.
    poll = "        IOSleep(fastPoll ? 8 : (dispAsleep ? 100 : 16));"
    setup = "    bool fastPoll = false;"
    site = "        const bool uiDeadlineBoost = !activeGaming && highRefreshUi && (t < uiBoostEnd);"
    for key in (poll, setup, site):
        require(cf_s.count(key) == 1, '014 cadence hook mismatch: ' + key)
    cf_s = cf_s.replace(setup, setup + """
    uint64_t burstSpan = 0, watchEnd = 0;
    nanoseconds_to_absolutetime(100000000ull, &burstSpan);""")
    cf_s = cf_s.replace(poll, "        IOSleep(opdPollMs(dispAsleep, fastPoll, lastT < watchEnd));")
    cf_s = cf_s.replace(site, """
        if (!dispAsleep && !activeGaming && activePanelHz >= 90 && (touchDelta || latchDelta))
            watchEnd = t + burstSpan;
        const unsigned peak = busy[1] > busy[2] ? (busy[1] > busy[3] ? busy[1] : busy[3])
                                                 : (busy[2] > busy[3] ? busy[2] : busy[3]);
        if (t >= uiBoostEnd && opdUiBurst(dispAsleep, activeGaming, activePanelHz,
                                          recent, submitDelta, peak, gpuBusyPct))
            uiBoostEnd = t + burstSpan;
""" + site)
if runtime_019:
    require(media_enabled and runtime_flags, '019 requires the 22G100 UI governor')
    shutil.copyfile(SRC_V520 / 'OpdStartup019.h', OUT / 'OpdStartup019.h')
    def cpu019(needle, update):
        require(cf_s.count(needle) == 1, '019 unexpected CPU source: ' + needle)
        return cf_s.replace(needle, update)
    cf_s = cpu019('namespace {', '#include <kern/clock.h>\n#include "OpdStartup019.h"\nnamespace {')
    cf_s = cpu019('const bool dispAsleep =', 'bool dispAsleep =')
    cf_s = cpu019('        IOSleep(opdPollMs(dispAsleep, fastPoll, lastT < watchEnd));', """
        const bool slept = dispAsleep;
        dispAsleep = opdCpuWait019(dispAsleep, opdPollMs(dispAsleep, fastPoll, lastT < watchEnd));
        const bool resumed = slept && !dispAsleep;""")
    cf_s = cpu019('        const bool uiDeadlineBoost = !activeGaming && highRefreshUi && (t < uiBoostEnd);', """
        if (dispAsleep) {
            watchEnd = uiBoostEnd = 0;
        } else if (resumed && highRefreshUi && !activeGaming) {
            watchEnd = t + burstSpan;
            if (uiBoostEnd < watchEnd) uiBoostEnd = watchEnd;
        }
        const bool uiDeadlineBoost = !dispAsleep && !activeGaming && highRefreshUi && (t < uiBoostEnd);""")
    cf_s = cpu019('const uint64_t effLoad = (uiDeadlineBoost && d > 0 && busy[d] > effBusy) ? busy[d] : effBusy;',
                  """const uint64_t effLoad = (uiDeadlineBoost && d > 0 && busy[d] > effBusy) ? busy[d] :
                opdStartupLoad019(d, busy[d], effBusy, coldBoot, dispAsleep, activeGaming, maxCpuTempMc);""")
    cf_s = cpu019('        fastPoll = framing || uiDeadlineBoost || maxPBusy >= 500;',
                  """        fastPoll = framing || uiDeadlineBoost || maxPBusy >= 500 ||
            (coldBoot && !dispAsleep && !activeGaming && maxPBusy >= 120 && peak >= 320);""")
if runtime_025:
    def cpu025(needle, update):
        require(cf_s.count(needle) == 1, '025 unexpected CPU source: ' + needle)
        return cf_s.replace(needle, update)
    # Build 025: Eliminate idle 19 Hz turbo pinning & high idle heat while keeping
    # instant touch / widget-scroll / lock-wake responsiveness at SM8650's efficiency knee.
    cf_s = cpu025(
        'extern volatile uint32_t native_hid_input_events[8] __attribute__((weak_import));',
        'extern volatile uint32_t native_hid_input_events[8] __attribute__((weak_import));\n'
        'extern volatile uint32_t opd2404_backlight_power_epoch __attribute__((weak_import));'
    )
    cf_s = cpu025(
        'nanoseconds_to_absolutetime(750000000ull, &touchBoostHoldAbs);',
        'nanoseconds_to_absolutetime(380000000ull, &touchBoostHoldAbs);\n'
        '    uint32_t prevBlEpoch025 = &opd2404_backlight_power_epoch ? __atomic_load_n(&opd2404_backlight_power_epoch, __ATOMIC_RELAXED) : 0u;'
    )
    cf_s = cpu025(
        '        if (!activeGaming && highRefreshUi &&\n'
        '            (touchDelta || beforeMissDelta >= 1u || untilMissDelta >= 1u ||\n'
        '             ((latchDelta >= 1u || submitDelta >= 2u) &&\n'
        '              (busy[1] >= 250u || busy[2] >= 250u || busy[3] >= 250u ||\n'
        '               ewmaBusy[2] >= 250u || ewmaBusy[3] >= 250u)))) {',
        '        const uint32_t curBlEpoch025 = &opd2404_backlight_power_epoch ? __atomic_load_n(&opd2404_backlight_power_epoch, __ATOMIC_RELAXED) : prevBlEpoch025;\n'
        '        const bool blTransition = (curBlEpoch025 != prevBlEpoch025);\n'
        '        prevBlEpoch025 = curBlEpoch025;\n'
        '        if (!dispAsleep && !activeGaming && highRefreshUi &&\n'
        '            (touchDelta || blTransition ||\n'
        '             (displayLatchHz >= 45u && (beforeMissDelta >= 1u || untilMissDelta >= 1u)) ||\n'
        '             (displayLatchHz >= 30u && untilMissDelta >= 1u) ||\n'
        '             (displayLatchHz >= 45u && (latchDelta >= 1u || submitDelta >= 2u) &&\n'
        '              (busy[1] >= 250u || busy[2] >= 250u || busy[3] >= 250u ||\n'
        '               ewmaBusy[2] >= 250u || ewmaBusy[3] >= 250u)))) {'
    )
    cf_s = cpu025(
        '        const bool warmUiGpu = !activeGaming && framing && (gpuBusyPct >= 25u);',
        '        const bool activeFraming = framing && (displayLatchHz >= 45u || touchDelta || uiDeadlineBoost || maxPBusy >= 350u);\n'
        '        const bool warmUiGpu = !activeGaming && activeFraming && (gpuBusyPct >= 25u);'
    )
    cf_s = cpu025(
        '            if (framing || uiDeadlineBoost) {',
        '            if (activeFraming || uiDeadlineBoost) {'
    )
    cf_s = cpu025(
        '                    const uint32_t uiPct = (d == 3)\n'
        '                        ? ((domTempMc[3] >= 91000) ? 84u : 92u)\n'
        '                        : ((d == 2)\n'
        '                            ? ((domTempMc[2] >= 90000) ? 72u : 86u)\n'
        '                            : 80u);',
        '                    const uint32_t uiPct = (d == 3)\n'
        '                        ? ((domTempMc[3] >= 86000) ? 74u : 82u)\n'
        '                        : ((d == 2)\n'
        '                            ? ((domTempMc[2] >= 84000) ? 60u : 72u)\n'
        '                            : ((domTempMc[1] >= 86000) ? 68u : 76u));'
    )
    cf_s = cpu025(
        '                } else if (!framing && !uiDeadlineBoost && !activeGaming && d > 0 && maxPBusy < 450u) {\n'
        '                    if (capPct > 68u) capPct = 68u;\n'
        '                }',
        '                } else if (!activeFraming && !uiDeadlineBoost && !activeGaming && d > 0 && maxPBusy < 450u) {\n'
        '                    if (capPct > 62u) capPct = 62u;\n'
        '                } else if (coldBoot && !touchDelta && !uiDeadlineBoost && !activeGaming && d > 0) {\n'
        '                    if (capPct > 72u) capPct = 72u;\n'
        '                } else if (!activeGaming && !touchDelta && d > 0 && effTempMc >= 78000) {\n'
        '                    const unsigned coolCap = (effTempMc >= 90000) ? 55u : ((effTempMc >= 86000) ? 65u : ((effTempMc >= 82000) ? 74u : 82u));\n'
        '                    if (capPct > coolCap) capPct = coolCap;\n'
        '                }'
    )
    cf_s = cpu025(
        '        fastPoll = framing || uiDeadlineBoost || maxPBusy >= 500 ||',
        '        fastPoll = activeFraming || uiDeadlineBoost || maxPBusy >= 500 ||'
    )
if runtime_027:
    watch = 'activePanelHz >= 90 && (touchDelta || latchDelta)'
    require(runtime_025 and cf_s.count(watch) == 1, '027 CPU cadence hook mismatch')
    shutil.copyfile(SRC_V520 / 'OpdCadence027.h', OUT / 'OpdCadence027.h')
    cf_s = '#include "OpdCadence027.h"\n' + cf_s.replace(
        watch, 'activePanelHz >= 90 &&\n'
        '            opdWatch027(touchDelta, blTransition, latchDelta, displayLatchHz, submitDelta)')
    def cpu027(site, addition):
        require(cf_s.count(site) == 1, '027 CPU hint hook mismatch: ' + site)
        return cf_s.replace(site, addition + site)
    cf_s = cpu027('    bool fastPoll = false;', '    OpdPosterBurst027 posterBurst;\n    unsigned lastPose027 = 0;\n')
    cf_s = cpu027('extern volatile uint32_t opd2404_backlight_power_epoch',
                  'extern unsigned opd2404_poster_reads027, opd2404_upright027;\n')
    cf_s = cpu027('volatile uint32_t gObsUiBoost = 0;', 'volatile uint32_t posterTicks027 = 0;\n')
    cf_s = cpu027('        const bool uiDeadlineBoost = !dispAsleep', '''
        const unsigned upright = __atomic_load_n(&opd2404_upright027, __ATOMIC_RELAXED);
        if (lastPose027 && lastPose027 != upright && !dispAsleep && !resumed &&
            highRefreshUi && !activeGaming && maxCpuTempMc > 0 && maxCpuTempMc < 80000) {
            const uint64_t end = t + uiBoostHoldAbs;
            if (uiBoostEnd < end) uiBoostEnd = end;
        }
        lastPose027 = upright;
        const bool posterActive = posterBurst.update(
            __atomic_load_n(&opd2404_poster_reads027, __ATOMIC_RELAXED), ns,
            !dispAsleep && highRefreshUi && !resumed, activeGaming, maxCpuTempMc, peak);
        if (posterActive) __atomic_fetch_add(&posterTicks027, 1u, __ATOMIC_RELAXED);
''')
    cf_s = cf_s.replace('highRefreshUi && (t < uiBoostEnd);',
                        'highRefreshUi && (t < uiBoostEnd || posterActive);')
    require(cf_s.count('t < uiBoostEnd || posterActive') == 1, '027 CPU hint not applied')
    cf_s = cpu027('    IOLog("cai-cpu: stage=', r'''    if (rd(posterTicks027))
        IOLog("cai-poster-cpu27: reads=%u ticks=%u\n", rd(opd2404_poster_reads027), rd(posterTicks027));
''')
if runtime_029:
    require(runtime_028 and runtime_027, '029 requires the existing poster budget')
    shutil.copyfile(SRC_V520 / 'OpdPosterBurst029.h', OUT / 'OpdPosterBurst029.h')
    cf_s = cpu025('#include "OpdCadence027.h"', '#include "OpdPosterBurst029.h"')
    cf_s = cpu025('OpdPosterBurst027 posterBurst;', 'OpdPosterBurst029 posterBurst;')
    cf_s = cpu025('        lastPose027 = upright;\n        const bool posterActive = posterBurst.update(',
                  '        const bool posterRotated = lastPose027 && upright && lastPose027 != upright;\n'
                  '        lastPose027 = upright;\n        const bool posterActive = posterBurst.update(')
    cf_s = cpu025('!dispAsleep && highRefreshUi && !resumed, activeGaming, maxCpuTempMc, peak);',
                  r'''!dispAsleep && highRefreshUi && !resumed, activeGaming, maxCpuTempMc, peak,
            posterRotated, t < uiBoostEnd, submitDelta >= 2u || (latchDelta && displayLatchHz >= 30u));
        if (posterBurst.report)
            IOLog("cai-poster-sched29: reads=%u reason=%u count=%u peak=%u\n",
                posterBurst.burst.previous, (unsigned)posterBurst.reason,
                posterBurst.counts[posterBurst.reason], peak);''')
    cf_s = cpu025('if (rd(posterTicks027))', 'if (rd(opd2404_poster_reads027) || rd(posterTicks027))')
if runtime_030:
    require(runtime_029, '030 requires the existing thermal and sleep protections')
    cf_s = cpu025(r'count=%u peak=%u\n",', r'count=%u peak=%u mc=%d sleep=%u hz=%u game=%u dt=%llu\n",')
    cf_s = cpu025('posterBurst.counts[posterBurst.reason], peak);',
                  'posterBurst.counts[posterBurst.reason], peak, maxCpuTempMc, (unsigned)dispAsleep,\n'
                  '                (unsigned)activePanelHz, (unsigned)activeGaming, (unsigned long long)ns);')
if runtime_033:
    require(runtime_025, '033 requires the Build 025 thermal and sleep protections')
    def cpu033(needle, update):
        require(cf_s.count(needle) == 1, '033 unexpected CPU source: ' + needle)
        return cf_s.replace(needle, update)
    cf_s = cpu033(
        '                } else if (!activeFraming && !uiDeadlineBoost && !activeGaming && d > 0 && maxPBusy < 450u) {\n'
        '                    if (capPct > 62u) capPct = 62u;\n'
        '                } else if (coldBoot && !touchDelta && !uiDeadlineBoost && !activeGaming && d > 0) {\n'
        '                    if (capPct > 72u) capPct = 72u;\n'
        '                } else if (!activeGaming && !touchDelta && d > 0 && effTempMc >= 78000) {\n'
        '                    const unsigned coolCap = (effTempMc >= 90000) ? 55u : ((effTempMc >= 86000) ? 65u : ((effTempMc >= 82000) ? 74u : 82u));\n'
        '                    if (capPct > coolCap) capPct = coolCap;\n'
        '                }',
        '                } else if (!activeFraming && !uiDeadlineBoost && !activeGaming && d > 0 && maxPBusy < 450u) {\n'
        '                    if (capPct > 62u) capPct = 62u;\n'
        '                }\n'
        '                if (!dispAsleep && coldBoot && !touchDelta && !uiDeadlineBoost && !activeGaming && d > 0) {\n'
        '                    if (capPct > 72u) capPct = 72u;\n'
        '                }\n'
        '                if (!dispAsleep && !activeGaming && d > 0 && (!touchDelta || effTempMc >= 86000) && effTempMc >= 78000) {\n'
        '                    const unsigned coolCap = (effTempMc >= 90000) ? 55u : ((effTempMc >= 86000) ? 65u : ((effTempMc >= 82000) ? 74u : 82u));\n'
        '                    if (capPct > coolCap) capPct = coolCap;\n'
        '                }\n'
        '                if (!dispAsleep && !activeGaming && d == 0 && effTempMc >= 82000) {\n'
        '                    const unsigned eCoolCap = (effTempMc >= 90000) ? 55u : ((effTempMc >= 86000) ? 65u : 78u);\n'
        '                    if (capPct > eCoolCap) capPct = eCoolCap;\n'
        '                }'
    )
    if runtime_034:
        def cpu034(needle, update):
            require(cf_s.count(needle) == 1, '034 unexpected CPU source: ' + needle)
            return cf_s.replace(needle, update)
        cf_s = cpu034(
            '                if (!dispAsleep && !activeGaming && d > 0 && (!touchDelta || effTempMc >= 86000) && effTempMc >= 78000) {\n'
            '                    const unsigned coolCap = (effTempMc >= 90000) ? 55u : ((effTempMc >= 86000) ? 65u : ((effTempMc >= 82000) ? 74u : 82u));\n'
            '                    if (capPct > coolCap) capPct = coolCap;\n'
            '                }',
            '                if (!dispAsleep && !activeGaming && d > 0) {\n'
            '                    const bool activeUi034 = uiDeadlineBoost || activeFraming || touchDelta;\n'
            '                    if (activeUi034) {\n'
            '                        if (effTempMc >= 88000) {\n'
            '                            const unsigned uiCap = (effTempMc >= 94000) ? 65u : ((effTempMc >= 91000) ? 74u : 82u);\n'
            '                            if (capPct > uiCap) capPct = uiCap;\n'
            '                        }\n'
            '                    } else if (effTempMc >= 78000) {\n'
            '                        const unsigned coolCap = (effTempMc >= 90000) ? 55u : ((effTempMc >= 86000) ? 65u : ((effTempMc >= 82000) ? 74u : 82u));\n'
            '                        if (capPct > coolCap) capPct = coolCap;\n'
            '                    }\n'
            '                }\n'
            '                if (!dispAsleep && !activeFraming && !uiDeadlineBoost && !activeGaming && d == 0 && capPct > 65u) {\n'
            '                    capPct = 65u;\n'
            '                }'
        )
    cf_s = cpu033(
        '                if (wantL3 > curL3) {',
        '                if (dispAsleep && gL3Levels.count > 1) {\n'
        '                    unsigned maxSleepL3 = 0;\n'
        '                    while (maxSleepL3 + 1 < gL3Levels.count && gL3Levels.khz[maxSleepL3 + 1] <= 1152000u)\n'
        '                        ++maxSleepL3;\n'
        '                    if (wantL3 > maxSleepL3) wantL3 = maxSleepL3;\n'
        '                } else if (!activeGaming && maxCpuTempMc >= 82000 && gL3Levels.count > 1) {\n'
        '                    const uint32_t thermL3CapKHz = (maxCpuTempMc >= 90000)\n'
        '                        ? 1344000u\n'
        '                        : ((maxCpuTempMc >= 86000) ? 1555200u : 1747200u);\n'
        '                    unsigned maxThermL3 = 0;\n'
        '                    while (maxThermL3 + 1 < gL3Levels.count && gL3Levels.khz[maxThermL3 + 1] <= thermL3CapKHz)\n'
        '                        ++maxThermL3;\n'
        '                    if (wantL3 > maxThermL3) wantL3 = maxThermL3;\n'
        '                }\n'
        '                if (wantL3 > curL3) {'
    )
    cf_s = cpu033(
        '                if (maxCpuTempMc >= 99000 && wantDdr > 4u) wantDdr = 4u;\n'
        '                else if (maxCpuTempMc >= 95000 && wantDdr > 6u) wantDdr = 6u;',
        '                if (maxCpuTempMc >= 99000 && wantDdr > 4u) wantDdr = 4u;\n'
        '                else if (maxCpuTempMc >= 95000 && wantDdr > 6u) wantDdr = 6u;\n'
        '                if (dispAsleep && wantDdr > 3u) wantDdr = 3u;\n'
        '                else if (!activeGaming && maxCpuTempMc >= 84000) {\n'
        '                    const unsigned thermMaxDdr = (maxCpuTempMc >= 92000)\n'
        '                        ? 4u\n'
        '                        : ((maxCpuTempMc >= 88000) ? 5u : 6u);\n'
        '                    if (wantDdr > thermMaxDdr) wantDdr = thermMaxDdr;\n'
        '                }'
    )
    if runtime_034:
        cf_s = cpu034(
            '                } else if (!activeGaming && maxCpuTempMc >= 82000 && gL3Levels.count > 1) {\n'
            '                    const uint32_t thermL3CapKHz = (maxCpuTempMc >= 90000)\n'
            '                        ? 1344000u\n'
            '                        : ((maxCpuTempMc >= 86000) ? 1555200u : 1747200u);',
            '                } else if (!activeGaming && gL3Levels.count > 1 &&\n'
            '                           ((uiDeadlineBoost || activeFraming) ? (maxCpuTempMc >= 88000) : (maxCpuTempMc >= 82000))) {\n'
            '                    const uint32_t thermL3CapKHz = (uiDeadlineBoost || activeFraming)\n'
            '                        ? ((maxCpuTempMc >= 92000) ? 1555200u : 1747200u)\n'
            '                        : ((maxCpuTempMc >= 90000) ? 1344000u : ((maxCpuTempMc >= 86000) ? 1555200u : 1747200u));'
        )
if runtime_036:
    require(runtime_035 and runtime_034, '036 requires 035 thermal caps')
    from opd2404_power036 import stage_power036
    shutil.copyfile(SRC_V520 / 'OpdPower036.h', OUT / 'OpdPower036.h')
    cf_s = stage_power036(cf_s)
if runtime_037:
    require(runtime_036, '037 requires the 036 sleep and thermal policy')
    from opd2404_power037 import stage_power037
    shutil.copyfile(SRC_V520 / 'OpdPower037.h', OUT / 'OpdPower037.h')
    cf_s = stage_power037(cf_s)
if runtime_041:
    require(runtime_037, '041 requires the 037 power guard')
    cf_s = cpu025('    bool coldBoot = true;', '    bool coldBoot = true;\n    OpdRegistration041 registration041;')
    cf_s = cpu025('        prevTouches = curTouches;', """
        const bool lateRegistration041 = registration041.sample(t-coldStart, coldSpan,
            curLatches, touchDelta, dispAsleep, activeGaming);
        prevTouches = curTouches;""")
    cf_s = cpu025('opdStartupLoad019(d, busy[d], effBusy, coldBoot,',
                  'opdStartupLoad019(d, busy[d], effBusy, coldBoot || lateRegistration041,')
(OUT / 'PadCpuFreq.cpp').write_text(cf_s)

# Trim unused verbose *_report format strings in staged copies to keep __PRELINK_TEXT headroom clean
TRIM_DIR = OUT / 'trimmed'
TRIM_DIR.mkdir(exist_ok=True)
def _trim_report(src_path: Path, stem: str, fn_name: str, sz_type: str = 'size_t') -> Path:
    txt = src_path.read_text()
    trimmed = re.sub(
        rf'extern "C" unsigned {fn_name}\(.*?\n\}}\s*(?=\n|$)',
        f'extern "C" unsigned {fn_name}(char *, {sz_type}) {{ return 0; }}\n',
        txt,
        count=1,
        flags=re.S,
    )
    dst_p = TRIM_DIR / f'{stem}.cpp'
    dst_p.write_text(trimmed)
    return dst_p

for stem, src_p in (
    ('BoardServices', OUT / 'BoardServices.cpp'),
    ('PadBacklight', _trim_report(SRC_V520 / 'PadBacklight.cpp', 'PadBacklight', 'opd2404_backlight_report')),
    ('PadBacklightService', SRC_V520 / 'PadBacklightService.cpp'),
    ('PadAudio', _trim_report(SRC_V520 / 'PadAudio.cpp', 'PadAudio', 'opd2404_audio_driver_report')),
    ('PadAudioService', SRC_V520 / 'PadAudioService.cpp'),
    ('PadSensors', _trim_report(SRC_V520 / 'PadSensors.cpp', 'PadSensors', 'opd2404_sensors_report')),
    ('PadFastRpc', OUT / 'PadFastRpc.cpp'),
    ('PadRpmhVote', _trim_report(PAD_PKG / 'PadRpmhVote.cpp', 'PadRpmhVote', 'opd2404_rpmh_report')),
    ('PadQupSerialVote', PAD_PKG / 'PadQupSerialVote.cpp'),
    ('PadHaptics', _trim_report(PAD_PKG / 'PadHaptics.cpp', 'PadHaptics', 'opd2404_haptics_report')),
    ('PadThermal', _trim_report(PAD_PKG / 'PadThermal.cpp', 'PadThermal', 'opd2404_thermal_report')),
    ('PadThermalLevel', _trim_report(PAD_PKG / 'PadThermalLevel.cpp', 'PadThermalLevel', 'opd2404_thermal_level_report')),
    ('PadCpuFreq', OUT / 'PadCpuFreq.cpp'),
    ('BoardClock', _trim_report(DEVICE / 'package/BoardClock.cpp', 'BoardClock', 'sheng_board_clock_row', 'unsigned')),
):
    dst = OUT / f'{stem}.o'
    extra_f = pad_flags + (('-I', str(DEVICE / 'package')) if stem == 'BoardClock' else ())
    if stem == 'BoardServices' and runtime_039:
        extra_f += runtime_039
    if stem in ('PadBacklightService', 'PadBacklight'):
        extra_f += runtime_017 + runtime_018 + runtime_019 + runtime_025 + runtime_033
    if stem == 'PadCpuFreq':
        extra_f += runtime_016 + runtime_019 + runtime_025 + runtime_033 + runtime_034 + runtime_035 + runtime_036 + runtime_037 + runtime_041
    if stem == 'PadAudio' and os.environ.get('OPD_COMPOSITE_011') == '1':
        extra_f += ('-DOPD_AUDIO_011=1',)
    if stem == 'BoardClock' and os.environ.get('OPD_RECOVERY_010') == '1':
        extra_f += runtime_020 + ('-DOPD_RTC_FLOOR=' + str(int(os.environ['OPD_RTC_FLOOR'])) + 'u',)
    compile_cpp(src_p, dst, extra_f, werror=False)
    if stem.endswith('Service'):
        post = OUT / f'{stem}.late.o'
        make_late(dst, f'{stem}.cpp', post)
        dst = post
    extra_objects.append(dst)

# Provide sheng_cpufreq_probe + appsync stage globals (until kern_exec appsync hooks are added) + wifi probe bridge
bridge_cpp = OUT / 'Opd2404Bridge.cpp'
bridge_cpp.write_text('''#include <stdint.h>
#include <pexpert/pexpert.h>
extern "C" void opd2404_cpufreq_start(void) __attribute__((weak_import));
extern "C" void opd2404_thermal_start(void) __attribute__((weak_import));
extern "C" void opd2404_haptics_start(void) __attribute__((weak_import));
extern "C" void opd2404_wifi_start(void) __attribute__((weak_import));
extern "C" uint64_t sheng_cpu_idle_mach(int);
extern "C" uint64_t opd2404_cpu_idle_mach(int cpu) { return sheng_cpu_idle_mach(cpu); }
extern "C" void sheng_cpufreq_probe(void) {
    if (opd2404_thermal_start) opd2404_thermal_start();
    if (opd2404_cpufreq_start) opd2404_cpufreq_start();
    if (opd2404_haptics_start) opd2404_haptics_start();
}
#define WDEF __attribute__((weak, visibility("hidden")))
extern "C" {
WDEF volatile int appsync_mount_stages[4];
WDEF volatile int appsync_mount_status[4];
WDEF void opd2404_wifi_request_observed(bool, bool, bool, int) {}
WDEF void opd2404_wifi_dhcp(bool, unsigned, bool) {}
WDEF void opd2404_wifi_input_progress(unsigned, uint64_t, bool) {}
WDEF void opd2404_wifi_country_get(unsigned, int) {}
extern void sheng_bluetooth_probe(void) __attribute__((weak_import));
void opd2404_bluetooth_start(void) { if (sheng_bluetooth_probe) sheng_bluetooth_probe(); }
WDEF void opd2404_iris33_start(uintptr_t) {}
WDEF void armcpu_pad_sgi_probe(void) {}
WDEF void cai_cpu_log(void) {}
WDEF void cai_display_sample(uint64_t, uint64_t, uint64_t) {}
WDEF void cai_station_trace(const char *, uint64_t, uint64_t) {}
WDEF bool cai_wlan_claim_late_publish(void) { return false; }
WDEF void native_ufs_dpu_step(unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned) {}
WDEF void opd2404_cpu_idle_nudge_wfi_cores(void) {}
WDEF uint64_t opd2404_display_pacing[12];
WDEF void opd2404_sched_set_pcore_rotation(uint64_t, uint64_t) {}
WDEF volatile int vt_host_error_stage, vt_paravirt_stage;
WDEF volatile uint32_t vt_host_errors, vt_host_frames_dropped, vt_host_frames_in, vt_host_frames_out, vt_host_sessions;
WDEF volatile uint32_t vt_paravirt_messages, vt_paravirt_opens, vt_paravirt_refused;
WDEF volatile uint32_t opd2404_dpu_dbg[4];
}
''')
if media_enabled:
    # Strong references to the selected board driver must pull it out of
    # the archive even when the baseline provides a placeholder.
    lines = bridge_cpp.read_text().splitlines(keepends=True)
    bridge_cpp.write_text("".join(x for x in lines if not (x.startswith("WDEF") and
                           ("vt_host_" in x or "vt_paravirt_" in x or "opd2404_iris33_start" in x))))
compile_cpp(bridge_cpp, OUT / 'Opd2404Bridge.o', ('-Oz',), werror=False)
extra_objects.append(OUT / 'Opd2404Bridge.o')

# =============================================================================
# 7. Wi-Fi + Software AWDL (nw_mainline_awdl.a + WifiNet + XuanyuanWifiAwdl + PadWifiRuntime)
# =============================================================================
WIFI_OUT = OUT / 'wifi'
WIFI_OUT.mkdir(exist_ok=True)
awdl_lib = WORKSPACE / 'build/ath12k-awdl-arm64e-ios18.6.2/nw_mainline_awdl.a'
require(awdl_lib.is_file(), f'Missing {awdl_lib}')
shutil.copyfile(awdl_lib, OUT / 'nw_mainline_awdl.a')

# Generate PadAth12kCallbacks.inc from board/device/package/WifiProbe.cpp
wp_src = (KITS / 'WifiProbe.cpp').read_text()
def wp_part(first, end):
    i = wp_src.index(first)
    return wp_src[i:wp_src.index(end, i)]
arena = wp_part('constexpr unsigned kArenaBlocks', '// Each line carries')
arena = arena.replace('if (&native_ufs_extra_va == nullptr || !native_ufs_extra_va', 'if (!native_ufs_extra_va')
arena = arena.replace('    n = (n + 63)', '    if (!n || n > gArena.bytes) return nullptr;\n    n = (n + 63)')
alloc = wp_part('void pHalt() {', '// Data-backed firmware files')
alloc = alloc.replace('uint64_t pDmaMap(void *p, size_t, int)', 'uint64_t pDmaMap(void *p, size_t n, int)')
alloc = alloc.replace('return gArena.iova + ((uint8_t *)p - gArena.va);',
                      'const size_t offset=(uint8_t *)p-gArena.va;\n    return n <= gArena.bytes-offset ? gArena.iova+offset : 0;')
alloc = alloc.replace('void pDmaSync(uint64_t, size_t, int) {}', 'void pDmaSync(uint64_t, size_t, int) { __asm__ volatile("dsb sy" ::: "memory"); }')
fw_part = wp_part('struct FwCache {', '// Configuration space of the endpoint')
fw_part = fw_part.replace(
    'bool boardMac(uint8_t m[6]) {\n    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);',
    'bool boardMac(uint8_t m[6]) {\n'
    '    IORegistryEntry *chosen = IORegistryEntry::fromPath("/chosen", gIODTPlane);\n'
    '    if (OSData *wm = chosen ? OSDynamicCast(OSData, chosen->getProperty("mac-address-wifi0")) : nullptr) {\n'
    '        if (wm->getLength() == 6) {\n'
    '            memcpy(m, wm->getBytesNoCopy(), 6);\n'
    '            if ((m[0] & 1u) == 0u && (m[0]|m[1]|m[2]|m[3]|m[4]|m[5]) != 0) { chosen->release(); return true; }\n'
    '        }\n'
    '    }'
)
cfg_part = wp_part('uint32_t gPcieCap, gMsiCap;', '// The network side (WifiNet.cpp)')
cfg_part = cfg_part.replace('    const uint32_t w = gCfg[(o & ~3u) / 4];',
                            '    if ((size != 1 && size != 2 && size != 4) || o > 4096u-size || (o & (size-1))) return -1;\n    const uint32_t w = gCfg[(o & ~3u) / 4];')
cfg_part = cfg_part.replace('    if (size == 4)',
                            '    if ((size != 1 && size != 2 && size != 4) || o > 4096u-size || (o & (size-1))) return -1;\n    if (size == 4)')
ctrl_part = wp_part('struct ControlClient {', 'void wifiStack(volatile')
(WIFI_OUT / 'PadAth12kCallbacks.inc').write_text(arena + alloc + fw_part + cfg_part + ctrl_part)

# Minimal CaihongPhy.h (maps WMI phy mode to Apple80211 PHY bitmask)
(WIFI_OUT / 'CaihongPhy.h').write_text('''#pragma once
static inline unsigned cai_phy(unsigned mode) {
    if (mode >= 17) return 0x80u; // 11be/EHT
    if (mode >= 11) return 0x40u; // 11ax/HE
    if (mode >= 7)  return 0x20u; // 11ac/VHT
    if (mode >= 4)  return 0x10u; // 11n/HT
    return 0x04u;                 // 11a/g
}
''')

wifi_inc = (
    '-DXY_AWDL_ENABLED=1',
    '-I', str(WIFI_OUT), '-I', str(SRC_V520), '-I', str(KITS), '-I', str(PAD_PKG),
    '-I', str(WORKSPACE / 'build/ath12k-awdl-arm64e-ios18.6.2/opd2404/include'),
    '-I', str(WORKSPACE / 'drivers/ath12k-wifi-awdl/Ath12kWifi/include'),
    '-I', str(ROOT / 'kits/ArmSmmu4K'), '-Oz',
)
# Generate PadWifiProfile.inc directly from stock OPD2404 FDT (board/firmware/caihong.dtb)
fdt_path = _find_fw('firmware/uefi/caihong.dtb', 'board/firmware/caihong.dtb')
def fdt_prop(node, name, kind='u'):
    vals = run(['fdtget', '-t', kind, fdt_path, node, name], text=True).split()
    return [int(v) for v in vals] if kind == 'u' else vals
def fdt_children(node):
    return run(['fdtget', '-l', fdt_path, node], text=True).split()
radio_node, pcie_node, rsc_node = '/soc/qcom,cnss-kiwi@b0000000', '/soc/qcom,pcie@1c00000', '/soc/rsc@17a00000/drv@2'
wifi_supplies = ['vdd-wlan-io', 'vdd-wlan-io12', 'vdd-wlan', 'vdd-wlan-aon', 'vdd-wlan-dig', 'vdd-wlan-rfa1', 'vdd-wlan-rfa2']
supply_labels = {tuple(fdt_prop(radio_node, s + '-supply')): s for s in wifi_supplies}
wifi_regs = {}
for parent in fdt_children(rsc_node):
    if not parent.startswith('rpmh-regulator-'):
        continue
    pp = rsc_node + '/' + parent
    for child in fdt_children(pp):
        cn = pp + '/' + child
        if 'phandle' not in run(['fdtget', '-p', fdt_path, cn], text=True).split():
            continue
        h = tuple(fdt_prop(cn, 'phandle'))
        if h in supply_labels:
            s = supply_labels[h]
            rname, = fdt_prop(pp, 'qcom,resource-name', 's')
            low, high, *_ = fdt_prop(radio_node, 'qcom,' + s + '-config')
            require(low == high and low % 1000 == 0, f'CNSS rail {s}')
            wifi_regs[s] = (rname, low // 1000)
raw_phy = fdt_prop(pcie_node, 'qcom,phy-sequence')
require(len(wifi_regs) == len(wifi_supplies) and len(raw_phy) % 3 == 0, 'WCN7850 FDT resources')
prof_lines = ['// Generated from board/firmware/caihong.dtb', 'static PadWifiRail padWifiRails[] __attribute__((section("__DATA,__data"))) = {']
prof_lines += [f'    {{"{wifi_regs[s][0]}", {wifi_regs[s][1]}}},' for s in wifi_supplies]
prof_lines += ['};', 'static PadWifiPhyWord padWifiPhySequence[] __attribute__((section("__DATA,__data"))) = {']
prof_lines += [f'    {{0x{raw_phy[i]:x}, 0x{raw_phy[i+1]:x}, {raw_phy[i+2]}}},' for i in range(0, len(raw_phy), 3)]
prof_lines += ['};']
(WIFI_OUT / 'PadWifiProfile.inc').write_text('\n'.join(prof_lines) + '\n')

# Stage SmmuTakeover.h with 64 bank attempts (SM8650 Apps SMMU has 71 banks) and skip display bank 4
_sheng_ufs_dir = ROOT / 'drivers/ShengUfs' if (ROOT / 'drivers/ShengUfs/SmmuTakeover.h').is_file() else WORKSPACE / 'build/refer/darwin24/ShengUfs'
smmu_hdr = (_sheng_ufs_dir / 'SmmuTakeover.h').read_text()
smmu_hdr = smmu_hdr.replace(
    'enum {kBankAttempts = 8};',
    'enum {kBankAttempts = 64};'
).replace(
    '  p.bank = banks - 1 - bankFromTop;\n',
    '  p.bank = banks - 1 - bankFromTop;\n'
    '  if (p.bank == 4) { p.error = "reserved context bank already used"; return p; }\n'
)
(WIFI_OUT / 'SmmuTakeover.h').write_text(smmu_hdr)

# Stage PadWifiDma.inc: clear any stale exact 0x1401 SMR (PERST# was just toggled & BusMaster=0),
# pick a free bank/slot via planUfsSmmu (64 attempts), and record exact SMMU diagnostics on failure.
pwd_inc = (PAD_PKG / 'PadWifiDma.inc').read_text()
pwd_inc = pwd_inc.replace(
    '        const UfsSmmuPlan plan = planUfsSmmu(0x1401, padWifiIova, padWifiArenaSize, read);\n'
    '        s.bank = plan.bank; s.slot = plan.slot;\n'
    '        if (plan.error || plan.bank == 4 || smmu + (plan.pages + plan.bank) * 4096 == gHost.cb) return false;',
    '        {\n'
    '            const unsigned groups = (read(0x20) & 255u) < 128u ? (read(0x20) & 255u) : 128u;\n'
    '            for (unsigned gi = 0; gi < groups; ++gi) {\n'
    '                const uint32_t m = read(0x800 + 4u * gi);\n'
    '                if (m == (0x80000000u | 0x1401u)) {\n'
    '                    write(0x800 + 4u * gi, 0u);\n'
    '                    write(0xc00 + 4u * gi, 0u);\n'
    '                }\n'
    '            }\n'
    '        }\n'
    '        const UfsSmmuPlan plan = planUfsSmmu(0x1401, padWifiIova, padWifiArenaSize, read);\n'
    '        s.bank = plan.bank; s.slot = plan.slot;\n'
    '        if (plan.error || plan.bank == 4 || smmu + (plan.pages + plan.bank) * 4096 == gHost.cb) {\n'
    '            unsigned ec = 99u;\n'
    '            if (!plan.error) ec = 10u;\n'
    '            else if (!__builtin_strcmp(plan.error, "SMMU AArch64 stage 1 unsupported")) ec = 1u;\n'
    '            else if (!__builtin_strcmp(plan.error, "DMA exceeds SMMU address width")) ec = 2u;\n'
    '            else if (!__builtin_strcmp(plan.error, "unsupported SMMU geometry")) ec = 3u;\n'
    '            else if (!__builtin_strcmp(plan.error, "no free context bank")) ec = 4u;\n'
    '            else if (!__builtin_strcmp(plan.error, "conflicting UFS stream mapping")) ec = 5u;\n'
    '            else if (!__builtin_strcmp(plan.error, "reserved context bank already used")) ec = 6u;\n'
    '            else if (!__builtin_strcmp(plan.error, "reserved context bank not bypass")) ec = 7u;\n'
    '            else if (!__builtin_strcmp(plan.error, "no free stream-match group")) ec = 8u;\n'
    '            opd2404_wifi_smmu_diag[0] = ec;\n'
    '            opd2404_wifi_smmu_diag[1] = plan.bank;\n'
    '            opd2404_wifi_smmu_diag[2] = plan.slot;\n'
    '            opd2404_wifi_smmu_diag[3] = plan.smr ? plan.smr : read(0x20);\n'
    '            opd2404_wifi_smmu_diag[4] = plan.s2cr ? plan.s2cr : read(0x24);\n'
    '            return false;\n'
    '        }\n'
    '        opd2404_wifi_smmu_diag[0] = 0u;\n'
    '        opd2404_wifi_smmu_diag[1] = plan.bank;\n'
    '        opd2404_wifi_smmu_diag[2] = plan.slot;'
)
(WIFI_OUT / 'PadWifiDma.inc').write_text(pwd_inc)

# Compact PadWifiPower.inc to stay well below the 22G100 __PRELINK_TEXT 0x1c6000 hole
pwp_inc = (PAD_PKG / 'PadWifiPower.inc').read_text()
pwp_inc = pwp_inc.replace(
    'IOLog("OPD2404 WiFi retrain: attempts=%u step=%u ltssm=%x ep=%08x bar=%08x bhi=%x ee=%x bank=%u slot=%u\\n",\n'
    '          state.attempts, state.step, state.ltssm, state.endpoint, state.bar, state.bhi, state.ee,\n'
    '          state.bank, state.slot);',
    'IOLog("wifi-rt:%u/%u/%x/%x\\n", state.attempts, state.step, state.ltssm, state.endpoint);'
)
pwp_inc = pwp_inc.replace(
    'IOLog("OPD2404 WiFi power: attempt %u failed at step=%u clocks=%x phy=%x ltssm=%x ep=%08x bhi=%x ee=%x%s\\n",\n'
    '                  attempt, state.step, state.clocks, state.phy, state.ltssm, state.endpoint, state.bhi, state.ee,\n'
    '                  attempt < 3 ? ", retrying" : "");',
    'IOLog("wifi-f:%u/%u/%x/%x/%x\\n", attempt, state.step, state.clocks, state.ltssm, state.endpoint);'
)
pwp_inc = pwp_inc.replace(
    'IOLog("OPD2404 WiFi power: rails=%u attempts=%u step=%u gdsc=%08x,%08x clocks=%x phy=%x ltssm=%x ep=%08x bar=%08x bhi=%x ee=%x bank=%u slot=%u\\n",\n'
    '          state.rails, state.attempts, state.step, state.core, state.domain, state.clocks, state.phy,\n'
    '          state.ltssm, state.endpoint, state.bar, state.bhi, state.ee, state.bank, state.slot);',
    'IOLog("wifi-p:r=%u a=%u s=%u c=%x lt=%x ep=%x bhi=%x ee=%x b=%u\\n",\n'
    '          state.rails, state.attempts, state.step, state.clocks, state.ltssm, state.endpoint, state.bhi, state.ee, state.bank);'
)
pwp_inc = re.sub(
    r'static bool padWifiVotes\(PadWifiPower &state\)\n\{.*?\n\}\n\n(?=static bool padWifiOutbound)',
    '''static bool padWifiVotes(PadWifiPower &state)
{
    uint32_t bases[sizeof(padWifiRails) / sizeof(padWifiRails[0])]{};
    for (unsigned i = 0; i < sizeof(bases) / sizeof(bases[0]); ++i) {
        Opd2404RpmhInfo info{};
        if (!opd2404_rpmh_lookup(padWifiRails[i].name, &info) ||
            ((info.address >> 16) & 7u) != 4u) return false;
        bases[i] = info.address;
    }
    state.step = 2;
    for (unsigned i = 0; i < sizeof(bases) / sizeof(bases[0]); ++i) {
        const uint32_t addresses[] = {bases[i], bases[i] + 4};
        const uint32_t values[] = {padWifiRails[i].millivolts, 1};
        if (!opd2404_rpmh_send(OPD2404_RPMH_CLIENT_DPU, addresses, values, 2)) return false;
        ++state.rails;
    }
    return true;
}

''',
    pwp_inc,
    count=1,
    flags=re.S,
)
pwp_inc = re.sub(r'extern "C" unsigned opd2404_wifi_power_report\(.*?\n\}\n',
                 'extern "C" unsigned opd2404_wifi_power_report(char *, size_t) { return 0; }\n'
                 'extern "C" uint32_t opd2404_wifi_power_step(void) { return padWifiPower.step; }\n',
                 pwp_inc, flags=re.S)
pwp_inc = pwp_inc.replace(
    '        if (padWifiVotes(state)) { railsReady = true; break; }',
    '        if (padWifiVotes(state)) { railsReady = true; __atomic_store_n(&opd2404_wifi_rails_up, 1u, __ATOMIC_RELEASE); break; }'
)
pwp_inc = pwp_inc.replace(
    'static void padWifiPowerThread(void *, wait_result_t)\n{\n    PadWifiPower state{};',
    'extern "C" volatile uint32_t native_usb_stats[8] __attribute__((weak_import));\n'
    'static void padWifiPowerThread(void *, wait_result_t)\n{\n'
    '    // Wait up to 4s for PadUsbDwc3 Apps SMMU setup to avoid 0x15000000 race.\n'
    '    if (&native_usb_stats) { for (unsigned w = 0; w < 80 && native_usb_stats[0] < 9; ++w) IOSleep(50); }\n'
    '    PadWifiPower state{};'
)
(WIFI_OUT / 'PadWifiPower.inc').write_text(pwp_inc)

# Compile PadWifiPower.cpp (SM8650 WCN7850 RPMh rails + PCIe0 PHY/link training + SMMU 128 MiB DMA arena + opd2404_wifi_start)
(WIFI_OUT / 'PadWifiPower.cpp').write_text('''// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <libkern/c++/OSSharedPtr.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>
#include "QcomRpmh.h"
#include "PadRpmhVote.h"
#include "SmmuTakeover.h"

extern "C" {
volatile uint32_t opd2404_wifi_smmu_diag[6];
volatile uint32_t opd2404_wifi_rails_up;
uintptr_t cai_apps_smmu(void);
extern uint8_t *volatile native_ufs_extra_va;
extern volatile uint32_t native_ufs_extra_iova;
extern volatile uint32_t native_ufs_extra_bytes;
extern volatile uint32_t native_ufs_extra_uncached;
extern volatile uint32_t native_ufs_extra_stream;
}

namespace {
constexpr uint32_t kDpuFaults = 0xc00001feU;
static volatile uint32_t padA750CxReady = 1;
static struct { uintptr_t smmu; uintptr_t cb; } gHost{};
static uintptr_t gExtraSmmu = 0, gExtraCb = 0;
static uint32_t gExtraBank = 0;

static inline uint32_t read32(uintptr_t base, unsigned offset) {
    return *reinterpret_cast<volatile uint32_t *>(base + offset);
}
static inline void write32(uintptr_t base, unsigned offset, uint32_t value) {
    *reinterpret_cast<volatile uint32_t *>(base + offset) = value;
}
static void dpuClean(const void *start, size_t length) {
    for (size_t off = 0; off < length; off += 64)
        __asm__ volatile("dc civac, %0" :: "r"(static_cast<const uint8_t *>(start) + off) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}
static bool dpuTlbFlush(uintptr_t cb) {
    write32(cb, 0x618, 0);
    write32(cb, 0x7f0, 0);
    __asm__ volatile("dsb sy" ::: "memory");
    for (unsigned spin = 0; spin < 100000; ++spin)
        if (!(read32(cb, 0x7f4) & 1)) return true;
    return false;
}
static OSSharedPtr<IOMemoryMap> padMapA750Mmio(uint64_t phys, uint64_t length, bool inhibit = false) {
    (void)inhibit;
    auto *md = IOMemoryDescriptor::withPhysicalAddress(phys, length, kIODirectionInOut);
    if (!md) return nullptr;
    auto *mp = md->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache);
    md->release();
    return OSSharedPtr<IOMemoryMap>(mp, OSNoRetain);
}
static unsigned padReportWifiPcie(char *, size_t) { return 0; }
#include "PadWifiPower.inc"
}

extern "C" void opd2404_wifi_power_launch(void) {
    static uint32_t launched = 0;
    if (__atomic_exchange_n(&launched, 1u, __ATOMIC_ACQ_REL)) return;
    gHost.smmu = cai_apps_smmu();
    gHost.cb = 0;
    thread_t th = nullptr;
    if (kernel_thread_start(padWifiPowerThread, nullptr, &th) == KERN_SUCCESS && th) {
        thread_deallocate(th);
    }
}
''')
compile_cpp(WIFI_OUT / 'PadWifiPower.cpp', WIFI_OUT / 'PadWifiPower.o',
            (*wifi_inc, '-DXNU_PAD_WIFI_STACK=1', '-DXNU_PAD_IRIS33=1',
             '-I', str(_sheng_ufs_dir),
             '-I', str(USB)), werror=False)

# Compile WifiNet.cpp (late), XuanyuanWifiAwdl.cpp, PadWifiRuntime.cpp (from upstream/breezeczz-caihong/package which has zero CaihongOdm/Lease deps!)
compile_cpp(SRC_V520 / 'WifiNet.cpp', WIFI_OUT / 'WifiNet.o', wifi_inc + runtime_033, werror=False)
wifi_late = WIFI_OUT / 'WifiNet.late.o'
make_late(WIFI_OUT / 'WifiNet.o', 'WifiNet.cpp', wifi_late)
compile_cpp(SRC_V520 / 'XuanyuanWifiAwdl.cpp', WIFI_OUT / 'XuanyuanWifiAwdl.o', wifi_inc + runtime_033, werror=False)
# bsd_autoconf runs this probe synchronously, before mounting Data. Only the
# PCIe worker may enter opd2404_wifi_start after the link and DMA are ready.
pwr_src = (PAD_PKG / 'PadWifiRuntime.cpp').read_text().replace('#include <sys/kern_control_private.h>', '// Darwin 24: included in sys/kern_control.h')
require('sheng_wifi_probe' not in pwr_src, 'Review upstream Wi-Fi probe before using it on the BSD startup thread')
pwr_src = pwr_src.replace(
    'extern "C" void opd2404_wifi_start() {',
    'extern "C" bool opd2404_gop_asleep(void) __attribute__((weak_import));\n'
    'extern "C" uint32_t opd2404_wifi_power_step(void) __attribute__((weak_import));\n'
    'static int opd2404FactoryCal(unsigned bv, unsigned cv, uint32_t b, uint32_t c, nw_factory_fw *bdf, nw_factory_fw *reg) {\n'
    '    (void)bv; (void)cv; (void)b; (void)c;\n'
    '    if (!bdf || !reg || bdf == reg) return -22;\n'
    '    *bdf = nw_factory_fw{"bdwlan.elf", 88860};\n'
    '    *reg = nw_factory_fw{"regdb.bin", 24278};\n'
    '    return 0;\n'
    '}\n'
    'extern "C" void opd2404_wifi_diag(uint32_t out[4]) {\n'
    '    out[0] = opd2404_wifi_power_step ? opd2404_wifi_power_step() : 0u;\n'
    '    out[1] = runtimeStage;\n'
    '    out[2] = nw_wifi_stats.stage;\n'
    '    out[3] = static_cast<uint32_t>(nw_wifi_stats.last_err);\n'
    '}\n'
    'extern "C" void opd2404_wifi_start() {'
)
pwr_src = re.sub(r'static unsigned formatWifiReport\(.*?\n\}\n(?=extern "C" unsigned opd2404_wifi_report)',
                 'static unsigned formatWifiReport(char *, size_t, bool, unsigned) { return 0; }\n',
                 pwr_src, flags=re.S)
pwr_src = pwr_src.replace(
    '        board.msi_cap = gMsiCap;',
    '        board.msi_cap = gMsiCap;\n        board.factory_cal = opd2404FactoryCal;'
)
pwr_src += '''
extern "C" bool cai_network_stack();
extern "C" void opd2404_wifi_power_launch(void);
extern "C" void sheng_wifi_probe(void) {
    unsigned mode = 0;
    if (!PE_parse_boot_argn("wifi", &mode, sizeof(mode)) || !mode) return;
    publishMac();
    if (!cai_network_stack()) IOLog("cai-net: enumeration failed\\n");
    unsigned pcie = 0;
    if (PE_get_default("opd2404-wifi-pcie", &pcie, sizeof(pcie)) && pcie == 4) {
        opd2404_wifi_power_launch();
    }
}
'''
(WIFI_OUT / 'PadWifiRuntime.cpp').write_text(pwr_src)
compile_cpp(WIFI_OUT / 'PadWifiRuntime.cpp', WIFI_OUT / 'PadWifiRuntime.o', wifi_inc, werror=False)
wifi_objects = [wifi_late, WIFI_OUT / 'XuanyuanWifiAwdl.o', WIFI_OUT / 'PadWifiRuntime.o', WIFI_OUT / 'PadWifiPower.o']
print('PASS Wi-Fi + Software AWDL + PadWifiPower compiled')

# =============================================================================
# 7b. Bluetooth (QcaBluetooth + WCN7850 PadBluetooth over QUP2 SE6 + Skywalk H4)
# =============================================================================
BT_OUT = OUT / 'bluetooth'
BT_OUT.mkdir(exist_ok=True)
QBT = WORKSPACE / 'upstream/QcaBluetooth'
BT_FW = _find_fw('firmware/bluetooth', 'board/radio-firmware/radio-firmware/bluetooth')
bt_fw_rows = []
for fw_name, prop_name in (('hmtbtfw20.tlv', 'opd2404-bt-rampatch'), ('hmtnv20.bin', 'opd2404-bt-nvm')):
    fw_blob = (BT_FW / fw_name).read_bytes()
    dg = ', '.join(f'0x{b:02x}' for b in hashlib.sha256(fw_blob).digest())
    bt_fw_rows.append(f'{{"qca/{fw_name}", "{prop_name}", {len(fw_blob)}, {{{dg}}}}},')
(BT_OUT / 'PadBluetoothFirmware.inc').write_text('\n'.join(bt_fw_rows) + '\n')

bt_c_flags = (
    '-I', str(QBT / 'include'), '-I', str(QBT / 'src'),
    '-I', str(QBT / 'shim'), '-I', str(QBT / 'out/linux'),
    '-Wno-sign-compare', '-Oz',
)
bt_objects = []
# Heap-allocate qbt_transport's 2x8 KiB FIFOs so static __DATA stays below the 22G100 segment boundary
qbt_tr_s = (QBT / 'src/qbt_transport.c').read_text()
qbt_tr_s = '#include <kern/kalloc.h>\n' + qbt_tr_s.replace(
    '    uint8_t rx[BT_SK_FIFO],tx[BT_SK_FIFO];',
    '    uint8_t *rx,*tx;'
).replace(
    '    bt_ops=*ops;lck_mtx_unlock(&bt_sk_lock);return 0;',
    '    if (!bt_sk.rx) bt_sk.rx = kalloc_data(BT_SK_FIFO, Z_WAITOK | Z_ZERO);\n'
    '    if (!bt_sk.tx) bt_sk.tx = kalloc_data(BT_SK_FIFO, Z_WAITOK | Z_ZERO);\n'
    '    if (!bt_sk.rx || !bt_sk.tx) { lck_mtx_unlock(&bt_sk_lock); return ENOMEM; }\n'
    '    bt_ops=*ops;lck_mtx_unlock(&bt_sk_lock);return 0;'
)
(BT_OUT / 'qbt_transport.c').write_text(qbt_tr_s)

for src_p in (QBT / 'src/qbt_core.c', QBT / 'src/qbt_linux.c',
              BT_OUT / 'qbt_transport.c', QBT / 'out/linux/btqca.c'):
    dst = BT_OUT / f'{src_p.stem}.o'
    compile_c(src_p, dst, recipe='bsd/DEVELOPMENT/kern_exec.o.json', extra=bt_c_flags, werror=False)
    bt_objects.append(dst)

# Stage PadBluetooth.cpp: wait for WCN7850 RPMh rails (opd2404_wifi_rails_up) before UART boot,
# export compact opd2404_bt_diag(), and trim verbose opd2404_bluetooth_report to protect __PRELINK_TEXT.
pbt_s = (SRC_V520 / 'PadBluetooth.cpp').read_text()
pbt_s = pbt_s.replace(
    'extern "C" bool cai_radio_owned();',
    'extern "C" bool cai_radio_owned();\nextern "C" volatile uint32_t opd2404_wifi_rails_up;'
)
pbt_s = pbt_s.replace(
    '                if(waitWlan && !cai_radio_owned()) {',
    '                for (unsigned rw = 0; rw < 200 && !__atomic_load_n(&opd2404_wifi_rails_up, __ATOMIC_ACQUIRE); ++rw) IOSleep(50);\n'
    '                if(waitWlan && !cai_radio_owned()) {'
)
pbt_s = re.sub(
    r'extern "C" unsigned opd2404_bluetooth_report\(.*?\n\}\s*$',
    'extern "C" unsigned opd2404_bluetooth_report(char *, size_t) { return 0; }\n'
    'extern "C" void opd2404_bt_diag(uint32_t out[4]) {\n'
    '    out[0] = GET(stage);\n'
    '    out[1] = static_cast<uint32_t>(GET(error));\n'
    '    out[2] = GET(baud);\n'
    '    out[3] = qbt_transport_activity[2];\n'
    '}\n',
    pbt_s,
    flags=re.S,
)
(BT_OUT / 'PadBluetooth.cpp').write_text(pbt_s)
compile_cpp(BT_OUT / 'PadBluetooth.cpp', BT_OUT / 'PadBluetooth.o',
            ('-I', str(QBT / 'include'), '-I', str(QBT / 'src'),
             '-I', str(BT_OUT), '-I', str(PAD_PKG), '-I', str(KITS), '-Oz'),
            werror=False)
bt_objects.append(BT_OUT / 'PadBluetooth.o')
print(f'PASS Bluetooth (QcaBluetooth + PadBluetooth WCN7850) compiled ({len(bt_objects)} objects)')

# =============================================================================
# 8. Archive everything into libNativeLegacyDisplay.late.a
# =============================================================================
all_objs = [
    disp_late, *disp_stub_objs,
    OUT / 'LegacyDisplayProbe.o', OUT / 'LegacyDisplaySupport27.o',
    OUT / 'CaihongDisplaySupport.o', OUT / 'PadDpuPower.o',
    gop_late, OUT / 'KeyStoreProbe.o', keyevents_late,
    hid_late, *hid_stub_objs, event_late, *event_stubs, OUT / 'HidInputProbe.o',
    OUT / 'CaihongDisplayStubs.o', OUT / 'CaihongGpuProbe.o',
    *touch_objects, *usb_objects, *batt_objects, *aes_objects,
    *extra_objects, *wifi_objects, *bt_objects,
]
if media_enabled:
    sys.path.insert(0, str(SCRIPTS_DIR))
    from opd2404_media import build_iris
    all_objs += build_iris(OUT, DEVICE, PAD_PKG, KITS, compile_c, compile_cpp, llvm)
archive = OUT / 'libNativeLegacyDisplay.late.a' 
archive.unlink(missing_ok=True)
run(['xcrun', 'ar', 'rcs', archive, *all_objs])
(OUT / 'build-report.json').write_text(json.dumps({
    'archive_sha256': sha(archive),
    'source_sha256': {},
    'build': BUILD,
    'objects': len(all_objs),
}, indent=2) + '\n')
print(f'SUCCESS: Built {archive} ({len(all_objs)} objects, {archive.stat().st_size:,} bytes)')
