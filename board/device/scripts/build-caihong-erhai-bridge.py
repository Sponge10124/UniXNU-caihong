#!/usr/bin/env python3
"""Rebuild the Caihong iPadOS Metal frontend with the Erhai shared-memory policy."""
from pathlib import Path
import subprocess
import sys
import tempfile

from importlib.machinery import SourceFileLoader
from importlib.util import module_from_spec, spec_from_loader

helper = Path(__file__).with_name('build-caihong-erhai-turnip.py')
spec = spec_from_loader('erhai_turnip', SourceFileLoader('erhai_turnip', str(helper)))
build = module_from_spec(spec)
spec.loader.exec_module(build)
tree = build.TREE
patch = build.DEVICE / 'package/erhai-turnip/caihong-shared-memory.patch'
source = tree / '.cache/gpu-reference/metal2vulkan'
scripts = tree / 'scripts'
plugin_source = tree / 'drivers/AdrenoMetal/NativeAdrenoMetalPlugin.mm'
output = build.WORK / 'plugin-v4'

def replace_once(text, before, after):
    if text.count(before) != 1:
        raise SystemExit(f'Expected one source match for {before}')
    return text.replace(before, after)

bridge_script = (scripts / 'build-adreno-metal-bridge.py').read_text()
bridge_script = replace_once(bridge_script, '\n\n\ndef git_tree', f'\nPATCHES.append(Path({str(patch)!r}))\n\n\ndef git_tree')
bridge_script = replace_once(bridge_script, "out = ROOT / 'build/adreno-metal-bridge'", f'out = Path({str(build.WORK / "bridge-v2")!r})')
plugin_script = (scripts / 'build-adreno-metal-plugin.py').read_text()
plugin_script = replace_once(plugin_script, "bundle = OUT / 'NativeAdrenoMetal.bundle'", f'OUT = Path({str(output)!r})\nbundle = OUT / "NativeAdrenoMetal.bundle"')
turnip = build.BUILD / 'src/freedreno/vulkan/libvulkan_freedreno.dylib'
plugin_script = replace_once(plugin_script, 'turnip_profile = TURNIP.parents[3]', f'TURNIP = Path({str(turnip)!r})\nturnip_profile = TURNIP.parents[3]')
plugin_script = replace_once(plugin_script, "    (ROOT / 'build/turnip-smoke/TurnipReplay.h').unlink(missing_ok=True)", '    pass')
original = plugin_source.read_text()
with tempfile.NamedTemporaryFile(mode='w', dir=scripts, suffix='.py') as bridge:
    bridge.write(bridge_script)
    bridge.flush()
    plugin_script = replace_once(plugin_script, "ROOT / 'scripts/build-adreno-metal-bridge.py'", f'Path({bridge.name!r})')
    plugin_script = plugin_script.replace("ROOT / 'build/adreno-metal-bridge'", f'Path({str(build.WORK / "bridge-v2")!r})')
    with tempfile.NamedTemporaryFile(mode='w', dir=scripts, suffix='.py') as plugin:
        plugin.write(plugin_script)
        plugin.flush()
        modified = replace_once(original, '            snprintf(text, sizeof text, "PUB no device: %.40s", nmb_last_error());', """            const char *error = nmb_last_error();
            os_log_error(OS_LOG_DEFAULT, "NativeAdrenoMetal device refusal: %{public}s", error);
            const char prefix[] = "no bundled Vulkan device meets the runtime contract: ";
            const bool aggregate = strncmp(error, prefix, sizeof(prefix) - 1) == 0;
            const char *reason = aggregate ? error + sizeof(prefix) - 1 : error;
            if (!*reason)
                reason = aggregate ? "Vulkan enumerated zero physical devices" : "no error text";
            snprintf(text, sizeof text, "%.48s", reason);
            streamText7(*gpu, text);
            const size_t n = strlen(reason);
            snprintf(text, sizeof text, "v4 %.45s", n > 48 ? reason + 48 : "see r1");""")
        plugin_source.write_text(modified)
        try:
            subprocess.run([sys.executable, plugin.name, '--target', 'ios27', '--no-replay', '--reuse-bridge'], check=True)
        finally:
            plugin_source.write_text(original)
            if subprocess.run(['git', '-C', source, 'apply', '--reverse', '--check', patch]).returncode == 0:
                subprocess.run(['git', '-C', source, 'apply', '--reverse', patch], check=True)
build.package((build.WORK / 'patches.sha256').read_text(), output / 'NativeAdrenoMetal.bundle',
              build.DEVICE / 'out/erhai-turnip-v4-bundle', replace_turnip=False)
