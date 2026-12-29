"""Stage only the 22G100 PosterBoard cache-key adapter; leave the XNU tree untouched."""
from pathlib import Path
import os
import shutil

# The cache adapter used to call proc_selfname even on long, unrelated
# absolute paths. Both supported grammars require the same container prefix,
# 36-byte UUID and one of two exact directories before a >255-byte leaf.
_VFS028 = r'''
static inline bool
opd_cache_candidate028(const char *path, size_t len)
{
    static const char base_app[] = "/var/mobile/Containers/Data/Application/";
    static const char base_plug[] = "/var/mobile/Containers/Data/PluginKitPlugin/";
    static const char cache[] = "/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/";
    static const char tmp[] = "/tmp/";
    const size_t skip = len >= 8 && !memcmp(path, "/private", 8) ? 8 : 0;
    size_t base_len = 0;
    if (len > skip + sizeof(base_app) - 1 && !memcmp(path + skip, base_app, sizeof(base_app) - 1))
        base_len = sizeof(base_app) - 1;
    else if (len > skip + sizeof(base_plug) - 1 && !memcmp(path + skip, base_plug, sizeof(base_plug) - 1))
        base_len = sizeof(base_plug) - 1;
    else
        return false;
    const size_t prefix = skip + base_len + 36;
    if (len <= prefix + sizeof(tmp) - 1 + 255) return false;
    return !memcmp(path + prefix, tmp, sizeof(tmp) - 1) ||
        (len > prefix + sizeof(cache) - 1 + 255 &&
        !memcmp(path + prefix, cache, sizeof(cache) - 1));
}

/* Called only after lookup failed, before the pathname buffer is freed.
 * No path, image, UUID or derived identifier is logged. A missing cached
 * file is distinct from a permission failure and from a decode failure. */
static void __attribute__((noinline))
opd_snapshot_error028(const char *path, size_t cap, unsigned op, int err)
{
    if (!path || cap < 12 || path[0] != '/' || err == ERECYCLE) return;
    if (cap >= 8 && !strncmp(path, "/private", 8)) {
        path += 8;
        cap -= 8;
    }
    if (cap < 12 || strncmp(path, "/var/mobile/", 12)) return;
    unsigned kind = 0;
    if (strnstr(path, "/MappedImageCache/PBFPosterSnapshotReservation global cache/", cap))
        kind = 1;
    else if (strnstr(path, "/Wallpaper", cap) || strnstr(path, "/Poster", cap))
        kind = 2;
    else if (strnstr(path, "/SplashBoard/", cap) || strnstr(path, "/Snapshots/", cap))
        kind = 3;
    else if (strnstr(path, ".cpbitmap", cap))
        kind = 4;
    if (!kind) return;
    char name[MAXCOMLEN + 1];
    proc_selfname(name, sizeof(name));
    unsigned client = !strcmp(name, "SpringBoard") ? 1 :
        !strcmp(name, "PosterBoard") ? 2 : !strcmp(name, "backboardd") ? 3 : 0;
    if (!client) return;
    static unsigned errors[3][4][2];
    unsigned count = 1u + os_atomic_inc_orig(&errors[client-1][kind-1][err != ENOENT], relaxed);
    if (count <= 2 || !(count & 127u))
        printf("cai-poster28: client=%u kind=%u op=%u err=%d count=%u\n",
            client, kind, op, err, count);
}
'''

_VFS029 = r'''
/* Save only numeric classes before compaction or symlink expansion. A
 * resolved vnode does not prove that data was read or decoded. A missing
 * vnode without error can mean CREATE or a deferred compound operation. */
struct opd_tag029 {
    unsigned char client, group, temp, bitmap, pose, op;
};

static struct opd_tag029 __attribute__((noinline))
opd_class029(const char *path, size_t len, unsigned client, unsigned op)
{
    struct opd_tag029 tag = {0};
    if (op > 3 || len < 16) return tag;
    tag.client = (unsigned char)client;
    tag.op = (unsigned char)op;
    tag.temp = strnstr(path, "/tmp/", len) != NULL;
    const size_t tail = tag.temp && path[len-7] == '.' ? len-7 : len;
    tag.bitmap = !memcmp(path+tail-9, ".cpbitmap", 9);
    tag.group = strnstr(path, "%2FSNAPSHOT_GALLERY_WITH_COMPLICATIONS-dC(", len) ? 1 :
        (strnstr(path, "%2FSNAPSHOT_SWITCHER_", len) &&
         strnstr(path, "FULLQUALITY-dC(", len)) ? 2 : 3;
    const char *p = strnstr(path, "-o[", len);
    if (p && (path+len)-p >= 5 && p[3] >= '1' && p[3] <= '4' && p[4] == ']')
        tag.pose = (unsigned char)(p[3]-'0');
    return tag;
}

static void __attribute__((noinline))
opd_result029(struct opd_tag029 tag, bool resolved, int err)
{
    static unsigned counts[3][2][2][4][4];
    const unsigned state = err ? (err == ENOENT ? 2 : 3) : (resolved ? 0 : 1);
    unsigned *slot = &counts[tag.group-1][tag.temp][tag.bitmap][tag.op][state];
    const unsigned n = 1u + os_atomic_inc_orig(slot, relaxed);
    if (n <= 2 || !(n & 127u))
        printf("cai-poster29: client=%u group=%u tmp=%u bitmap=%u pose=%u op=%u state=%u err=%d count=%u\n",
            tag.client, tag.group, tag.temp, tag.bitmap, tag.pose, tag.op, state, err, n);
}
'''

