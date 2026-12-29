"""Compile the board's Iris33 transport for the 22G100 kernel."""
from pathlib import Path
import hashlib
import os
import shutil
import subprocess


def _stage_tiles036(text):
    """Adapt only the staged tiled HEIF encoder. Keep decode and video inputs unchanged."""
    def replace_once(before, after):
        nonlocal text
        if text.count(before) != 1:
            raise ValueError("036 Iris tile source mismatch: " + before[:52])
        text = text.replace(before, after, 1)

    replace_once('#include "OpdTiles017.h"', '''#ifndef OPD_RUNTIME_036
#define OPD_RUNTIME_036 1
#endif
#include "OpdTiles017.h"''')
    replace_once('struct SurfaceView {', 'struct SurfaceView {\n    bool tileInput036 = false;')
    replace_once('view.size && (view.planes == 2 || rgbSingle);',
                 '''view.size && (view.planes == 2 || rgbSingle ||
            (view.tileInput036 && opdtiles::mono036(view)));
        if (view.tileInput036 && view.planes != 2) {
            static uint32_t samples036[2];
            const unsigned count = __atomic_add_fetch(&samples036[good ? 1 : 0], 1u, __ATOMIC_RELAXED);
            if (count <= 4u || !(count & 127u))
                IOLog("vt-poster036: fmt=%08x planes=%u mono=%u n=%u\\n",
                      view.format, view.planes, unsigned(opdtiles::mono036(view)), count);
        }''')
    start = text.index("int queueEncodeFrame(Session *")
    end = text.index("    bool forceKey = tile != nullptr;", start)
    original = text[start:end]
    if original.count("    SurfaceView view;") != 1:
        raise ValueError("036 Iris queue view mismatch")
    replace_once(original, original.replace("    SurfaceView view;",
        "    SurfaceView view;\n    view.tileInput036 = tile != nullptr;") +
        """#if OPD_RUNTIME_036
    if (tile && !opdtiles::window036(view)) return -12905;
#endif
""")
    return text


