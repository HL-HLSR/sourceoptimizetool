#include "scheduler.h"
#include <stdio.h>
#include <functional>
#include <thread>
using namespace sgt::shader_reset;
static unsigned failures = 0, checks = 0;
static void Check(bool condition, const char* message) {
    ++checks; if (!condition) ++failures;
    printf("%s %s\n", condition ? "PASS" : "FAIL", message);
}
struct Fake : Backend {
    Sample sample;
    unsigned reads, calls;
    bool read_ok, call_ok, recompute;
    std::function<void()> on_read, on_call;
    Fake() : reads(0), calls(0), read_ok(true), call_ok(true), recompute(false) {
        sample.width = sample.config_width = 960; sample.height = sample.config_height = 540;
        sample.material_thread_mode = 0; sample.scene_ready = true; sample.serialized = true;
        sample.frame_state_known = true;
    }
    virtual bool ReadSample(Sample& out) {
        ++reads; if (on_read) on_read(); out = sample; return read_ok;
    }
    virtual bool UncacheUnusedMaterials(bool value) {
        ++calls; recompute = value; if (on_call) on_call(); return call_ok;
    }
    void Size(int width, int height) {
        sample.width = sample.config_width = width; sample.height = sample.config_height = height;
    }
};
struct Fixture {
    Scheduler scheduler; Fake backend;
    explicit Fixture(bool enable = true) {
        scheduler.Initialize(); scheduler.SetEnabled(enable); Pump(3);
    }
    void Frame(bool patch = true) { scheduler.FrameStart(backend, patch); }
    void Pump(unsigned count, bool patch = true) { while (count--) Frame(patch); }
    void Resize() { backend.Size(640, 480); }
};
static void TestDeferral() {
    Fixture f; Check(f.backend.calls == 0 && !f.scheduler.Snapshot().transitioning,
        "initial baseline never performs cleanup");
    f.Resize(); f.Frame(); f.Frame();
    Check(f.backend.calls == 0 && f.scheduler.Snapshot().resize_generations == 0,
        "changed dimensions need three stable frame starts");
    f.Frame();
    Check(f.backend.calls == 0 && f.scheduler.Snapshot().pending_generation == 1,
        "confirmed resize is deferred beyond the confirming frame");
    f.Frame(); Stats s = f.scheduler.Snapshot();
    Check(f.backend.calls == 1 && f.backend.recompute && s.attempted_generation == 1 && s.completed == 1,
        "next stable frame makes one public cleanup with snapshots=true");
    f.Pump(20); Check(f.backend.calls == 1, "unchanged dimensions never repeat cleanup");
    f.backend.Size(960, 540); f.Pump(4);
    Check(f.backend.calls == 2 && f.scheduler.Snapshot().resize_generations == 2,
        "resize back is a distinct once-only generation");
}
static void TestDisabledAndPatch() {
    Fixture f(false); f.Resize(); f.Pump(8);
    Check(!f.scheduler.Snapshot().enabled && f.backend.calls == 0,
        "default-disabled policy never calls cleanup");
    f.scheduler.SetEnabled(true); f.Pump(8);
    Check(f.backend.calls == 0, "enable does not replay an old disabled resize");
    Fixture g; g.Resize(); g.Pump(4, false);
    Check(g.backend.calls == 0 && g.scheduler.Snapshot().pending_generation == 0,
        "unapplied materials patch does not schedule cleanup");
    g.Pump(5); Check(g.backend.calls == 0, "later material application does not replay old resize");
    Fixture h; h.Resize(); h.Pump(3); h.scheduler.SetEnabled(false); h.Pump(5);
    Check(h.backend.calls == 0 && h.scheduler.Snapshot().cancelled == 1,
        "disable cancels a pending resize");
    Fixture j; j.Resize(); j.Pump(3); j.Frame(false); j.Pump(5);
    Check(j.backend.calls == 0 && j.scheduler.Snapshot().cancelled == 1,
        "material patch removal cancels a pending resize");
}
static void TestDeviceEvents() {
    Fixture f; f.Resize(); f.scheduler.Released(); const unsigned reads = f.backend.reads;
    f.Pump(5); Check(f.backend.calls == 0 && f.backend.reads == reads,
        "released device blocks even public dimension sampling");
    f.scheduler.Restored(1); Check(f.backend.calls == 0,
        "release/restore callbacks never perform cleanup");
    f.Pump(3); Check(f.backend.calls == 0, "restored device and dimensions stabilize before repair");
    f.Frame(); Stats s = f.scheduler.Snapshot();
    Check(f.backend.calls == 1 && s.release_events == 1 && s.restore_events == 1 && s.restore_flags == 1,
        "restore flags/events are observed and drained once after unwind");
    Fixture g; g.scheduler.Released(); g.scheduler.Restored(7); g.Pump(8);
    Check(g.backend.calls == 0, "device notification without resolution change does not repair");
    Fixture h; h.Resize(); h.Pump(3); h.scheduler.Released(); h.scheduler.Restored(3); h.Pump(2);
    Check(h.backend.calls == 0, "new reset event restarts stabilization for pending resize");
    h.Frame(); Check(h.backend.calls == 1, "pending resize drains once after new event stabilizes");
}
static void TestTransitionsAndDimensions() {
    Fixture f; f.Resize(); f.Pump(3); f.scheduler.LevelTransition(); f.Pump(8);
    Check(f.backend.calls == 0 && f.scheduler.Snapshot().cancelled == 1,
        "level transition cancels pending work and rebaselines resized output");
    Fixture g; g.Resize(); g.Pump(3); g.backend.sample.scene_ready = false; g.Frame();
    g.backend.sample.scene_ready = true; g.Pump(8);
    Check(g.backend.calls == 0, "loading/disconnected observation rebaselines without a load cleanup");
    Fixture h; h.Resize(); h.Frame(); h.backend.Size(960, 540); h.Pump(6);
    Check(h.backend.calls == 0 && h.scheduler.Snapshot().resize_generations == 0,
        "transient dimension bounce never becomes a resize generation");
    Fixture j; j.Resize(); j.backend.sample.resizing = true; j.Pump(8);
    Check(j.backend.calls == 0, "public config resizing flag blocks cleanup");
    j.backend.sample.resizing = false; j.Pump(4);
    Check(j.backend.calls == 1, "config resizing exit can stabilize and repair");
    Fixture k; k.Resize(); k.Pump(2); k.backend.sample.aa_samples = 2; k.Frame(); k.Frame();
    Check(k.backend.calls == 0, "named config change restarts stability even at fixed dimensions");
    k.Pump(2); Check(k.backend.calls == 1, "stable dimensions and named config drain once");
    Fixture m; m.backend.Size(0, 0); m.Pump(8);
    Check(m.backend.calls == 0, "invalid backbuffer size never triggers cleanup");
}
static void TestExecutionGates() {
    Fixture f; f.Resize(); f.backend.sample.serialized = false; f.backend.sample.material_thread_mode = 2;
    f.Pump(8); Check(f.backend.calls == 0 && f.scheduler.Snapshot().pending_generation == 1,
        "queued rendering retains pending work without calling cleanup");
    f.backend.sample.serialized = true; f.backend.sample.material_thread_mode = 0; f.Pump(3);
    Check(f.backend.calls == 1, "serial material mode must itself stabilize before cleanup");
    Fixture g; g.Resize(); g.Pump(3); unsigned reads = g.backend.reads;
    g.scheduler.FrameStart(g.backend, true, false, true);
    g.scheduler.FrameStart(g.backend, true, true, false);
    Check(g.backend.calls == 0 && g.backend.reads == reads && g.scheduler.Snapshot().wrong_thread_rejected == 1,
        "wrong owner or host boundary never samples or cleans materials");
    g.Frame(); Check(g.backend.calls == 1, "qualified owner boundary can drain the deferred generation");
    Fixture h; h.Resize(); h.backend.read_ok = false; h.Pump(8);
    Check(h.backend.calls == 0 && h.scheduler.Snapshot().sample_failures == 8,
        "public sampling failure blocks execution");
}
static void TestChangingSamples() {
    Fixture f; f.Resize(); bool once = true;
    f.backend.on_read = [&]() { if (once) { once = false; f.scheduler.Released(); f.scheduler.Restored(9); } };
    f.Frame(); Check(f.backend.calls == 0 && f.scheduler.Snapshot().stable_frames == 0,
        "device callback during sampling invalidates the sample");
    f.Pump(4); Check(f.backend.calls == 1, "newer device sample stabilizes before a single attempt");
    Fixture g; g.Resize(); g.Pump(3); const unsigned final_read = g.backend.reads + 2;
    g.backend.on_read = [&]() { if (g.backend.reads == final_read) g.backend.Size(800, 600); };
    g.Frame(); Check(g.backend.calls == 0, "final dimension recheck catches a last-moment size change");
    g.Pump(4); Check(g.backend.calls == 1 && g.scheduler.Snapshot().attempted_generation == 2,
        "new stable size coalesces superseded work into its own generation");
    Fixture h; h.Resize(); h.Pump(3); const unsigned transition_read = h.backend.reads + 2;
    h.backend.on_read = [&]() { if (h.backend.reads == transition_read) h.scheduler.LevelTransition(); };
    h.Frame(); Check(h.backend.calls == 0 && h.scheduler.Snapshot().pending_generation == 0,
        "level transition during final recheck cancels operation");
}
static void TestReentryFailureStop() {
    Fixture f; f.Resize(); f.backend.on_call = [&]() {
        f.Frame(); f.scheduler.Released(); f.scheduler.Restored(11);
    }; f.Pump(4); f.Pump(8); Stats s = f.scheduler.Snapshot();
    Check(f.backend.calls == 1 && s.reentry_rejected == 1 && s.changed_during_call == 1,
        "recursive frame and reset during cleanup never reenter or repeat generation");
    Fixture g; g.backend.call_ok = false; g.Resize(); g.Pump(4); g.backend.Size(800, 600); g.Pump(8);
    g.scheduler.SetEnabled(false); g.scheduler.SetEnabled(true); g.backend.Size(960, 540); g.Pump(8);
    Check(g.backend.calls == 1 && g.scheduler.Snapshot().faulted && g.scheduler.Snapshot().failures == 1,
        "backend failure consumes generation and latches future repair inactive");
    Fixture h; h.Resize(); h.Pump(3); h.scheduler.Stop(); const unsigned reads = h.backend.reads;
    h.scheduler.Released(); h.scheduler.Restored(4); h.Pump(8); s = h.scheduler.Snapshot();
    Check(h.backend.calls == 0 && h.backend.reads == reads && s.stopped && s.cancelled == 1 &&
        s.release_events == 0 && s.restore_events == 0,
        "Stop cancels pending work and makes later callbacks and frames inert");
    Fixture j; j.Resize(); j.backend.on_call = [&]() { j.scheduler.Stop(); }; j.Pump(4); j.Pump(8);
    Check(j.backend.calls == 1 && j.scheduler.Snapshot().stopped,
        "Stop during public call prevents any subsequent execution");
}
static void TestAtomicMailbox() {
    Scheduler scheduler; scheduler.Initialize();
    std::thread releases([&]() { for (unsigned i = 0; i != 10000; ++i) scheduler.Released(); });
    std::thread restores([&]() { for (unsigned i = 0; i != 10000; ++i) scheduler.Restored(1); });
    releases.join(); restores.join(); scheduler.Restored(5); Stats s = scheduler.Snapshot();
    Check(s.release_events == 10000 && s.restore_events == 10001 && s.device_available && s.restore_flags == 5,
        "concurrent callback mailbox preserves events and atomic availability stamp");
}
static void TestGuardedFrameState() {
    Fixture f; f.Resize(); f.backend.sample.in_frame = true; f.Pump(8);
    Stats s = f.scheduler.Snapshot();
    Check(f.backend.calls == 0 && s.frame_inside == 8 && s.pending_generation == 1,
        "guarded IsInFrame true retains pending resize without cleanup");
    f.backend.sample.in_frame = false; f.Frame(); s = f.scheduler.Snapshot();
    Check(f.backend.calls == 1 && s.frame_outside == 5 && s.frame_state_known && !s.in_frame,
        "outside material frame still requires serial stable device and final guarded recheck");
    Fixture g; g.Resize(); g.Pump(3); g.backend.sample.frame_state_known = false; g.Pump(8);
    s = g.scheduler.Snapshot();
    Check(g.backend.calls == 0 && s.boundary_guard_failures == 8 && !s.frame_state_known && s.pending_generation == 1,
        "unknown IsInFrame from failed identity guard blocks cleanup without an unproven call");
    g.backend.sample.frame_state_known = true; g.Pump(3);
    Check(g.backend.calls == 1, "guard recovery restabilizes before pending cleanup");
    Fixture h; h.Resize(); h.Pump(3); const unsigned last_read = h.backend.reads + 2;
    h.backend.on_read = [&]() { if (h.backend.reads == last_read) h.backend.sample.in_frame = true; };
    h.Frame(); s = h.scheduler.Snapshot();
    Check(h.backend.calls == 0 && s.frame_inside == 1 && s.pending_generation == 1,
        "final guarded frame read becoming true cancels this attempt before public cleanup");
    Fixture j; j.Resize(); j.Pump(3); const unsigned last_guard = j.backend.reads + 2;
    j.backend.on_read = [&]() { if (j.backend.reads == last_guard) j.backend.sample.frame_state_known = false; };
    j.Frame(); s = j.scheduler.Snapshot();
    Check(j.backend.calls == 0 && s.boundary_guard_failures == 1 && s.attempts == 0,
        "final identity guard failure is counted and never calls cleanup");
}
int main() {
    TestDeferral(); TestDisabledAndPatch(); TestDeviceEvents(); TestTransitionsAndDimensions();
    TestExecutionGates(); TestChangingSamples(); TestReentryFailureStop(); TestAtomicMailbox(); TestGuardedFrameState();
    printf("RESULT checks=%u failures=%u\n", checks, failures); return failures ? 1 : 0;
}
