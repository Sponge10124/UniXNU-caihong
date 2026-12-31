#!/usr/bin/env python3
"""Self-contained OPD2404 (SM8650) R5 board driver builder for iPadOS 27.0.1 (24A446, arm64e).

Compiles and PAC-verifies all closed-source IOKit subclass bindings against the 24A446 kernelcache:
- IOMobileFramebufferLegacy (DPU 10.0 + GOP fallback, legacy-display-24A446-v517.json, slot 241 setAPIPowerState)
- IOHIDDevice (Touch + Accel/Gyro/Mag/Compass/Fusion + Buttons, hid-device-24A446.json)
- AppleUSBXDCI & AppleUSBXHCI (QcomDwc3, usb-xdci-24A446.json + usb-xhci-24A446.json)
- IOAESAccelerator (NativeAES FairPlay UID0 + AES-ECB, 181 slots, software-aes-24A446.json)
Plus all OPD2404 R5 peripherals:
- Adreno 750 GPU probe (IOGLESMetalBundleName + DVFS)
- ADSP + PMIC GLINK Battery (ShengBattery)
- Audio (PadAudio + PadAw882xx + PadAudioReach + ShengGpr + DMA zero-bzero audit)
- Backlight, Sensors + FastRPC (+ sensor-registry.bin), CpuFreq + CaihongCpu + Thermal + Haptics
- Novatek NT36532 Touch + Pogo keyboard + Buttons
- WCN7850 Wi-Fi PCIe/SMMU + Software AWDL (WifiNet + PadWifiRuntime + XuanyuanWifiAwdl + CaihongWlanBoard)
- WCN7850 Bluetooth (QcaBluetooth + PadBluetooth + PadQupSerialVote + Services)
- Iris33 HW Video Decode + VtParavirt (QcomIris + 4 caihong patches + PadIrisVideoProbe)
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

_dev_env = os.environ.get("UNIXNU_DEVICE")
WORKSPACE = (
    Path(_dev_env).resolve().parents[1]
    if _dev_env and (Path(_dev_env).resolve().parents[1] / "drivers/opd2404-src").is_dir()
    else Path(__file__).resolve().parents[3]
)
ROOT = Path(os.environ.get("UNIXNU_TREE") or Path(__file__).resolve().parents[1]).resolve()
DEVICE = Path(_dev_env or (WORKSPACE / "board/device")).resolve()
SRC_R5 = WORKSPACE / "drivers/opd2404-src"
SUP = SRC_R5 / "support"
PAD_PKG = WORKSPACE / "upstream/breezeczz-caihong/package"
PAD_PATCHES = WORKSPACE / "upstream/breezeczz-caihong/patches"
KITS = ROOT / "kits/sheng"
OUT = ROOT / "build/native-legacy-display"
OUT.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "kits/XnuPrelink"))
from kernel_target import ARCH, IOS_VERSION, TRIPLE

BUILD = os.environ.get("UNIXNU_IPSW_BUILD") or "24A446"
assert ARCH == "arm64e" and BUILD == "24A446", (ARCH, IOS_VERSION, BUILD)

SCRIPTS_DIR = DEVICE / "scripts"
ABI_PATH = SCRIPTS_DIR / "legacy-display-24A446-v517.json"
abi = json.loads(ABI_PATH.read_text())
BASE = abi.get("base_slots", 168)
slide = int(abi["collection_slide"], 16)
slots = [(int(t, 16), int(d, 16)) for t, d in abi["slots"]]
D, R = abi["display"], abi["request"]
PURE_TARGET = int(abi["pure_target"], 16) if "pure_target" in abi else slots[214][0]


def find_fw(*candidates: str) -> Path:
    for rel in candidates:
        p = WORKSPACE / rel
        if p.exists():
            return p
    raise SystemExit(f"Missing required firmware input (checked: {', '.join(candidates)})")


def run(cmd, **kw):
    return subprocess.check_output([str(x) for x in cmd], timeout=300, **kw)


def require(v, why):
    if not v:
        raise SystemExit(why)


def sha(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def discriminator(name: str) -> int:
    mask = (1 << 64) - 1
    rotl = lambda x, b: ((x << b) | (x >> (64 - b))) & mask
    key = bytes([0xb5, 0xd4, 0xc9, 0xeb, 0x79, 0x10, 0x4a, 0x79, 0x6f, 0xec, 0x8b, 0x1b, 0x42, 0x87, 0x81, 0xd4])
    k0, k1 = struct.unpack("<2Q", key)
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
        m = struct.unpack_from("<Q", data, i)[0]
        v[3] ^= m; rounds(2); v[0] ^= m
    b = (len(data) << 56) & mask
    for i, c in enumerate(data[full:]):
        b |= c << (8 * i)
    v[3] ^= b; rounds(2); v[0] ^= b; v[2] ^= 0xff; rounds(4)
    return (v[0] ^ v[1] ^ v[2] ^ v[3]) % 0xffff + 1


def macho(data: bytes) -> dict:
    magic, cpu, _, _, count = struct.unpack_from("<5I", data)
    require(magic == 0xfeedfacf and cpu == 0x100000c, "arm64 Mach-O object")
    commands, segments, offset = [], [], 32
    for _ in range(count):
        command, size = struct.unpack_from("<2I", data, offset)
        commands.append((command, offset, size))
        if command == 0x19:
            nsects = struct.unpack_from("<I", data, offset + 64)[0]
            sections = []
            for i in range(nsects):
                at = offset + 72 + 80 * i
                va, length, fileoff = struct.unpack_from("<QQI", data, at + 32)
                sections.append({
                    "name": data[at : at + 16].rstrip(b"\0").decode(),
                    "va": va, "size": length, "fileoff": fileoff, "command_offset": at,
                })
            segments.append({"sections": sections})
        offset += size
    return {"commands": commands, "segments": segments}


def object_symbols(data: bytes) -> list:
    commands = macho(data)["commands"]
    st = next(p for c, p, _ in commands if c == 2)
    sy, count, strings, _ = struct.unpack_from("<4I", data, st + 8)
    found = []
    for i in range(count):
        ix, kind, _, _, va = struct.unpack_from("<IBBHQ", data, sy + i * 16)
        found.append((data[strings + ix : data.index(b"\0", strings + ix)].decode(), va, kind))
    return found


def object_vtable(data: bytes, found: list, name: str, count: int) -> list:
    va = next(v for n, v, _ in found if n == name)
    entries = {}
    for segment in macho(data)["segments"]:
        for sec in segment["sections"]:
            if sec["va"] <= va < sec["va"] + sec["size"]:
                ro, rc = struct.unpack_from("<2I", data, sec["command_offset"] + 56)
                for i in range(rc):
                    offset, bits = struct.unpack_from("<2I", data, ro + i * 8)
                    if bits >> 27 & 1 and bits >> 25 & 3 == 3 and bits >> 28 == 11:
                        entries[sec["va"] + offset] = (
                            found[bits & 0xffffff][0],
                            struct.unpack_from("<Q", data, sec["fileoff"] + offset)[0],
                        )
    return [entries.get(va + 16 + i * 8) for i in range(count)]


XNU_OBJ = ROOT / "build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837"
r_cpp = json.loads((XNU_OBJ / "iokit/DEVELOPMENT/IOPlatformExpert.cpo.json").read_text().strip().rstrip(","))
sdk = run(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"], text=True).strip()
llvm = Path(run(["brew", "--prefix", "llvm"], text=True).strip()) / "bin"


def compile_cpp(src: Path, dst: Path, extra=(), werror=False):
    cmd, args, i = [], r_cpp["arguments"], 0
    while i < len(args):
        value = args[i]
        if value == r_cpp["file"]:
            cmd.append(str(src))
        elif value == "-o":
            cmd += ["-o", str(dst)]
            i += 1
        elif value in ("-MF", "-MT", "-MJ"):
            i += 1
        elif value == "-Xclang" and i + 1 < len(args) and args[i + 1].startswith("-W"):
            i += 1
        elif not value.startswith("-W"):
            cmd.append(value)
        i += 1
    cmd += [
        "-Wall", "-Wextra",
        *(["-Werror"] if werror else []),
        "-Wno-unused-parameter", "-Wno-unnecessary-virtual-specifier", "-Wno-c99-designator",
        "-Wno-reorder-init-list", "-Wno-deprecated-enum-enum-conversion",
        "-I", str(ROOT / ".cache/xnu-work/osfmk"),
        *extra,
    ]
    res = subprocess.run(cmd, cwd=r_cpp["directory"], capture_output=True, text=True)
    if res.returncode:
        raise SystemExit(f"FAILED C++ {src}:\n{res.stdout}\n{res.stderr[-4000:]}")


def compile_c(src: Path, dst: Path, recipe="osfmk/DEVELOPMENT/startup.o.json", extra=(), werror=False):
    rc = json.loads((XNU_OBJ / recipe).read_text().strip().rstrip(","))
    cmd, args, i = [], rc["arguments"], 0
    while i < len(args):
        value = args[i]
        if value == rc["file"]:
            cmd.append(str(src))
        elif value in ("-o", "-MF", "-MT", "-MJ"):
            if value == "-o":
                cmd += ["-o", str(dst)]
            i += 1
        elif value == "-Xclang" and i + 1 < len(args) and args[i + 1].startswith("-W"):
            i += 1
        elif not value.startswith("-W"):
            cmd.append(value)
        i += 1
    cmd += [
        "-Wall", "-Wextra",
        *(["-Werror"] if werror else []),
        "-Wno-unused-parameter", "-mgeneral-regs-only",
        "-I", str(ROOT / ".cache/xnu-work/osfmk"), "-I", str(KITS),
        *extra,
    ]
    res = subprocess.run(cmd, cwd=rc["directory"], capture_output=True, text=True)
    if res.returncode:
        raise SystemExit(f"FAILED C {src}:\n{res.stdout}\n{res.stderr[-4000:]}")


def make_late(obj_path: Path, source_name: str, late_path: Path):
    run([
        llvm / "llvm-objcopy", "--remove-section=__DATA,__mod_init_func",
        f"--globalize-symbol=__GLOBAL__sub_I_{source_name}", obj_path, late_path,
    ])


def emit_stubs(prefix: str, bindings: dict, data_syms: set, out_dir: Path) -> list[Path]:
    text, addresses = ".text\n.p2align 2\n", ""
    for name, va in sorted(bindings.items()):
        if name in data_syms or name.endswith("10gMetaClassE") or name.startswith("__ZTV"):
            addresses += f".globl {name}\n.set {name}, {va:#x}\n"
        else:
            addresses += f".globl {name}.original\n.set {name}.original, {va:#x}\n"
            text += f".globl {name}\n{name}:\n bti c\n b {name}.original\n"
    (out_dir / f"{prefix}-bindings.S").write_text(text)
    (out_dir / f"{prefix}-addresses.S").write_text(addresses)
    objs = []
    for st in (f"{prefix}-bindings", f"{prefix}-addresses"):
        o = out_dir / f"{st}.o"
        run(["xcrun", "clang", "-target", TRIPLE, "-isysroot", sdk, "-c", out_dir / f"{st}.S", "-o", o])
        objs.append(o)
    return objs


# =============================================================================
# 1. IOMobileFramebufferLegacy (24A446, v517 ABI w/ slot 241 setAPIPowerState) + DPU 10.0 + GOP
# =============================================================================
PROTOTYPES = {
    "isMainDisplay": "bool isMainDisplay()",
    "getDotPitch": "IOReturn getDotPitch(uint32_t *)",
    "supportedFrameInfo": "IOReturn supportedFrameInfo(uint32_t,uint32_t *,char *,uint32_t *)=0",
    "getDisplayDimensions": "void getDisplayDimensions(uint32_t *,uint32_t *)",
    "startHardware": "bool startHardware()",
    "kickSwapQueue": "void kickSwapQueue()",
    "completeCurrentSwap": "void completeCurrentSwap()",
    "validateSwap": "bool validateSwap(const OriginalLegacySwapRequest *)",
    "getRefreshAttributes": "bool getRefreshAttributes(uint64_t *,bool)",
    "collectCompletionReports": "IOReturn collectCompletionReports(uint32_t,void *,uint32_t *,uint32_t)=0",
    "applyStateRequest": "int applyStateRequest(OriginalLegacyStateRequest *,bool)",
    "setAPIPowerState": "IOReturn setAPIPowerState(unsigned long,IOService *)",
    "cancelSwapsAfterTimeout": "bool cancelSwapsAfterTimeout()",
    "create_default_fb_surface": "void create_default_fb_surface()",
}
by_slot = {slot: name for name, slot in abi["methods"].items()}
pure = {i for i, (t, _) in enumerate(slots) if t == PURE_TARGET}
renames = []
for base, (name, suffix) in abi["names"].items():
    mangled = f"_ZN25IOMobileFramebufferLegacy{len(name)}{name}{suffix}"
    slot = abi["methods"].get(base) or int(base[len("opaque"):])
    require(discriminator(mangled) == slots[slot][1], f"Reviewed name {name} has diversity of slot {slot}")
    renames.append(f"#define {base} {name}\n")
leaves = " ".join(f"LEAF({i})" for i in abi["leaves"])

header = f"""// SPDX-License-Identifier: BSD-2-Clause-Patent
// Generated for iPadOS 27.0.1 (24A446) from {ABI_PATH.name}.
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
"""
for i in range(BASE, len(slots)):
    if i in by_slot:
        header += f" virtual {PROTOTYPES[by_slot[i]]};\n"
    elif i in pure:
        header += f" virtual __attribute__((noreturn)) void opaque{i}()=0;\n"
    else:
        header += f' virtual __attribute__((deprecated("Unclassified ABI: never call from source"))) void opaque{i}();\n'
header += f'}};\nstatic_assert(sizeof(IOMobileFramebufferLegacy)=={abi["instance_size"]},"Actual original instance extent");\n'
(OUT / "OriginalLegacyFramebufferABI.h").write_text(header)

# Generate PadDpuPanelData.h from firmware/pad-info/live.dtb
spec = importlib.util.spec_from_file_location("prep_dpu", WORKSPACE / "upstream/breezeczz-caihong/scripts/prepare_pad_dpu.py")
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
mod.FDT = find_fw("firmware/pad-info/live.dtb", "board/pad-info/live.dtb")
mod.generate(OUT / "PadDpuPanelData.h")
pd_txt = (OUT / "PadDpuPanelData.h").read_text()
if "padQdcmAvailable = false;" in pd_txt:
    pd_txt += """
