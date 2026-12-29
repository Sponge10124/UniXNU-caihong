#!/usr/bin/env python3
"""Check the 028 filename prefilter and privacy of failed lookup telemetry."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
from unittest.mock import patch
from opd2404_poster019 import stage_lookup019

STUB = '''char native_lookup_log[160][112];
error = copyinstr(
assert((resolve_flags & RESOLVE_CHECKED) && (resolve_prefix_len == 0));
error = mac_vnode_check_lookup_preflight
if ((error = lookup(ndp))) {
    goto error_out;
}
'''
PRE = r'''
#include <string.h>
#include <stdio.h>
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#define ERECYCLE 1024
#define MAXCOMLEN 16
#define os_atomic_inc_orig(p,order) ((*(p))++)
static const char *client = "SpringBoard";
#define proc_selfname(s,n) snprintf(s,n,"%s",client)
'''
TEST = r'''
int main(void) {
    char path[1152];
    while (fgets(path, sizeof(path), stdin)) {
        size_t len = strcspn(path, "\n");
        assert(path[len] == '\n');
        path[len] = 0;
        char *s = strdup(path);
        assert(s);
        bool candidate = opd_cache_candidate028(s, len);
        size_t n = opd_poster_key019(s, len);
        if (n == len) n = opd_poster_key024(s, len);
        assert(n == len || candidate);
        putchar(candidate ? '1' : '0');
        free(s);
    }
    putchar('\n');
    const char *wall = "/private/var/mobile/Library/Wallpaper/test-secret";
    for (unsigned i = 0; i < 130; ++i)
        opd_snapshot_error028(wall, strlen(wall)+1, 0, ENOENT);
    opd_snapshot_error028(wall, strlen(wall)+1, 2, EACCES);
    opd_snapshot_error028(wall, strlen(wall)+1, 0, ERECYCLE);
    opd_snapshot_error028(wall, 6, 0, EIO);
    opd_snapshot_error028(NULL, 0, 0, ENOENT);
    opd_snapshot_error028("/var/mobile/Library/other", 26, 0, ENOENT);
    client = "Other";
    opd_snapshot_error028(wall, strlen(wall)+1, 0, ENOENT);
    client = "PosterBoard";
    const char *cache = "/var/mobile/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/a.cpbitmap";
    opd_snapshot_error028(cache, strlen(cache)+1, 1, EIO);
    client = "backboardd";
    const char *snap = "/var/mobile/Library/SplashBoard/Snapshots/a";
    opd_snapshot_error028(snap, strlen(snap)+1, 0, ENOENT);
    const char *image = "/var/mobile/Library/Cache/test-secret.cpbitmap";
    opd_snapshot_error028(image, strlen(image)+1, 0, ENOENT);
}
'''

with tempfile.TemporaryDirectory(prefix="opd-028-poster-") as td:
    folder = Path(td)
    src, dst = folder/"stub.c", folder/"staged.c"
    src.write_text(STUB)
    with patch.dict(os.environ, OPD_RUNTIME_027="1"):
        stage_lookup019(src, dst)
        assert "cai-poster28:" not in dst.read_text()
        stage_lookup019(src, dst, runtime028=True)
    staged = dst.read_text()
    assert staged.index("opd_cache_candidate028(cnp") < staged.index("proc_selfname(poster_name")
    assert staged.index("lookup(ndp)") < staged.index("opd_snapshot_error028(cnp") < staged.index("goto error_out;")
    source = PRE + staged[:staged.index("char native_lookup_log")] + TEST
    exe = folder/"test"
    subprocess.run(["xcrun", "--sdk", "macosx", "clang", "-std=c11", "-Wall", "-Wextra",
                    "-Werror", "-include", "stdlib.h", "-O1", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-I", folder, "-x", "c", "-", "-o", exe],
                   text=True, input=source, check=True)
    paths = {}
    for prefix in ("/var/mobile/", "/private/var/mobile/"):
        base = prefix + "Containers/Data/Application/12345678-ABCD-1234-ABCD-0123456789AB/"
        for leaf in ("tmp/", "Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/"):
            for length in range(500):
                paths[base + leaf + "a"*length + ".cpbitmap"] = length + 9 > 255
        paths[base+"Documents/"+"a"*500] = False
        paths[prefix+"Library/Wallpaper/"+"a"*500] = False
    paths.update({"":False, "/private":False, "/var":False})
    rows = subprocess.check_output([exe], input="".join(x+"\n" for x in paths), text=True).splitlines()
    assert rows[0] == "".join(str(int(v)) for v in paths.values())
    expected = [(1,2,0,2,i) for i in (1,2,128)] + [(1,2,2,13,1),(2,1,1,5,1),(3,3,0,2,1),(3,4,0,2,1)]
    assert rows[1:] == ["cai-poster28: client=%d kind=%d op=%d err=%d count=%d"%v for v in expected]
    print(f"PASS 028 {len(paths)} cache path boundaries, unrelated paths, error classes, privacy and rate limits")

if len(sys.argv) == 2:
    out = Path(sys.argv[1])
    for artifact in (out/"work/vfs_lookup.o", out/"kernel.macho"):
        assert b"cai-poster28: client=" in artifact.read_bytes()
    print("PASS 028 staged lookup diagnostics linked")