_CYCLE041 = r'''
/* Scheduling only. A namei success precedes the actual file operation; it
 * does not prove that image bytes were written. No path or derived file ID
 * survives the lookup. Keep the old boost on ambiguity or contention.
 * [63:32] read generation, [16] target seen, [15:8] numeric class, [7:0]
 * outstanding temp CREATEs. A zero class means overlapping requests. */
unsigned long long opd2404_poster_cycle041;
static void
opd_cycle041(struct opd_tag029 tag, bool resolved, int err)
{
    if (tag.client != 1 || !tag.bitmap || tag.group < 1 || tag.group > 2) return;
    const bool start = tag.temp && tag.op == 1 && !resolved && !err;
    const bool finish = tag.temp && tag.op == 2 && resolved && !err;
    const bool target = !tag.temp && tag.op == 3;
    if (!(start || finish || target)) return;

    unsigned long long old = __atomic_load_n(&opd2404_poster_cycle041, __ATOMIC_RELAXED);
    const unsigned depth = (unsigned)(old & 255u);
    const unsigned generation = __atomic_load_n(&opd2404_poster_reads027, __ATOMIC_RELAXED);
    const unsigned kind = tag.group | ((unsigned)tag.pose << 2) | ((tag.rule39 == 24) << 5);
    const unsigned long long key = ((unsigned long long)generation << 32) | (kind << 8);
    unsigned long long next = 0;
    if (start) {
        // On overflow disable the optimization, never wrap to a false match.
        if (depth == 255) return;
        next = depth ? depth + 1u : key | 1u;
    } else if (finish) {
        if (!depth || depth == 255) return;
        if (depth > 1) next = depth - 1u;
        else if (old == (key | 1u)) next = key;
    } else {
        if (depth || !old) return;
        if (!err && generation && old == key)
            next = ((unsigned long long)generation << 32) | 0x10000u;
    }
    // No locks or retries in namei. A lost race just drops the idle hint.
    if (!__atomic_compare_exchange_n(&opd2404_poster_cycle041, &old, next, false,
                                     __ATOMIC_RELAXED, __ATOMIC_RELAXED))
        __atomic_store_n(&opd2404_poster_cycle041, 0ull, __ATOMIC_RELAXED);
}
'''

_CONTEXT036 = r'''
#ifdef KERNEL
#include <sys/sysctl.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
// PosterBoard writes one temporary bitmap between CREATE and DELETE
// (the source of the atomic rename). Expose only that caller's requested
// orientation. Overlapping transactions invalidate the entire interval.
static uint64_t opd_window036;

static uint64_t
opd_ms036(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000000ull;
}

static unsigned
opd_active036(uint64_t stamp, unsigned pid, uint64_t ms)
{
    const uint64_t start = stamp >> 24;
    if (!stamp || !pid || pid > 0x1fffffu || ((stamp >> 3) & 0x1fffffu) != pid ||
        ms < start || ms - start > 1800u) return 0;
    return stamp & 7u;
}

static uint64_t
opd_next036(uint64_t old, unsigned pid, uint64_t ms, unsigned pose, bool begin)
{
    if (!pid || pid > 0x1fffffu || ms > (UINT64_MAX >> 24)) return 0;
    const unsigned active = opd_active036(old, pid, ms);
    if (!begin) return active && active != 7 ? 0 : old;
    if (active || !pose || pose > 4) pose = 7;
    return (ms << 24) | ((uint64_t)pid << 3) | pose;
}

static void
opd_mark036(unsigned pose, bool begin)
{
    const unsigned pid = (unsigned)proc_selfpid();
    uint64_t old = __atomic_load_n(&opd_window036, __ATOMIC_ACQUIRE);
    uint64_t next;
    do {
        next = opd_next036(old, pid, opd_ms036(), pose, begin);
    } while (!__atomic_compare_exchange_n(&opd_window036, &old, next, false,
                                          __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
}

static int
opd_poster_pose036 SYSCTL_HANDLER_ARGS
{
    const uint64_t stamp = __atomic_load_n(&opd_window036, __ATOMIC_ACQUIRE);
    unsigned pose = opd_active036(stamp, (unsigned)proc_selfpid(), opd_ms036());
    if (pose > 4) pose = 0;
    return SYSCTL_OUT(req, &pose, sizeof(pose));
}
SYSCTL_PROC(_kern, OID_AUTO, opd_poster_pose036, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
    0, 0, opd_poster_pose036, "I", "Current caller's poster bitmap orientation");
#endif
'''


