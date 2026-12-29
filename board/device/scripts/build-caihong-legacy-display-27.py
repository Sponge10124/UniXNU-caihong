#!/usr/bin/env python3
"""Bind the owned GOP backend to the original IOMobileFramebufferLegacy of the iPadOS 27 (24A446) fileset.

The class ABI (vtable targets and diversities, instance size, field offsets, original bindings) comes from the reviewed fixture
legacy-display-24A446.json. The kernel is arm64e: every vtable entry of the owned subclass must carry the diversity the original
callers authenticate with, so every original slot is declared under a name whose discriminator is that slot's diversity. Original
code is bound at its fileset address plus the collection slide; no original instruction or vtable is changed.
"""
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
from kernel_target import ARCH, IOS_VERSION, TRIPLE
# The OS profile's build selects the class fixtures: the reviewed iPadOS 27 ones, or the macOS 27.3 ones that
# gen-board-abi.py writes from the symbols of the macOS collection.
BUILD = os.environ.get('UNIXNU_IPSW_BUILD') or '24A446'
MACOS = os.environ.get('UNIXNU_XNU_TARGET') == 'macosx'
if ARCH != 'arm64e' or IOS_VERSION.split('.')[0] != '27' or (BUILD, MACOS) not in (('24A446', False), ('26C5035r', True)):
    raise SystemExit('This Legacy display builder supports arm64e iPadOS 27 (24A446) and macOS 27.3 (26C5035r).')
ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/native-legacy-display'
OUT.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(ROOT / 'kits/XnuPrelink'))
ABI_PATH = Path(__file__).resolve().with_name(f'legacy-display-{BUILD}.json')
abi = json.loads(ABI_PATH.read_text())
# IOService's vtable length in this kernel and the pure-virtual target of the collection: fixed for iPadOS 27, recorded
# in the fixture for macOS.
BASE = abi.get('base_slots', 168)
slide = int(abi['collection_slide'], 16)
# Original targets are fixed collection addresses. XnuPrelink recomputes the
# BTI/B adapter displacement after placing native text; no prior build is needed.
slots = [(int(t, 16), int(d, 16)) for t, d in abi['slots']]
D, R, N = abi['display'], abi['request'], abi.get('notify', {})


def run(cmd, **kw):
    return subprocess.check_output([str(x) for x in cmd], timeout=300, **kw)


def require(v, why):
    if not v:
        raise SystemExit(why)


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def discriminator(name):
    """clang ptrauth_string_discriminator: SipHash-2-4 with the fixed key, modulo 0xffff, plus one."""
    mask = (1 << 64) - 1
    rotl = lambda x, b: ((x << b) | (x >> (64 - b))) & mask  # noqa: E731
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


# Prototypes of the original slots the owned backend overrides or calls; every other slot is an opaque dispatch target.
PROTOTYPES = {
    'isMainDisplay': 'bool isMainDisplay()', 'getDotPitch': 'IOReturn getDotPitch(uint32_t *)',
    'supportedFrameInfo': 'IOReturn supportedFrameInfo(uint32_t,uint32_t *,char *,uint32_t *)=0',
    'getDisplayDimensions': 'void getDisplayDimensions(uint32_t *,uint32_t *)', 'startHardware': 'bool startHardware()',
    'kickSwapQueue': 'void kickSwapQueue()', 'completeCurrentSwap': 'void completeCurrentSwap()',
    'validateSwap': 'bool validateSwap(const OriginalLegacySwapRequest *)',
    'getRefreshAttributes': 'bool getRefreshAttributes(uint64_t *,bool)',
    'collectCompletionReports': 'IOReturn collectCompletionReports(uint32_t,void *,uint32_t *,uint32_t)=0',
    'applyStateRequest': 'int applyStateRequest(OriginalLegacyStateRequest *,bool)',
    # Slot 366: swap_wait_gated calls it (this only, result logged) after a swap waited 5 s, then cancels its own queue (slot 367).
    'cancelSwapsAfterTimeout': 'bool cancelSwapsAfterTimeout()',
    # Slot 316 initializes optional family state and returns void; x0 is not an IOSurface result.
    'create_default_fb_surface': 'void create_default_fb_surface()'}
# A macOS fixture carries its own prototypes (the reference labels plus the family hooks it implements).
PROTOTYPES = abi.get('prototypes', PROTOTYPES)
by_slot = {slot: name for name, slot in abi['methods'].items()}
PURE_TARGET = int(abi['pure_target'], 16) if 'pure_target' in abi else slots[214][0]
pure = {i for i, (t, _) in enumerate(slots) if t == PURE_TARGET}
renames = []
for base, (name, suffix) in abi['names'].items():
    mangled = f'_ZN25IOMobileFramebufferLegacy{len(name)}{name}{suffix}'
    slot = abi['methods'].get(base) or int(base[len('opaque'):])
    require(discriminator(mangled) == slots[slot][1], f'Reviewed name {name} has the diversity of slot {slot}')
    renames.append(f'#define {base} {name}\n')
leaves = ' '.join(f'LEAF({i})' for i in abi['leaves'])
# The macOS family's swap request and notification fields (gen-board-abi.py); the iPadOS header has none of them.
MACOS_CONSTANTS = ('#define NATIVE_LEGACY_MACOS 1\n'
    f"static constexpr unsigned kLegacyCurrentSwap={D['current']};\n"
    f"static constexpr unsigned kRequestDropReasons={R.get('drop_reasons', 0)},kRequestSwapInfoA={R.get('swap_info_a', 0)},kRequestSwapInfoB={R.get('swap_info_b', 0)};\n"
    f"static constexpr unsigned kLegacySwapInfoTime={D.get('swap_info_time', 0)},kLegacySwapInfoHeld={D.get('swap_info_held', 0)};\n"
    f"static constexpr unsigned kNotifyAsyncReference={N.get('async_reference', 0)},kNotifyMask={N.get('mask', 0)},kNotifyLastTime={N.get('last_time', 0)};\n"
    ) if MACOS else ''
