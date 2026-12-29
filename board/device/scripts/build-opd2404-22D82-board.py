#!/usr/bin/env python3
"""Self-contained OPD2404 (SM8650) board driver builder for iPadOS 18.3.2 (22D82, arm64e).

Compiles and PAC-verifies all closed-source IOKit subclass bindings against the 22D82 kernelcache:
- IOMobileFramebufferLegacy (366 slots, DPU 10.0 + GOP fallback)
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

BUILD = os.environ.get('UNIXNU_IPSW_BUILD') or '22D82'
assert ARCH == 'arm64e' and BUILD == '22D82', (ARCH, IOS_VERSION, BUILD)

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
# 1. IOMobileFramebufferLegacy (22D82, 366 slots) + DPU 10.0 + GOP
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
// Generated for iPadOS 18.3.2 (22D82) from {ABI_PATH.name}.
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
mod.FDT = WORKSPACE / 'board/pad-info/live.dtb'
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
compile_cpp(fb, OUT / 'NativeLegacyDisplay.o',
            ('-I', str(view), '-I', str(OUT), '-I', str(ROOT / 'drivers/GopFramebuffer'), '-I', str(PAD_PKG), '-Oz', '-mno-outline'),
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
print(f'PASS LegacyDisplay 22D82: {len(slots)} PAC slots verified, {len(owned)} owned, {len(bindings)} bindings')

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
int opd2404_dpu_concurrent_wb = 0, opd2404_dpu_overlap_mode = 0, opd2404_dpu_reuse_layout = 0;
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
void opd2404_display_fence_wait(void) {}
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
extern "C" void opd2404_gop_set_asleep(bool asleep) {
    __atomic_store_n(&logicalDisplayAsleep, asleep, __ATOMIC_RELEASE);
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
extern "C" { int cai_bt_status; volatile uint32_t qbt_transport_activity[4]; }
''')
compile_cpp(cai_support, OUT / 'CaihongDisplaySupport.o', ('-Oz',))
compile_cpp(PAD_PKG / 'PadDpuPower.cpp', OUT / 'PadDpuPower.o', ('-I', str(OUT), '-I', str(view), '-I', str(PAD_PKG), '-I', str(KITS), '-Oz'), werror=False)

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
for _sdir, _rel in ((WORKSPACE / 'build/refer/darwin24/IOHIDFamily/IOHIDFamily', 'IOKit/hid'),
                    (WORKSPACE / 'build/refer/darwin24/IOHIDFamily/IOHIDSystem/IOKit/hidsystem', 'IOKit/hidsystem')):
    _dst = hid_inc / _rel
    _dst.mkdir(parents=True, exist_ok=True)
    for _p in sorted(_sdir.glob('*.h')):
        shutil.copyfile(_p, _dst / _p.name)
macos_sdk = Path(run(['xcrun', '--sdk', 'macosx', '--show-sdk-path'], text=True).strip())
sdk_kernel = macos_sdk / 'System/Library/Frameworks/Kernel.framework/Versions/A/Headers'

hid_flags = ('-DCAIHONG_HID_22G100=1', '-I', str(DEVICE / 'package'), '-Oz')
compile_cpp(SRC_V520 / 'NativeHidInput.cpp', SRC_HID / 'NativeHidInput.o',
            (*hid_flags, '-DNATIVE_HID_SOURCE_API=1', '-I', str(hid_inc), '-idirafter', str(sdk_kernel)), werror=False)

hid_abi = json.loads((SCRIPTS_DIR / f'hid-device-{BUILD}.json').read_text())
require(hid_abi['kernelcache_sha256'] == abi['kernelcache_sha256'] and
        int(hid_abi['instance_size'], 16) == 208 and int(hid_abi['vtable'], 16) == 0xfffffe0007fa73c8,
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
print(f'PASS IOHIDDevice 22D82: {len(hid_slots)} PAC slots verified across {len(vtables)} vtables, {len(hid_bindings)} bindings')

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
event_kc = (WORKSPACE / 'build/ipsw/22D82/kernelcache.decompressed').read_bytes()
require(hashlib.sha256(event_kc).hexdigest() == abi['kernelcache_sha256'] ==
        'b43f6f5cc5327c2b54d15f8f74a56130483661621c1dbe53ddcf61be3d6e200a', '22D82 J720AP HID event kernel')
event_base = 0xfffffe0007004000
event_vtable = 0xfffffe0007fa9870
def event_slot(table, index):
    word, = struct.unpack_from('<Q', event_kc, table - event_base + 16 + 8 * index)
    require(word >> 63 and ((word >> 48) & 7) == 1, f'event slot {index} pointer format')
    return event_base + (word & 0x3fffffff), (word >> 32) & 0xffff

event_raw = event_object.read_bytes()
event_symbols = object_symbols(event_raw)
event_slots = object_vtable(event_raw, event_symbols, '__ZTV14OPDTouchDriver', 221)
require(len(event_slots) == 221 and not event_slots[-1] and all(event_slots[:220]), 'OPDTouchDriver size')
event_refs = {
    '__ZN16IOHIDEventDriverC2EPK11OSMetaClass': 0xfffffe000a1c06c0,
    '__ZN16IOHIDEventDriverD2Ev': 0xfffffe000a1c0728,
    '__ZN16IOHIDEventDriver10gMetaClassE': 0xfffffe000b0da9a0,
    '__ZTV16IOHIDEventDriver': event_vtable,
    '__ZN10IOHIDEvent11getChildrenEv': 0xfffffe000a1dc8c4,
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
require(event_slot(event_vtable, 198) == (0xfffffe000a1d1cd0, 0x1134), 'IOHIDEventDriver dispatch')
for i, div in ((18, 0x8758), (23, 0x02c5), (24, 0x130e), (25, 0xf637), (26, 0x6e23)):
    require(event_slot(0xfffffe0007faa120, i)[1] == div, f'IOHIDEvent accessor {i}')
require(event_slot(0xfffffe0007faa120, 16) == (0xfffffe000a1d27d0, 0xf7f8), '22D82 getTimeStamp')
require(event_slot(0xfffffe0007faa120, 35) == (0xfffffe000a1d2804, 0xb736), '22D82 getTimeStampOfType')
require(event_slot(0xfffffe0007faa120, 26)[0] == 0xfffffe000a1d95ac, '22D82 IOHIDEvent::setFixedValue')
require({n for n, _, k in event_symbols if k == 1 and 'IOHID' in n} == set(event_refs), 'event imports')
event_stubs = emit_stubs('hid-event', {name: va + slide for name, va in event_refs.items()}, set(), OUT)
event_late = OUT / 'OPDTouchDriver.late.o'
make_late(event_object, 'OPDTouchDriver.cpp', event_late)
del event_kc
print(f'PASS OPDTouchDriver 22D82: 220 slots, {len(event_refs)} bindings, 7 IOHIDEvent accessors')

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
fw_bin = WORKSPACE / 'board/firmware/novatek/caihong_nt36532_csot.bin'
fw_bytes = fw_bin.read_bytes()
fw_c = OUT / 'NvtFirmware.c'
fw_c.write_text('/* caihong NT36532 CSOT touch firmware. */\n#include <stdint.h>\n'
                f'const uint32_t native_touch_firmware_size = {len(fw_bytes)};\n'
                f'const uint8_t native_touch_firmware[{len(fw_bytes)}] __attribute__((section("__DATA,__data"))) = {{'
                + ','.join(str(b) for b in fw_bytes) + '};\n')
touch_objects = []
compile_cpp(DEVICE / 'package/CaihongButtons.cpp', OUT / 'CaihongButtons.o',
            ('-DCAIHONG_BUTTONS_ONLY=1', '-I', str(KITS), '-Oz'))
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
usb_header = '// Generated from usb-xdci-22D82.json\n#pragma once\n#include <IOKit/IOService.h>\n'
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
xhci_header = '// Generated from usb-xhci-22D82.json\n#pragma once\n#include <IOKit/IOService.h>\n'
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

# Use board/device/drivers/QcomDwc3/QcomDwc3.cpp with #ifdef XDCI_DESIRED_POWER + apps SMMU accessor
dwc_src = (USB / 'QcomDwc3.cpp').read_text()
dwc_src = dwc_src.replace(
    '    uint32_t XDCI_DESIRED_POWER() override {return gDeviceStackAllowed ? AppleUSBXDCI::XDCI_DESIRED_POWER() : 0;}',
    '#ifdef XDCI_DESIRED_POWER\n    uint32_t XDCI_DESIRED_POWER() override {return gDeviceStackAllowed ? AppleUSBXDCI::XDCI_DESIRED_POWER() : 0;}\n#endif'
)
dwc_src += '''
extern "C" bool cai_radio_owned() { return true; }
extern "C" uintptr_t cai_apps_smmu() {
    if (!gSmmu.va) return 0;
    return reinterpret_cast<uintptr_t>(gSmmu.va);
}
'''
dwc = USB_OUT / 'QcomDwc3.cpp'
dwc.write_text(dwc_src)
usb_flags = ('-I', str(USB_OUT), '-I', str(USB), '-I', str(KITS), '-I', str(ROOT / 'kits/ArmSmmu4K'), '-Oz')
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
print(f'PASS USB XDCI ({len(usb_slots)}) + XHCI ({len(xhci_slots)}) 22D82: {len(usb_bindings)} bindings verified')

# =============================================================================
# 4. Adreno 750 GPU Probe + ADSP + Battery
# =============================================================================
gpu_probe_flags = (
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
print(f'PASS NativeAES 22D82: {len(aes_slots)} PAC slots verified, {len(aes_used)} bindings')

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
fastrpc_s = fastrpc_s.replace('const uintptr_t base = gRpc.smmu.va;', 'gRpc.stage=12;')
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
(OUT / 'PadFastRpc.cpp').write_text(fastrpc_s)

# BoardServices (guard optional iris33/appsync symbols as weak if not built)
bs_s = (SRC_V520 / 'BoardServices.cpp').read_text()
bs_s = bs_s.replace('void opd2404_iris33_start(uintptr_t);', 'void opd2404_iris33_start(uintptr_t) __attribute__((weak_import));')
bs_s = bs_s.replace('if(enabled("opd2404-iris33"))opd2404_iris33_start(0);', 'if(enabled("opd2404-iris33") && opd2404_iris33_start)opd2404_iris33_start(0);')
(OUT / 'BoardServices.cpp').write_text(bs_s)

for stem, src_p in (
    ('BoardServices', OUT / 'BoardServices.cpp'),
    ('PadBacklight', SRC_V520 / 'PadBacklight.cpp'),
    ('PadBacklightService', SRC_V520 / 'PadBacklightService.cpp'),
    ('PadAudio', SRC_V520 / 'PadAudio.cpp'),
    ('PadAudioService', SRC_V520 / 'PadAudioService.cpp'),
    ('PadSensors', SRC_V520 / 'PadSensors.cpp'),
    ('PadFastRpc', OUT / 'PadFastRpc.cpp'),
    ('PadRpmhVote', PAD_PKG / 'PadRpmhVote.cpp'),
    ('PadQupSerialVote', PAD_PKG / 'PadQupSerialVote.cpp'),
    ('PadHaptics', PAD_PKG / 'PadHaptics.cpp'),
    ('PadThermal', PAD_PKG / 'PadThermal.cpp'),
    ('PadThermalLevel', PAD_PKG / 'PadThermalLevel.cpp'),
    ('PadCpuFreq', PAD_PKG / 'PadCpuFreq.cpp'),
):
    dst = OUT / f'{stem}.o'
    compile_cpp(src_p, dst, pad_flags, werror=False)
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
extern "C" void sheng_cpufreq_probe(void) {
    if (opd2404_cpufreq_start) opd2404_cpufreq_start();
    if (opd2404_thermal_start) opd2404_thermal_start();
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
WDEF int opd2404_wifi_retrain_pci(void) { return -1; }
WDEF void sheng_bluetooth_probe(void) {}
WDEF void opd2404_iris33_start(uintptr_t) {}
WDEF void armcpu_pad_sgi_probe(void) {}
WDEF void cai_cpu_log(void) {}
WDEF void cai_display_sample(uint64_t, uint64_t, uint64_t) {}
WDEF void cai_station_trace(const char *, uint64_t, uint64_t) {}
WDEF bool cai_wlan_claim_late_publish(void) { return false; }
WDEF void native_ufs_dpu_step(unsigned, int) {}
WDEF uint64_t opd2404_cpu_idle_mach(unsigned) { return 0; }
WDEF void opd2404_cpu_idle_nudge_wfi_cores(void) {}
WDEF void opd2404_display_pacing(uint64_t, uint64_t, uint64_t) {}
WDEF void opd2404_sched_set_pcore_rotation(unsigned) {}
WDEF volatile int vt_host_error_stage, vt_paravirt_stage;
WDEF volatile uint32_t vt_host_errors, vt_host_frames_dropped, vt_host_frames_in, vt_host_frames_out, vt_host_sessions;
WDEF volatile uint32_t vt_paravirt_messages, vt_paravirt_opens, vt_paravirt_refused;
}
''')
compile_cpp(bridge_cpp, OUT / 'Opd2404Bridge.o', ('-Oz',), werror=False)
extra_objects.append(OUT / 'Opd2404Bridge.o')

# =============================================================================
# 7. Wi-Fi + Software AWDL (nw_mainline_awdl.a + WifiNet + XuanyuanWifiAwdl + PadWifiRuntime)
# =============================================================================
WIFI_OUT = OUT / 'wifi'
WIFI_OUT.mkdir(exist_ok=True)
awdl_lib = WORKSPACE / 'build/ath12k-awdl-arm64e-ios18.3.2/nw_mainline_awdl.a'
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
    '-I', str(WORKSPACE / 'build/ath12k-awdl-arm64e-ios18.3.2/opd2404/include'),
    '-I', str(WORKSPACE / 'drivers/ath12k-wifi-awdl/Ath12kWifi/include'),
    '-I', str(ROOT / 'kits/ArmSmmu4K'), '-Oz',
)
# Compile WifiNet.cpp (late), XuanyuanWifiAwdl.cpp, PadWifiRuntime.cpp (from upstream/breezeczz-caihong/package which has zero CaihongOdm/Lease deps!)
compile_cpp(SRC_V520 / 'WifiNet.cpp', WIFI_OUT / 'WifiNet.o', wifi_inc, werror=False)
wifi_late = WIFI_OUT / 'WifiNet.late.o'
make_late(WIFI_OUT / 'WifiNet.o', 'WifiNet.cpp', wifi_late)
compile_cpp(SRC_V520 / 'XuanyuanWifiAwdl.cpp', WIFI_OUT / 'XuanyuanWifiAwdl.o', wifi_inc, werror=False)
# bsd_autoconf runs this probe synchronously, before mounting Data. Only the
# PCIe worker may enter opd2404_wifi_start after the link and DMA are ready.
pwr_src = (PAD_PKG / 'PadWifiRuntime.cpp').read_text().replace('#include <sys/kern_control_private.h>', '// Darwin 24: included in sys/kern_control.h')
require('sheng_wifi_probe' not in pwr_src, 'Review upstream Wi-Fi probe before using it on the BSD startup thread')
pwr_src += '''
extern "C" bool cai_network_stack();
extern "C" void sheng_wifi_probe(void) {
    unsigned mode = 0;
    if (!PE_parse_boot_argn("wifi", &mode, sizeof(mode)) || !mode) return;
    publishMac();
    if (!cai_network_stack()) IOLog("cai-net: enumeration failed\\n");
}
'''
(WIFI_OUT / 'PadWifiRuntime.cpp').write_text(pwr_src)
compile_cpp(WIFI_OUT / 'PadWifiRuntime.cpp', WIFI_OUT / 'PadWifiRuntime.o', wifi_inc, werror=False)
wifi_objects = [wifi_late, WIFI_OUT / 'XuanyuanWifiAwdl.o', WIFI_OUT / 'PadWifiRuntime.o']
print('PASS Wi-Fi + Software AWDL compiled')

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
    *extra_objects, *wifi_objects,
]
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
