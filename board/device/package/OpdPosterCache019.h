// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// 22G100 PosterBoard encodes the entire source URL in a single cache
// filename. Use short tokens for fixed vocabulary only. No hashing,
// truncation or directory changes. A mismatch must leave the path intact.
static bool
opd_poster_uuid019(const char *s, const char *end)
{
    if (end-s < 36) return false;
    for (unsigned i=0; i<36; ++i) {
        const char c=s[i];
        if (i==8 || i==13 || i==18 || i==23) {
            if (c!='-') return false;
        } else if (!(c>='0' && c<='9') && !(c>='A' && c<='F')) return false;
    }
    return true;
}

static bool
opd_poster_token019(const char **pos, const char *end, const char *token, size_t n)
{
    if ((size_t)(end-*pos)<n || memcmp(*pos,token,n)) return false;
    *pos+=n;
    return true;
}

static size_t __attribute__((noinline))
opd_poster_key019(char *path, size_t length)
{
    // length excludes NUL. Caller supplies a freshly copied, terminated
    // pathname, before lookup. Never translate relative paths or aliases.
    if (length<400 || length>=1024 || path[length]!='\0') return length;
    const char *q=path, *end=path+length;
#define OPD_KEY_TAKE(s) opd_poster_token019(&q,end,(s),sizeof(s)-1u)
    (void)OPD_KEY_TAKE("/private");
    if (!OPD_KEY_TAKE("/var/mobile/Containers/Data/Application/")) return length;
    const char *container=q;
    if (!opd_poster_uuid019(q,end)) return length;
    q+=36;
    const bool temp=OPD_KEY_TAKE("/tmp/");
    if (!temp && !OPD_KEY_TAKE("/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/"))
        return length;
    char *leaf=path+(q-path);
    const char variant=OPD_KEY_TAKE("%2Fprivate") ? 'p' : 'v';
    if (!OPD_KEY_TAKE("%2Fvar%2Fmobile%2FContainers%2FData%2FApplication%2F") ||
        end-q<36 || memcmp(container,q,36)) return length;
    q+=36;
    const char *store=NULL;
    size_t store_len=0;
    if (OPD_KEY_TAKE("%2FLibrary%2FApplication Support%2FPRBPosterExtensionDataStore%2F")) {
        store=q;
        while (q<end && *q>='0' && *q<='9') ++q;
        store_len=(size_t)(q-store);
        if (!store_len || store_len>8 || !OPD_KEY_TAKE("%2FExtensions")) return length;
    } else if (!OPD_KEY_TAKE("%2Ftmp%2FPFTemporaryDirectory")) return length;
    char provider;
    if (OPD_KEY_TAKE("%2Fcom.apple.PhotosUIPrivate.PhotosPosterProvider")) provider='P';
    else if (OPD_KEY_TAKE("%2Fcom.apple.MercuryPoster")) provider='M';
    else return length;
    if (!OPD_KEY_TAKE("%2Fconfigurations%2F") || !opd_poster_uuid019(q,end)) return length;
    const char *configuration=q;
    q+=36;
    if (!OPD_KEY_TAKE("%2Fversions%2F")) return length;
    const char *version=q;
    while (q<end && *q>='0' && *q<='9') ++q;
    const size_t version_len=(size_t)(q-version);
    if (!version_len || version_len>8 || !OPD_KEY_TAKE("%2FSNAPSHOT_")) return length;
    char kind;
    if (OPD_KEY_TAKE("SWITCHER_FLOATING_LAYER_FULLQUALITY")) kind='F';
    else if (OPD_KEY_TAKE("SWITCHER_UNLOCKED_FULLQUALITY")) kind='U';
    else if (OPD_KEY_TAKE("SWITCHER_FULLQUALITY")) kind='S';
    else if (OPD_KEY_TAKE("EDITING_CONFIRMATION")) kind='E';
    else if (OPD_KEY_TAKE("GALLERY_WITH_COMPLICATIONS")) kind='G';
    else return length;
    if (!OPD_KEY_TAKE("-dC(b[{{0, 0}, {1060, 1500}}]-s[2.000000]-o[")) return length;
    if (q==end || *q<'1' || *q>'4') return length;
    const char orientation=*q++;
    if (!OPD_KEY_TAKE("]-ui[1]-ax[0]-s[0])-cP(") || end-q<64) return length;
    const char *color=q;
    for (unsigned i=0; i<64; ++i,++q) {
        if (!(*q>='0' && *q<='9') && !(*q>='a' && *q<='f') && !(*q>='A' && *q<='F')) return length;
    }
    if (!OPD_KEY_TAKE(")")) return length;
    const char *tail=q;
    if (!OPD_KEY_TAKE(".atx.cpbitmap")) return length;
    if (temp) {
        if (!OPD_KEY_TAKE(".") || end-q!=6) return length;
        for (;q<end;++q) {
            if (!(*q>='a' && *q<='z') && !(*q>='A' && *q<='Z') && !(*q>='0' && *q<='9')) return length;
        }
    }
    if (q!=end || end-leaf<=255) return length;
#undef OPD_KEY_TAKE
    // Unambiguous, scoped to this container. Keep the nonce for mkstemp
    // and the cpbitmap extension for both ends of atomic replacement.
    char *w=leaf;
    memcpy(w,"opd19-",6); w+=6;
    *w++=variant; *w++=provider; *w++=kind; *w++=orientation; *w++='-';
    if (store_len) { memmove(w,store,store_len); w+=store_len; }
    *w++='-'; memmove(w,configuration,36); w+=36;
    *w++='-'; memmove(w,version,version_len); w+=version_len;
    *w++='-'; memmove(w,color,64); w+=64;
    memmove(w,tail,(size_t)(end-tail)+1);
    return (size_t)(w-path)+(size_t)(end-tail);
}