header = f'''// SPDX-License-Identifier: BSD-2-Clause-Patent
// Opaque ABI storage for the original iPadOS 27 (24A446) class, generated from {ABI_PATH.name}. Each original slot is declared
// under a name whose pointer-authentication discriminator is the original slot's diversity (the names below), so original
// callers authenticate the owned subclass's entries. Only qualified base prototypes may be called from source.
#pragma once
#include <IOKit/IOService.h>
#include <libkern/libkern.h>
extern "C" OSObject *native_legacy_default_surface_create(OSObject *,uint32_t,uint32_t);
struct OriginalLegacySwapRequest;
struct OriginalLegacyStateRequest {{uint32_t skipRequested,requested,skipPowered,powered;uint8_t changed;uint8_t pad[11];}};
static constexpr unsigned kLegacyVsyncClients={D['vsync_clients']};
static constexpr unsigned kRequestRect0={R['rect0']},kRequestRect1={R['rect1']},kRequestMasks={R['masks']},kRequestOptions={R['options']},kRequestDims={R['dims']},kRequestSurfaces={R['surfaces']},kRequestNext={R['next']};
#define NATIVE_LEGACY_LEAVES(LEAF) {leaves}
#define NATIVE_LEGACY_DEFAULT_SURFACE 1
#define NATIVE_LEGACY_CANCEL_SWAPS 1
{MACOS_CONSTANTS}static constexpr unsigned kLegacyDefaultSurface={D['default_surface']};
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
  // Transfer the factory reference to the family; its stop path releases this field.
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
 // Tail queue: head {D['head']}, tail pointer {D['tail']}, each request's next {R['next']} and previous-link {R['prev']}; the head moves
 // to the current-swap slot {D['current']} for the original completion body.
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
r = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))
source = ROOT / 'kits/sheng/LegacyDisplayProbe.cpp'


def compile_cpp(src, dst, extra=()):
    cmd, args, i = [], r['arguments'], 0
    while i < len(args):
        value = args[i]
        if value == r['file']:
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
    cmd += ['-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-Wno-unnecessary-virtual-specifier', '-Wno-c99-designator',
            '-Wno-reorder-init-list', '-Wno-deprecated-enum-enum-conversion', '-I', str(ROOT / '.cache/xnu-work/osfmk'), *extra]
    if src.stem in ('LegacyDisplayProbe','LegacyDisplaySupport27','KeyStoreProbe','HidInputProbe','NativeHidInput',
                   'AdspProbe','BatteryProbe','UsbProbe','PadDpuPower','CaihongDisplaySupport','PadThermal','PadHaptics'):
        cmd.append('-Oz')
    run(cmd, cwd=r['directory'])


sys.path.insert(0,str(Path(os.environ['UNIXNU_DEVICE']).parent/'v475'))
import integrate
view=OUT/'caihong'
integrate.adapt(view,OUT)
integrate.frameinfo.adapt(view,Path(os.environ['UNIXNU_DEVICE'])/'scripts/legacy-display-24A446.json')
fb=view/'NativeLegacyDisplay.cpp'
import runpy
runpy.run_path(str(Path(os.environ['UNIXNU_DEVICE']).parent/'v477/overlay.py'))['display'](fb)
runpy.run_path(str(Path(os.environ['UNIXNU_DEVICE']).parent/'v482/overlay.py'))['display'](fb)
runpy.run_path(str(Path(os.environ['UNIXNU_DEVICE']).parent/'v484/delta.py'))['display'](fb)
runpy.run_path(str(Path(os.environ['UNIXNU_DEVICE']).parent/'v497/facing.py'))['display'](fb)
compile_cpp(fb,OUT/'NativeLegacyDisplay.o',('-I',str(OUT),'-I',str(ROOT/'drivers/GopFramebuffer'),'-I',str(integrate.pad/'package'),'-Os'))

def macho(data):
    """Load commands, segments and sections of an arm64e relocatable object."""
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


obj = OUT / 'NativeLegacyDisplay.o'
raw = obj.read_bytes()
image = macho(raw)
st = next(p for c, p, _ in image['commands'] if c == 2)
sy, count, strings, _ = struct.unpack_from('<4I', raw, st + 8)
symbols = []
for i in range(count):
    ix, kind, section, _, va = struct.unpack_from('<IBBHQ', raw, sy + i * 16)
    symbols.append((raw[strings + ix:raw.index(b'\0', strings + ix)].decode(), va, kind))
vtable = next(va for name, va, _ in symbols if name == '__ZTV19NativeLegacyDisplay')
entries = {}
for segment in image['segments']:
    for sec in segment['sections']:
        if sec['va'] <= vtable < sec['va'] + sec['size']:
            ro, rc = struct.unpack_from('<2I', raw, sec['command_offset'] + 56)
            for i in range(rc):
                offset, bits = struct.unpack_from('<2I', raw, ro + i * 8)
                # extern, 8 bytes, ARM64_RELOC_AUTHENTICATED_POINTER
                if bits >> 27 & 1 and bits >> 25 & 3 == 3 and bits >> 28 == 11:
                    word = struct.unpack_from('<Q', raw, sec['fileoff'] + offset)[0]
                    entries[sec['va'] + offset] = (symbols[bits & 0xffffff][0], word)
compiled = [entries.get(vtable + 16 + i * 8) for i in range(len(slots))]
require(all(compiled) and vtable + 16 + len(slots) * 8 not in entries, f'Exact owned {len(slots)}-entry vtable')
for i, (name, word) in enumerate(compiled):
    require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == slots[i][1],
            f'Slot {i} ({name}) signed with IA, address diversity and the original diversity {slots[i][1]:#x}')
family = range(*(int(x, 16) for x in abi['family_text'])) if 'family_text' in abi else range(0xfffffe000a27c000, 0xfffffe000a29a000)
bindings = {name: int(va, 16) + slide for name, va in abi['bindings'].items()}
owned, native = [], []
for i, (name, _) in enumerate(compiled):
    if name.startswith(('__ZN19NativeLegacyDisplay', '__ZNK19NativeLegacyDisplay')):
        owned.append(i)
        if name=='__ZN19NativeLegacyDisplay13setPropertiesEP8OSObject':
            original='__ZN25IOMobileFramebufferLegacy13setPropertiesEP8OSObject'
            require(i not in pure and slots[i][0]+slide==0xfffffff00a290038,'v454 property handler ABI')
            bindings[original]=slots[i][0]+slide
    elif '25IOMobileFramebufferLegacy' in name:
        require(i not in pure, f'No unresolved original abstract target at slot {i}')
        require(bindings.get(name, slots[i][0] + slide) == slots[i][0] + slide, 'One original address per name')
        bindings[name] = slots[i][0] + slide
    else:
        require(i < BASE and slots[i][0] not in family, f'Slot {i} ({name}) is inherited unchanged by the original family')
        native.append(i)
require(pure <= set(owned), 'Every original abstract slot is implemented by the owned backend')
undefined = {n for n, _, k in symbols if k == 1 and 'IOMobileFramebufferLegacy' in n}
require(undefined <= set(bindings), 'Every original-class import is bound: ' + ', '.join(sorted(undefined - set(bindings))))

asm = OUT / 'original-bindings.S'
# Absolute symbols get no fixup: a pointer to one is neither signed nor moved. Every original function is therefore reached through
# an owned stub in kernel text (the vtable signs and moves it like any native code), whose branch lands on the original. Data
# symbols are reached through GOT entries, which keep their absolute value.
DATA = {'__ZN25IOMobileFramebufferLegacy10gMetaClassE', '__ZTV25IOMobileFramebufferLegacy'}
text, addresses = '.text\n.p2align 2\n', ''
for name, va in sorted(bindings.items()):
    target = f'{va:#x}'
    if name in DATA:
        # Reached through GOT entries: plain pointers that the emitter does not move.
        addresses += f'.globl {name}\n.set {name}, {va:#x}\n'
    else:
        # The absolute target lives in the other object, so the branch stays a relocation the linker resolves.
        addresses += f'.globl {name}.original\n.set {name}.original, {target}\n'
        text += f'.globl {name}\n{name}:\n bti c\n b {name}.original\n'
asm.write_text(text)
(OUT / 'original-addresses.S').write_text(addresses)
sdk = run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
run(['xcrun', 'clang', '-target', TRIPLE, '-isysroot', sdk, '-c', asm, '-o', OUT / 'original-bindings.o'])
run(['xcrun', 'clang', '-target', TRIPLE, '-isysroot', sdk, '-c', OUT / 'original-addresses.S', '-o', OUT / 'original-addresses.o'])
llvm = Path(run(['brew', '--prefix', 'llvm'], text=True).strip()) / 'bin'
late = OUT / 'NativeLegacyDisplay.late.o'
run([llvm / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_NativeLegacyDisplay.cpp', obj, late])

# The board probe and the owned support code, compiled with the kernel's own C++ flags.
def compile_c(src, dst, recipe='osfmk/DEVELOPMENT/startup.o.json', extra=()):
    """A C board core with the flags of one kernel C file (osfmk for the cores, bsd for the VFS readers)."""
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
    cmd += ['-Wall', '-Wextra', '-Werror', '-mgeneral-regs-only', '-I', str(ROOT / '.cache/xnu-work/osfmk'), '-I', str(ROOT / 'kits/sheng'), *extra]
    if src.stem in ('GeniSpi','NvtProtocol','NvtTouchCore','ShengBattmgr','ShengChargeAuth','MhiBoot','QcomMdt','QcomSmem','QcomSmp2p'):
        cmd.append('-Oz')
    run(cmd, cwd=rc['directory'])


compile_cpp(source, OUT / 'LegacyDisplayProbe.o')
support = OUT / 'LegacyDisplaySupport27.cpp'
support.write_text('''// SPDX-License-Identifier: BSD-2-Clause-Patent
// Generated by build-gop-legacy-display-27.py. The iPadOS 27 IOSurface has no allocation-size getter: bound the copy by the
// surface's memory descriptor instead. Board probes not yet built for iPadOS 27 start nothing.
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
// The board diagnostic page is not drawn on iPadOS 27: the keystore service's extension rows go nowhere.
extern "C" {char boot_progress_ext[8][48];}
// No boot progress animation runs on iPadOS 27: the scanout is always free and no pulse anchors to the framebuffer.
extern "C" int boot_progress_prepare_scanout(void) {return 1;}
extern "C" void boot_progress_cancel_scanout(void) {}
extern "C" void boot_progress_stage(const char *) {}
extern "C" int boot_progress_pulse_anchor(uintptr_t,uint64_t,unsigned,unsigned,unsigned) {return 0;}
''')
compile_cpp(support, OUT / 'LegacyDisplaySupport27.o')
# The keystore state service (AppleKeyStoreState) and its probe, unchanged from iPadOS 17.
keystore_source = ROOT / 'kits/sheng/KeyStoreProbe.cpp'
compile_cpp(keystore_source, OUT / 'KeyStoreProbe.o')
print(run(['python3', ROOT / 'scripts/build-arm-driver.py', 'NativeKeyStoreEvents'], text=True), end='')
keyevents = ROOT / 'build/apple-key-store-state'
keyevents_late = keyevents / 'NativeKeyStoreEvents.late.o'
run([llvm / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_NativeKeyStoreEvents.cpp',
     keyevents / 'NativeKeyStoreEvents.o', keyevents_late])
print(run(['python3', ROOT / 'scripts/build-arm-driver.py', 'NativeGOPPresenter'], text=True), end='')
gop = ROOT / 'build/native-gop-presenter'
gop_late = gop / 'NativeGOPPresenter.late.o'
run([llvm / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_NativeGOPPresenter.cpp',
     gop / 'NativeGOPPresenter.o', gop_late])
# Keyboard, buttons and touch, the iPadOS 17 drivers: their source-API objects (public IOHIDFamily headers, so every IOHIDDevice
# virtual keeps its real name and pointer-authentication discriminator), linked against the original IOHIDDevice of this fileset.
DEVICE = Path(os.environ.get('UNIXNU_DEVICE') or (ROOT / 'kits/sheng').resolve().parent)
SRC = OUT / 'hid-src'
SRC.mkdir(parents=True, exist_ok=True)
import shutil as _shutil
hid_inc = SRC / 'include'
for _sdir, _rel in ((ROOT / 'refer/IOHIDFamily/IOHIDFamily', 'IOKit/hid'), (ROOT / 'refer/IOHIDFamily/IOHIDSystem/IOKit/hidsystem', 'IOKit/hidsystem')):
    _dst = hid_inc / _rel
    _dst.mkdir(parents=True, exist_ok=True)
    for _p in sorted(_sdir.glob('*.h')):
        _shutil.copyfile(_p, _dst / _p.name)
macos_sdk = Path(run(['xcrun', '--sdk', 'macosx', '--show-sdk-path'], text=True).strip())
sdk_kernel = macos_sdk / 'System/Library/Frameworks/Kernel.framework/Versions/A/Headers'
compile_cpp(ROOT / 'kits/sheng/NativeHidInput.cpp', SRC / 'NativeHidInput.o',
            ('-DNATIVE_HID_SOURCE_API=1', '-I', str(hid_inc), '-idirafter', str(sdk_kernel)))
hid_abi = json.loads(Path(__file__).resolve().with_name(f'hid-device-{BUILD}.json').read_text())
hid_slots = [(int(t, 16), int(d, 16)) for t, d in hid_abi['slots']]
hid_pure = {i for i, (t, _) in enumerate(hid_slots) if t == PURE_TARGET}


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
    """[(symbol, signed word)] of the first count entries of vtable name (authenticated pointer relocations)."""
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


# The keyboard cover's HID device (KeyboardCover.cpp) with the command NativeHidInput was compiled with: the same public IOHIDFamily
# headers, so its IOHIDDevice virtuals sign with the original discriminators and bind to the same original entries.
KEYBOARD_DIR = OUT / 'keyboard'
KEYBOARD_DIR.mkdir(exist_ok=True)

hid_bindings = {n: int(v, 16) + slide for n, v in hid_abi['bindings'].items()}
by_diversity = {}
for i, (_, d) in enumerate(hid_slots):
    by_diversity.setdefault(d, []).append(i)
hid_vtables = []
slot_of = {}
for hid_object in (SRC / 'NativeHidInput.o',):
    hid_raw = hid_object.read_bytes()
    hid_found = object_symbols(hid_raw)
    vtables = [n for n, _, k in hid_found if n.startswith('__ZTV') and k != 1 and '9MetaClassE' not in n]
    for vt_name in vtables:
        for i, entry in enumerate(object_vtable(hid_raw, hid_found, vt_name, len(hid_slots))):
            if entry and '11IOHIDDevice' in entry[0]:
                require(slot_of.setdefault(entry[0], i) == i, f'{entry[0]}: one slot in every owned vtable')
    for name in sorted({n for n, _, k in hid_found if k == 1 and ('11IOHIDDevice' in n)} - set(hid_bindings)):
        if name in slot_of:
            slot = slot_of[name]
        else:
            matches = by_diversity.get(discriminator(name[1:]), [])
            require(len(matches) == 1, f'{name}: one original IOHIDDevice slot with its discriminator')
            slot = matches[0]
        require(slot not in hid_pure, f'{name}: not an abstract original slot')
        hid_bindings[name] = hid_slots[slot][0] + slide
    for vt_name in vtables:
        entries = object_vtable(hid_raw, hid_found, vt_name, len(hid_slots))
        require(all(entries), f'{vt_name}: at least the {len(hid_slots)} IOHIDDevice entries')
        for i, (name, word) in enumerate(entries):
            require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == hid_slots[i][1],
                    f'{vt_name} slot {i} ({name}) signed with the original diversity {hid_slots[i][1]:#x}')
            if '11IOHIDDevice' in name:
                require(hid_bindings.get(name) == hid_slots[i][0] + slide, f'{vt_name} slot {i} ({name}) is the original entry')
    hid_vtables += vtables
HID_DATA = {'__ZN11IOHIDDevice10gMetaClassE', '__ZTV11IOHIDDevice'}
hid_text, hid_addresses = '.text\n.p2align 2\n', ''
for name, va in sorted(hid_bindings.items()):
    if name in HID_DATA:
        hid_addresses += f'.globl {name}\n.set {name}, {va:#x}\n'
    else:
        hid_addresses += f'.globl {name}.original\n.set {name}.original, {va:#x}\n'
        hid_text += f'.globl {name}\n{name}:\n bti c\n b {name}.original\n'
(OUT / 'hid-bindings.S').write_text(hid_text)
(OUT / 'hid-addresses.S').write_text(hid_addresses)
for stem in ('hid-bindings', 'hid-addresses'):
    run(['xcrun', 'clang', '-target', TRIPLE, '-isysroot', sdk, '-c', OUT / (stem + '.S'), '-o', OUT / (stem + '.o')])
hid_late = OUT / 'NativeHidInput.late.o'
run([llvm / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_NativeHidInput.cpp',
     SRC / 'NativeHidInput.o', hid_late])
hid_probe = ROOT / 'kits/sheng/HidInputProbe.cpp'
compile_cpp(hid_probe, OUT / 'HidInputProbe.o')
stubs_source = ROOT / 'kits/sheng/CaihongDisplayStubs.c'
stubs_obj = OUT / 'CaihongDisplayStubs.o'
compile_c(stubs_source, stubs_obj, extra=['-DCAIHONG_BUTTONS'])
compile_cpp(ROOT / 'kits/sheng/CaihongButtons.cpp', OUT / 'CaihongButtons.o', ('-I',str(ROOT/'kits/sheng'),'-I',str(DEVICE.parents[1]/'UniXNU-caihong/out/recovery/caihong-breezeczz-v424-ipados27/source'),'-Oz'))
# NT36532 SPI touch driver + stripped CSOT firmware (249,856 B) for caihong.
fw_bin = DEVICE / 'firmware/novatek/caihong_nt36532_csot.bin'
require(fw_bin.is_file(), f'caihong touch firmware missing: {fw_bin}')
fw_bytes = fw_bin.read_bytes()
fw_c = OUT / 'NvtFirmware.c'
fw_c.write_text('/* Generated caihong NT36532 CSOT touch firmware. */\n#include <stdint.h>\n'
                f'const uint32_t native_touch_firmware_size = {len(fw_bytes)};\n'
                f'const uint8_t native_touch_firmware[{len(fw_bytes)}] = {{'
                + ','.join(str(b) for b in fw_bytes) + '};\n')
touch_objects = []
for stem in ('GeniSpi', 'NvtProtocol', 'NvtTouchCore'):
    dst = OUT / (stem + '.o')
    compile_c(ROOT / 'kits/sheng' / (stem + '.c'), dst)
    touch_objects.append(dst)
compile_c(fw_c, OUT / 'NvtFirmware.o')
touch_objects.append(OUT / 'NvtFirmware.o')
compile_cpp(ROOT / 'kits/sheng/TouchProbe.cpp', OUT / 'TouchProbe.o', ('-I', str(ROOT / 'kits/sheng'),'-Oz'))
touch_objects.append(OUT / 'TouchProbe.o')
compile_cpp(ROOT/'kits/sheng/CaiPogo.cpp',OUT/'CaiPogo.o',('-I',str(ROOT/'kits/sheng'),'-I',str(DEVICE.parents[1]/'ref/breezeczz-caihong-d573282f/package'),'-Oz'))
touch_objects.append(OUT/'CaiPogo.o')
# QcomDwc3 USB device/host controller (AppleUSBXDCI + AppleUSBXHCI) for wired usbmuxd logging & USB peripherals.
KITS = ROOT / 'kits/sheng'
RADIO = DEVICE.parents[1]/'UniXNU-caihong/out/recovery/caihong-breezeczz-v424-ipados27'
RS = RADIO/'source'
USB = DEVICE / 'drivers/QcomDwc3'
require((USB / 'QcomDwc3.cpp').exists(), 'QcomDwc3 module directory')
USB_OUT = OUT / 'qcom-dwc3'
USB_OUT.mkdir(parents=True, exist_ok=True)
for stem in ('QcomRpmh', 'GeniI2c'):
    compile_c(KITS / (stem + '.c'), USB_OUT / (stem + '.o'))
usb_abi = json.loads(Path(__file__).resolve().with_name(f'usb-xdci-{BUILD}.json').read_text())
usb_slots = [(int(t, 16), int(d, 16)) for t, d in usb_abi['slots']]
usb_methods = {int(k): v for k, v in usb_abi['methods'].items()}
usb_pure = {i for i, (t, _) in enumerate(usb_slots) if t == PURE_TARGET}
usb_names = ({int(k): v for k, v in usb_abi['macros'].items()} if 'macros' in usb_abi else
             {179: 'XDCI_KEEP_CONFIGURATIONS', 227: 'XDCI_DESIRED_POWER', 267: 'XDCI_TRANSPORT_ACTIVE', 268: 'XDCI_POWER_ON',
              269: 'XDCI_POWER_OFF', 270: 'XDCI_PARAMETERS', 275: 'XDCI_CONTROLLER_RESET', 277: 'XDCI_PERIODIC_USAGE',
              278: 'XDCI_PERIODIC_SET'})
usb_header = '// Generated from the reviewed AppleUSBXDCI fixture; opaque private storage only.\n#pragma once\n#include <IOKit/IOService.h>\n'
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
 bool terminate(IOOptionBits options=0) override;
 IOWorkLoop *getWorkLoop() const override;
 IOReturn callPlatformFunction(const OSSymbol *,bool,void *,void *,void *,void *) override;
 IOReturn setPowerState(unsigned long,IOService *) override;
 unsigned long maxCapabilityForDomainState(IOPMPowerFlags) override;
 unsigned long initialPowerStateForDomainState(IOPMPowerFlags) override;
 IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
 IOReturn powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
'''
for i in range(usb_abi.get('base_slots', 168), len(usb_slots)):
    m = usb_methods[i]
    suffix = '=0' if i in usb_pure else ''
    usb_header += f' virtual {m["returns"]} {m["name"]}({m["parameters"]}){suffix};\n'
