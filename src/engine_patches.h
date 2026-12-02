#ifndef SGT_ENGINE_PATCHES_H
#define SGT_ENGINE_PATCHES_H
#include <stddef.h>
#include "restore_memory_gate.h"

namespace sgt {
enum PatchId { PATCH_PROGRESS = 0, PATCH_SLEEP, PATCH_MATERIALS, PATCH_RESTORE_HASH, PATCH_COUNT };
enum PatchGuard { GUARD_OK = 0, GUARD_NO_MODULE, GUARD_UNREADABLE,
    GUARD_PE, GUARD_HASH_UNREADABLE, GUARD_HASH_MISMATCH, GUARD_CONTEXT, GUARD_WRITE, GUARD_EXECUTABLE };
enum PatchBytes { BYTES_UNKNOWN, BYTES_ORIGINAL, BYTES_PATCHED };
struct PatchSpec {
    const char* name;
    unsigned rva, length, write_offset, write_length;
    unsigned char original[20], patched[20];
};
struct PatchSample { PatchGuard guard; unsigned length; unsigned char bytes[20]; };
struct PatchState { bool available, applied, owned, foreign, conflict; PatchGuard guard; PatchBytes bytes; };
class PatchIO {
public:
    virtual ~PatchIO() {}
    virtual PatchSample Read(const PatchSpec& spec) = 0;
    /* Compare all context bytes again immediately before writing ONLY the
     * mutation range. False may mean a write happened but verification failed;
     * the controller always rereads and retains ownership of a still-owned byte. */
    virtual bool Write(const PatchSpec& spec, bool enable) = 0;
};
const PatchSpec& GetPatchSpec(PatchId id);
const char* PatchReason(PatchGuard guard);
const char* SupportedEngineSha256();
PatchGuard CheckEnginePe(const unsigned char* data, size_t length);
bool SameSha256(const char* actual, const char* expected);

/* Verdict of the whole-image code check. A check that could not run (file
 * open, allocation) reports no difference: it refuses this one operation and
 * is asked again. Only a located byte difference is final. A first check that
 * never runs is asked kAttempts times, then stays unreadable. */
class CodeGate {
public:
    typedef bool (*Check)(void* module, unsigned* mismatch_rva);
    static const unsigned kAttempts = 8;
    explicit CodeGate(Check check) : check_(check), state_(0), attempts_(0) {}
    void Reset() { state_ = 0; attempts_ = 0; }
    PatchGuard Guard() const;      /* verdict so far, no check */
    PatchGuard Read(void* module); /* one passed check is remembered */
    bool Write(void* module);      /* checked again before every write */
private:
    bool Run(void* module);
    Check check_;
    int state_;
    unsigned attempts_;
};

class GuardedPatch {
public:
    explicit GuardedPatch(PatchId id = PATCH_PROGRESS);
    const PatchState& Refresh(PatchIO& io);
    const PatchState& SetEnabled(bool enable, PatchIO& io);
    const PatchState& state() const { return state_; }
private:
    PatchId id_;
    PatchState state_;
};

/* No SDK interfaces, hooks or target-module writes in construction. */
class EnginePatches {
public:
    EnginePatches();
    ~EnginePatches();
    void Refresh();
    void SetLoad(bool enabled);
    void SetMaterials(bool enabled);
    void SetRestoreMemory(bool enabled, bool idle_bootstrap);
    bool RestoreMemoryInstalled() const;
    bool RestoreMemoryEnabled() const;
    memory_gate::Stats RestoreMemoryStats() const;
    const PatchState& state(PatchId id) const;
private:
    GuardedPatch patches_[PATCH_COUNT];
};
}
#endif
