#include "ambient_cache.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <new>

static bool g_fail_allocation = false;
void* operator new(size_t size) {
    if (g_fail_allocation) throw std::bad_alloc();
    void* memory = malloc(size ? size : 1);
    if (!memory) throw std::bad_alloc();
    return memory;
}
void operator delete(void* memory) throw() { free(memory); }

using namespace gh_ambient;
static_assert(sizeof(void*) == 4, "Expected an x86 build");
static_assert(sizeof(PointBits) == 12, "Point layout mismatch");
static_assert(sizeof(ColorBits) == 72, "Color layout mismatch");

static const char* g_fixture = NULL;
static bool CheckCondition(bool condition, int line, const char* expression) {
    if (!condition) printf("  assertion failed at line %d: %s\n", line, expression);
    return condition;
}
#define CHECK(expr) { if (!CheckCondition((expr), __LINE__, #expr)) return false; }

static Context KnownContext() {
    Context context;
    context.known = true;
    for (unsigned int i = 0; i < sizeof(context.map_sha256); ++i)
        context.map_sha256[i] = static_cast<unsigned char>(i + 1);
    context.sample_count = 162;
    context.radiosity_mode = 4;
    context.material_generation = 1;
    context.renderer_generation = 1;
    return context;
}

static PointBits Point(uint32_t id = 0) {
    PointBits point = {{0x3f800000u + id, 0x40000000u, 0x40400000u}};
    return point;
}

static ColorBits Color(uint32_t id = 0) {
    ColorBits color;
    for (unsigned int i = 0; i < 18; ++i)
        color.rgb[i] = 0x3f000000u + id + i;
    return color;
}

static void Activate(Cache& cache, const Context& context) {
    cache.SetEnabled(true);
    cache.SetContext(context);
}

static bool DisabledByDefault() {
    Cache cache;
    cache.SetContext(KnownContext());
    ColorBits out = Color(99);
    CHECK(!cache.Store(Point(), Color()));
    CHECK(!cache.TryGet(Point(), out));
    CHECK(!cache.Ready());
    return true;
}

static bool RequiresKnownContext() {
    Cache cache;
    cache.SetEnabled(true);
    cache.SetContext(Context());
    ColorBits out;
    CHECK(!cache.Store(Point(), Color()));
    CHECK(!cache.TryGet(Point(), out));
    return true;
}

static bool ReturnsExactBits() {
    Cache cache;
    Activate(cache, KnownContext());
    const ColorBits expected = Color(17);
    ColorBits actual;
    CHECK(cache.Store(Point(), expected));
    CHECK(cache.TryGet(Point(), actual));
    CHECK(memcmp(&expected, &actual, sizeof(actual)) == 0);
    CHECK(cache.Size() == 1);
    return true;
}

static bool UnchangedContextPreservesEntries() {
    Cache cache;
    Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color()));
    cache.SetContext(context);
    cache.SetEnabled(true);
    ColorBits out;
    CHECK(cache.TryGet(Point(), out));
    return true;
}

static bool SampleCountChangeInvalidates() {
    Cache cache;
    Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color()));
    context.sample_count = 128;
    cache.SetContext(context);
    ColorBits out;
    CHECK(!cache.TryGet(Point(), out));
    CHECK(cache.Store(Point(), Color(200)));
    context.sample_count = 162;
    cache.SetContext(context);
    CHECK(!cache.TryGet(Point(), out));
    return true;
}

static bool MapFingerprintChangeInvalidates() {
    Cache cache;
    Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color()));
    context.map_sha256[31] ^= 1;
    cache.SetContext(context);
    ColorBits out;
    CHECK(!cache.TryGet(Point(), out));
    return true;
}

static bool MaterialAndRendererChangesInvalidate() {
    Cache cache;
    Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color()));
    ++context.material_generation;
    cache.SetContext(context);
    ColorBits out;
    CHECK(!cache.TryGet(Point(), out));
    CHECK(cache.Store(Point(), Color()));
    ++context.renderer_generation;
    cache.SetContext(context);
    CHECK(!cache.TryGet(Point(), out));
    return true;
}

static bool DisableAndUnknownContextDropEntries() {
    Cache cache;
    Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color()));
    cache.SetEnabled(false);
    CHECK(cache.Size() == 0);
    cache.SetEnabled(true);
    ColorBits out;
    CHECK(!cache.TryGet(Point(), out));
    cache.SetContext(context);
    CHECK(cache.Store(Point(), Color()));
    cache.SetContext(Context());
    CHECK(!cache.TryGet(Point(), out));
    CHECK(!cache.Ready());
    return true;
}

static bool CapacityIsBoundedAndEvictsOldest() {
    Cache cache(2);
    Activate(cache, KnownContext());
    CHECK(cache.Capacity() == 2);
    CHECK(cache.Store(Point(1), Color(1)));
    CHECK(cache.Store(Point(2), Color(2)));
    CHECK(cache.Store(Point(2), Color(2)));
    CHECK(cache.Store(Point(3), Color(3)));
    CHECK(cache.Size() == 2);
    ColorBits out;
    CHECK(!cache.TryGet(Point(1), out));
    CHECK(cache.TryGet(Point(2), out));
    CHECK(cache.TryGet(Point(3), out));
    Cache clamped(Cache::kMaxEntries + 100);
    CHECK(clamped.Capacity() == Cache::kMaxEntries);
    Cache zero(0);
    Activate(zero, KnownContext());
    CHECK(!zero.Store(Point(), Color()));
    return true;
}