usb_header += f'}};\nstatic_assert(sizeof(AppleUSBXDCI)=={usb_abi["instance_size"]},"Original controller instance size");\n'
(USB_OUT / 'OriginalUsbXdciABI.h').write_text(usb_header)
xhci_abi = json.loads(Path(__file__).resolve().with_name(f'usb-xhci-{BUILD}.json').read_text())
xhci_slots = [(int(t, 16), int(d, 16)) for t, d in xhci_abi['slots']]
xhci_methods = {int(k): v for k, v in xhci_abi['methods'].items()}
xhci_names = ({int(k): v for k, v in xhci_abi['macros'].items()} if 'macros' in xhci_abi else
              {188: 'XHCI_DESIRED_POWER', 315: 'XHCI_READ64', 317: 'XHCI_WRITE64'})
xhci_header = '// Generated from the reviewed AppleUSBXHCI fixture; opaque private storage only.\n#pragma once\n#include <IOKit/IOService.h>\n'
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
 bool attach(IOService *) override;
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
usb_flags = ('-I', str(USB_OUT), '-I', str(USB), '-I', str(KITS))
radio_flags=(*usb_flags,'-I',str(ROOT/'kits/ArmSmmu4K'),'-I',str(RS),'-I',str(RADIO/'native-check'),'-Oz')
dwc=USB_OUT/'QcomDwc3.cpp'
dwc.write_text((RS/'QcomDwc3.cpp').read_text()+'''
extern "C" uintptr_t cai_apps_smmu(){
    if(!gSmmu.va || gSmmuPages!=128 || !cai_wlan_isolated())return 0;
    return reinterpret_cast<uintptr_t>(gSmmu.va);
}
''')
compile_cpp(dwc, USB_OUT / 'QcomDwc3.o', radio_flags)
compile_cpp(KITS / 'UsbProbe.cpp', USB_OUT / 'UsbProbe.o', usb_flags)
usb_raw = (USB_OUT / 'QcomDwc3.o').read_bytes()
usb_found = object_symbols(usb_raw)
usb_bindings = {n: int(v, 16) + slide for n, v in usb_abi['bindings'].items()}
usb_vt = '__ZTV12QcomDwc3Xdci'
usb_entries = object_vtable(usb_raw, usb_found, usb_vt, len(usb_slots))
require(all(usb_entries), f'{usb_vt}: at least the {len(usb_slots)} AppleUSBXDCI entries')
for i, (name, word) in enumerate(usb_entries):
    require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == usb_slots[i][1],
            f'{usb_vt} slot {i} ({name}) signed with the original diversity {usb_slots[i][1]:#x}')
    if '12AppleUSBXDCI' in name:
        require(i not in usb_pure, f'{usb_vt} slot {i} ({name}) implements an abstract original slot')
        require(usb_bindings.setdefault(name, usb_slots[i][0] + slide) == usb_slots[i][0] + slide, f'{name}: one original address')
    elif not name.startswith(('__ZN12QcomDwc3Xdci', '__ZNK12QcomDwc3Xdci')):
        require(i < usb_abi.get('base_slots', 168), f'{usb_vt} slot {i} ({name}) is inherited from IOService')
