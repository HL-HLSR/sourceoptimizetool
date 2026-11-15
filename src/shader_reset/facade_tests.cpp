#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "shader_reset.h"
#include "boundary_guard.h"
#include "materialsystem/materialsystem_config.h"
#include <stdio.h>
#include <thread>
using namespace sgt::shader_reset;
static unsigned failures = 0, checks = 0, calls = 0, dimension_reads = 0;
static unsigned release_adds = 0, release_removes = 0, restore_adds = 0, restore_removes = 0;
static bool true_argument = false;
static int width = 960, height = 540;
static void (*release_callback)() = NULL;
static void (*restore_callback)(int) = NULL;
static MaterialSystem_Config_t config;
class FakeBoundary : public BoundaryReader {
public:
    bool known, inside;
    void* expected;
    FakeBoundary() : known(true), inside(false), expected(NULL) {}
    virtual bool Initialize(void* materials) { expected = materials; return true; }
    virtual void Close() { expected = NULL; }
    virtual bool Read(void* materials, bool& out) {
        if (!known || materials != expected) return false;
        out = inside; return true;
    }
    virtual const char* Reason() const { return "fixture: explicit boundary backend"; }
};
static void Check(bool condition, const char* message) {
    ++checks; if (!condition) ++failures;
    printf("%s %s\n", condition ? "PASS" : "FAIL", message);
}
// The fixture constructs only the exact public slots used by the adapter.
// Every later slot, including IsInFrame, is absent. The explicitly injected
// boundary backend supplies authored state without dispatching a tail slot.
// x86 __fastcall's ignored
// EDX parameter gives these test functions the public __thiscall stack shape.
static bool __fastcall True(void*, void*) { return true; }
static bool __fastcall False(void*, void*) { return false; }
static MaterialThreadMode_t __fastcall Mode(void*, void*) { return MATERIAL_SINGLE_THREADED; }
static const MaterialSystem_Config_t& __fastcall Config(void*, void*) { return config; }
static void __fastcall Dimensions(void*, void*, int& out_width, int& out_height) {
    ++dimension_reads; out_width = width; out_height = height;
}
static void __fastcall AddRelease(void*, void*, void (*callback)()) {
    ++release_adds; release_callback = callback;
}
static void __fastcall RemoveRelease(void*, void*, void (*callback)()) {
    ++release_removes; Check(callback == release_callback, "release callback removal uses exact registered pointer");
    release_callback = NULL;
}
static void __fastcall AddRestore(void*, void*, void (*callback)(int)) {
    ++restore_adds; restore_callback = callback;
}
static void __fastcall RemoveRestore(void*, void*, void (*callback)(int)) {
    ++restore_removes; Check(callback == restore_callback, "restore callback removal uses exact registered pointer");
    restore_callback = NULL;
}
static void __fastcall Cleanup(void*, void*, bool recompute) {
    ++calls; true_argument = recompute;
}
static void Pump(unsigned count) { while (count--) FrameStart(true); }
static void Size(int w, int h) {
    width = w; height = h; config.m_VideoMode.m_Width = w; config.m_VideoMode.m_Height = h;
}
int main() {
    void* client_table[29] = {};
    void* material_table[67] = {};
    client_table[26] = reinterpret_cast<void*>(&True);
    client_table[27] = reinterpret_cast<void*>(&True);
    client_table[28] = reinterpret_cast<void*>(&False);
    material_table[11] = reinterpret_cast<void*>(&Mode);
    material_table[17] = reinterpret_cast<void*>(&Config);
    material_table[31] = reinterpret_cast<void*>(&Dimensions);
    material_table[44] = reinterpret_cast<void*>(&AddRelease);
    material_table[45] = reinterpret_cast<void*>(&RemoveRelease);
    material_table[46] = reinterpret_cast<void*>(&AddRestore);
    material_table[47] = reinterpret_cast<void*>(&RemoveRestore);
    material_table[66] = reinterpret_cast<void*>(&Cleanup);
    struct Object { void** vtable; } fake_client = { client_table }, fake_materials = { material_table };
    FakeBoundary boundary; SetBoundaryReaderForTests(&boundary);
    Size(960, 540); Initialize(&fake_client, &fake_materials); Stats stats;
    Check(GetStats(stats) && stats.callback_registered && !stats.enabled && RequiresResidence(),
        "facade initializes disabled with removable callbacks and honest lifetime residence");
    Pump(3); Size(640, 480); Pump(8);
    Check(calls == 0, "facade default OFF never performs public cleanup");
    SetEnabled(true); Pump(4); Check(calls == 0, "facade enable does not replay disabled resize");
    Size(960, 540); Pump(3); Check(calls == 0, "facade actual public dispatch waits beyond confirmation");
    Pump(1); Check(calls == 1 && true_argument, "facade invokes public slot +0x108 with true exactly once");
    void (*late_release)() = release_callback;
    void (*late_restore)(int) = restore_callback;
    release_callback(); const unsigned before = dimension_reads; Pump(4);
    Check(dimension_reads == before && calls == 1, "facade release event blocks SDK sampling outside callbacks");
    restore_callback(42); Pump(4); GetStats(stats);
    Check(calls == 1 && stats.restore_flags == 42 && stats.last_release_thread_id == GetCurrentThreadId() &&
        stats.last_restore_thread_id == GetCurrentThreadId(), "facade records reset flags and actual callback thread IDs");
    sgt::ObservedFeature observed = Observe();
    Check((observed.flags & SGT_FEATURE_AVAILABLE) && !(observed.flags & SGT_FEATURE_APPLIED),
        "facade observation never claims visually proven application");
    Stop(); late_release(); late_restore(99); Pump(4); GetStats(stats);
    Check(stats.stopped && stats.release_events == 1 && stats.restore_events == 1 && calls == 1 &&
        release_adds == 1 && release_removes == 1 && restore_adds == 1 && restore_removes == 1,
        "Stop removes callbacks and late copied callback pointers remain inert");
    Initialize(&fake_client, &fake_materials); SetEnabled(true); Pump(3);
    std::thread foreign([]() { release_callback(); restore_callback(7); }); foreign.join();
    Size(640, 480); Pump(8); GetStats(stats);
    Check(stats.foreign_callback_thread && calls == 1 && stats.sample_failures != 0,
        "foreign-thread reset callback disqualifies host boundary and blocks repair");
    Stop();
    Initialize(&fake_client, &fake_materials); SetEnabled(true); Pump(3);
    Size(960, 540); boundary.inside = true; Pump(8); GetStats(stats);
    Check(calls == 1 && stats.frame_inside == 8 && stats.pending_generation == 1,
        "facade explicit guarded inside-frame observation prevents pending cleanup");
    boundary.inside = false; Pump(1); GetStats(stats);
    Check(calls == 2 && stats.frame_outside == 5,
        "facade observes outside-frame state again at final public cleanup check");
    Size(800, 600); boundary.known = false; const unsigned prior_dimensions = dimension_reads;
    Pump(8); GetStats(stats);
    Check(calls == 2 && stats.boundary_guard_failures == 8 && dimension_reads == prior_dimensions,
        "facade unknown boundary never dispatches unproven tail or prefix sample");
    boundary.known = true; Pump(4);
    Check(calls == 3, "facade recovered explicit guard restabilizes before new resize cleanup");
    Stop(); SetBoundaryReaderForTests(NULL);
    printf("RESULT checks=%u failures=%u\n", checks, failures); return failures ? 1 : 0;
}
