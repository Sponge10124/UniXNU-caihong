// Host replay. No graphics, preference store, device or microphone access.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "OpdFrameState.h"

namespace audio {
constexpr unsigned kInFlight = 4, ShengAudioInputRunning = 2;
struct ShengAudioControl { uint32_t in_seq = 3, state = 0; uint64_t in_written = 0; } ctl;
struct {
    bool capturing = true;
    uint32_t capInFlight = 0, capGeneration = 3, want = 2, capSubmitFailures = 0, capDelayMs = 0;
    uint64_t capRetryAt = 0, capNext = 0, capPos = 0, captureAnchor = 1, requestedCaptureAnchor = 1;
    ShengAudioControl *ctl = &audio::ctl;
} gAudio;
uint64_t now = 10, accepted = 0, budget = 0, attempts = 0;
bool restart = false;
uint64_t nowMs() { return now; }
uint64_t captureFramesNow() { return now * 48; }
bool askCapture(uint64_t ticket) {
    assert(ticket == accepted && gAudio.capInFlight < kInFlight);
    ++attempts;
    if (accepted >= budget) return false;
    ++accepted;
    ++gAudio.capInFlight;
    if (restart) ctl.in_seq = 7;
    return true;
}
// Extracted unchanged from the driver being tested.
#include "refill.inc"
void test() {
    for (unsigned delay : {5,10,20,40,80,100,100}) {
        auto before = attempts;
        refillCapture();
        assert(ctl.state == 0 && ctl.in_seq == 3 && attempts == before+1 && !gAudio.capInFlight);
        assert(gAudio.capRetryAt == now + delay && !gAudio.capNext);
        now += delay-1;
        refillCapture();
        assert(attempts == before+1);
        ++now;
    }
    budget = 2;
    refillCapture();
    assert(ctl.state == 2 && ctl.in_seq == 4 && ctl.in_written == now*48);
    assert(gAudio.capNext == 2 && gAudio.capInFlight == 2 && gAudio.capDelayMs == 5);
    gAudio.capInFlight = 0; // both returned before backoff expired
    budget = 20;
    refillCapture();
    assert(accepted == 2);
    now += 5;
    refillCapture();
    assert(accepted == 6 && gAudio.capInFlight == 4 && ctl.in_seq == 4 && !gAudio.capRetryAt);
    refillCapture();
    assert(accepted == 6 && gAudio.capSubmitFailures == 8);
    gAudio.capInFlight = 0;
    gAudio.want = 0; refillCapture();
    gAudio.want = 2; gAudio.requestedCaptureAnchor++; refillCapture();
    gAudio.requestedCaptureAnchor = 1; ctl.in_seq++; refillCapture();
    ctl.in_seq--; gAudio.capturing = false; refillCapture();
    assert(accepted == 6);
    gAudio = {}; ctl = {}; accepted = 0; restart = true;
    refillCapture();
    assert(accepted == 1 && !ctl.state && ctl.in_seq == 7);
    refillCapture();
    assert(accepted == 1);
    gAudio = {}; ctl = {}; accepted = 0; restart = false;
    ctl.in_seq = gAudio.capGeneration = UINT32_MAX;
    refillCapture();
    assert(ctl.in_seq == 0 && ctl.state == 2 && accepted == 4);
    puts("PASS capture credits, empty queue, 5..100 ms backoff, stop, restart and sequence wrap");
}
}

namespace routing {
// Simulated preference services. Writes are permitted only to the driver's suite.
using CFStringRef = const char *;
using CFPropertyListRef = const int *;
using CFNumberRef = const int *;
using CFIndex = long;
using Boolean = bool;
#define CFSTR(x) x
constexpr int kCFPreferencesCurrentUser = 1, kCFPreferencesAnyHost = 2, kCFNumberIntType = 3;
constexpr auto appID = "com.apple.audio.virtualaudio";
constexpr auto suiteID = "org.unixnu.sheng.audio.opd2404.j720.22G100";
int value, existing, stored, writes, last;
bool deny, attached, allocFail;
void CFRelease(CFPropertyListRef p) { assert(p); }
bool CFEqual(CFPropertyListRef a, CFNumberRef b) { return *a == *b; }
CFNumberRef CFNumberCreate(void *, int, const int *v) { value = *v; return allocFail ? nullptr : &value; }
CFPropertyListRef CFPreferencesCopyAppValue(const char *key, const char *app) {
    assert(!strcmp(key, "ProductIDOverride") && !strcmp(app, appID));
    return existing ? &existing : nullptr;
}
CFPropertyListRef CFPreferencesCopyValue(const char *key, const char *suite, int u, int h) {
    assert(!strcmp(key, "ProductIDOverride") && !strcmp(suite, suiteID) && u == 1 && h == 2);
    return stored ? &stored : nullptr;
}
void CFPreferencesSetValue(const char *key, CFNumberRef n, const char *suite, int u, int h) {
    assert(!strcmp(key, "ProductIDOverride") && !strcmp(suite, suiteID) && u == 1 && h == 2);
    ++writes;
    if (!deny) stored = *n;
}
void CFPreferencesAddSuitePreferencesToApp(const char *app, const char *suite) {
    assert(!strcmp(app, appID) && !strcmp(suite, suiteID));
    attached = true;
}
void CFPreferencesRemoveSuitePreferencesFromApp(const char *app, const char *suite) {
    assert(!strcmp(app, appID) && !strcmp(suite, suiteID));
    attached = false;
}
CFIndex CFPreferencesGetAppIntegerValue(const char *key, const char *app, bool *valid) {
    assert(!strcmp(key, "ProductIDOverride") && !strcmp(app, appID));
    *valid = attached && stored;
    return stored;
}
#define os_log(log,fmt,x) (last = (x))
#include "OpdAudioProfile.h"
#undef os_log
#undef CFSTR
void test() {
    existing = 46;
    opdAudioProfileOnce(); assert(!last && !attached && !writes && existing == 46);
    existing = 0; allocFail = true;
    opdAudioProfileOnce(); assert(last == -1 && !attached && !writes);
    allocFail = false; deny = true;
    opdAudioProfileOnce(); assert(last == -2 && !attached && writes == 1);
    deny = false;
    opdAudioProfileOnce(); assert(last == 1 && stored == 107 && attached && writes == 2);
    attached = false;
    opdAudioProfileOnce(); assert(last == 1 && attached && writes == 2);
    puts("PASS audio suite mock, existing preference, allocation failure, denied write, profile 107 and reuse");
}
}