usb_slot_by_diversity = {d: i for i, (_, d) in enumerate(usb_slots)}
for name in sorted({n for n, _, k in usb_found if k == 1 and '12AppleUSBXDCI' in n} - set(usb_bindings)):
    slot = usb_slot_by_diversity.get(discriminator(name[1:]))
    require(slot is not None and slot not in usb_pure, f'{name}: an original concrete AppleUSBXDCI slot')
    usb_bindings[name] = usb_slots[slot][0] + slide
xhci_bindings = {n: int(v, 16) + slide for n, v in xhci_abi['bindings'].items()}
xhci_vt = '__ZTV12QcomDwc3Xhci'
xhci_entries = object_vtable(usb_raw, usb_found, xhci_vt, len(xhci_slots))
require(all(xhci_entries), f'{xhci_vt}: at least the {len(xhci_slots)} AppleUSBXHCI entries')
for i, (name, word) in enumerate(xhci_entries):
    require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == xhci_slots[i][1],
            f'{xhci_vt} slot {i} ({name}) signed with the original diversity {xhci_slots[i][1]:#x}')
    if '12AppleUSBXHCI' in name:
        require(xhci_bindings.setdefault(name, xhci_slots[i][0] + slide) == xhci_slots[i][0] + slide, f'{name}: one original address')
    elif not name.startswith(('__ZN12QcomDwc3Xhci', '__ZNK12QcomDwc3Xhci')):
        require(i < xhci_abi.get('base_slots', 168), f'{xhci_vt} slot {i} ({name}) is inherited from IOService')