def _lookup029(text: str) -> str:
    # Capture once per namei attempt. Never carry a path pointer across
    # lookup_handle_symlink(), vnode recycling or deferred compound opens.
    def change(old, new):
        nonlocal text
        assert text.count(old) == 1, old
        text = text.replace(old, new)
    start = text.index('const bool poster_client = poster_board ||')
    end = text.index(';\n#if defined(OPD_RUNTIME_027)', start)
    clients = text[text.index('strncmp(poster_name, "SBRenderer"', start):end]
    change(clients, 'opd_provider029(poster_name)')
    boundary = '/* Called only after lookup failed'
    change(boundary, _VFS029 + '\nstatic inline bool\nopd_provider029(const char *poster_name)\n'
           '{\n    return ' + clients + ';\n}\n\n' + boundary)
    change('size_t resolve_prefix_len = 0;', 'size_t resolve_prefix_len = 0;\n\tstruct opd_tag029 opd_tag = {0};')
    change('vnode_recycled:\n', 'vnode_recycled:\n\topd_tag.client = 0;\n')
    start = text.index('const bool switcher_read =')
    end = text.index('/* The cache reader', start)
    change(text[start:end], '''if (poster_client)
			opd_tag = opd_class029(cnp->cn_pnbuf, orig_len, poster_board ? 1 :
			    (!strcmp(poster_name, "SpringBoard") ? 2 : 3), cnp->cn_nameiop);
		''')
    change('if (switcher_read && n < orig_len) {', '''if (n == orig_len) opd_tag.client = 0;
		if (opd_tag.client == 1 && !opd_tag.temp && opd_tag.op == LOOKUP &&
		    (opd_tag.group == 1 || opd_tag.group == 2)) {''')
    success = '\t\t\treturn 0;\n\t\t}\n\ncontinue_symlink:'
    change(success, '''			if (__improbable(opd_tag.client))
				opd_result029(opd_tag, ndp->ni_vp != NULLVP, 0);
''' + success)
    failure = '\treturn error;\n}\n\nint\nnamei_compound_available('
    change(failure, '''	if (__improbable(opd_tag.client))
		opd_result029(opd_tag, false, error);
''' + failure)
    # Preserve legacy reporting for sibling caches. /var symlink expansion
    # may leave "private/var/...". Relative paths are diagnostic only.
    change("cap < 12 || path[0] != '/' || err == ERECYCLE", "cap < 12 || err == ERECYCLE || op > 3")
    change('if (cap < 12 || strncmp(path, "/var/mobile/", 12)) return;', '''if (cap >= 8 && !strncmp(path, "private/", 8)) {
        path += 7;
        cap -= 7;
    }
    const bool relative = path[0] != '/';
    if (relative) {
        if (cap < 25 || strncmp(path, "%2F", 3) || !strnstr(path, "%2FSNAPSHOT_", cap)) return;
    } else if (cap < 12 || strncmp(path, "/var/mobile/", 12)) return;''')
    change('unsigned kind = 0;\n    if (strnstr(path, "/MappedImageCache/',
           'unsigned kind = 0;\n    if (relative) kind = 5;\n    else if (strnstr(path, "/MappedImageCache/')
    change('!strcmp(name, "backboardd") ? 3 : 0;', '!strcmp(name, "backboardd") ? 3 : opd_provider029(name) ? 4 : 0;')
    change('static unsigned errors[3][4][2];', 'static unsigned errors[4][5][4][2];')
    change('&errors[client-1][kind-1][err != ENOENT]', '&errors[client-1][kind-1][op][err != ENOENT]')
    return text

