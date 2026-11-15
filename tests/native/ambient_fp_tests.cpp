#include "ambient_cache.h"
#include <stdio.h>
#include <string.h>

using namespace gh_ambient;
static_assert(sizeof(void*) == 4, "Expected the production x86 ABI");

static bool Check(bool okay, int line, const char* expression) {
    if (!okay) printf("  assertion failed at line %d: %s\n", line, expression);
    return okay;
}
#define CHECK(expr) { if (!Check((expr), __LINE__, #expr)) return false; }

static Context KnownContext() {
    Context context;
    context.known = true;
    context.map_sha256[0] = 1;
    context.sample_count = 162;
    context.material_generation = context.renderer_generation = 1;
    context.mxcsr = 0x1f80;
    context.x87control = _MCW_EM;
    return context;
}
static PointBits Point() {
    const PointBits point = {{0x3f800000u, 0x40000000u, 0x40400000u}};
    return point;
}
static ColorBits Color() {
    ColorBits color;
    for (unsigned i = 0; i != 18; ++i) color.rgb[i] = 0x3f000000u;
    return color;
}
static void Activate(Cache& cache, const Context& context) {
    cache.SetEnabled(true);
    cache.SetContext(context);
}
static bool Reusable(const Cache& cache) {
    ColorBits output;
    uint32_t postMxcsr = 0;
    return cache.TryReuse(Point(), output, postMxcsr);
}

static bool RequiresTwoCompatibleOriginals() {
    Cache cache;
    const Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(!Reusable(cache));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(Reusable(cache));
    return true;
}

static bool IncompatibleObservationCannotRecover() {
    Cache cache;
    const Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, false));
    CHECK(!Reusable(cache));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(!Reusable(cache)); // Regression: true, false, true used to verify.
    CHECK(cache.Size() == 1 && !cache.Blocked());
    return true;
}

static bool IncompatibleSeedRemainsIneligible() {
    Cache cache;
    const Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color(), context.mxcsr, false));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    cache.SetContext(context);
    cache.SetEnabled(true);
    CHECK(!Reusable(cache));
    return true;
}

static bool LaterFailureRevokesVerification() {
    Cache cache;
    const Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(Reusable(cache));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, false));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(!Reusable(cache));
    return true;
}

static bool ExplicitContextChangeAllowsFreshValidation() {
    Cache cache;
    Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color(), context.mxcsr, false));
    ++context.material_generation;
    cache.SetContext(context);
    CHECK(cache.Size() == 0);
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(!Reusable(cache));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(Reusable(cache));
    return true;
}

static bool ExplicitToggleAllowsFreshValidation() {
    Cache cache;
    const Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color(), context.mxcsr, false));
    cache.SetEnabled(false);
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(!Reusable(cache));
    CHECK(cache.Store(Point(), Color(), context.mxcsr, true));
    CHECK(Reusable(cache));
    return true;
}

static bool MxcsrControlChangeCannotVerify() {
    Cache cache;
    const Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color(), context.mxcsr ^ 0x2000u, true));
    CHECK(cache.Store(Point(), Color(), context.mxcsr ^ 0x2000u, true));
    CHECK(!Reusable(cache));
    return true;
}

int main() {
    struct Test { const char* name; bool (*run)(); };
    const Test tests[] = {
        {"requires-two-compatible-originals", RequiresTwoCompatibleOriginals},
        {"true-false-true-remains-ineligible", IncompatibleObservationCannotRecover},
        {"false-true-remains-ineligible", IncompatibleSeedRemainsIneligible},
        {"later-failure-revokes-verification", LaterFailureRevokesVerification},
        {"context-change-restarts-validation", ExplicitContextChangeAllowsFreshValidation},
        {"toggle-restarts-validation", ExplicitToggleAllowsFreshValidation},
        {"mxcsr-control-change-rejected", MxcsrControlChangeCannotVerify}
    };
    unsigned failures = 0;
    const unsigned count = sizeof(tests) / sizeof(tests[0]);
    for (unsigned i = 0; i != count; ++i) {
        const bool passed = tests[i].run();
        printf("%s %s\n", passed ? "PASS" : "FAIL", tests[i].name);
        if (!passed) ++failures;
    }
    printf("RESULT tests=%u failures=%u\n", count, failures);
    return failures ? 1 : 0;
}
