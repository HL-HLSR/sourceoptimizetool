#include "native_fp.h"
#include "ambient_cache.h"
#include <stdio.h>
#include <xmmintrin.h>

static_assert(sizeof(void*) == 4, "Expected the production x86 ABI");
struct __declspec(align(16)) FxImage { unsigned char bytes[512]; };
static void Save(FxImage& image) {
    void* p = &image;
    __asm {
        mov eax, p
        fxsave [eax]
    }
}
static void Restore(const FxImage& image) {
    const void* p = &image;
    __asm {
        mov eax, p
        fxrstor [eax]
    }
}
struct PreserveEnvironment {
    FxImage original;
    PreserveEnvironment() { Save(original); }
    ~PreserveEnvironment() { Restore(original); }
private:
    PreserveEnvironment(const PreserveEnvironment&);
    PreserveEnvironment& operator=(const PreserveEnvironment&);
};
static unsigned short RawControl() {
    unsigned short value = 0;
    __asm { fnstcw value }
    return value;
}
static unsigned short RawStatus() {
    unsigned short value = 0;
    __asm { fnstsw value }
    return value;
}
static void SetRawControl(unsigned short value) { __asm { fldcw value } }

struct Observation {
    unsigned short rawBefore, rawAfter, statusBefore, statusAfter;
    unsigned mxcsrBefore, mxcsrAfter, readControl, combinedControl;
};

// No FP calculation takes place with exceptions unmasked. Every path restores
// the complete fixture environment before returning to logging/assertions.
static Observation Observe(unsigned short rawControl, unsigned mxcsr) {
    PreserveEnvironment preserve;
    __asm { fninit }
    _mm_setcsr(mxcsr);
    SetRawControl(rawControl);
    Observation observation;
    observation.rawBefore = RawControl();
    observation.statusBefore = RawStatus();
    observation.mxcsrBefore = _mm_getcsr();
    observation.readControl = sgt::native::ReadX87Control();
    _controlfp_s(&observation.combinedControl, 0, 0);
    observation.rawAfter = RawControl();
    observation.statusAfter = RawStatus();
    observation.mxcsrAfter = _mm_getcsr();
    return observation;
}

static unsigned failures = 0;
static void Check(bool passed, const char* label) {
    printf("%s %s\n", passed ? "PASS" : "FAIL", label);
    if (!passed) ++failures;
}
static bool Preserved(const Observation& observation) {
    return observation.rawBefore == observation.rawAfter &&
        observation.statusBefore == observation.statusAfter &&
        observation.mxcsrBefore == observation.mxcsrAfter;
}
static bool CacheAccepts(unsigned control, unsigned mxcsr) {
    gh_ambient::Context context;
    context.known = true; context.map_sha256[0] = 1;
    context.sample_count = 162; context.mxcsr = mxcsr; context.x87control = control;
    gh_ambient::PointBits point = {{0x3f800000u, 0x40000000u, 0x40400000u}};
    gh_ambient::ColorBits color;
    for (unsigned i = 0; i != 18; ++i) color.rgb[i] = 0x3f000000u;
    gh_ambient::Cache cache;
    cache.SetEnabled(true); cache.SetContext(context);
    cache.Store(point, color, mxcsr, true); cache.Store(point, color, mxcsr, true);
    gh_ambient::ColorBits output; uint32_t post = 0;
    return cache.TryReuse(point, output, post);
}

int main() {
    const Observation masked = Observe(0x037f, 0x1f80);
    Check(Preserved(masked) && (masked.readControl & _MCW_EM) == _MCW_EM,
        "masked x87 independent read preserves all observed controls/status");
    Check(CacheAccepts(masked.readControl, masked.mxcsrBefore),
        "actual helper value permits masked verified cache entry");

    struct Case { unsigned short raw; const char* label; };
    const Case cases[] = {
        {0x037d, "unmasked x87 denormal rejected with SSE fully masked"},
        {0x037e, "unmasked x87 invalid rejected with SSE fully masked"},
        {0x035f, "unmasked x87 precision rejected with SSE fully masked"}
    };
    for (unsigned i = 0; i != sizeof(cases) / sizeof(cases[0]); ++i) {
        const Observation mixed = Observe(cases[i].raw, 0x1f80);
        const bool rejected = (mixed.readControl & _MCW_EM) != _MCW_EM;
        Check(Preserved(mixed) && mixed.rawBefore == cases[i].raw && rejected &&
            !CacheAccepts(mixed.readControl, mixed.mxcsrBefore), cases[i].label);
        printf("  raw=%04x helper=%08x combined=%08x mxcsr=%08x\n",
            mixed.rawBefore, mixed.readControl, mixed.combinedControl, mixed.mxcsrBefore);
    }

    const Observation down = Observe(0x077f, 0x1f80);
    const Observation up = Observe(0x0b7f, 0x1f80);
    const Observation precision53 = Observe(0x027f, 0x1f80);
    Check(Preserved(down) && Preserved(up) && Preserved(precision53) &&
        down.readControl != up.readControl && masked.readControl != precision53.readControl,
        "x87 rounding and precision identity retained independently of SSE");
    const Observation sseDown = Observe(0x037f, 0x3f80);
    Check(Preserved(sseDown) && sseDown.readControl == masked.readControl &&
        sseDown.mxcsrBefore != masked.mxcsrBefore,
        "SSE rounding does not contaminate the x87 control read");
    printf("RESULT failures=%u\n", failures);
    return failures ? 1 : 0;
}