XHCI_BASE = xhci_abi.get('base_slots', 168)
kernel_text = range(*(int(x, 16) for x in xhci_abi['kernel_text'])) if 'kernel_text' in xhci_abi else range(0xfffffe000b000000, 1 << 64)
xhci_io = {i for i, (t, _) in enumerate(xhci_slots[:XHCI_BASE]) if t not in kernel_text and i not in (0, 1, 7)}
for i in sorted(xhci_io):
    require('12AppleUSBXHCI' in xhci_entries[i][0] or 'QcomDwc3Xhci' in xhci_entries[i][0], f'{xhci_vt} slot {i} ({xhci_entries[i][0]}) reaches the original override')
xhci_slot_by_diversity = {d: i for i, (_, d) in enumerate(xhci_slots)}
for name in sorted({n for n, _, k in usb_found if k == 1 and '12AppleUSBXHCI' in n} - set(xhci_bindings)):
    slot = xhci_slot_by_diversity.get(discriminator(name[1:]))
    require(slot is not None, f'{name}: an original concrete AppleUSBXHCI slot')
    xhci_bindings[name] = xhci_slots[slot][0] + slide
usb_bindings.update(xhci_bindings)
USB_DATA = {'__ZN12AppleUSBXDCI10gMetaClassE', '__ZTV12AppleUSBXDCI', '__ZN12AppleUSBXHCI10gMetaClassE', '__ZTV12AppleUSBXHCI'}
usb_text, usb_addresses = '.text\n.p2align 2\n', ''
for name, va in sorted(usb_bindings.items()):
    if name in USB_DATA:
        usb_addresses += f'.globl {name}\n.set {name}, {va:#x}\n'
    else:
        usb_addresses += f'.globl {name}.original\n.set {name}.original, {va:#x}\n'
        usb_text += f'.globl {name}\n{name}:\n bti c\n b {name}.original\n'
(USB_OUT / 'usb-bindings.S').write_text(usb_text)
(USB_OUT / 'usb-addresses.S').write_text(usb_addresses)
for stem in ('usb-bindings', 'usb-addresses'):
    run(['xcrun', 'clang', '-target', TRIPLE, '-isysroot', sdk, '-c', USB_OUT / (stem + '.S'), '-o', USB_OUT / (stem + '.o')])
usb_late = USB_OUT / 'QcomDwc3.late.o'
run([llvm / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func', '--globalize-symbol=__GLOBAL__sub_I_QcomDwc3.cpp',
     USB_OUT / 'QcomDwc3.o', usb_late])
usb_objects = [USB_OUT / 'QcomRpmh.o', USB_OUT / 'GeniI2c.o', usb_late, USB_OUT / 'usb-bindings.o', USB_OUT / 'usb-addresses.o', USB_OUT / 'UsbProbe.o']
# SM8650 Adreno 750 GPU bring-up probe (CaihongGpuProbe.cpp -> sheng_gpu_power_probe).
gpu_probe_flags = ('-I',str(ROOT/'kits/Sm8550Platform'),
    '-I', str(KITS),
    '-I', str(KITS/'board473'), '-I',str(DEVICE.parents[1]/'ref/breezeczz-caihong-d573282f/package'),
    '-I', str(ROOT / 'kits/ArmSmmu4K'),
    '-I', str(ROOT / 'kits/AdrenoPM4'),
    '-I', str(ROOT / 'kits/AdrenoFirmware'),
    '-DNATIVE_ADRENO_SQE_BYTES=0x30000',
)
compile_cpp(KITS / 'CaihongGpuProbe.cpp', OUT / 'CaihongGpuProbe.o', (*gpu_probe_flags,'-Oz'))

# Caihong PMIC GLINK runs on the ADSP. QcomRpmh.o is already in usb_objects.
batt = OUT / 'batt'
batt.mkdir(exist_ok=True)
batt_objects = []
for stem in ('QcomMdt', 'FatVolume', 'QcomQrtr', 'ShengQrtr', 'QcomSmem', 'QcomSmp2p',
             'QcomGlink', 'QcomQmp', 'ShengBattmgr', 'ShengChargeAuth'):
    dst = batt / (stem + '.o')
    compile_c(KITS / (stem + '.c'), dst, extra=('-DCAIHONG_BATTMGR',))
    batt_objects.append(dst)
compile_c(KITS / 'AdspFirmware.c', batt / 'AdspFirmware.o', 'bsd/DEVELOPMENT/kern_exec.o.json', extra=('-DCAIHONG_ADSP',))
batt_objects.append(batt / 'AdspFirmware.o')
for stem in ('AdspProbe', 'BatteryProbe', 'ShengBattery'):
    dst = batt / (stem + '.o')
    compile_cpp((RS if stem=='AdspProbe' else KITS)/(stem+'.cpp'),dst,('-DCAIHONG_ADSP','-DCAIHONG_WLAN_CATALOG',*radio_flags))
    if stem == 'ShengBattery':
        dst = batt / 'ShengBattery.late.o'
        run([llvm / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func',
             '--globalize-symbol=__GLOBAL__sub_I_ShengBattery.cpp', batt / 'ShengBattery.o', dst])
    batt_objects.append(dst)

input_objects = [hid_late, OUT / 'hid-bindings.o', OUT / 'hid-addresses.o', OUT / 'HidInputProbe.o', stubs_obj, OUT / 'CaihongButtons.o', OUT / 'CaihongGpuProbe.o'] + touch_objects + usb_objects + batt_objects
print(f'HID: {len(hid_bindings)} original IOHIDDevice bindings, vtables {hid_vtables} match the original diversities; touch fw {len(fw_bytes)} B; USB {len(usb_bindings)} bindings')

from hashlib import sha256
for stem in ('CaihongPcieWlanLayout','CaihongThreads'):
    dst=OUT/(stem+'.o')
    src=RS/(stem+'.c')
    if stem=='CaihongThreads':
        import runpy
        data=runpy.run_path(str(DEVICE.parent/'v467/board.py'))['threads'](src.read_text())
        src=OUT/'CaihongThreads.c'
        src.write_text(data)
    compile_c(src,dst,extra=(*radio_flags,'-Wno-unused-parameter'))
    input_objects.append(dst)