// Build 024: Universal deterministic 128-bit compaction for any >255-byte
// PBFPosterSnapshotReservation / container tmp cpbitmap cache filename
// (covers landscape {1500, 1060}, dark mode ui[2], accessibility ax[1],
// descriptors/* gallery items, and all 15+ wallpaper providers).
static inline unsigned long long
opd_poster_mix64_024(unsigned long long x)
{
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

static size_t __attribute__((noinline, unused))
opd_poster_key024(char *path, size_t length)
{
    if (length < 280 || length >= 1024 || path[length] != '\0') return length;
    const char *q = path, *end = path + length;
#define OPD_KEY24_TAKE(s) opd_poster_token019(&q, end, (s), sizeof(s) - 1u)
    (void)OPD_KEY24_TAKE("/private");
    if (!OPD_KEY24_TAKE("/var/mobile/Containers/Data/Application/") &&
        !OPD_KEY24_TAKE("/var/mobile/Containers/Data/PluginKitPlugin/")) return length;
    if (!opd_poster_uuid019(q, end)) return length;
    q += 36;
    const bool temp = OPD_KEY24_TAKE("/tmp/");
    if (!temp && !OPD_KEY24_TAKE("/Library/Caches/MappedImageCache/PBFPosterSnapshotReservation global cache/"))
        return length;
    char *leaf = path + (q - path);
    // Must be a single leaf component (no slashes) and actually exceed NAME_MAX (255).
    for (const char *s = leaf; s < end; ++s) {
        if (*s == '/') return length;
    }
    if ((size_t)(end - leaf) <= 255u) return length;

    // Preserve optional mkstemp 6-char nonce (.XXXXXX) when in /tmp/.
    const char *nonce = end;
    if (temp && end - leaf > 7 && end[-7] == '.') {
        bool ok = true;
        for (const char *s = end - 6; s < end; ++s) {
            if (!(*s >= 'a' && *s <= 'z') && !(*s >= 'A' && *s <= 'Z') && !(*s >= '0' && *s <= '9')) {
                ok = false;
                break;
            }
        }
        if (ok) nonce = end - 7;
    }
    // Preserve known bitmap/surface extension so atomic rename and cache lookups match.
    const char *ext = nonce;
    if (nonce - leaf > 13 && memcmp(nonce - 13, ".atx.cpbitmap", 13) == 0) {
        ext = nonce - 13;
    } else if (nonce - leaf > 9 && memcmp(nonce - 9, ".cpbitmap", 9) == 0) {
        ext = nonce - 9;
    } else if (nonce - leaf > 12 && memcmp(nonce - 12, ".atx.surface", 12) == 0) {
        ext = nonce - 12;
    } else if (nonce - leaf > 8 && memcmp(nonce - 8, ".surface", 8) == 0) {
        ext = nonce - 8;
    } else {
        // Only compact poster cache/bitmap/surface files; leave arbitrary tmp files alone.
        if (temp) return length;
    }

    // Two independent 64-bit hashes over exact stem [leaf, ext) -> 128-bit key (32 hex chars).
    unsigned long long h1 = 0xcbf29ce484222325ULL;
    unsigned long long h2 = 0x84222325cbf29ce4ULL ^ (unsigned long long)(ext - leaf);
    for (const char *s = leaf; s < ext; ++s) {
        const unsigned char b = (unsigned char)*s;
        h1 = (h1 ^ b) * 0x100000001b3ULL;
        h2 = opd_poster_mix64_024(h2 ^ ((unsigned long long)b * 0x9e3779b97f4a7c15ULL));
    }
    h1 = opd_poster_mix64_024(h1);
    h2 = opd_poster_mix64_024(h2);

    static const char hex[] = "0123456789abcdef";
    const size_t tail_len = (size_t)(end - ext);
    if (6u + 32u + tail_len > 255u) return length;
    char *w = leaf;
    memcpy(w, "opd24-", 6);
    w += 6;
    for (int i = 15; i >= 0; --i) *w++ = hex[(h1 >> (i * 4)) & 0xfu];
    for (int i = 15; i >= 0; --i) *w++ = hex[(h2 >> (i * 4)) & 0xfu];
    memmove(w, ext, tail_len + 1u);
#undef OPD_KEY24_TAKE
    return (size_t)(w - path) + tail_len;
}
