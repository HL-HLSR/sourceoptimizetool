#ifndef SGT_SHADER_RESET_SCHEDULER_H
#define SGT_SHADER_RESET_SCHEDULER_H
#include <atomic>
#include <stdint.h>

namespace sgt { namespace shader_reset {
struct Sample {
    int width, height, material_thread_mode;
    int config_width, config_height, dx_level, aa_samples, aa_quality;
    uint32_t config_flags;
    bool scene_ready, serialized, resizing, frame_state_known, in_frame;
    Sample() : width(0), height(0), material_thread_mode(-1),
        config_width(0), config_height(0), dx_level(0), aa_samples(0), aa_quality(0),
        config_flags(0), scene_ready(false), serialized(false), resizing(false), frame_state_known(false), in_frame(false) {}
};
class Backend {
public:
    virtual ~Backend() {}
    virtual bool ReadSample(Sample& out) = 0;
    // A true result means only that the public call returned, not that image
    // quality was restored. Always invoked with recompute_state_snapshots=true.
    virtual bool UncacheUnusedMaterials(bool recompute_state_snapshots) = 0;
};
struct Stats {
    uint64_t frame_starts, resize_generations, pending_generation;
    uint64_t attempted_generation, attempts, completed, failures;
    uint64_t cancelled, deferred, reentry_rejected, wrong_thread_rejected;
    uint64_t sample_failures, changed_during_call;
    uint64_t frame_inside, frame_outside, boundary_guard_failures;
    uint32_t release_events, restore_events, device_stamp;
    int restore_flags, width, height, anchor_width, anchor_height;
    int material_thread_mode;
    int config_width, config_height, dx_level, aa_samples, aa_quality;
    uint32_t config_flags, owner_thread_id, last_release_thread_id, last_restore_thread_id;
    unsigned stable_frames;
    bool enabled, stopped, transitioning, device_available, faulted;
    bool callback_registered, resident, boundary_qualified, foreign_callback_thread;
    bool frame_state_known, in_frame;
    const char* reason;
    const char* boundary_reason;
    Stats();
};
// No Windows or Source SDK dependency. Callback methods publish atomic state
// only; the owner-thread scheduler drains it at the qualified host boundary.
class Scheduler {
public:
    Scheduler();
    void Initialize();
    void SetEnabled(bool enabled);
    void LevelTransition();
    void Stop();
    void Released();
    void Restored(int flags);
    void FrameStart(Backend& backend, bool materials_patch_applied,
        bool owner_thread = true, bool qualified_boundary = true);
    Stats Snapshot() const;
private:
    std::atomic<bool> active_;
    // Low bit is device availability; remaining bits form one atomic event
    // sequence. Each callback changes both in one CAS, avoiding torn samples.
    std::atomic<uint32_t> device_stamp_, releases_, restores_;
    std::atomic<int> restore_flags_;
    Stats state_;
    bool processing_, have_candidate_, have_anchor_;
    uint32_t stable_stamp_;
    uint64_t pending_frame_;
    Sample candidate_;
    void DeviceEvent(bool available);
    void CancelPending();
    void ResetBaseline();
    void Defer(const char* reason);
    bool ObserveBoundary(const Sample& sample);
};
}}
#endif