def build_iris(out, device, ref, kits, compile_c, compile_cpp, llvm):
    # Keep the shared decoder sources pristine. Apply the same-board HFI and
    # encoder patches only in this build. Never apply them to other devices.
    source = device / "drivers/QcomIris"
    stage = out / "iris33"
    if stage.exists():
        shutil.rmtree(stage)
    for sub in ("include", "kernel", "src", "shim", "tests"):
        shutil.copytree(source / sub, stage / sub)
    for name in ("hfi-queues", "vpu33", "codec-fixes", "av1-decode", "encoder-v2"):
        patch = ref.parent / "patches/iris33" / ("caihong-" + name + ".patch")
        subprocess.run(["patch","--batch","-s","-F","0","-p1","-i",patch], cwd=stage, check=True)
    subprocess.run(["patch","--batch","-s","-F","0","-p1","-i",source/"opd2404-22G100.patch"],
                   cwd=stage, check=True)
    fw = device.parent / "pad-info/vpu33_4v.mbn"
    assert hashlib.sha256(fw.read_bytes()).hexdigest() == "bfedc3257f5e4ebbfd656f3baa0c8b170415e735fdfc540cdd191889aa924e4e"
    assert "constexpr bool VtEncoder = true;" in (stage/"kernel/VtHost.cpp").read_text()
    probe = (ref/"PadIrisVideoProbe.cpp").read_text()
    start = probe.index("IOLock *padPlatformLock(PadPlatformResource")
    end = probe.index("\n}",start) + 2
    probe = probe[:start] + "// BoardServices owns the shared platform locks." + probe[end:]
    probe = probe.replace("int vt_paravirt_attach(void) __attribute__((weak_import));","int vt_paravirt_attach(void);")
    probe = probe.replace("if (enabled && startPlatform() && vt_paravirt_attach) {","if (enabled && startPlatform()) {")
    (stage/"PadIrisVideoProbe.cpp").write_text(probe)
    if os.environ.get("OPD_IRIS_ORDERED_INIT") == "1":
        shutil.copyfile(source/"OpdIrisStartup.h",stage/"OpdIrisStartup.h")
        subprocess.run(["patch","--batch","-s","-F","0","-p1","-i",source/"opd2404-22G100-startup.patch"],
                       cwd=stage, check=True)
        if os.environ.get("OPD_SERVICES_009") == "1":
            subprocess.run(["patch","--batch","-s","-F","0","-p1","-i",source/"opd2404-22G100-pages.patch"],
                           cwd=stage, check=True)
            if os.environ.get("OPD_IRIS_ROOT_012") == "1":
                subprocess.run(["patch","--batch","-s","-F","0","-p1","-i",source/"opd2404-22G100-root.patch"],
                               cwd=stage, check=True)
                if os.environ.get("OPD_IRIS_CALLBACKS_013") == "1":
                    subprocess.run(["patch","--batch","-s","-F","0","-p1","-i",source/"opd2404-22G100-callbacks.patch"],
                                   cwd=stage, check=True)
    if os.environ.get("OPD_IRIS_015") == "1":
        if not all(os.environ.get(flag) == "1" for flag in
                   ("OPD_IRIS_ORDERED_INIT", "OPD_SERVICES_009", "OPD_IRIS_ROOT_012", "OPD_IRIS_CALLBACKS_013")):
            raise ValueError("015 root diagnostics require the 014 Iris baseline")
        subprocess.run(["patch","--batch","-s","-F","0","-p1","-i",source/"opd2404-22G100-015-root.patch"],
                       cwd=stage, check=True)
    smmu = kits.parent / "ArmSmmu4K"
    if os.environ.get("OPD_IRIS_016") == "1":
        if os.environ.get("OPD_IRIS_015") != "1":
            raise ValueError("016 Iris requires the 015 root checks")
        # build-adreno750-kits.py supplies the kernel's shared ArmSmmu4K
        # implementation. Its live result includes four extra size_t fields.
        # Use its actual headers for both C and C++ users, including updates.
        smmu = device / "package/board473"
        if not all((smmu / ("ArmSmmu4KLive." + suffix)).is_file() for suffix in ("c", "h")):
            raise FileNotFoundError("Missing board473 live SMMU implementation")
        subprocess.run(["patch","--batch","-s","-F","0","-p1","-i",source/"opd2404-22G100-016-abi.patch"],
                       cwd=stage, check=True)
    if os.environ.get("OPD_IRIS_017") == "1":
        if os.environ.get("OPD_IRIS_016") != "1":
            raise ValueError("017 tile sessions require the 016 board473 Iris ABI")
        shutil.copyfile(source/"OpdTiles017.h", stage/"kernel/OpdTiles017.h")
        subprocess.run(["patch","--batch","-s","-F","0","-p1","-i",source/"opd2404-22G100-017-tiles.patch"],
                       cwd=stage, check=True)
    vpu = stage/"src/IrisVpu.c"
    vpu.write_text(vpu.read_text().replace("static bool poll(", "static bool iris_vpu_poll(").replace("poll(io,","iris_vpu_poll(io,"))
    # The 45 KiB completion ring lives as long as the service. Acquire it
    # before publication, with an explicit failure path and no smaller queue.
    m = stage / "kernel/IrisMedia.cpp"
    data = m.read_text()
    assert data.count("Note gRing[RingSize];")==1
    data = data.replace("Note gRing[RingSize];","Note *gRing;")
    data += """
extern "C" bool cai_iris_prepare_notes() {
    if (!gRing) gRing = static_cast<Note *>(IOMallocZero(sizeof(Note)*RingSize));
    return gRing != nullptr;
}
"""
    m.write_text(data)
    pv = stage / "kernel/VtParavirt.cpp"
    data = pv.read_text()
    start = "int vt_paravirt_attach(void) {"
    assert data.count(start)==1
    data = data.replace(start, 'extern "C" bool cai_iris_prepare_notes();\n' + start + "\n    if (!cai_iris_prepare_notes()) return -1;")
    if os.environ.get("OPD_RUNTIME_033") == "1":
        # Fix kernel UAF race: clientClose() detached & freed host without holding
        # `lock`, racing with externalMethod(3) -> vt_host_message(host, ...).
        close_old = (
            "    void *closingHost = host;\n"
            "    host = nullptr;\n"
            "    vt_host_client_close(closingHost);"
        )
        close_new = (
            "    void *closingHost = nullptr;\n"
            "    if (lock) {\n"
            "        IOLockLock(lock);\n"
            "        closingHost = host;\n"
            "        host = nullptr;\n"
            "        IOLockUnlock(lock);\n"
            "    } else {\n"
            "        closingHost = host;\n"
            "        host = nullptr;\n"
            "    }\n"
            "    vt_host_client_close(closingHost);"
        )
        assert data.count(close_old) == 1, "VtParavirt clientClose anchor mismatch"
        data = data.replace(close_old, close_new, 1)
        seq_old = "const uint32_t seq = vt_paravirt_messages;"
        seq_new = "const uint32_t seq = __atomic_fetch_add(&vt_paravirt_messages, 1u, __ATOMIC_RELAXED);"
        if data.count(seq_old) == 1:
            data = data.replace(seq_old, seq_new, 1)
            data = data.replace("    vt_paravirt_messages = seq + 1;\n", "", 1)
        # Fix kernel UAF in VtHost decoder workerMain(): wakeup must precede unlock
        # so teardown() cannot IOLockFree(s->lock) + delete s before IOLockWakeup().
        vh = stage / "kernel/VtHost.cpp"
        vdata = vh.read_text()
        wake_old = (
            "    s->workerRunning = false;\n"
            "    IOLockUnlock(s->lock);\n"
            "    IOLockWakeup(s->lock, &s->workerRunning, false);"
        )
        wake_new = (
            "    s->workerRunning = false;\n"
            "    IOLockWakeup(s->lock, &s->workerRunning, false);\n"
            "    IOLockUnlock(s->lock);"
        )
        assert vdata.count(wake_old) == 1, "VtHost workerMain wakeup anchor mismatch"
        vh.write_text(vdata.replace(wake_old, wake_new, 1))
    if os.environ.get("OPD_RUNTIME_036") == "1":
        vh = stage / "kernel/VtHost.cpp"
        vh.write_text(_stage_tiles036(vh.read_text()))
    pv.write_text(data)
    common = tuple(opt for path in (stage/"include",stage/"src",stage/"kernel",stage/"shim",
                   source/"linux-iris",ref,ref/"iris33",device/"package",kits,smmu)
                   for opt in ("-I",str(path))) + ("-Oz","-mno-outline")
    objs = []
    for src in sorted((stage/"src").glob("*.c")) + [source/"linux-iris/iris_vpu_buffer.c",
                  ref/"iris33/PadIrisClock.c",ref/"iris33/Sm8550AppsSmmu.c", ref/"PadIrisFirmware.c"]:
        dst = stage / (src.stem+".o")
        recipe = "bsd/DEVELOPMENT/kern_exec.o.json" if src.name=="PadIrisFirmware.c" else "osfmk/DEVELOPMENT/startup.o.json"
        compile_c(src,dst,recipe=recipe,extra=common,werror=False)
        objs.append(dst)
    for src in [stage/"PadIrisVideoProbe.cpp",stage/"kernel/IrisMedia.cpp",stage/"kernel/VtHost.cpp",stage/"kernel/VtParavirt.cpp"]:
        dst = stage / (src.stem+".o")
        compile_cpp(src,dst,common,werror=False)
        if src.name == "VtParavirt.cpp":
            late = dst.with_suffix(".late.o")
            subprocess.run([llvm/"llvm-objcopy","--remove-section=__DATA,__mod_init_func",
                            "--globalize-symbol=__GLOBAL__sub_I_VtParavirt.cpp",dst,late],check=True)
            dst = late
        objs.append(dst)
    print(f"PASS OPD2404 Iris33 and VideoToolbox, {len(objs)} objects")
    return objs
