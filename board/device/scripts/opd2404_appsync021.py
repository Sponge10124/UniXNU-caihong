#!/usr/bin/env python3
"""Stage 22G100 XNU 11417 AppSync kernel hooks into an isolated build work directory.

Never mutates the shared .cache/xnu-work tree. Mirrors the verified v520/xnu-12377
AppSync strategy:
  1. kern_trustcache.c: make trust_cache_rt_storage writable and include appsync_trust.inc
     (dynamic engineering trust-cache registration for /var/.../*.app/* when appsync=1).
  2. ubc_subr.c: call appsync_trust_user_code() in ubc_cs_blob_add() before AMFI query.
  3. kern_exec.c:
     - clear load_result.platform_binary for appsync_is_user_code() before runtime
       mitigations so sideloaded apps run as ordinary third-party apps (no platform
       hardened-IPC EXC_GUARD).
     - union-mount /private/var/ngpu/appsync/{lib,libexec,helper,coreservices} in
       native_gpu_addon_prepare() and publish appsync_mount_stages[4] / status[4].
"""
from pathlib import Path
import shutil


def stage_trustcache021(src: Path, dest: Path, inc_src: Path) -> None:
    text = src.read_text()
    ro_decl = 'SECURITY_READ_ONLY_LATE(TrustCacheRuntime_t) trust_cache_rt_storage;'
    ro_repl = (
        '/* Not read only: AMFI links a module loaded after lockdown '
        '(appsync_trust_user_code) into a list head stored here. */\n'
        'TrustCacheRuntime_t trust_cache_rt_storage;'
    )
    assert text.count(ro_decl) == 1, 'trust_cache_rt_storage anchor mismatch'
    text = text.replace(ro_decl, ro_repl, 1)

    end_anchor = '#endif /* CONFIG_SPTM */\n\nkern_return_t\ncheck_trust_cache_runtime_for_uuid('
    end_repl = (
        '#endif /* CONFIG_SPTM */\n\n'
        'extern kern_return_t appsync_trust_user_code(const char *path, const uint8_t cdhash[20], uint8_t hash_type);\n'
        'extern bool appsync_is_user_code(const char *path);\n'
        '#include "appsync_trust.inc"\n\n'
        'kern_return_t\ncheck_trust_cache_runtime_for_uuid('
    )
    assert text.count(end_anchor) == 1, 'check_trust_cache_runtime_for_uuid anchor mismatch'
    text = text.replace(end_anchor, end_repl, 1)

    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(inc_src, dest.parent / 'appsync_trust.inc')
    dest.write_text(text)


def stage_ubc_subr021(src: Path, dest: Path) -> None:
    text = src.read_text()
    inc_anchor = '#include <sys/ubc_internal.h>\n'
    inc_repl = (
        '#include <sys/ubc_internal.h>\n'
        '#include <pexpert/pexpert.h>\n'
        'extern kern_return_t appsync_trust_user_code(const char *path, const uint8_t cdhash[20], uint8_t hash_type);\n'
    )
    assert text.count(inc_anchor) == 1, 'ubc_internal.h anchor mismatch'
    text = text.replace(inc_anchor, inc_repl, 1)

    blob_anchor = (
        '\ttmp_blob.csb_ro_addr = blob_ro;\n'
        '\ttmp_blob.csb_vnode = vp;\n\n'
        '\t/* AMFI needs to see the current blob state at the RO address */'
    )
    blob_repl = (
        '\ttmp_blob.csb_ro_addr = blob_ro;\n'
        '\ttmp_blob.csb_vnode = vp;\n\n'
        '\t/* Register installed or staged user code before AMFI queries the cache.\n'
        '\t * cs_blob_init_validated has checked the signature structure and computed\n'
        '\t * this CDHash. VM still verifies executable page hashes when they fault. */\n'
        '\tuint32_t appsync_enabled = 0;\n'
        '\tPE_parse_boot_argn("appsync", &appsync_enabled, sizeof(appsync_enabled));\n'
        '\tif (appsync_enabled == 1) {\n'
        '\t\tint path_length = MAXPATHLEN;\n'
        '\t\tchar *path = kalloc_data(MAXPATHLEN, Z_WAITOK);\n'
        '\t\tif (!path) { error = ENOMEM; goto out; }\n'
        '\t\terrno_t path_error = vn_getpath(vp, path, &path_length);\n'
        '\t\tkern_return_t trusted = path_error ? KERN_FAILURE :\n'
        '\t\t    appsync_trust_user_code(path, tmp_blob.csb_cdhash, cs_hash_type(tmp_blob.csb_hashtype));\n'
        '\t\tkfree_data(path, MAXPATHLEN);\n'
        '\t\tif (!path_error && trusted != KERN_SUCCESS) { error = EACCES; goto out; }\n'
        '\t}\n\n'
        '\t/* AMFI needs to see the current blob state at the RO address */'
    )
    assert text.count(blob_anchor) == 1, 'ubc_cs_blob_add anchor mismatch'
    text = text.replace(blob_anchor, blob_repl, 1)

    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_text(text)


