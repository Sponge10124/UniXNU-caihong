#!/usr/bin/env python3
"""Portable cross-machine builder for OPD2404 NativeAdrenoMetal.bundle on iPadOS 27.0.1 (24A446, R5).

Zero hardcoded user paths — resolves all sources relative to this script.
Supports:
  --arch arm64e|arm64          (default: arm64e)
  --ios-version 27.0           (default: 27.0)
  --rust-toolchain <name>      (optional, e.g. 1.98.0 or nightly; auto-detects if omitted)
  --pass-diag                  (enable bounded GPU pass timestamps for backboardd diagnostics)
  --rebuild-rust               (force Rust staticlib rebuild)
  --clean                      (clean build/metal before compiling)

Included OPD2404 / Adreno 750 R5 fixes baked into metal/NativeMetal-fuxi:
  - A750 CP_PROTECT skip (ib_writer.cpp) & simple sysmem linear pass path (emitter.cpp, -DOPD2404_SIMPLE_SYSMEM=1)
  - Pure-GPU portrait rotation, 2-plane YCbCr CSC, and HEIF photo wallpaper fallback
  - QuartzCore triple-buffered pacing & plain-RT UBWC auto layout
  - R5 ObjC exception boundary (SettingsScope.m) for Settings routes & CADisplay queries
  - Cross-process read-only shared AIR shader cache
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse
import hashlib
import json
import os
import plistlib
import re
import shutil
import subprocess as sp
import sys

METAL_DIR = Path(__file__).resolve().parent
ROOT = METAL_DIR.parent
DRV = METAL_DIR / "NativeMetal-fuxi"
MESA_SRC = METAL_DIR / "mesa-prebuilt/mesa"
MESA_BUILD = METAL_DIR / "mesa-prebuilt/build"
V497_METAL = METAL_DIR / "v497-ir3-pac"
PAC_TOOL = V497_METAL / "pac"

MESA_COMPILER_LIBS = [
    "src/freedreno/ir3/libfreedreno_ir3.a",
    "src/freedreno/isa/libir3encode.a",
    "src/freedreno/isa/libir3decode.a",
    "src/freedreno/common/libfreedreno_common.a",
    "src/freedreno/fdl/libfreedreno_layout.a",
    "src/compiler/nir/libnir.a",
    "src/compiler/isaspec/libisaspec.a",
    "src/compiler/libcompiler.a",
    "src/util/libmesa_util.a",
    "src/c11/impl/libmesa_util_c11.a",
    "src/util/libmesa_util_simd.a",
    "src/util/blake3/libblake3.a",
]


def find_llvm_bin() -> Path:
    for cand in (
        os.environ.get("LLVM_BIN"),
        "/opt/homebrew/opt/llvm/bin",
        "/usr/local/opt/llvm/bin",
    ):
        if cand and (Path(cand) / "llvm-ar").is_file():
            return Path(cand)
    brew = shutil.which("brew")
    if brew:
        prefix = sp.check_output([brew, "--prefix", "llvm"], text=True).strip()
        p = Path(prefix) / "bin"
        if (p / "llvm-ar").is_file():
            return p
    raise SystemExit("ERROR: Homebrew LLVM not found. Install with: brew install llvm (or set LLVM_BIN)")


def find_cargo() -> str:
    for cand in (
        shutil.which("cargo"),
        str(Path.home() / ".cargo/bin/cargo"),
        "/opt/homebrew/opt/rustup/bin/cargo",
        "/usr/local/opt/rustup/bin/cargo",
    ):
        if cand and Path(cand).is_file():
            return cand
    raise SystemExit("ERROR: cargo not found. Install rustup from https://rustup.rs")


def detect_rust_toolchain(requested: str | None) -> list[str]:
    if requested:
        return [f"+{requested}"]
    rustup = shutil.which("rustup") or str(Path.home() / ".cargo/bin/rustup")
    if rustup and Path(rustup).is_file():
        out = sp.check_output([rustup, "toolchain", "list"], text=True)
        for preferred in ("1.98.0", "nightly"):
            for line in out.splitlines():
                tc = line.split()[0]
                if tc.startswith(preferred):
                    return [f"+{tc}"]
    return []


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def machine_auth(llvm: Path, obj_path: Path, env: dict) -> dict:
    dis = sp.check_output(
        [str(llvm / "llvm-objdump"), "-d", "--no-show-raw-insn", "--no-leading-addr", str(obj_path)],
        text=True,
        env=env,
    )
    counts = dict.fromkeys("blraaz blraa braaz braa retab ret blr xpaci".split(), 0)
    for line in dis.splitlines():
        fields = line.split(None, 1)
        if fields and fields[0] in counts:
            counts[fields[0]] += 1
    return counts


def cdhash_of(path: Path) -> str:
    out = sp.check_output(["codesign", "-dvvvv", str(path)], stderr=sp.STDOUT, text=True)
    m = re.search(r"^CDHash=([0-9a-f]{40})$", out, re.M)
    assert m, f"No CDHash for {path}"
    assert "Page size=4096" in out, f"Expected 4096-byte CodeDirectory pages for {path}"
    return m.group(1)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--arch", choices=("arm64e", "arm64"), default="arm64e")
    ap.add_argument("--ios-version", default="27.0", help="Target iOS deployment version (default: 27.0)")
    ap.add_argument("--rust-toolchain", default=None, help="Optional rustup toolchain (e.g. 1.98.0 or nightly)")
    ap.add_argument("--pass-diag", action="store_true", help="Enable bounded backboardd GPU pass timestamp diagnostics")
    ap.add_argument("--rebuild-rust", action="store_true")
    ap.add_argument("--build-dir", type=Path, help="Isolated build and output directory")
    ap.add_argument("--clean", action="store_true")
    args = ap.parse_args()

    llvm = find_llvm_bin()
    clang = sp.check_output(["xcrun", "-f", "clang"], text=True).strip()
    clangxx = sp.check_output(["xcrun", "-f", "clang++"], text=True).strip()
    sdk = sp.check_output(["xcrun", "--sdk", "iphoneos", "--show-sdk-path"], text=True).strip()

    build = ROOT / "build" / f"metal-{args.arch}-ios{args.ios_version}"
    if args.build_dir:
        if args.clean:
            ap.error("Do not clean a custom build directory")
        build = args.build_dir.resolve()
    if args.clean and build.exists():
        shutil.rmtree(build)
    out = build / "out"
    out.mkdir(parents=True, exist_ok=True)

    triple = f"{args.arch}-apple-ios{args.ios_version}"
    rust_target = "arm64e-apple-ios" if args.arch == "arm64e" else "aarch64-apple-ios"
    env = dict(
        os.environ,
        SDKROOT=sdk,
        PAD_METAL_SDK=sdk,
        PAD_METAL_BIN=str(Path(clang).parent),
        PAD_METAL_LLVM=str(llvm),
    )

    print(f"=== Building NativeAdrenoMetal.bundle ({triple}, R5) ===", flush=True)
    print(f"  SDK  : {sdk}", flush=True)
    print(f"  LLVM : {llvm}", flush=True)
    print(f"  OUT  : {out}", flush=True)

    sample_mesa_lib = MESA_BUILD / MESA_COMPILER_LIBS[0]
    assert sample_mesa_lib.is_file(), f"Missing Mesa lib: {sample_mesa_lib}"

    # 1. Build Rust staticlib (with LLVM IR PAC auth pass when arm64e)
    rust_lib = out / ("rust-auth.a" if args.arch == "arm64e" else "rust-arm64.a")
    meta_path = out / "rust-meta.json"
    rust_src_h = hashlib.sha256()
    for rp in sorted((DRV / "rust").rglob("*")):
        if rp.is_file() and rp.suffix in (".rs", ".toml", ".h"):
            rust_src_h.update(str(rp.relative_to(DRV)).encode())
            rust_src_h.update(rp.read_bytes())
    rust_src_sha = rust_src_h.hexdigest()
    if rust_lib.is_file() and meta_path.is_file() and not args.rebuild_rust:
        meta = json.loads(meta_path.read_text())
        if sha(rust_lib.read_bytes()) == meta.get("archive_sha256") and meta.get("src_sha256") == rust_src_sha:
            print(f"[1/4] Reused {rust_lib.name} ({rust_lib.stat().st_size:,} B)", flush=True)
        else:
            args.rebuild_rust = True
    else:
        args.rebuild_rust = True

    if args.rebuild_rust:
        cargo = find_cargo()
        tc = detect_rust_toolchain(args.rust_toolchain)
        target_dir = build / "rust-target"
        manifest = DRV / "rust/native-metal-v2-ffi/Cargo.toml"
        rust_env = dict(
            env,
            CARGO_NET_OFFLINE="true",
            IPHONEOS_DEPLOYMENT_TARGET=args.ios_version,
            RUSTC_BOOTSTRAP="1",
            **{
                f"CC_{rust_target.replace('-', '_')}": clang,
                f"CXX_{rust_target.replace('-', '_')}": clangxx,
                f"AR_{rust_target.replace('-', '_')}": str(llvm / "llvm-ar"),
                f"CFLAGS_{rust_target.replace('-', '_')}": f"-target {triple} -isysroot {sdk}",
            },
        )
        print(f"[1/4] Building Rust native-metal-v2-ffi ({rust_target}, toolchain={tc or 'default'})...", flush=True)
        cargo_cmd = [
            cargo, *tc, "-Z", "build-std=std,panic_unwind", "rustc", "--release",
            "--manifest-path", str(manifest),
            "--target", rust_target,
            "--target-dir", str(target_dir),
            "--lib",
        ]
        if args.arch == "arm64e":
            cargo_cmd += ["--", "--emit=llvm-bc", "-Csave-temps"]
        sp.run(cargo_cmd, check=True, env=rust_env)

        release = target_dir / rust_target / "release"
        raw_archive = release / "libnative_metal_v2_ffi.a"
        assert raw_archive.is_file(), f"Missing {raw_archive}"

        if args.arch == "arm64e":
            assert PAC_TOOL.is_file(), f"Missing arm64e PAC tool: {PAC_TOOL}"
            print("  Running arm64e LLVM IR PAC auth + llc on Rust members...", flush=True)
            ir_work = build / "rust-ir"
            if ir_work.exists():
                shutil.rmtree(ir_work)
            ir_work.mkdir(parents=True)
            names = sp.check_output([str(llvm / "llvm-ar"), "t", str(raw_archive)], text=True).splitlines()

            def auth_member(pair):
                idx, name = pair
                bc = release / "deps" / Path(name).with_suffix(".bc")
                if not bc.is_file():
                    raw = ir_work / f"{idx}.raw.o"
                    raw.write_bytes(sp.check_output([str(llvm / "llvm-ar"), "p", str(raw_archive), name]))
                    bc = ir_work / f"{idx}.bc"
                    sp.run(
                        [str(llvm / "llvm-objcopy"), "--dump-section", f"__LLVM,__bitcode={bc}",
                         str(raw), str(ir_work / f"{idx}.stripped.o")],
                        check=True,
                    )
                auth_bc = ir_work / f"{idx}.auth.bc"
                obj = ir_work / f"{idx}.o"
                counts = sp.check_output([str(PAC_TOOL), str(bc), str(auth_bc)], text=True)
                assert re.fullmatch(r"Signed function addresses (\d+), authenticated indirect calls (\d+)\n", counts), counts
                sp.run([str(llvm / "llc"), "-O=2", "-filetype=obj", "-relocation-model=pic", str(auth_bc), "-o", str(obj)], check=True)
                return obj

            with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
                objs = list(pool.map(auth_member, enumerate(names)))
            rust_lib.unlink(missing_ok=True)
            sp.run([str(llvm / "llvm-ar"), "rcsD", str(rust_lib), *[str(o) for o in objs]], check=True)
        else:
            shutil.copy2(raw_archive, rust_lib)

        meta_path.write_text(json.dumps(dict(
            arch=args.arch,
            ios_version=args.ios_version,
            archive_sha256=sha(rust_lib.read_bytes()),
            src_sha256=rust_src_sha,
        ), indent=2) + "\n")
        print(f"  {rust_lib.name} ready ({rust_lib.stat().st_size:,} B)", flush=True)

    # 2. Compile C++ pm4-a740, air-to-nir, ObjC++ NativeAdrenoMetalV2.mm, and R5 SettingsScope.m
    base_flags = [
        clangxx, "-target", triple, "-isysroot", sdk,
        "-std=c++20", "-O2", "-DNDEBUG=1", "-fstack-protector-strong",
        "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-missing-field-initializers",
    ]
    pm4_dir = DRV / "cpp/pm4-a740"
    air_dir = DRV / "cpp/air-to-nir"
    air_mesa_flags = [
        "-DNM_AIR_HAS_MESA=1", "-DHAVE_FUNC_ATTRIBUTE_PACKED=1",
        "-DUTIL_ARCH_LITTLE_ENDIAN=1", "-DUTIL_ARCH_BIG_ENDIAN=0",
        "-DHAVE_PTHREAD=1", "-DHAVE_TIMESPEC_GET=1", "-DHAVE_STRUCT_TIMESPEC=1",
        "-Dnir_intrinsic_load_global_ir3=nir_intrinsic_load_global_offset",
        "-Dnir_intrinsic_store_global_ir3=nir_intrinsic_store_global_offset",
        "-D_nir_load_global_ir3_indices=_nir_load_global_offset_indices",
        "-D_nir_store_global_ir3_indices=_nir_store_global_offset_indices",
        "-D_nir_build_load_global_ir3=_nir_build_load_global_offset",
        "-D_nir_build_store_global_ir3=_nir_build_store_global_offset",
        "-Wno-deprecated-declarations", "-Wno-c99-designator",
        "-Wno-nested-anon-types", "-Wno-gnu-anonymous-struct",
        "-I", str(air_dir / "include"), "-I", str(air_dir / "src"),
        "-isystem", str(MESA_SRC / "include"), "-isystem", str(MESA_SRC / "src"),
        "-isystem", str(MESA_SRC / "src/compiler"), "-isystem", str(MESA_SRC / "src/compiler/nir"),
        "-isystem", str(MESA_SRC / "src/freedreno"), "-isystem", str(MESA_SRC / "src/freedreno/common"),
        "-isystem", str(MESA_SRC / "src/freedreno/ir3"),
        "-isystem", str(MESA_BUILD / "src"), "-isystem", str(MESA_BUILD / "src/compiler"),
        "-isystem", str(MESA_BUILD / "src/compiler/nir"),
        "-isystem", str(MESA_BUILD / "src/freedreno/ir3"),
        "-isystem", str(MESA_BUILD / "src/freedreno/isa"),
    ]

    jobs = []
    pm4_objs, air_objs = [], []
    (build / "obj/pm4").mkdir(parents=True, exist_ok=True)
    (build / "obj/air").mkdir(parents=True, exist_ok=True)

    for name in ("descriptors_a740.cpp", "emitter.cpp", "gmem_a740.cpp", "ib_writer.cpp", "sysmem_3d.cpp", "ubwc_a740.cpp"):
        obj = build / "obj/pm4" / f"{Path(name).stem}.o"
        pm4_objs.append(obj)
        extra_pm4 = ["-DOPD2404_SIMPLE_SYSMEM=1"] if name == "emitter.cpp" else []
        jobs.append((base_flags + [
            "-O3", *extra_pm4, "-I", str(DRV / "schema/include"), "-I", str(pm4_dir / "include"),
            "-isystem", str(pm4_dir / "third_party/mesa-registers/generated"),
            "-c", str(pm4_dir / "src" / name), "-o", str(obj),
        ], name))

    for name in ("mtlb_parser.cpp", "bitcode_reader.cpp", "air_metadata.cpp", "air_to_nir.cpp", "ir3_pipeline.cpp", "air_to_nir_cabi.cpp", "air_cache.cpp"):
        obj = build / "obj/air" / f"{Path(name).stem}.o"
        air_objs.append(obj)
        jobs.append((base_flags + air_mesa_flags + ["-c", str(air_dir / "src" / name), "-o", str(obj)], name))

    plugin_o = out / "Plugin.o"
    jobs.append(([
        clangxx, "-target", triple, "-isysroot", sdk,
        "-std=c++20", "-O2", "-DNDEBUG=1",
        f"-DOPD2404_PASS_DIAG={int(args.pass_diag)}",
        "-DOPD2404_SIMPLE_SYSMEM=1",
        "-fno-exceptions", "-fno-objc-exceptions", "-fobjc-arc", "-fstack-protector-strong",
        "-DNM_V2_HAS_AIR_COMPILER=1", "-DNM_V2_HAS_AIR_CACHE=1",
        "-Wno-deprecated-declarations", "-Wno-unused-parameter", "-Wno-missing-field-initializers",
        "-I", str(DRV / "schema/include"), "-I", str(DRV / "cpp/pm4-a740/include"),
        "-I", str(DRV / "cpp/air-to-nir/include"), "-I", str(DRV / "objc/NativeAdrenoMetalV2"),
        "-c", str(DRV / "objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm"), "-o", str(plugin_o),
    ], "NativeAdrenoMetalV2.mm"))

    scope_o = out / "SettingsScope.o"
    scope_src = DRV / "objc/NativeAdrenoMetalV2/SettingsScope.m"
    assert scope_src.is_file(), f"Missing R5 SettingsScope.m: {scope_src}"
    jobs.append(([
        clang, "-target", triple, "-isysroot", sdk,
        "-O2", "-fobjc-arc", "-fobjc-exceptions", "-fobjc-arc-exceptions",
        "-fstack-protector-strong", "-Wall", "-Wextra", "-Werror",
        "-c", str(scope_src), "-o", str(scope_o),
    ], "SettingsScope.m"))

    print(f"[2/4] Compiling {len(jobs)} C++/ObjC/ObjC++ units in parallel...", flush=True)
    def _run(job):
        cmd, label = job
        sp.run(cmd, env=env, check=True)
        print(f"  compiled {label}", flush=True)

    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        list(pool.map(_run, jobs))

    print("[3/4] Archiving libpm4_a740.a and libair_to_nir.a...", flush=True)
    pm4_lib = out / "libpm4_a740.a"
    air_lib = out / "libair_to_nir.a"
    pm4_lib.unlink(missing_ok=True)
    air_lib.unlink(missing_ok=True)
    sp.run([str(llvm / "llvm-ar"), "rcsD", str(pm4_lib), *[str(o) for o in pm4_objs]], check=True)
    sp.run([str(llvm / "llvm-ar"), "rcsD", str(air_lib), *[str(o) for o in air_objs]], check=True)

    # 4. Link, audit, strip, sign NativeAdrenoMetal.bundle
    print("[4/4] Linking, auditing, stripping, and ad-hoc signing NativeAdrenoMetal.bundle...", flush=True)
    ir3_objs = [V497_METAL / n for n in ("ir3.c.o", "ir3_ra.c.o", "ir3_shader.c.o")]
    mesa_libs = [MESA_BUILD / rel for rel in MESA_COMPILER_LIBS]
    raw_exe = out / "NativeAdrenoMetal.raw"
    linkmap = out / "NativeAdrenoMetal.map"
    link_cmd = [
        clangxx, "-target", triple, "-isysroot", sdk,
        "-bundle", "-Wl,-dead_strip", f"-Wl,-map,{linkmap}",
        str(plugin_o), str(scope_o), *[str(o) for o in ir3_objs],
        str(rust_lib), str(pm4_lib), str(air_lib), *[str(m) for m in mesa_libs],
        "-lobjc", "-lz", "-lm",
    ]
    for fw in ("Foundation", "CoreFoundation", "Metal", "IOSurface", "IOKit", "QuartzCore"):
        link_cmd.extend(["-framework", fw])
    sp.run(link_cmd + ["-o", str(raw_exe)], check=True, env=env)

    version = sp.check_output(["xcrun", "vtool", "-show-build", str(raw_exe)], text=True)
    assert re.search(r"platform\s+IOS\b", version), version

    bundle = out / "NativeAdrenoMetal.bundle"
    if bundle.exists():
        shutil.rmtree(bundle)
    bundle.mkdir(parents=True)
    exe = bundle / "NativeAdrenoMetal"
    shutil.copy2(raw_exe, exe)
    sp.run(["xcrun", "strip", "-x", str(exe)], check=True)
    info_plist = {
        "CFBundleExecutable": "NativeAdrenoMetal",
        "CFBundleIdentifier": "org.blu-sharky.NativeAdrenoMetal",
        "CFBundlePackageType": "BNDL",
        "CFBundleShortVersionString": "3",
        "CFBundleVersion": "3",
        "MinimumOSVersion": args.ios_version,
        "NSPrincipalClass": "NativeAdrenoMetalDevice",
    }
    (bundle / "Info.plist").write_bytes(plistlib.dumps(info_plist))

    pac_stats = machine_auth(llvm, exe, env) if args.arch == "arm64e" else {}
    if args.arch == "arm64e":
        assert pac_stats["blraaz"] > 0 and pac_stats["retab"] > 0 and pac_stats["blr"] == 0 and pac_stats["xpaci"] == 0, pac_stats

    build_meta = {
        "arch": args.arch,
        "ios_version": args.ios_version,
        "simple_sysmem": True,
        "pass_diag": args.pass_diag,
        "pac": pac_stats,
        "rust": {"auth_archive_sha256": sha(rust_lib.read_bytes())},
        "pm4_archive_sha256": sha(pm4_lib.read_bytes()),
        "air_archive_sha256": sha(air_lib.read_bytes()),
    }
    (bundle / "gpu-build.json").write_text(json.dumps(build_meta, indent=2) + "\n")

    sp.run([
        "codesign", "--force", "--sign", "-", "--timestamp=none",
        "--pagesize", "4096", "--identifier", "org.blu-sharky.NativeAdrenoMetal",
        str(bundle),
    ], check=True)
    sp.run(["codesign", "--verify", "--strict", str(bundle)], check=True)

    cdh = cdhash_of(bundle)
    build_meta.update(plugin_cdhash=cdh, plugin_sha256=sha(exe.read_bytes()), plugin_bytes=exe.stat().st_size)
    (out / "bundle-summary.json").write_text(json.dumps(build_meta, indent=2) + "\n")
    print(f"PASS bundle: {bundle}")
    print(f"  CDHash={cdh} ({exe.stat().st_size:,} B) PAC={pac_stats}")


if __name__ == "__main__":
    main()