for stem in ('CaihongWcnVrmCatalog','CaihongPcie','CaihongWlanDmaPrepare','CaihongWlanDmaTrial','PadWifiRuntime','WifiNet','CaihongCpu'):
    src=RS if stem!='CaihongWlanDmaTrial' else RADIO.parent/'caihong-pcm-prepare-wlan-dma-20261216-0933/source'
    dst=OUT/(stem+'.o')
    if stem in ('WifiNet','PadWifiRuntime'): src=KITS
    if stem=='CaihongCpu':
        # Keep the stock limits and thermal path. Apply the existing high row as a floor during the 100 ms touch interval.
        policy=(RS/'CaihongPolicy.h').read_text()
        key='if (touch && p.first == 0 && demand < 65) demand = 65;'
        assert policy.count(key)==1
        (OUT/'CaihongPolicy.h').write_text(policy.replace(key,'if (touch && !warm && demand < p.high) demand = p.high; else '+key))
        version=DEVICE.parent/'v456'
        (OUT/'Scroll.h').write_text((version/'Scroll.h').read_text())
        cpu=(RS/'CaihongCpu.cpp').read_text()
        for before,after in [
            ('#include "CaihongPolicy.h"', '#include "CaihongPolicy.h"\n#include "Scroll.h"'),
            ('extern volatile uint64_t armcpu_ipi_sent;', 'extern volatile uint64_t armcpu_ipi_sent, native_gop_gpu_completions;'),
            ('bool warm = true;', """bool warm = true;
    unsigned scroll=1, previousPeriod=20, logMs=0;
    uint64_t activeNs=0, activeFrames=0, previousFrames=0;
    unsigned raised=0;
    PE_parse_boot_argn("cai-scroll",&scroll,sizeof(scroll));"""),
            ('bool log=n%100==0 && n<30000;', """const bool touching=now<touchUntil;
        const unsigned period=scrollPeriod(scroll==1,touching,warm);
        const uint64_t frames=native_gop_gpu_completions;
        if (valid && touching && frames>=previousFrames) {
            uint64_t ns=0;
            absolutetime_to_nanoseconds(elapsed,&ns);
            activeNs+=ns;
            activeFrames+=frames-previousFrames;
        }
        previousFrames=frames;
        bool log=(n==0 || logMs>=2000) && n<30000;
        if (log) IOLog("cai-scroll: mode=%u period=%u active_us=%llu copies=%llu raised=%u\\n",
            scroll,period,(unsigned long long)(activeNs/1000),(unsigned long long)activeFrames,raised);
        if (log) logMs=0;
        logMs+=period;"""),
            ('target(p,actual,peak,now<touchUntil,warm)', 'scrollRow(p,actual,peak,touching,warm,scroll==1)'),
            ('if (next>=d.vote', 'if (next>target(p,actual,peak,touching,warm)) ++raised;\n                if (next>=d.vote'),
            ('next>=d.vote || warm || ++d.lower>=4','scrollChange(d.lower,next,d.vote,warm,previousPeriod)'),
            ('IOSleep(20);','previousPeriod=period;\n        IOSleep(period);')]:
            assert cpu.count(before)==1,before
            cpu=cpu.replace(before,after)
        (OUT/'UiDeadline.h').write_bytes((DEVICE.parent/'v465/UiDeadline.h').read_bytes())
        (OUT/'GpuSamples.h').write_bytes((DEVICE.parent/'v464/GpuSamples.h').read_bytes())
        (OUT/'Stroke.h').write_bytes((DEVICE.parent/'v464/Stroke.h').read_bytes())
        assert cpu.count('previousFrames=frames;')==1
        cpu=cpu.replace('#include "Scroll.h"','#include "Scroll.h"\n#include "Stroke.h"')
        cpu=cpu.replace('    unsigned raised=0;', '    unsigned raised=0; CaiGestures series{};')
        cpu=cpu.replace('        previousFrames=frames;',r"""        uint64_t sampleNs=0;
        absolutetime_to_nanoseconds(elapsed,&sampleNs);
        bool saturated=true;
        for(unsigned i=0;i<8;++i) if(busy[i]<95) saturated=false;
        series.add(valid && frames>=previousFrames,touching,sampleNs,frames-previousFrames,saturated);
        previousFrames=frames;""")
        cpu=cpu.replace('        if (log) logMs=0;',r"""        if (log && series.seq) {
            for (const auto &win : series.ring) if (win.id)
                IOLog("cai-stroke: id=%u us=%llu copies=%llu no_copy_us=%llu busy_us=%llu\n",
                    win.id,(unsigned long long)(win.ns/1000),(unsigned long long)win.frames,
                    (unsigned long long)(win.longest/1000),(unsigned long long)(win.allBusy/1000));
        }
        if (log) logMs=0;""")
        import runpy
        cpu=runpy.run_path(str(DEVICE.parent/'v465/frequency.py'))['cpu'](cpu)
        import runpy
        board=DEVICE.parent/'v475'
        power=DEVICE.parents[1]/'ref/breezeczz-caihong-d573282f/package'
        cpu=runpy.run_path(str(board/'adapt.py'))['build'](cpu,OUT,power)
        for unit in ('PadThermal','PadRpmhVote','PadCpuFreq','PadHaptics'):
            base=power if unit in ('PadRpmhVote','PadHaptics') else OUT
            extra=(*radio_flags,'-I'+str(power),'-I'+str(KITS),'-I'+str(OUT))
            board_object=OUT/(unit+'.o')
            compile_cpp(base/(unit+'.cpp'),board_object,extra)
            input_objects.append(board_object)
        (OUT/'CaihongCpu.cpp').write_text(integrate.measure(cpu))
        src=OUT
    compile_cpp(src/(stem+'.cpp'),dst,radio_flags)
    if stem=='WifiNet':
        late_wifi=OUT/'WifiNet.late.o'
        run([llvm/'llvm-objcopy','--remove-section=__DATA,__mod_init_func','--globalize-symbol=__GLOBAL__sub_I_WifiNet.cpp',dst,late_wifi])
        dst=late_wifi
    input_objects.append(dst)
for lib,digest in [(RADIO/'native-check/nw_mainline.a','d8971125909cbdb0e5b875faddf06e8669c94424633cf446a396796a772c2332'),(RADIO.parent/'caihong-radio-reference-20261216-0835/calibration-qmi/libCaihongWlanBoard.arm64e.a','784bb996033fe347e47effea1f53e81449b4ea8d6115c669f9e2725f7c989929')]:
    assert sha256(lib.read_bytes()).hexdigest()==digest
    import shutil
    shutil.copyfile(lib,OUT/lib.name)
import runpy
version=DEVICE.parent/'v456'
bt=runpy.run_path(str(DEVICE.parent/'v475/bt.py'))
bt['prepare'](OUT)
component=bt['component']
includes=['-I'+str(p) for p in [component/'include',component/'src',component/'shim',version]]
for src in [component/'src'/name for name in ('qbt_core.c','qbt_linux.c')]+[OUT/'qbt_transport.c',version/'Services.c',version/'btqca.c']:
    dst=OUT/(src.stem+'.o')
    compile_c(src,dst,'bsd/DEVELOPMENT/kern_exec.o.json',extra=(*includes,'-Wno-sign-compare','-Wno-unused-parameter'))
    input_objects.append(dst)
for src in (OUT/'PadBluetooth.cpp',bt['pad']/'package/PadQupSerialVote.cpp'):
    dst=OUT/(src.stem+'.o')
    compile_cpp(src,dst,(*includes,'-I'+str(bt['pad']/'package'),'-Oz'))
    input_objects.append(dst)
PP=bt['pad']/'package'
flags=('-I'+str(KITS),'-I'+str(PP),'-Oz')
for stem in ('ShengGpr','PadAudioReach','PadAw882xx'):
    src=(KITS if stem=='ShengGpr' else PP)/(stem+'.c')
    if stem=='PadAudioReach':
        (OUT/src.name).write_text(src.read_text().replace('../sources/UniXNU-sheng/package/ShengGpr.h','ShengGpr.h'))
        src=OUT/src.name
    dst=OUT/(stem+'.o')
    compile_c(src,dst,extra=(*flags,'-Wno-unused-parameter'))
    input_objects.append(dst)