def stage_lookup019(src: Path, dst: Path, *, runtime028: bool = False, runtime029: bool = False) -> None:
    header = Path(__file__).resolve().parents[1]/'package/OpdPosterCache019.h'
    text = src.read_text()
    decl = 'char native_lookup_log[160][112];'
    site = 'assert((resolve_flags & RESOLVE_CHECKED) && (resolve_prefix_len == 0));'
    assert text.count(decl)==text.count(site)==1
    assert text.index('error = copyinstr(') < text.index(site) < text.index('error = mac_vnode_check_lookup_preflight')
    runtime027 = ('#define OPD_RUNTIME_027 1\nunsigned opd2404_poster_reads027;\n'
                  if os.environ.get('OPD_RUNTIME_027') == '1' else '')
    text = text.replace(decl,runtime027+'#include "OpdPosterCache019.h"\n'+decl)
    text = text.replace(site,site+r'''

	/* OPD2404 22G100. Keep the original directory and all normal lookup,
	 * mount, ownership, sandbox and authorization checks. Only compress
	 * canonical absolute cache names copied from PosterBoard/wallpaper userspace. */
	if (__improbable(ndp->ni_pathlen > 280 && ndp->ni_pathlen <= MAXPATHLEN &&
	    UIO_SEG_IS_USER_SPACE(ndp->ni_segflg) && cnp->cn_pnbuf[0] == '/' &&
	    (cnp->cn_pnbuf[1] == 'v' || cnp->cn_pnbuf[1] == 'p'))) {
		char poster_name[MAXCOMLEN + 1];
		proc_selfname(poster_name, sizeof(poster_name));
		size_t orig_len = ndp->ni_pathlen - 1u;
		size_t n = orig_len;
		const bool poster_board = strcmp(poster_name, "PosterBoard") == 0;
		const bool poster_client = poster_board ||
		    strcmp(poster_name, "SpringBoard") == 0 ||
		    strncmp(poster_name, "SBRenderer", 10) == 0 ||
		    strncmp(poster_name, "PhotosPoster", 12) == 0 ||
		    strncmp(poster_name, "MercuryPoster", 13) == 0 ||
		    strncmp(poster_name, "Collections", 11) == 0 ||
		    strncmp(poster_name, "WeatherPoster", 13) == 0 ||
		    strncmp(poster_name, "Astronomy", 9) == 0 ||
		    strncmp(poster_name, "EmojiPoster", 11) == 0 ||
		    strncmp(poster_name, "Kaleidoscope", 12) == 0 ||
		    strncmp(poster_name, "Wallpaper", 9) == 0 ||
		    strcmp(poster_name, "Preferences") == 0 ||
		    strcmp(poster_name, "Photos") == 0 ||
		    strncmp(poster_name, "LegacyPoster", 12) == 0 ||
		    strncmp(poster_name, "MonogramPoster", 14) == 0 ||
		    strncmp(poster_name, "AmbientPoster", 13) == 0;
#if defined(OPD_RUNTIME_027) && OPD_RUNTIME_027
		const bool switcher_read = poster_board && cnp->cn_nameiop == LOOKUP &&
		    strnstr(cnp->cn_pnbuf, "/Library/Caches/MappedImageCache/", orig_len) &&
		    strnstr(cnp->cn_pnbuf, "%2FSNAPSHOT_SWITCHER_", orig_len) &&
		    strnstr(cnp->cn_pnbuf, "FULLQUALITY-dC(", orig_len);
		/* The cache reader must resolve the same leaf as the writer.
		 * Keep existing PosterBoard entries and the same client allowlist. */
		if (poster_client) {
#else
		if (poster_board) {
#endif
			n = opd_poster_key019(cnp->cn_pnbuf, orig_len);
			if (n < orig_len) {
#if defined(OPD_RUNTIME_027) && OPD_RUNTIME_027
				if (!poster_board) {
					static unsigned shared_keys;
					unsigned shared = os_atomic_inc_orig(&shared_keys, relaxed);
					if (shared < 4u) printf("cai-poster27: shared=%u op=%u\n",
					    shared + 1u, (unsigned)cnp->cn_nameiop);
				}
#endif
				static unsigned poster_keys;
				unsigned count = os_atomic_inc_orig(&poster_keys, relaxed);
				if (count < 3u) {
					printf("cai-poster19: bytes=%u compact=%u\n",
					    (unsigned)orig_len, (unsigned)n);
				}
				ndp->ni_pathlen = (u_int)(n + 1u);
			}
		}
		if (n == orig_len && poster_client) {
			n = opd_poster_key024(cnp->cn_pnbuf, orig_len);
			if (n < orig_len) {
				static unsigned poster_keys24;
				unsigned count24 = os_atomic_inc_orig(&poster_keys24, relaxed);
				if (count24 < 6u || (count24 & 255u) == 0u) {
					printf("cai-poster24: proc=%s bytes=%u compact=%u n=%u\n",
					    poster_name, (unsigned)orig_len, (unsigned)n, count24 + 1u);
				}
				ndp->ni_pathlen = (u_int)(n + 1u);
			}
		}
#if defined(OPD_RUNTIME_027) && OPD_RUNTIME_027
		/* A scheduling hint only. Never access the device or block in namei. */
		if (switcher_read && n < orig_len) {
			(void)os_atomic_inc_orig(&opd2404_poster_reads027, relaxed);
		}
#endif
	}''')
    if runtime028:
        assert runtime027
        gate = "(cnp->cn_pnbuf[1] == 'v' || cnp->cn_pnbuf[1] == 'p')"
        failed = 'if ((error = lookup(ndp))) {'
        assert text.count(gate) == text.count(failed) == 1
        text = text.replace(decl, _VFS028 + decl)
        text = text.replace(gate, gate + ' &&\n\t    opd_cache_candidate028(cnp->cn_pnbuf, ndp->ni_pathlen - 1u)')
        text = text.replace(failed, failed + r'''
            if (UIO_SEG_IS_USER_SPACE(ndp->ni_segflg))
                opd_snapshot_error028(cnp->cn_pnbuf, cnp->cn_pnlen, cnp->cn_nameiop, error);''')
    if runtime029:
        assert runtime028
        text = _lookup029(text)
        if os.environ.get("OPD_RUNTIME_039") == "1":
            # Track sibling lookups without recording path data or changing
            # naming, deletion, access checks or replacement semantics.
            for before, after in (
                ("client, group, temp, bitmap, pose, op;", "client, group, temp, bitmap, pose, op, surface39, rule39;"),
                ('tag.bitmap = !memcmp(path+tail-9, ".cpbitmap", 9);',
                 'tag.bitmap = !memcmp(path+tail-9, ".cpbitmap", 9);\n    tag.surface39 = !memcmp(path+tail-8, ".surface", 8);'),
                ('n = opd_poster_key019(cnp->cn_pnbuf, orig_len);',
                 'n = opd_poster_key019(cnp->cn_pnbuf, orig_len);\n\t\t\topd_tag.rule39 = (n < orig_len ? 19 : 24);'),
                ('unsigned *slot = &counts[tag.group-1]', r'''if (tag.client == 1 && tag.group <= 2 && (tag.surface39 || tag.bitmap)) {
        static unsigned hits[2][2][2][2][4][4];
        unsigned *counter = &hits[tag.group-1][tag.rule39==24][tag.temp][tag.bitmap][tag.op][state];
        unsigned samples = 1u + os_atomic_inc_orig(counter, relaxed);
        if (samples == 1 || (samples && !(samples & (samples-1)) && samples >= 8))
            printf("cai-cache39: group=%u rule=%u tmp=%u bitmap=%u op=%u state=%u count=%u\n",
                tag.group, tag.rule39, tag.temp, tag.bitmap, tag.op, state, samples);
    }
    unsigned *slot = &counts[tag.group-1]'''),
            ):
                if text.count(before) != 1:
                    raise ValueError("039 cache diagnostics anchor " + before)
                text = text.replace(before, after)
        if os.environ.get("OPD_RUNTIME_041") == "1":
            if os.environ.get("OPD_RUNTIME_039") != "1":
                raise ValueError("041 poster scheduling requires 039 cache classes")
            decl41 = 'static void __attribute__((noinline))\nopd_result029('
            body41 = 'static unsigned counts[3][2][2][4][4];'
            if text.count(decl41) != 1 or text.count(body41) != 1:
                raise ValueError("041 poster cycle hooks")
            text = text.replace(decl41, _CYCLE041 + '\n' + decl41)
            text = text.replace(body41, body41 + '\n    opd_cycle041(tag, resolved, err);')
        if os.environ.get("OPD_RUNTIME_036") == "1" and os.environ.get("OPD_RUNTIME_037") != "1":
            anchor = 'static unsigned counts[3][2][2][4][4];'
            assert text.count(anchor) == 1
            text = text.replace(_VFS029, _CONTEXT036 + _VFS029)
            text = text.replace(anchor, '''#ifdef KERNEL
    if (!err && tag.client == 1 && tag.temp && tag.bitmap && tag.group <= 2) {
        if (tag.op == CREATE && !resolved) opd_mark036(tag.pose, true);
        else if (tag.op == DELETE && resolved) opd_mark036(tag.pose, false);
    }
#endif
    ''' + anchor)
    shutil.copyfile(header,dst.parent/header.name)
    dst.write_text(text)