static bool ConflictingResultBlocksContext() {
    Cache cache;
    Context context = KnownContext();
    Activate(cache, context);
    CHECK(cache.Store(Point(), Color(1)));
    CHECK(!cache.Store(Point(), Color(2)));
    CHECK(cache.Blocked());
    CHECK(!cache.Ready());
    ColorBits out;
    CHECK(!cache.TryGet(Point(), out));
    cache.SetEnabled(true);
    cache.SetContext(context);
    CHECK(!cache.Store(Point(), Color(3)));
    ++context.material_generation;
    cache.SetContext(context);
    CHECK(!cache.Blocked());
    CHECK(cache.Store(Point(), Color(3)));
    return true;
}

static bool InvalidNumbersAndSettingsAreRejected() {
    Cache cache;
    Context context = KnownContext();
    Activate(cache, context);
    PointBits invalid = Point();
    invalid.xyz[0] = 0x7fc00000u;
    CHECK(!cache.Store(invalid, Color()));
    invalid.xyz[0] = 0x7f800000u;
    CHECK(!cache.Store(invalid, Color()));
    ColorBits bad = Color();
    bad.rgb[0] = 0xff800000u;
    CHECK(!cache.Store(Point(), bad));
    CHECK(cache.Blocked());
    cache.SetEnabled(false);
    cache.SetEnabled(true);
    context.sample_count = 0;
    cache.SetContext(context);
    CHECK(!cache.Ready());
    context.sample_count = 162;
    context.radiosity_mode = 2;
    cache.SetContext(context);
    CHECK(!cache.Ready());
    return true;
}

static bool AllocationFailureFallsBack() {
    Cache cache;
    Context context = KnownContext();
    Activate(cache, context);
    struct FailScope {
        FailScope() { g_fail_allocation = true; }
        ~FailScope() { g_fail_allocation = false; }
    };
    bool stored = true;
    { FailScope failure; stored = cache.Store(Point(), Color()); }
    CHECK(!stored);
    CHECK(cache.Blocked());
    CHECK(!cache.Ready());
    CHECK(cache.Size() == 0);
    ColorBits out;
    CHECK(!cache.TryGet(Point(), out));
    return true;
}

static bool RecordedGameOutputsRemainExact() {
    FILE* input = fopen(g_fixture, "rb");
    CHECK(input != NULL);
    char magic[4];
    uint32_t count = 0;
    Context context = KnownContext();
    bool header = fread(magic, 1, 4, input) == 4 && memcmp(magic, "ACV1", 4) == 0 &&
        fread(&count, sizeof(count), 1, input) == 1 && count == 1694 &&
        fread(context.map_sha256, 1, 32, input) == 32;
    if (!header) { fclose(input); CHECK(header); }
    Cache cache;
    cache.SetEnabled(true);
    unsigned int hits = 0, misses = 0, wrong = 0;
    for (uint32_t i = 0; i < count; ++i) {
        PointBits point;
        ColorBits expected, actual;
        const bool read = fread(&context.sample_count, sizeof(uint32_t), 1, input) == 1 &&
            fread(&context.radiosity_mode, sizeof(uint32_t), 1, input) == 1 &&
            fread(&point, sizeof(point), 1, input) == 1 &&
            fread(&expected, sizeof(expected), 1, input) == 1;
        if (!read) { fclose(input); CHECK(read); }
        cache.SetContext(context);
        if (cache.TryGet(point, actual)) {
            ++hits;
            if (memcmp(&actual, &expected, sizeof(actual))) ++wrong;
        } else {
            ++misses;
            if (!cache.Store(point, expected)) { fclose(input); CHECK(false); }
        }
    }
    const bool exact_end = fgetc(input) == EOF;
    fclose(input);
    printf("  recording: hits=%u misses=%u wrong=%u\n", hits, misses, wrong);
    CHECK(exact_end);
    CHECK(hits == 968 && misses == 726 && wrong == 0);
    CHECK(cache.Size() == 242);
    return true;
}

int main(int argc, char** argv) {
    if (argc != 2) { printf("Usage: cache_core_tests.exe ambient_fixture.bin\n"); return 2; }
    g_fixture = argv[1];
    struct Test { const char* name; bool (*run)(); };
    const Test tests[] = {
        {"disabled-by-default", DisabledByDefault},
        {"unknown-context", RequiresKnownContext},
        {"exact-output-bits", ReturnsExactBits},
        {"unchanged-context", UnchangedContextPreservesEntries},
        {"sampling-invalidation", SampleCountChangeInvalidates},
        {"map-content-invalidation", MapFingerprintChangeInvalidates},
        {"material-renderer-invalidation", MaterialAndRendererChangesInvalidate},
        {"disable-and-unknown-drop", DisableAndUnknownContextDropEntries},
        {"bounded-capacity", CapacityIsBoundedAndEvictsOldest},
        {"conflict-blocks-context", ConflictingResultBlocksContext},
        {"invalid-data-rejected", InvalidNumbersAndSettingsAreRejected},
        {"allocation-failure-fallback", AllocationFailureFallsBack},
        {"real-game-recording", RecordedGameOutputsRemainExact}
    };
    unsigned int failures = 0;
    const unsigned int count = sizeof(tests) / sizeof(tests[0]);
    for (unsigned int i = 0; i < count; ++i) {
        bool passed = false;
        try { passed = tests[i].run(); }
        catch (const std::exception& error) { printf("  unexpected exception: %s\n", error.what()); }
        printf("%s %s\n", passed ? "PASS" : "FAIL", tests[i].name);
        if (!passed) ++failures;
    }
    printf("RESULT tests=%u failures=%u pointer_bytes=%u\n", count, failures, static_cast<unsigned int>(sizeof(void*)));
    return failures ? 1 : 0;
}