for stem in ('BoardServices','PadBacklight','PadBacklightService','PadAudio','PadAudioService','PadSensors','PadFastRpc'):
    src=(version if stem=='BoardServices' else PP)/(stem+'.cpp')
    if stem=='PadAudioService':
        data=src.read_text()
        a=data.index('        opd2404_audio_request(ShengAudioStopOutput);')
        b=data.index('        opd2404_audio_service_stats[2]',a)
        assert data[a:b].count('opd2404_audio_request(')==4
        data=data[:a]+'        streams.close(opd2404_audio_request);\n'+data[b:]
        data=data.replace('    task_t owner = nullptr;', '    CaiStreams streams;\n    task_t owner = nullptr;')
        key='        return kIOReturnSuccess;\n    }\n};\nOSDefineMetaClassAndStructors(ShengAudioUserClient'
        assert data.count(key)==1 and 'CaiStreams streams;' in data
        data=data.replace(key,'        streams.accepted(selector);\n'+key)
        key='        IOBufferMemoryDescriptor *m = opd2404_audio_memory(type);'
        assert data.count(key)==1
        data=data.replace(key,'        __atomic_fetch_add(&opd2404_audio_service_stats[6],1,__ATOMIC_RELAXED);\n'+key)
        data=data.replace('class ShengAudio :',(version/'AudioStreams.h').read_text().replace('#pragma once','')+'\nclass ShengAudio :')
        src=OUT/src.name
        src.write_text(data)
    if stem=='PadBacklightService':
        # iPadOS reads the two OSNumber properties as nits. Lmax and the calibration table use 16.16.
        data=src.read_text()
        key='static_cast<uint64_t>(p.nits) << 16'
        assert data.count(key)==1 and 'static_cast<uint64_t>(f.nits) << 16' in data
        src=OUT/src.name
        store='__atomic_store_n(&gRequest, (1ULL << 63) | (static_cast<uint64_t>(goal) << 16) | ms, __ATOMIC_RELEASE);'
        take='__atomic_exchange_n(&gRequest, 0ULL, __ATOMIC_ACQUIRE)'
        assert data.count(store)==data.count(take)==1
        data=data.replace(store,'').replace(take,'__atomic_fetch_and(&gRequest,caiServiceOwns,__ATOMIC_ACQUIRE)')
        a=data.index('        uint32_t goal = level;')
        b=data.index('        opd2404_backlight_service_stats[1]',a)
        data=data[:a]+"""        uint32_t goal=0, ms=0;
        int32_t raw=0;
        unsigned kind=0;
        __atomic_fetch_add(&cai_bl_calls,1u,__ATOMIC_RELAXED);
        if (!caiBrightness(dict,goal,ms,raw,kind)) return kIOReturnSuccess;
        if (!caiQueueBrightness(&gRequest,kind,goal,ms)) return kIOReturnSuccess;
        __atomic_store_n(&cai_bl_kind,kind,__ATOMIC_RELAXED);
        opd2404_backlight_service_stats[4]=raw;
"""+data[b:]
        data=data.replace('class PadBacklightService :', (version/'Brightness.inc').read_text()+'\nextern "C" { unsigned cai_bl_calls, cai_bl_kind; }\nclass PadBacklightService :')
        # Announce only applied levels. Failure leaves the last known level available for a retry.
        assert data.count('        level = next;')==data.count('        publishLevel(goal);')==1
        data=data.replace('        level = next;', '        if (!rc) { level = next; publishLevel(next); }')
        data=data.replace('        publishLevel(goal);','')
        data=data.replace('if (next != self->to) sender->','if (next != self->to && (next == self->level)) sender->')
        data=data.replace('        registerService();','        setName("backlight");\n        registerService();')
        marker='extern "C" void opd2404_backlight_service_start(void) {'
        assert data.count(marker)==data.count('    svc->release();\n}')==1
        data=data.replace(marker,(version/'bridge.inc').read_text()+'\n'+marker)
        data=data.replace('    svc->release();\n}', '    __atomic_store_n(&caiBacklight,svc,__ATOMIC_RELEASE);\n}')
        src.write_text(data.replace(key,'p.nits'))
    if stem in ('PadSensors','PadAudio'):
        data=src.read_text()
        if stem=='PadAudio':
            data+='\nextern "C" int cai_audio_status(){return __atomic_load_n(&gAudio.stage,__ATOMIC_ACQUIRE); }\n'
        else:
            assert data.count('        s.events++;')==1
            data='extern "C" void cai_motion_sample(unsigned,const __INT32_TYPE__ *,unsigned);\n'+data.replace('        s.events++;',"""        s.events++;
        if(cnt>=3 && (idx==kSensAccel || idx==kSensGyro))
            cai_motion_sample(idx==kSensAccel?0u:1u,s.valMilli,s.events);""")
            data=runpy.run_path(str(version/'sensors.py'))['adapt'](data)
        src=OUT/src.name
        src.write_text(data)
    if stem=='PadFastRpc':
        import re
        reg=(PP/'PadSensorsRegistryData.h').read_text()
        start=reg.index('static uint8_t kPadSensorRegBlob')
        end=reg.index('};',start)+2
        blob=bytes(int(h,16) for h in re.findall(r'0x([a-fA-F0-9]{2})',reg[start:end]))
        assert len(blob)==152846
        (OUT/'sensor-registry.bin').write_bytes(blob)
        s=src.read_text().replace('#include "PadSensorsRegistryData.h"',reg[:start].replace('#pragma once','')+'''static const uint8_t *kPadSensorRegBlob;
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOService.h>
'''+reg[end:])
        s=s.replace('    gRpc.stage = 1;', '''    auto chosen=IORegistryEntry::fromPath("/chosen",gIODTPlane);
    auto data=chosen?OSDynamicCast(OSData,chosen->getProperty("cai-sensor-registry")):nullptr;
    if (!data || data->getLength()!=152846) {
        if(chosen)chosen->release();
        gRpc.stage=-98;return;
    }
    data->retain();
    kPadSensorRegBlob=static_cast<const uint8_t*>(data->getBytesNoCopy());
    chosen->release();
    gRpc.stage = 1;''',1)
        s=s.replace('            roData = kPadSensorRegBlob','            if(tbl[mid].offset>152846 || tbl[mid].size>152846-tbl[mid].offset) return false;\n            roData = kPadSensorRegBlob')
        src=OUT/src.name
        src.write_text(s)
    # This GLINK backend wakes on IRQ/send, without polling mode switches.
    # Sleep policy stays with iPadOS. Resolve absent optional callbacks at compile time.
    if stem in ('PadAudio','PadSensors','PadFastRpc'):
        import re
        s,n=re.subn(r'void (opd2404_(?:adsp_\w+_set_active|adsp_glink_unknown_names|display_sleep_request))\(([^)]*)\) __attribute__\(\(weak_import\)\);',
            r'constexpr void (*\1)(\2) = nullptr;',src.read_text())
        assert n==(3 if stem=='PadSensors' else 1),stem
        if stem in ('PadAudio','PadFastRpc'):
            # Wait in the worker, never in the display startup thread. WLAN reserves slot 2 first.
            s='extern "C" bool cai_radio_owned();\nextern "C" __UINTPTR_TYPE__ cai_apps_smmu();\n'+s
            audio=stem=='PadAudio'
            key='    setStage(10);' if audio else '    IOSleep(8000);'
            fail='setStage(-9);' if audio else 'gRpc.stage=-9;'
            assert s.count(key)==1
            s=s.replace(key, """
    for(unsigned i=0;i<1200 && !cai_radio_owned();++i)IOSleep(100);
    if(!cai_radio_owned()){"""+fail+"""return;}
""" + ('    setStage(10);' if audio else '    gRpc.stage=11;'))
            key='if (!mapRegion(kSmmu, kSmmuSize, gAudio.smmu))' if audio else 'if (!mapRegion(kSmmuBase, kSmmuSize, gRpc.smmu))'
            assert s.count(key)==1
            s=s.replace(key,'const uintptr_t base=cai_apps_smmu();\n    if (!base)')
            s=s.replace('const uintptr_t base = gAudio.smmu.va;', 'setStage(13);').replace('const uintptr_t base = gRpc.smmu.va;', 'gRpc.stage=12;')
            s=s.replace('> kSmmuSize)', '> 0xd0000u)')
            s=re.sub(r'^constexpr (?:uint64_t|size_t) kSmmu(?:Base|Size)? = .*?;$','',s,flags=re.M)
            s=s.replace('if (!setupBuffer() || !setupShared())','if (!setupBuffer()) { setStage(-10); return; }\n    setStage(11);\n    if (!setupShared())').replace('    if (!setupSmmu())', ('    setStage(12);\n' if audio else '')+'    if (!setupSmmu())')
            s=s.replace('    if (!setupDma())','    gRpc.stage=13;\n    if (!setupDma())').replace('        opd2404_adsp_fastrpc_attach(onState','        gRpc.stage=14;\n        opd2404_adsp_fastrpc_attach(onState')
            # These DMA windows have device memory attributes on iPadOS. DC ZVA faults.
            s="""
static __attribute__((noinline)) void cai_dma_zero(void *ptr, __SIZE_TYPE__ n){
    volatile unsigned char *p=static_cast<volatile unsigned char *>(ptr);
    while(n--)*p++=0;
}
""" + s
            if audio:
                assert s.count('memset(gAudio.bufferVa, 0,')==1
                s=s.replace('memset(gAudio.bufferVa, 0,','cai_dma_zero(gAudio.bufferVa,')
            else:
                s="""
static __attribute__((noinline)) void cai_dma_copy(void *dst,const void *src,__SIZE_TYPE__ n){
    volatile unsigned char *d=static_cast<volatile unsigned char *>(dst);
    const volatile unsigned char *p=static_cast<const volatile unsigned char *>(src);
    while(n--)*d++=*p++;
}
""" + s
                for buf in ('slotVa','gRpc.dmaVa'):
                    assert s.count('memset('+buf+', 0,')==1
                    s=s.replace('memset('+buf+', 0,','cai_dma_zero('+buf+',')
                assert s.count('memcpy(slotVa +')==s.count('memcpy(args[i].ptr, slotVa +')==1
                s=s.replace('memcpy(slotVa +','cai_dma_copy(slotVa +').replace('memcpy(args[i].ptr, slotVa +','cai_dma_copy(args[i].ptr, slotVa +')
            assert 'mapRegion(kSmmu' not in s
        # All callback locks and storage must exist before registration. No DMA in this step.
        if stem=='PadAudio':
            reg='    opd2404_adsp_audio_attach(dspReceive, nullptr);'
            launch='    thread_t thread = THREAD_NULL;'
        elif stem=='PadFastRpc':
            reg='        opd2404_adsp_fastrpc_attach(onState, onRx, nullptr);'
            launch='    thread_t th = THREAD_NULL;'
        else:
            reg=s[s.index('    if (opd2404_adsp_qrtr_attach) {'):s.index('    uint32_t prevUp = 0, prevDown = 0;')].rstrip()
            launch='    thread_t th = THREAD_NULL;'
        assert s.count(reg)==s.count(launch)==1,stem
        s=s.replace(reg,'').replace(launch,reg+'\n'+launch)
        assert s.index(reg)<s.index(launch)
        if stem=='PadAudio':
            publish='    if (!publishService()) { setStage(-58); return; }'
            serving='    __atomic_store_n(&gAudio.serving, 1u, __ATOMIC_RELEASE);'
            assert s.count(publish)==s.count(serving)==1
            s=s.replace(publish,'').replace(serving,serving+"""
    if (!publishService()) {
        __atomic_store_n(&gAudio.serving, 0u, __ATOMIC_RELEASE);
        setStage(-58);
        return;
    }""")
            s+=r"""
extern "C" void cai_audio_report(){
    IOLog("cai-audio: open=%d close=%d map=%d req=%d fail=%d start=%u stop=%u sent=%u done=%u status=%d\n",
        opd2404_audio_service_stats[1],opd2404_audio_service_stats[2],opd2404_audio_service_stats[5],
        opd2404_audio_service_stats[3],opd2404_audio_service_stats[4],gAudio.starts,gAudio.stops,
        gAudio.sentPeriods,gAudio.donePeriods,gAudio.lastStatus);
}
"""
            s=s.replace('__atomic_store_n(&gAudio.stage, s, __ATOMIC_RELEASE);','__atomic_store_n(&gAudio.stage, s, __ATOMIC_RELEASE); cai_step(0,s);')
        else:
            stage_object,stage_id=('gRpc',1) if stem=='PadFastRpc' else ('gSens',2)
            s,n=re.subn(r'\b'+stage_object+r'\.stage\s*=\s*(-?\d+);',lambda m:'{ '+m[0]+' cai_step('+str(stage_id)+','+m[1]+'); }',s)
            assert n>2
        assert 'cai_step(' in s
        s='extern "C" void cai_step(unsigned,int);\n'+s
        src.write_text(s)
    dst=OUT/(stem+'.o')
    compile_cpp(src,dst,flags)
    if stem.endswith('Service'):
        post=OUT/(stem+'.late.o')
        run([llvm/'llvm-objcopy','--remove-section=__DATA,__mod_init_func','--globalize-symbol=__GLOBAL__sub_I_'+stem+'.cpp',dst,post])
        dst=post
    input_objects.append(dst)
