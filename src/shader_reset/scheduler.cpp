#include "scheduler.h"

namespace sgt { namespace shader_reset {
static const unsigned kStableFrames = 3;
class ProcessingExit {
    bool& value_;
    ProcessingExit(const ProcessingExit&);
    ProcessingExit& operator=(const ProcessingExit&);
public:
    explicit ProcessingExit(bool& value) : value_(value) {}
    ~ProcessingExit() { value_ = false; }
};
Stats::Stats() : frame_starts(0), resize_generations(0), pending_generation(0),
    attempted_generation(0), attempts(0), completed(0), failures(0), cancelled(0),
    deferred(0), reentry_rejected(0), wrong_thread_rejected(0), sample_failures(0),
    changed_during_call(0), frame_inside(0), frame_outside(0), boundary_guard_failures(0),
    release_events(0), restore_events(0), device_stamp(1),
    restore_flags(0), width(0), height(0), anchor_width(0), anchor_height(0),
    material_thread_mode(-1), config_width(0), config_height(0), dx_level(0),
    aa_samples(0), aa_quality(0), config_flags(0), owner_thread_id(0),
    last_release_thread_id(0), last_restore_thread_id(0), stable_frames(0), enabled(false), stopped(true),
    transitioning(true), device_available(true), faulted(false),
    callback_registered(false), resident(false), boundary_qualified(false), foreign_callback_thread(false),
    frame_state_known(false), in_frame(false),
    reason("unavailable: shader reset adapter not initialized"),
    boundary_reason("unavailable: no guarded frame sample") {}
Scheduler::Scheduler() : active_(false), device_stamp_(1), releases_(0), restores_(0),
    restore_flags_(0), processing_(false), have_candidate_(false), have_anchor_(false),
    stable_stamp_(1), pending_frame_(0) {}
void Scheduler::Initialize() {
    active_.store(false);
    state_ = Stats(); state_.stopped = false;
    state_.reason = "disabled: experimental shader reset requested off";
    processing_ = false; have_candidate_ = false; have_anchor_ = false;
    stable_stamp_ = 1; pending_frame_ = 0;
    device_stamp_.store(1); releases_.store(0); restores_.store(0); restore_flags_.store(0);
    active_.store(true);
}
void Scheduler::CancelPending() {
    if (state_.pending_generation) ++state_.cancelled;
    state_.pending_generation = 0; pending_frame_ = 0;
}
void Scheduler::ResetBaseline() {
    CancelPending(); have_anchor_ = false; have_candidate_ = false;
    state_.stable_frames = 0; state_.anchor_width = 0; state_.anchor_height = 0;
}
void Scheduler::SetEnabled(bool enabled) {
    state_.enabled = enabled;
    if (!enabled) {
        CancelPending(); state_.reason = "disabled: experimental shader reset requested off";
    }
}
void Scheduler::LevelTransition() {
    if (state_.stopped) return;
    ResetBaseline(); state_.transitioning = true;
    state_.reason = "deferred: level transition; establish a new baseline";
}
void Scheduler::Stop() {
    active_.store(false); CancelPending(); state_.stopped = true;
    state_.reason = "stopped: shader reset callbacks inert";
}
void Scheduler::DeviceEvent(bool available) {
    uint32_t old = device_stamp_.load();
    while (!device_stamp_.compare_exchange_weak(old,
        ((old + 2u) & ~uint32_t(1)) | (available ? 1u : 0u))) {}
}
void Scheduler::Released() {
    if (!active_.load()) return;
    releases_.fetch_add(1); DeviceEvent(false);
}
void Scheduler::Restored(int flags) {
    if (!active_.load()) return;
    restore_flags_.store(flags); restores_.fetch_add(1); DeviceEvent(true);
}
void Scheduler::Defer(const char* reason) {
    ++state_.deferred; state_.reason = reason;
}
bool Scheduler::ObserveBoundary(const Sample& sample) {
    state_.frame_state_known = sample.frame_state_known;
    state_.in_frame = sample.in_frame;
    if (!sample.frame_state_known) {
        ++state_.boundary_guard_failures;
        state_.boundary_reason = "unavailable: public IsInFrame identity guard failed";
        return false;
    }
    if (sample.in_frame) ++state_.frame_inside;
    else ++state_.frame_outside;
    state_.boundary_reason = sample.in_frame ? "observed: material IsInFrame true" : "observed: material IsInFrame false";
    return true;
}
static bool SameConfig(const Sample& a, const Sample& b) {
    return a.config_width == b.config_width && a.config_height == b.config_height &&
        a.dx_level == b.dx_level && a.aa_samples == b.aa_samples &&
        a.aa_quality == b.aa_quality && a.config_flags == b.config_flags &&
        a.material_thread_mode == b.material_thread_mode;
}
Stats Scheduler::Snapshot() const {
    Stats out = state_;
    out.device_stamp = device_stamp_.load();
    out.device_available = (out.device_stamp & 1u) != 0;
    out.release_events = releases_.load(); out.restore_events = restores_.load();
    out.restore_flags = restore_flags_.load(); return out;
}
void Scheduler::FrameStart(Backend& backend, bool patch, bool owner, bool boundary) {
    if (!owner) { ++state_.wrong_thread_rejected; return; }
    if (processing_) { ++state_.reentry_rejected; return; }
    if (state_.stopped) return;
    ++state_.frame_starts; state_.boundary_qualified = boundary;
    if (!boundary) { Defer("deferred: host frame boundary is not qualified"); return; }
    processing_ = true;
    ProcessingExit exit(processing_);
    const uint32_t stamp = device_stamp_.load();
    if (!(stamp & 1u)) {
        state_.stable_frames = 0;
        Defer("deferred: material device released"); return;
    }
    Sample sample;
    if (!backend.ReadSample(sample)) {
        ++state_.sample_failures; state_.stable_frames = 0;
        Defer("deferred: public frame sample unavailable"); return;
    }
    if (!ObserveBoundary(sample)) {
        state_.stable_frames = 0;
        Defer("deferred: public IsInFrame identity guard failed"); return;
    }
    state_.material_thread_mode = sample.material_thread_mode;
    state_.config_width = sample.config_width; state_.config_height = sample.config_height;
    state_.dx_level = sample.dx_level; state_.aa_samples = sample.aa_samples;
    state_.aa_quality = sample.aa_quality; state_.config_flags = sample.config_flags;
    if (device_stamp_.load() != stamp) {
        state_.stable_frames = 0;
        Defer("deferred: device event during frame sample"); return;
    }
    if (!sample.scene_ready) {
        ResetBaseline(); state_.transitioning = true;
        Defer("deferred: client loading or disconnected"); return;
    }
    if (sample.width <= 0 || sample.height <= 0 || sample.resizing) {
        state_.stable_frames = 0;
        Defer("deferred: backbuffer invalid or material config is resizing"); return;
    }
    if (!have_candidate_ || state_.width != sample.width || state_.height != sample.height) {
        CancelPending(); have_candidate_ = true;
        state_.width = sample.width; state_.height = sample.height;
        state_.stable_frames = 1; stable_stamp_ = stamp; candidate_ = sample;
    } else if (stable_stamp_ != stamp || !SameConfig(candidate_, sample)) {
        stable_stamp_ = stamp; state_.stable_frames = 1;
        candidate_ = sample;
    } else if (state_.stable_frames < kStableFrames) ++state_.stable_frames;
    if (state_.stable_frames < kStableFrames) {
        Defer("deferred: backbuffer/device must stabilize across frame starts"); return;
    }
    if (!have_anchor_) {
        have_anchor_ = true; state_.anchor_width = sample.width; state_.anchor_height = sample.height;
        state_.transitioning = false;
        state_.reason = "ready: initial/level baseline; no resize repair scheduled"; return;
    }
    if (state_.anchor_width != sample.width || state_.anchor_height != sample.height) {
        state_.anchor_width = sample.width; state_.anchor_height = sample.height;
        ++state_.resize_generations;
        if (state_.enabled && patch && !state_.faulted) {
            state_.pending_generation = state_.resize_generations;
            pending_frame_ = state_.frame_starts;
            Defer("deferred: confirmed resize; wait for next frame start"); return;
        }
    }
    if (!state_.enabled) {
        CancelPending(); state_.reason = "disabled: experimental shader reset requested off"; return;
    }
    if (!patch) {
        CancelPending(); state_.reason = "idle: material optimization is not applied"; return;
    }
    if (state_.faulted) {
        CancelPending(); state_.reason = "failed: public cleanup failed; adapter latched inactive"; return;
    }
    if (!state_.pending_generation) {
        state_.reason = "ready: no confirmed resolution change pending"; return;
    }
    if (sample.in_frame) {
        Defer("deferred: guarded public IsInFrame is true"); return;
    }
    if (pending_frame_ >= state_.frame_starts) {
        Defer("deferred: notification/confirmation frame has not unwound"); return;
    }
    if (!sample.serialized) {
        Defer("deferred: material mode is queued; serial frame boundary required"); return;
    }
    const uint64_t generation = state_.pending_generation;
    Sample final_sample;
    if (!backend.ReadSample(final_sample)) {
        ++state_.sample_failures;
        Defer("deferred: final public frame sample unavailable"); return;
    }
    if (!ObserveBoundary(final_sample)) {
        state_.stable_frames = 0;
        Defer("deferred: final public IsInFrame identity guard failed"); return;
    }
    if (state_.stopped || state_.transitioning || !state_.enabled ||
        state_.pending_generation != generation || !final_sample.scene_ready || !final_sample.serialized || final_sample.resizing ||
        final_sample.in_frame ||
        final_sample.width != sample.width || final_sample.height != sample.height ||
        !SameConfig(sample, final_sample) ||
        device_stamp_.load() != stamp) {
        state_.stable_frames = 0;
        Defer("deferred: final frame/device sample changed"); return;
    }
    // Consume before calling out: failure, recursive FrameStart, or a callback
    // during the operation must never cause a second attempt for this resize.
    state_.attempted_generation = state_.pending_generation;
    state_.pending_generation = 0; pending_frame_ = 0; ++state_.attempts;
    const bool returned = backend.UncacheUnusedMaterials(true);
    if (returned) ++state_.completed;
    else { ++state_.failures; state_.faulted = true; }
    if (state_.stopped) return;
    if (device_stamp_.load() != stamp) {
        ++state_.changed_during_call; state_.stable_frames = 0;
        state_.reason = "unproven: device changed during public cleanup; no reentry";
    } else state_.reason = returned ?
        "experimental: public snapshot cleanup returned; visual result unproven" :
        "failed: public cleanup failed; adapter latched inactive";
}
}}