def patch_kern_exec_text021(text: str) -> str:
    decl_anchor = '#include <sys/codesign.h>\n'
    decl_repl = (
        '#include <sys/codesign.h>\n'
        'extern bool appsync_is_user_code(const char *path);\n'
        'volatile int appsync_mount_stages[4], appsync_mount_status[4];\n'
    )
    assert text.count(decl_anchor) == 1, 'kern_exec codesign.h anchor mismatch'
    text = text.replace(decl_anchor, decl_repl, 1)

    mit_anchor = (
        '\t/*\n'
        '\t * Setup runtime mitigations.\n'
        '\t */\n'
        '\tif ((error = exec_setup_runtime_mitigations(imgp, &load_result, current_task(), new_task, map, p)) != 0) {'
    )
    mit_repl = (
        '\t/*\n'
        '\t * An appsync-trusted third-party app is in the engineering trust cache\n'
        '\t * only so its ad-hoc signature validates; clear platform_binary before\n'
        '\t * runtime mitigations and task setup so it runs as an ordinary user app.\n'
        '\t */\n'
        '\tif (load_result.platform_binary) {\n'
        '\t\tuint32_t appsync_enabled = 0;\n'
        '\t\tPE_parse_boot_argn("appsync", &appsync_enabled, sizeof(appsync_enabled));\n'
        '\t\tif (appsync_enabled == 1 && imgp->ip_vp != NULL) {\n'
        '\t\t\tint as_path_len = MAXPATHLEN;\n'
        '\t\t\tchar *as_path = kalloc_data(MAXPATHLEN, Z_WAITOK);\n'
        '\t\t\tif (as_path != NULL) {\n'
        '\t\t\t\tif (vn_getpath(imgp->ip_vp, as_path, &as_path_len) == 0 &&\n'
        '\t\t\t\t    appsync_is_user_code(as_path)) {\n'
        '\t\t\t\t\tload_result.platform_binary = FALSE;\n'
        '\t\t\t\t}\n'
        '\t\t\t\tkfree_data(as_path, MAXPATHLEN);\n'
        '\t\t\t}\n'
        '\t\t}\n'
        '\t}\n\n'
        + mit_anchor
    )
    assert text.count(mit_anchor) == 1, 'kern_exec exec_setup_runtime_mitigations anchor mismatch'
    text = text.replace(mit_anchor, mit_repl, 1)

    mount_anchor = (
        '\tnative_cryptex_os_view(p, scratch);\n'
        '\tnative_gestalt_cache_drop(p, scratch);\n'
        '\tnative_ls_store_drop(p, scratch);'
    )
    mount_repl = (
        '\t/* AppSync uses owner-signed copies at the original service paths. Mount\n'
        '\t * the adapter first so a missing library cannot hide a system executable. */\n'
        '\tuint32_t appsync_enabled = 0;\n'
        '\tPE_parse_boot_argn("appsync", &appsync_enabled, sizeof(appsync_enabled));\n'
        '\tif (appsync_enabled == 1) {\n'
        '\t\tstatic const char as_lib_source[] = "/private/var/ngpu/appsync/lib", as_lib_point[] = "/usr/lib";\n'
        '\t\tnative_gpu_addon_mount(p, scratch, 0x600, as_lib_source, sizeof(as_lib_source),\n'
        '\t\t    as_lib_point, sizeof(as_lib_point), "/usr/lib/dyld", "/usr/lib/UniXNUAppSync.dylib",\n'
        '\t\t    &appsync_mount_stages[0], &appsync_mount_status[0]);\n'
        '\t\tif (appsync_mount_stages[0] == 5 && !appsync_mount_status[0]) {\n'
        '\t\t\tstatic const char as_exec_source[] = "/private/var/ngpu/appsync/libexec", as_exec_point[] = "/usr/libexec";\n'
        '\t\t\tstatic const char as_helper_source[] = "/private/var/ngpu/appsync/helper";\n'
        '\t\t\tstatic const char as_helper_point[] = "/System/Library/PrivateFrameworks/MobileInstallation.framework/XPCServices/"\n'
        '\t\t\t    "com.apple.MobileInstallationHelperService.xpc";\n'
        '\t\t\tstatic const char as_sb_source[] = "/private/var/ngpu/appsync/coreservices";\n'
        '\t\t\tstatic const char as_sb_point[] = "/System/Library/CoreServices";\n'
        '\t\t\tnative_gpu_addon_mount(p, scratch, 0x600, as_exec_source, sizeof(as_exec_source),\n'
        '\t\t\t    as_exec_point, sizeof(as_exec_point), "/usr/libexec/launchd_cache_loader", "/usr/libexec/unixnu-appinst",\n'
        '\t\t\t    &appsync_mount_stages[1], &appsync_mount_status[1]);\n'
        '\t\t\tnative_gpu_addon_mount(p, scratch, 0x600, as_helper_source, sizeof(as_helper_source),\n'
        '\t\t\t    as_helper_point, sizeof(as_helper_point),\n'
        '\t\t\t    "/System/Library/PrivateFrameworks/MobileInstallation.framework/XPCServices/"\n'
        '\t\t\t    "com.apple.MobileInstallationHelperService.xpc/Info.plist",\n'
        '\t\t\t    "/System/Library/PrivateFrameworks/MobileInstallation.framework/XPCServices/"\n'
        '\t\t\t    "com.apple.MobileInstallationHelperService.xpc/UniXNUAppSync.runtime",\n'
        '\t\t\t    &appsync_mount_stages[2], &appsync_mount_status[2]);\n'
        '\t\t\tnative_gpu_addon_mount(p, scratch, 0x600, as_sb_source, sizeof(as_sb_source),\n'
        '\t\t\t    as_sb_point, sizeof(as_sb_point), "/System/Library/CoreServices/SystemVersion.plist",\n'
        '\t\t\t    "/System/Library/CoreServices/SpringBoard.app/UniXNUAppSync.runtime",\n'
        '\t\t\t    &appsync_mount_stages[3], &appsync_mount_status[3]);\n'
        '\t\t\tprintf("[appsync-runtime] installd=%d/%d helper=%d/%d SpringBoard=%d/%d\\n",\n'
        '\t\t\t    appsync_mount_stages[1], appsync_mount_status[1],\n'
        '\t\t\t    appsync_mount_stages[2], appsync_mount_status[2],\n'
        '\t\t\t    appsync_mount_stages[3], appsync_mount_status[3]);\n'
        '\t\t}\n'
        '\t\tprintf("[appsync-runtime] library=%d/%d\\n", appsync_mount_stages[0], appsync_mount_status[0]);\n'
        '\t}\n'
        + mount_anchor
    )
    assert text.count(mount_anchor) == 1, 'kern_exec native_gpu_addon_prepare anchor mismatch'
    return text.replace(mount_anchor, mount_repl, 1)