struct Rect { unsigned x0, y0, x1, y1; };
template<typename Pixel> void transpose() {
    constexpr unsigned W = 2120, H = 3000, in = 2128, out = 3008;
    assert(opdLogicalPitch(W,H,sizeof(Pixel),out*sizeof(Pixel),sizeof(Pixel)==8) == in*sizeof(Pixel));
    std::vector<Pixel> src(in * H, ~Pixel(0)), dst(out * W, ~Pixel(0));
    const Rect changes[] = {{0,0,W,H},{0,0,1,1},{29,64,33,65},{0,128,W,384},
                            {2119,2913,W,2976},{2119,2976,W,2977},{0,2999,1,H},
                            {2119,2999,W,H},{60,1193,455,1220},{31,63,33,66}};
    unsigned step = 0;
    for (auto r : changes) {
        ++step;
        for (unsigned y=r.y0; y<r.y1; ++y)
            for (unsigned x=r.x0; x<r.x1; ++x)
                src[y*in+x] = Pixel(step*10000000u+y*in+x) * (sizeof(Pixel)==8 ? 0x100000001ull : 1ull);
        auto grid = opdTurnGrid(3,r.x0,r.y0,r.x1,r.y1);
        assert(grid.row <= r.y0 && grid.row%64 == 0);
        if (step == 4) assert(grid.x * grid.y == 536 && grid.row == 128);
        // CPU model of the matched 32x32 shader, including absolute guards on the last tile.
        for (unsigned gy=0; gy<grid.y; ++gy) for (unsigned gx=0; gx<grid.x; ++gx) {
            Pixel tile[32][33] = {};
            for (unsigned j=0; j<32; ++j) for (unsigned i=0; i<16; ++i) {
                unsigned y=gy*32+j, pair=gx*16+i;
                if (y<H && pair<W/2) for(unsigned k=0;k<2;++k)
                    tile[j][2*i+k]=src[(grid.row+y)*in+pair*2+k];
            }
            for (unsigned j=0; j<32; ++j) for (unsigned i=0; i<16; ++i) {
                unsigned x=gx*32+j, pair=gy*16+i;
                if (x<W && pair<H/2) for(unsigned k=0;k<2;++k)
                    dst[(W-1-x)*out+grid.row+pair*2+k]=tile[2*i+k][j];
            }
        }
        for (unsigned row=0; row<W; ++row)
            for (unsigned col=0; col<out; ++col)
                assert(dst[row*out+col] == (col<H ? src[col*in+W-1-row] : ~Pixel(0)));
    }
    printf("PASS %zu-bit CPU transpose, %u frames, full comparison incl. edges and padding\n",sizeof(Pixel)*8,step);
}

int main() {
    audio::test();
    routing::test();
    OpdRotationState state;
    assert(!state.loadCached(0,0,9));
    auto a = state.begin();
    assert(state.loadCached(a,9,9) && !state.loadCached(a,9,10));
    assert(!state.loadCached(0,9,9));
    auto b = state.begin();
    assert(!state.loadCached(a,9,9) && !state.finish(a,9,9,true));
    assert(state.finish(b,9,9,true) && state.loadCached(0,0,9) && !state.loadCached(0,0,10));
    assert(state.finish(state.begin(),9,9,false) && !state.loadCached(0,9,9));
    assert(opdLogicalPitch(2120,3000,8,24000,true)==16960);
    for (auto grid : {opdTurnGrid(1,0,0,5,6),opdTurnGrid(3,0,1,1,1),opdTurnGrid(3,0,0,2121,3000)})
        assert(!grid.row && grid.x==67 && grid.y==94);
    for (unsigned y=0; y<3000; ++y) for (unsigned end : {y+1, 3000u}) {
        auto g=opdTurnGrid(3,0,y,2120,end);
        assert(g.row<=y && g.row+g.y*32>=end && (g.row==0 || g.row+g.y*32<=3000));
    }
    puts("PASS alias ownership, seed changes, failed submissions, bounds and fallback grids");
    transpose<uint32_t>(); transpose<uint64_t>();
}