static const uint8_t padQdcmDitherMatrix[16] = {};
static const uint16_t padQdcmStdIgcR[257] = {}, padQdcmStdIgcG[257] = {}, padQdcmStdIgcB[257] = {};
static const uint16_t padQdcmHdrIgcR[257] = {}, padQdcmHdrIgcG[257] = {}, padQdcmHdrIgcB[257] = {};
static const uint16_t padQdcmStdGamut[4913][3] = {}, padQdcmHdrGamut[4913][3] = {};
"""
    (OUT / "PadDpuPanelData.h").write_text(pd_txt)

view = OUT / "caihong"
view.mkdir(exist_ok=True)
shutil.copyfile(SRC_R5 / "PadDpuPanel.inc", view / "PadDpuPanel.inc")
shutil.copyfile(SRC_R5 / "PadDpuColor.inc", view / "PadDpuColor.inc")
fb = view / "NativeLegacyDisplay.cpp"
shutil.copyfile(SRC_R5 / "NativeLegacyDisplay.cpp", fb)
# R5 integration allows outlining in NativeLegacyDisplay.o (-Oz without -mno-outline)
compile_cpp(
    fb, OUT / "NativeLegacyDisplay.o",
    ("-I", str(view), "-I", str(OUT), "-I", str(ROOT / "drivers/GopFramebuffer"), "-I", str(PAD_PKG), "-Oz"),
)

raw = (OUT / "NativeLegacyDisplay.o").read_bytes()
symbols = object_symbols(raw)
compiled = object_vtable(raw, symbols, "__ZTV19NativeLegacyDisplay", len(slots))
require(all(compiled), f"Exact owned {len(slots)}-entry vtable")
for i, (name, word) in enumerate(compiled):
    require(
        word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == slots[i][1],
        f"Display slot {i} ({name}) PAC diversity {(word >> 32) & 0xffff:#x} != {slots[i][1]:#x}",
    )

family = range(*(int(x, 16) for x in abi["family_text"])) if "family_text" in abi else range(0xfffffe000a27c000, 0xfffffe000a29a000)
bindings = {name: int(va, 16) + slide for name, va in abi["bindings"].items()}
owned, native = [], []
for i, (name, _) in enumerate(compiled):
    if name.startswith(("__ZN19NativeLegacyDisplay", "__ZNK19NativeLegacyDisplay")):
        owned.append(i)
        if name == "__ZN19NativeLegacyDisplay13setPropertiesEP8OSObject":
            original = "__ZN25IOMobileFramebufferLegacy13setPropertiesEP8OSObject"
            require(i not in pure, "setProperties slot not pure")
            bindings[original] = slots[i][0] + slide
    elif "25IOMobileFramebufferLegacy" in name:
        require(i not in pure, f"No unresolved original abstract target at slot {i}")
        require(bindings.get(name, slots[i][0] + slide) == slots[i][0] + slide, "One original address per name")
        bindings[name] = slots[i][0] + slide
    else:
        require(i < BASE and slots[i][0] not in family, f"Slot {i} ({name}) inherited unchanged")
        native.append(i)
require(pure <= set(owned), f"Unimplemented pure slots: {sorted(pure - set(owned))}")
require(241 in owned and "padApiPowerState_561" in compiled[241][0], f"Slot 241 must override setAPIPowerState: {compiled[241]}")
undefined = {n for n, _, k in symbols if k == 1 and "IOMobileFramebufferLegacy" in n}
require(undefined <= set(bindings), "Unbound IOMFB imports: " + ", ".join(sorted(undefined - set(bindings))))

disp_stub_objs = emit_stubs("original", bindings, {"__ZN25IOMobileFramebufferLegacy10gMetaClassE", "__ZTV25IOMobileFramebufferLegacy"}, OUT)
disp_late = OUT / "NativeLegacyDisplay.late.o"
make_late(OUT / "NativeLegacyDisplay.o", "NativeLegacyDisplay.cpp", disp_late)
print(f"PASS LegacyDisplay 24A446: {len(slots)} PAC slots verified, {len(owned)} owned, {len(bindings)} bindings")

# LegacyDisplayProbe + Support + CaihongDisplaySupport + PadDpuPower + NativeGOPPresenter + KeyStore
compile_cpp(SRC_R5 / "LegacyDisplayProbe.cpp", OUT / "LegacyDisplayProbe.o", ("-I", str(ROOT / "scripts/fbconsole"), "-Oz"))

support = OUT / "LegacyDisplaySupport27.cpp"
support.write_text("""// SPDX-License-Identifier: BSD-2-Clause-Patent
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
""")
compile_cpp(support, OUT / "LegacyDisplaySupport27.o", ("-Oz",))
compile_cpp(SRC_R5 / "CaihongDisplaySupport.cpp", OUT / "CaihongDisplaySupport.o", ("-I", str(view), "-I", str(PAD_PKG), "-I", str(KITS), "-Oz"))
compile_cpp(PAD_PKG / "PadDpuPower.cpp", OUT / "PadDpuPower.o", ("-I", str(view), "-I", str(OUT), "-I", str(PAD_PKG), "-I", str(KITS), "-Oz"))

compile_cpp(KITS / "KeyStoreProbe.cpp", OUT / "KeyStoreProbe.o", ("-Oz",))
print(run([sys.executable, ROOT / "scripts/build-arm-driver.py", "NativeKeyStoreEvents"], text=True), end="")
keyevents = ROOT / "build/apple-key-store-state"
keyevents_late = keyevents / "NativeKeyStoreEvents.late.o"
make_late(keyevents / "NativeKeyStoreEvents.o", "NativeKeyStoreEvents.cpp", keyevents_late)

print(run([sys.executable, ROOT / "scripts/build-arm-driver.py", "NativeGOPPresenter"], text=True), end="")
gop = ROOT / "build/native-gop-presenter"
gop_late = gop / "NativeGOPPresenter.late.o"
make_late(gop / "NativeGOPPresenter.o", "NativeGOPPresenter.cpp", gop_late)

# =============================================================================
# 2. IOHIDDevice (24A446) + Touch + Pogo + Buttons
# =============================================================================
SRC_HID = OUT / "hid-src"
hid_inc = SRC_HID / "include"
for _sdir, _rel in (
    (ROOT / "refer/IOHIDFamily/IOHIDFamily", "IOKit/hid"),
    (ROOT / "refer/IOHIDFamily/IOHIDSystem/IOKit/hidsystem", "IOKit/hidsystem"),
):
    _dst = hid_inc / _rel
    _dst.mkdir(parents=True, exist_ok=True)
    for _p in sorted(_sdir.glob("*.h")):
        shutil.copyfile(_p, _dst / _p.name)
macos_sdk = Path(run(["xcrun", "--sdk", "macosx", "--show-sdk-path"], text=True).strip())
sdk_kernel = macos_sdk / "System/Library/Frameworks/Kernel.framework/Versions/A/Headers"

compile_cpp(
    SRC_R5 / "NativeHidInput.cpp", SRC_HID / "NativeHidInput.o",
    ("-DNATIVE_HID_SOURCE_API=1", "-I", str(hid_inc), "-idirafter", str(sdk_kernel), "-I", str(SRC_R5), "-Oz"),
)

hid_abi = json.loads((SCRIPTS_DIR / f"hid-device-{BUILD}.json").read_text())
hid_slots = [(int(t, 16), int(d, 16)) for t, d in hid_abi["slots"]]
hid_pure = {i for i, (t, _) in enumerate(hid_slots) if t == PURE_TARGET}
hid_bindings = {n: int(v, 16) + slide for n, v in hid_abi["bindings"].items()}
by_div = {}
for i, (_, d) in enumerate(hid_slots):
    by_div.setdefault(d, []).append(i)
hid_raw = (SRC_HID / "NativeHidInput.o").read_bytes()
hid_found = object_symbols(hid_raw)
vtables = [n for n, _, k in hid_found if n.startswith("__ZTV") and k != 1 and "9MetaClassE" not in n]
slot_of = {}
for vt_name in vtables:
    for i, entry in enumerate(object_vtable(hid_raw, hid_found, vt_name, len(hid_slots))):
        if entry and "11IOHIDDevice" in entry[0]:
            require(slot_of.setdefault(entry[0], i) == i, f"{entry[0]}: one slot")
for name in sorted({n for n, _, k in hid_found if k == 1 and "11IOHIDDevice" in n} - set(hid_bindings)):
    if name in slot_of:
        slot = slot_of[name]
    else:
        matches = by_div.get(discriminator(name[1:]), [])
        require(len(matches) == 1, f"{name}: one original IOHIDDevice slot")
        slot = matches[0]
    require(slot not in hid_pure, f"{name}: pure slot")
    hid_bindings[name] = hid_slots[slot][0] + slide
for vt_name in vtables:
    entries = object_vtable(hid_raw, hid_found, vt_name, len(hid_slots))
    require(all(entries), f"{vt_name}: {len(hid_slots)} entries")
    for i, (name, word) in enumerate(entries):
        require(
            word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == hid_slots[i][1],
            f"{vt_name} slot {i} ({name}) PAC diversity {(word >> 32) & 0xffff:#x} != {hid_slots[i][1]:#x}",
        )
hid_stub_objs = emit_stubs("hid", hid_bindings, {"__ZN11IOHIDDevice10gMetaClassE", "__ZTV11IOHIDDevice"}, OUT)
hid_late = OUT / "NativeHidInput.late.o"
make_late(SRC_HID / "NativeHidInput.o", "NativeHidInput.cpp", hid_late)
compile_cpp(SRC_R5 / "HidInputProbe.cpp", OUT / "HidInputProbe.o", ("-I", str(SRC_R5), "-Oz"))
compile_c(SRC_R5 / "CaihongDisplayStubs.c", OUT / "CaihongDisplayStubs.o", extra=("-DCAIHONG_BUTTONS", "-Oz"))
compile_cpp(SRC_R5 / "CaihongButtons.cpp", OUT / "CaihongButtons.o", ("-I", str(KITS), "-I", str(SUP), "-Oz"))
print(f"PASS IOHIDDevice 24A446: {len(hid_slots)} PAC slots verified across {len(vtables)} vtables")

fw_bin = find_fw("firmware/novatek/caihong_nt36532_csot.bin", "board/firmware/novatek/caihong_nt36532_csot.bin")
fw_bytes = fw_bin.read_bytes()
fw_c = OUT / "NvtFirmware.c"
fw_c.write_text(
    "/* caihong NT36532 CSOT touch firmware. */\n#include <stdint.h>\n"
    f"const uint32_t native_touch_firmware_size = {len(fw_bytes)};\n"
    f"const uint8_t native_touch_firmware[{len(fw_bytes)}] = {{"
    + ",".join(str(b) for b in fw_bytes) + "};\n"
)
touch_objects = []
for stem in ("GeniSpi", "NvtProtocol", "NvtTouchCore"):
    dst = OUT / f"{stem}.o"
    compile_c(KITS / f"{stem}.c", dst, extra=("-Oz",))
    touch_objects.append(dst)
compile_c(fw_c, OUT / "NvtFirmware.o")
touch_objects.append(OUT / "NvtFirmware.o")
compile_cpp(SRC_R5 / "TouchProbe.cpp", OUT / "TouchProbe.o", ("-I", str(SRC_R5), "-I", str(KITS), "-Oz"))
touch_objects.append(OUT / "TouchProbe.o")
compile_cpp(SRC_R5 / "CaiPogo.cpp", OUT / "CaiPogo.o", ("-I", str(KITS), "-I", str(PAD_PKG), "-Oz"))
touch_objects.append(OUT / "CaiPogo.o")

# =============================================================================
# 3. USB DWC3 (AppleUSBXDCI + AppleUSBXHCI)
# =============================================================================
USB = DEVICE / "drivers/QcomDwc3"
USB_OUT = OUT / "qcom-dwc3"
USB_OUT.mkdir(parents=True, exist_ok=True)
for stem in ("QcomRpmh", "GeniI2c"):
    compile_c(KITS / f"{stem}.c", USB_OUT / f"{stem}.o", extra=("-Oz",))

usb_abi = json.loads((SCRIPTS_DIR / f"usb-xdci-{BUILD}.json").read_text())
usb_slots = [(int(t, 16), int(d, 16)) for t, d in usb_abi["slots"]]
usb_methods = {int(k): v for k, v in usb_abi["methods"].items()}
usb_pure = {i for i, (t, _) in enumerate(usb_slots) if t == PURE_TARGET}
usb_names = (
    {int(k): v for k, v in usb_abi["macros"].items()}
    if "macros" in usb_abi
    else {
        179: "XDCI_KEEP_CONFIGURATIONS", 227: "XDCI_DESIRED_POWER", 267: "XDCI_TRANSPORT_ACTIVE",
        268: "XDCI_POWER_ON", 269: "XDCI_POWER_OFF", 270: "XDCI_PARAMETERS",
        275: "XDCI_CONTROLLER_RESET", 277: "XDCI_PERIODIC_USAGE", 278: "XDCI_PERIODIC_SET",
    }
)
usb_header = "// Generated from usb-xdci-24A446.json\n#pragma once\n#include <IOKit/IOService.h>\n"
for slot, macro in usb_names.items():
    usb_header += f"#define {macro} {usb_methods[slot]['name']}\n"
usb_header += f"""class AppleUSBXDCI : public IOService {{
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
"""
for i in range(usb_abi.get("base_slots", 168), len(usb_slots)):
    m = usb_methods[i]
    usb_header += f" virtual {m['returns']} {m['name']}({m['parameters']}){'=0' if i in usb_pure else ''};\n"
usb_header += f'}};\nstatic_assert(sizeof(AppleUSBXDCI)=={usb_abi["instance_size"]},"Original controller instance size");\n'
(USB_OUT / "OriginalUsbXdciABI.h").write_text(usb_header)

xhci_abi = json.loads((SCRIPTS_DIR / f"usb-xhci-{BUILD}.json").read_text())
xhci_slots = [(int(t, 16), int(d, 16)) for t, d in xhci_abi["slots"]]
xhci_methods = {int(k): v for k, v in xhci_abi["methods"].items()}
xhci_names = (
    {int(k): v for k, v in xhci_abi["macros"].items()}
    if "macros" in xhci_abi
    else {188: "XHCI_DESIRED_POWER", 315: "XHCI_READ64", 317: "XHCI_WRITE64"}
)
xhci_header = "// Generated from usb-xhci-24A446.json\n#pragma once\n#include <IOKit/IOService.h>\n"
for slot, macro in xhci_names.items():
    xhci_header += f"#define {macro} {xhci_methods[slot]['name']}\n"
xhci_header += f"""class AppleUSBXHCI : public IOService {{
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
"""
for i in range(xhci_abi.get("base_slots", 168), len(xhci_slots)):
    m = xhci_methods[i]
    xhci_header += f" virtual {m['returns']} {m['name']}({m['parameters']});\n"
xhci_header += f'}};\nstatic_assert(sizeof(AppleUSBXHCI)=={xhci_abi["instance_size"]},"Original controller instance size");\n'
(USB_OUT / "OriginalUsbXhciABI.h").write_text(xhci_header)

AWDL_BUILD = WORKSPACE / "build/ath12k-awdl-arm64e-ios27.0"
AWDL_INC = AWDL_BUILD / "opd2404/include"
AWDL_LIB = AWDL_BUILD / "nw_mainline_awdl.a"
require(AWDL_LIB.is_file(), f"Missing {AWDL_LIB}. Run `--stage awdl` before building the kernel.")
shutil.copyfile(AWDL_LIB, OUT / "nw_mainline_awdl.a")

usb_flags = ("-I", str(USB_OUT), "-I", str(USB), "-I", str(KITS))
radio_flags = (
    *usb_flags,
    "-I", str(ROOT / "kits/ArmSmmu4K"),
    "-I", str(SUP),
    "-I", str(SRC_R5),
    "-I", str(AWDL_INC),
    "-I", str(WORKSPACE / "drivers/ath12k-wifi-awdl/Ath12kWifi/include"),
    "-Oz",
)
compile_cpp(SRC_R5 / "QcomDwc3.cpp", USB_OUT / "QcomDwc3.o", radio_flags)
compile_cpp(KITS / "UsbProbe.cpp", USB_OUT / "UsbProbe.o", usb_flags)

usb_raw = (USB_OUT / "QcomDwc3.o").read_bytes()
usb_found = object_symbols(usb_raw)
usb_bindings = {n: int(v, 16) + slide for n, v in usb_abi["bindings"].items()}
usb_entries = object_vtable(usb_raw, usb_found, "__ZTV12QcomDwc3Xdci", len(usb_slots))
require(all(usb_entries), f"XDCI {len(usb_slots)} entries")
for i, (name, word) in enumerate(usb_entries):
    require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == usb_slots[i][1], f"XDCI slot {i}")
    if "12AppleUSBXDCI" in name:
        require(i not in usb_pure, f"XDCI slot {i} pure")
        usb_bindings[name] = usb_slots[i][0] + slide
usb_slot_by_div = {d: i for i, (_, d) in enumerate(usb_slots)}
for name in sorted({n for n, _, k in usb_found if k == 1 and "12AppleUSBXDCI" in n} - set(usb_bindings)):
    slot = usb_slot_by_div.get(discriminator(name[1:]))
    require(slot is not None and slot not in usb_pure, f"XDCI {name}")
    usb_bindings[name] = usb_slots[slot][0] + slide

xhci_bindings = {n: int(v, 16) + slide for n, v in xhci_abi["bindings"].items()}
xhci_entries = object_vtable(usb_raw, usb_found, "__ZTV12QcomDwc3Xhci", len(xhci_slots))
require(all(xhci_entries), f"XHCI {len(xhci_slots)} entries")
for i, (name, word) in enumerate(xhci_entries):
    require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == xhci_slots[i][1], f"XHCI slot {i}")
    if "12AppleUSBXHCI" in name:
        xhci_bindings[name] = xhci_slots[i][0] + slide
xhci_slot_by_div = {d: i for i, (_, d) in enumerate(xhci_slots)}
for name in sorted({n for n, _, k in usb_found if k == 1 and "12AppleUSBXHCI" in n} - set(xhci_bindings)):
    slot = xhci_slot_by_div.get(discriminator(name[1:]))
    require(slot is not None, f"XHCI {name}")
    xhci_bindings[name] = xhci_slots[slot][0] + slide
usb_bindings.update(xhci_bindings)
usb_stub_objs = emit_stubs("usb", usb_bindings, {"__ZN12AppleUSBXDCI10gMetaClassE", "__ZTV12AppleUSBXDCI", "__ZN12AppleUSBXHCI10gMetaClassE", "__ZTV12AppleUSBXHCI"}, USB_OUT)
usb_late = USB_OUT / "QcomDwc3.late.o"
make_late(USB_OUT / "QcomDwc3.o", "QcomDwc3.cpp", usb_late)
usb_objects = [USB_OUT / "QcomRpmh.o", USB_OUT / "GeniI2c.o", usb_late, *usb_stub_objs, USB_OUT / "UsbProbe.o"]
print(f"PASS USB XDCI ({len(usb_slots)}) + XHCI ({len(xhci_slots)}) 24A446: {len(usb_bindings)} bindings verified")

# =============================================================================
# 4. Adreno 750 GPU Probe + ADSP + Battery
# =============================================================================
gpu_probe_flags = (
    "-I", str(ROOT / "kits/Sm8550Platform"), "-I", str(KITS), "-I", str(KITS / "board473"),
    "-I", str(PAD_PKG), "-I", str(ROOT / "kits/ArmSmmu4K"), "-I", str(ROOT / "kits/AdrenoPM4"),
    "-I", str(ROOT / "kits/AdrenoFirmware"), "-DNATIVE_ADRENO_SQE_BYTES=0x30000", "-Oz",
)
compile_cpp(SRC_R5 / "CaihongGpuProbe.cpp", OUT / "CaihongGpuProbe.o", gpu_probe_flags)

batt = OUT / "batt"
batt.mkdir(exist_ok=True)
batt_objects = []
for stem in ("QcomMdt", "FatVolume", "QcomQrtr", "ShengQrtr", "QcomSmem", "QcomSmp2p",
             "QcomGlink", "QcomQmp", "ShengBattmgr", "ShengChargeAuth"):
    dst = batt / f"{stem}.o"
    compile_c(KITS / f"{stem}.c", dst, extra=("-DCAIHONG_BATTMGR", "-Oz"))
    batt_objects.append(dst)
compile_c(KITS / "AdspFirmware.c", batt / "AdspFirmware.o", "bsd/DEVELOPMENT/kern_exec.o.json", extra=("-DCAIHONG_ADSP", "-Oz"))
batt_objects.append(batt / "AdspFirmware.o")
for stem, src_p in (
    ("AdspProbe", SUP / "AdspProbe.cpp"),
    ("BatteryProbe", KITS / "BatteryProbe.cpp"),
    ("ShengBattery", SRC_R5 / "ShengBattery.cpp"),
):
    dst = batt / f"{stem}.o"
    compile_cpp(src_p, dst, ("-DCAIHONG_ADSP", "-DCAIHONG_WLAN_CATALOG", *radio_flags))
    if stem == "ShengBattery":
        late_b = batt / "ShengBattery.late.o"
        make_late(dst, "ShengBattery.cpp", late_b)
        dst = late_b
    batt_objects.append(dst)
print("PASS GPU Probe + ADSP + Battery compiled")

# =============================================================================
# 5. Wi-Fi PCIe/SMMU + Software AWDL + CPU / Thermal / Haptics
# =============================================================================
wifi_objects = []
compile_c(SUP / "CaihongPcieWlanLayout.c", OUT / "CaihongPcieWlanLayout.o", extra=radio_flags)
wifi_objects.append(OUT / "CaihongPcieWlanLayout.o")
compile_c(SRC_R5 / "CaihongThreads.c", OUT / "CaihongThreads.o", extra=radio_flags)
wifi_objects.append(OUT / "CaihongThreads.o")

for stem, src_p, extra_w in (
    ("CaihongWcnVrmCatalog", SUP / "CaihongWcnVrmCatalog.cpp", radio_flags),
    ("CaihongPcie", SUP / "CaihongPcie.cpp", radio_flags),
    ("CaihongWlanDmaPrepare", SRC_R5 / "CaihongWlanDmaPrepare.cpp", radio_flags),
    ("CaihongWlanDmaTrial", SUP / "CaihongWlanDmaTrial.cpp", radio_flags),
    ("PadWifiRuntime", SRC_R5 / "PadWifiRuntime.cpp", ("-DXY_AWDL_ENABLED=1", "-mno-outline", *radio_flags)),
    ("WifiNet", SRC_R5 / "WifiNet.cpp", ("-DXY_AWDL_ENABLED=1", "-mno-outline", *radio_flags)),
    ("XuanyuanWifiAwdl", SRC_R5 / "XuanyuanWifiAwdl.cpp", ("-DXY_AWDL_ENABLED=1", "-mno-outline", *radio_flags)),
    ("CaihongWlanBoard", SUP / "CaihongWlanBoard.cpp", radio_flags),
):
    dst = OUT / f"{stem}.o"
    compile_cpp(src_p, dst, extra_w)
    if stem == "WifiNet":
        late_w = OUT / "WifiNet.late.o"
        make_late(dst, "WifiNet.cpp", late_w)
        dst = late_w
    wifi_objects.append(dst)
require(b"__mod_init_func" not in (OUT / "XuanyuanWifiAwdl.o").read_bytes(), "XuanyuanWifiAwdl.o must not have __mod_init_func")

cpu_objects = []
cpu_flags = (*radio_flags, "-I", str(PAD_PKG), "-I", str(KITS), "-I", str(OUT))
for stem, src_p in (
    ("PadThermal", SRC_R5 / "PadThermal.cpp"),
    ("PadRpmhVote", PAD_PKG / "PadRpmhVote.cpp"),
    ("PadCpuFreq", SRC_R5 / "PadCpuFreq.cpp"),
    ("PadHaptics", PAD_PKG / "PadHaptics.cpp"),
    ("CaihongCpu", SRC_R5 / "CaihongCpu.cpp"),
):
    dst = OUT / f"{stem}.o"
    compile_cpp(src_p, dst, cpu_flags)
    cpu_objects.append(dst)
print("PASS Wi-Fi + AWDL + CPU/Thermal/Haptics compiled")

# =============================================================================
# 6. Bluetooth (QcaBluetooth + PadBluetooth + PadQupSerialVote + Services)
# =============================================================================
BT_OUT = OUT / "bluetooth"
BT_OUT.mkdir(exist_ok=True)
QBT = WORKSPACE / "upstream/QcaBluetooth"
BT_FW = find_fw("firmware/bluetooth", "board/radio-firmware/radio-firmware/bluetooth")
bt_fw_rows = []
for fw_name, prop_name in (("hmtbtfw20.tlv", "opd2404-bt-rampatch"), ("hmtnv20.bin", "opd2404-bt-nvm")):
    fw_blob = (BT_FW / fw_name).read_bytes()
    dg = ",".join(str(b) for b in hashlib.sha256(fw_blob).digest())
    bt_fw_rows.append(f'{{"qca/{fw_name}","{prop_name}",{len(fw_blob)},{{{dg}}}}},')
(BT_OUT / "PadBluetoothFirmware.inc").write_text("\n".join(bt_fw_rows) + "\n")

bt_c_flags = (
    "-I", str(QBT / "include"), "-I", str(QBT / "src"),
    "-I", str(QBT / "shim"), "-I", str(QBT / "out/linux"),
    "-Wno-sign-compare", "-Oz",
)
bt_objects = []
for src_p in (QBT / "src/qbt_core.c", QBT / "src/qbt_linux.c", SUP / "qbt_transport.c", SUP / "Services.c", QBT / "out/linux/btqca.c"):
    dst = BT_OUT / f"{src_p.stem}.o"
    compile_c(src_p, dst, recipe="bsd/DEVELOPMENT/kern_exec.o.json", extra=bt_c_flags)
    bt_objects.append(dst)
for src_p in (SRC_R5 / "PadBluetooth.cpp", PAD_PKG / "PadQupSerialVote.cpp"):
    dst = BT_OUT / f"{src_p.stem}.o"
    compile_cpp(src_p, dst, ("-I", str(QBT / "include"), "-I", str(QBT / "src"), "-I", str(BT_OUT), "-I", str(PAD_PKG), "-I", str(KITS), "-Oz"))
    bt_objects.append(dst)
print(f"PASS Bluetooth compiled ({len(bt_objects)} objects)")

# =============================================================================
# 7. BoardServices, Audio, Backlight, Sensors, FastRPC (+ sensor-registry.bin)
# =============================================================================
# Extract 152,846 B sensor-registry.bin for ADT /chosen/cai-sensor-registry
reg_txt = (PAD_PKG / "PadSensorsRegistryData.h").read_text()
r_start = reg_txt.index("static uint8_t kPadSensorRegBlob")
r_end = reg_txt.index("};", r_start) + 2
reg_blob = bytes(int(h, 16) for h in re.findall(r"0x([a-fA-F0-9]{2})", reg_txt[r_start:r_end]))
require(len(reg_blob) == 152846, f"Expected 152846 B sensor-registry.bin, got {len(reg_blob)}")
(OUT / "sensor-registry.bin").write_bytes(reg_blob)

svc_objects = []
pad_flags = ("-I", str(KITS), "-I", str(PAD_PKG), "-I", str(SRC_R5), "-Oz")
for stem, src_p in (
    ("ShengGpr", KITS / "ShengGpr.c"),
    ("PadAudioReach", PAD_PKG / "PadAudioReach.c"),
    ("PadAw882xx", SRC_R5 / "PadAw882xx.c"),
):
    if stem == "PadAudioReach":
        fixed = OUT / "PadAudioReach.c"
        fixed.write_text(src_p.read_text().replace("../sources/UniXNU-sheng/package/ShengGpr.h", "ShengGpr.h"))
        src_p = fixed
    dst = OUT / f"{stem}.o"
    compile_c(src_p, dst, extra=pad_flags)
    svc_objects.append(dst)

for stem in ("BoardServices", "PadBacklight", "PadBacklightService", "PadAudio", "PadAudioService", "PadSensors", "PadFastRpc"):
    dst = OUT / f"{stem}.o"
    compile_cpp(SRC_R5 / f"{stem}.cpp", dst, pad_flags)
    if stem.endswith("Service"):
        late_s = OUT / f"{stem}.late.o"
        make_late(dst, f"{stem}.cpp", late_s)
        dst = late_s
    svc_objects.append(dst)

# Machine-code audit on PadAudio.o: ZERO _bzero/_memset, ZERO dc zva on gAudio.bufferVa DMA!
dis = run(["xcrun", "objdump", "-dr", str(OUT / "PadAudio.o")], text=True)
cur_fn, fn_lines = "", {}
for line in dis.splitlines():
    if line.endswith(">:") and "<" in line:
        cur_fn = line[line.index("<") + 1 : line.rindex(">")]
        fn_lines[cur_fn] = []
    elif cur_fn:
        fn_lines[cur_fn].append(line)
checked_fns = []
for name, lines in fn_lines.items():
    if any(k in name for k in ("submitSpeakerPeriod", "submitDpPeriod", "submitHphPeriod", "cai_dma_zero")):
        checked_fns.append(name)
        blob = "\n".join(lines)
        require("_bzero" not in blob and "_memset" not in blob, f"Forbidden _bzero/_memset in {name}")
        require("zva" not in blob.lower(), f"Forbidden dc zva in {name}")
        if "submit" in name:
            require("cai_dma_zero" in blob, f"Missing cai_dma_zero in {name}")
require(len(checked_fns) == 4, f"Expected 4 audited PadAudio functions, got {checked_fns}")
print("PASS BoardServices + Audio (zero-bzero DMA verified) + Backlight + Sensors + FastRPC")

# =============================================================================
# 8. NativeAES (FairPlay UID0 + AES-ECB, 24A446 181-slot PAC vtable)
# =============================================================================
AES_OUT = OUT / "software-aes"
AES_OUT.mkdir(parents=True, exist_ok=True)
aes_abi = json.loads((SCRIPTS_DIR / f"software-aes-{BUILD}.json").read_text())
require(aes_abi["kernelcache_sha256"] == abi["kernelcache_sha256"], "AES fixture of 24A446")
require(int(aes_abi["instance_size"], 16) == 0x120, "IOAESAccelerator instance size 0x120")
aes_hdr = WORKSPACE / "upstream/UniXNU/drivers/SoftwareAES"
compile_cpp(SRC_R5 / "NativeAES.cpp", AES_OUT / "NativeAES.o", ("-DNATIVE_AES_DARWIN26=1", "-I", str(aes_hdr), "-Oz"))
aes_raw = (AES_OUT / "NativeAES.o").read_bytes()
aes_found = object_symbols(aes_raw)
aes_slots = [(int(t, 16), int(d, 16)) for t, d in aes_abi["slots"]]
aes_pure = int(aes_abi["pure_target"], 16)
aes_bindings = {n: int(val, 16) + slide for n, val in aes_abi["bindings"].items()}
aes_family = ("19IOCryptoAccelerator", "16IOAESAccelerator")
aes_own = ("__ZN9NativeAES", "__ZNK9NativeAES")
aes_entries = object_vtable(aes_raw, aes_found, "__ZTV9NativeAES", len(aes_slots) + 1)
require(all(aes_entries[: len(aes_slots)]) and not aes_entries[len(aes_slots)], f"NativeAES {len(aes_slots)} entries")
for i, (name, word) in enumerate(aes_entries[: len(aes_slots)]):
    require(word >> 63 and (word >> 48) & 1 and ((word >> 49) & 3) == 0 and ((word >> 32) & 0xffff) == aes_slots[i][1], f"NativeAES slot {i}")
    if not name.startswith(aes_own) and any(c in name for c in aes_family):
        require(aes_slots[i][0] != aes_pure, f"NativeAES slot {i} pure")
        aes_bindings[name] = aes_slots[i][0] + slide
aes_used = {n for n, _, k in aes_found if k == 1 and any(c in n for c in aes_family)}
require(not (aes_used - set(aes_bindings)), f"AES unresolved: {sorted(aes_used - set(aes_bindings))}")
aes_used |= {e[0] for e in aes_entries[: len(aes_slots)] if not e[0].startswith(aes_own) and any(c in e[0] for c in aes_family)}
aes_stub_objs = emit_stubs("aes", {k: aes_bindings[k] for k in aes_used}, set(), AES_OUT)
aes_late = AES_OUT / "NativeAES.late.o"
make_late(AES_OUT / "NativeAES.o", "NativeAES.cpp", aes_late)
compile_cpp(SRC_R5 / "SoftwareAesProbe.cpp", AES_OUT / "SoftwareAesProbe.o", ("-Oz",))
aes_objects = [aes_late, *aes_stub_objs, AES_OUT / "SoftwareAesProbe.o"]
print(f"PASS NativeAES 24A446: {len(aes_slots)} PAC slots verified, {len(aes_used)} bindings")

# =============================================================================
# 9. PadIris33 (QcomIris + 4 caihong patches + VtParavirt)
# =============================================================================
IRIS_DIR = OUT / "iris33-work"
IRIS_STAGE = IRIS_DIR / "qcom-iris-src"
IRIS_OBJ = OUT / "iris33"
IRIS_OBJ.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(SCRIPTS_DIR))
import gen_iris_inputs
gen_iris_inputs.generate(IRIS_DIR)

SHENG_IRIS = DEVICE / "drivers/QcomIris"
LINUX_IRIS = SHENG_IRIS / "tb710fu/linux-iris"
ARM_SMMU = ROOT / "kits/ArmSmmu4K"
if IRIS_STAGE.exists():
    shutil.rmtree(IRIS_STAGE)
for sub in ("include", "src", "kernel", "shim"):
    shutil.copytree(SHENG_IRIS / sub, IRIS_STAGE / sub)
for pn in ("caihong-hfi-queues.patch", "caihong-vpu33.patch", "caihong-codec-fixes.patch", "caihong-av1-decode.patch"):
    run(["patch", "--batch", "--fuzz=0", "-p1", "-i", PAD_PATCHES / "iris33" / pn], cwd=IRIS_STAGE)

# Move IrisMedia.cpp's 151 KiB static BSS to lazy IOMallocData to stay inside 24A446 __DATA budget
im_path = IRIS_STAGE / "kernel/IrisMedia.cpp"
im_src = im_path.read_text()
im_src = im_src.replace(
    "Media gTable[MaxSessions];\nuint32_t gNextId = 1;\nNote gRing[RingSize];",
    "Media *gTable = nullptr;\nuint32_t gNextId = 1;\nNote *gRing = nullptr;\n"
    "bool ensureStorage() {\n"
    "    if (!gTable) {\n"
    "        gTable = static_cast<Media *>(IOMallocData(sizeof(Media) * MaxSessions));\n"
    "        if (gTable) bzero(gTable, sizeof(Media) * MaxSessions);\n"
    "    }\n"
    "    if (!gRing) {\n"
    "        gRing = static_cast<Note *>(IOMallocData(sizeof(Note) * RingSize));\n"
    "        if (gRing) bzero(gRing, sizeof(Note) * RingSize);\n"
    "    }\n"
    "    return gTable && gRing;\n"
    "}",
    1,
).replace(
    "Media *find(uint32_t id) {\n    for (Media &m : gTable) if (m.used && m.id == id) return &m;",
    "Media *find(uint32_t id) {\n    if (!gTable) return nullptr;\n    for (unsigned _i = 0; _i < MaxSessions; ++_i) { Media &m = gTable[_i]; if (m.used && m.id == id) return &m; }",
    1,
).replace(
    "void note(const Note &n) {\n    if (gHead - gTail >= RingSize) {",
    "void note(const Note &n) {\n    if (!gRing) return;\n    if (gHead - gTail >= RingSize) {",
    1,
).replace(
    "    gSinkContext[device] = context;\n    const bool start = !gThreadStarted;",
    "    gSinkContext[device] = context;\n    const bool start = ensureStorage() && !gThreadStarted;",
    1,
).replace(
    "    IOLockLock(lock());\n    Media *m = nullptr;\n    for (Media &candidate : gTable) if (!candidate.used) { m = &candidate; break; }",
    "    IOLockLock(lock());\n    if (!ensureStorage()) { IOLockUnlock(lock()); return Enomem; }\n    Media *m = nullptr;\n    for (unsigned _i = 0; _i < MaxSessions; ++_i) if (!gTable[_i].used) { m = &gTable[_i]; break; }",
    1,
)
require("ensureStorage()" in im_src and "Media gTable[MaxSessions]" not in im_src, "IrisMedia BSS patch failed")
im_path.write_text(im_src)

# Rename static poll() in IrisVpu.c so it never shadows global BSD _poll in prelink symbol tables
vpu_c = IRIS_STAGE / "src/IrisVpu.c"
vpu_src = vpu_c.read_text()
require("static bool poll(" in vpu_src, "IrisVpu.c static poll anchor")
vpu_c.write_text(vpu_src.replace("static bool poll(", "static bool qcom_iris_vpu_poll(", 1).replace("poll(io,", "qcom_iris_vpu_poll(io,"))

iris_c_inc = (
    "-Oz", "-mno-outline",
    "-I", str(IRIS_STAGE / "include"), "-I", str(IRIS_STAGE / "src"), "-I", str(IRIS_STAGE / "shim"),
    "-I", str(LINUX_IRIS), "-I", str(PAD_PKG), "-I", str(PAD_PKG / "iris33"),
    "-I", str(KITS), "-I", str(IRIS_DIR), "-I", str(ARM_SMMU),
)
iris_cpp_inc = (
    "-Oz", "-mno-outline",
    "-I", str(IRIS_STAGE / "include"), "-I", str(IRIS_STAGE / "kernel"), "-I", str(IRIS_STAGE / "shim"),
    "-I", str(LINUX_IRIS), "-I", str(PAD_PKG), "-I", str(PAD_PKG / "iris33"),
    "-I", str(KITS), "-I", str(IRIS_DIR), "-I", str(ARM_SMMU),
)
iris_objects = []
for cf in sorted((IRIS_STAGE / "src").glob("*.c")) + [LINUX_IRIS / "iris_vpu_buffer.c", PAD_PKG / "iris33/PadIrisClock.c", PAD_PKG / "iris33/Sm8550AppsSmmu.c"]:
    co = IRIS_OBJ / f"{cf.stem}.o"
    compile_c(cf, co, recipe="osfmk/DEVELOPMENT/startup.o.json", extra=iris_c_inc)
    iris_objects.append(co)
fw_o = IRIS_OBJ / "PadIrisFirmware.o"
compile_c(PAD_PKG / "PadIrisFirmware.c", fw_o, recipe="bsd/DEVELOPMENT/kern_exec.o.json", extra=iris_c_inc)
iris_objects.append(fw_o)

for cppf in (SRC_R5 / "PadIrisVideoProbe.cpp", IRIS_STAGE / "kernel/IrisMedia.cpp", IRIS_STAGE / "kernel/VtHost.cpp", IRIS_STAGE / "kernel/VtParavirt.cpp"):
    cppo = IRIS_OBJ / f"{cppf.stem}.o"
    compile_cpp(cppf, cppo, iris_cpp_inc)
    if cppf.name == "VtParavirt.cpp":
        vlate = IRIS_OBJ / "VtParavirt.late.o"
        make_late(cppo, "VtParavirt.cpp", vlate)
        iris_objects.append(vlate)
    else:
        iris_objects.append(cppo)
print(f"PASS PadIris33 + VtParavirt compiled ({len(iris_objects)} objects)")

# =============================================================================
# 10. Archive all 89 objects into libNativeLegacyDisplay.late.a
# =============================================================================
all_objs = [
    disp_late, *disp_stub_objs,
    OUT / "LegacyDisplayProbe.o", OUT / "LegacyDisplaySupport27.o",
    gop_late, OUT / "KeyStoreProbe.o", keyevents_late,
    hid_late, *hid_stub_objs, OUT / "HidInputProbe.o",
    OUT / "CaihongDisplayStubs.o", OUT / "CaihongButtons.o", OUT / "CaihongGpuProbe.o",
    *touch_objects, *usb_objects, *batt_objects,
    *wifi_objects, *cpu_objects, *bt_objects, *svc_objects,
    OUT / "PadDpuPower.o", OUT / "CaihongDisplaySupport.o",
    *aes_objects, *iris_objects,
]
archive = OUT / "libNativeLegacyDisplay.late.a"
archive.unlink(missing_ok=True)
run(["xcrun", "ar", "rcs", archive, *all_objs])
(OUT / "build-report.json").write_text(
    json.dumps(
        {
            "archive_sha256": sha(archive),
            "kernelcache_sha256": abi["kernelcache_sha256"],
            "build": BUILD,
            "objects": len(all_objs),
            "sensor_registry_sha256": sha(OUT / "sensor-registry.bin"),
        },
        indent=2,
    )
    + "\n"
)
print(f"SUCCESS: Built {archive} ({len(all_objs)} objects, {archive.stat().st_size:,} B)")