(view/'CaihongDisplaySupport.cpp').write_text(integrate.support())
for name in ['PadDpuPower','CaihongDisplaySupport']:
    item=OUT/(name+'.o')
    src=(view if name=='CaihongDisplaySupport' else integrate.pad/'package')/(name+'.cpp')
    compile_cpp(src,item,('-I',str(view),'-I',str(integrate.pad/'package'),'-I',str(integrate.root/'ref/UniXNU-sheng/package')))
    input_objects.append(item)
archive = OUT / 'libNativeLegacyDisplay.late.a'
archive.unlink(missing_ok=True)
run(['xcrun', 'ar', 'rcs', archive, late, OUT / 'original-bindings.o', OUT / 'original-addresses.o',
     OUT / 'LegacyDisplayProbe.o', OUT / 'LegacyDisplaySupport27.o', gop_late,
     OUT / 'KeyStoreProbe.o', keyevents_late] + input_objects)
sources = [fb, ROOT / 'drivers/GopFramebuffer/NativeLegacyRequest.h',
           ROOT / 'drivers/GopFramebuffer/NativeGOPPresenter.cpp', ROOT / 'drivers/GopFramebuffer/NativeGOPWire.h',
           ROOT / 'drivers/GopFramebuffer/NativeHalfCodes.h', ROOT / 'drivers/GopFramebuffer/NativeLatchSchedule.h',
           ROOT / 'drivers/GopFramebuffer/NativeScanReturn.h', ROOT / 'drivers/GopFramebuffer/NativeSnapshotPin.h',
           ROOT / 'drivers/GopFramebuffer/NativeTimedPresent.h', source,
           ROOT / 'scripts' / ABI_PATH.name, keystore_source, ROOT / 'drivers/AppleKeyStoreState/NativeKeyStoreEvents.cpp',
           ROOT / f'scripts/hid-device-{BUILD}.json', hid_probe, stubs_source]
def source_name(path):
    try:
        return str(path.relative_to(ROOT))
    except ValueError:
        return str(path)
(OUT / 'build-report.json').write_text(json.dumps(dict(
    source_sha256={source_name(p): sha(p) for p in sources}, generated_abi_sha256=sha(OUT / 'OriginalLegacyFramebufferABI.h'),
    kernelcache_sha256=abi['kernelcache_sha256'], compiled_object_sha256=sha(obj), archive_sha256=sha(archive),
    bindings={n: hex(v) for n, v in bindings.items()}, virtual_entries=len(slots), owned_entries=owned,
    inherited_native_entries=native, original_bindings='fixed-collection-addresses', original_instructions_modified=False), indent=2) + '\n')
print(f'Built caihong Legacy backend on {BUILD}: {len(owned)} owned, {len(native)} native, {len(bindings)} bindings')
