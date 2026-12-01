#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include "../sgt_posix.h"
#endif
#include <new>
#include "shader_reset.h"
#include "boundary_guard.h"
#include "cdll_int.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/materialsystem_config.h"

namespace sgt { namespace shader_reset {
static Scheduler scheduler;
static IVEngineClient* client = NULL;
static IMaterialSystem* materials = NULL;
#ifdef _WIN32
static DWORD owner = 0;
#else
static uint32_t owner = 0;
#endif
static bool initialized = false, callbacks = false, resident = false;
static std::atomic<bool> callback_active(false), foreign_callback(false);
static std::atomic<uint32_t> release_thread(0), restore_thread(0);
// Process-lifetime storage deliberately has no registered static destructor.
// Controlled owner-thread Stop releases its held file/module references. At
// abrupt process detach the OS releases any references still held; no loader or
// SDK work is attempted from DllMain/static destruction.
static MaterialBoundaryGuard* boundary_guard = NULL;
static BoundaryReader* boundary_reader = NULL;
static bool EnsureBoundaryReader() {
    if (boundary_reader) return true;
    if (!boundary_guard) boundary_guard = new (std::nothrow) MaterialBoundaryGuard;
    boundary_reader = boundary_guard; return boundary_reader != NULL;
}
#ifdef SGT_SHADER_RESET_TEST
void SetBoundaryReaderForTests(BoundaryReader* reader) {
    if (!initialized) boundary_reader = reader ? reader : boundary_guard;
}
#endif
#ifdef _WIN32
static bool Owner() { return owner && owner == GetCurrentThreadId(); }
static void Released() {
    if (!callback_active.load()) return;
    const DWORD thread = GetCurrentThreadId(); release_thread.store(thread);
    if (thread != owner) foreign_callback.store(true);
    scheduler.Released();
}
static void Restored(int flags) {
    if (!callback_active.load()) return;
    const DWORD thread = GetCurrentThreadId(); restore_thread.store(thread);
    if (thread != owner) foreign_callback.store(true);
    scheduler.Restored(flags);
}
static bool PinCallbacks() {
    if (resident) return true;
    HMODULE module = NULL;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&Released), &module)) return false;
    resident = true; return true;
}
#else
static bool Owner() { return owner && owner == posix::CurrentThreadId(); }
static void Released() {
    if (!callback_active.load()) return;
    const uint32_t thread = posix::CurrentThreadId(); release_thread.store(thread);
    if (thread != owner) foreign_callback.store(true);
    scheduler.Released();
}
static void Restored(int flags) {
    if (!callback_active.load()) return;
    const uint32_t thread = posix::CurrentThreadId(); restore_thread.store(thread);
    if (thread != owner) foreign_callback.store(true);
    scheduler.Restored(flags);
}
static bool PinCallbacks() {
    if (resident) return true;
    if (!posix::PinAddress(reinterpret_cast<const void*>(&Released))) return false;
    resident = true; return true;
}
#endif
// The later public IsInFrame dispatch is permitted only by the separate exact
// target guard. Failure returns an unknown sample and never calls that slot.
static bool ReadPublicSample(Sample& out) {
    out.frame_state_known = boundary_reader->Read(materials, out.in_frame);
    if (!out.frame_state_known) return true;
#ifdef _WIN32
    __try {
#endif
        out.scene_ready = client->IsConnected() && client->IsInGame() && !client->IsDrawingLoadingImage();
        if (!out.scene_ready) return true;
        out.material_thread_mode = static_cast<int>(materials->GetThreadMode());
        out.serialized = out.material_thread_mode == MATERIAL_SINGLE_THREADED;
        materials->GetBackBufferDimensions(out.width, out.height);
        const MaterialSystem_Config_t& config = materials->GetCurrentConfigForVideoCard();
        out.config_width = config.m_VideoMode.m_Width; out.config_height = config.m_VideoMode.m_Height;
        out.dx_level = config.dxSupportLevel; out.aa_samples = config.m_nAASamples;
        out.aa_quality = config.m_nAAQuality; out.config_flags = config.m_Flags;
        out.resizing = config.Resizing();
        return true;
#ifdef _WIN32
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
#endif
}
static bool PublicCleanup(bool recompute) {
#ifdef _WIN32
    __try {
#endif
        // The supported engine's original public virtual call uses +0x108.
        // The isolated build verifies this typed SDK call compiles to +0x108.
        materials->UncacheUnusedMaterials(recompute); return true;
#ifdef _WIN32
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
#endif
}
class PublicBackend : public Backend {
public:
    virtual bool ReadSample(Sample& out) {
        if (!Owner() || !client || !materials || foreign_callback.load()) return false;
        return ReadPublicSample(out);
    }
    virtual bool UncacheUnusedMaterials(bool recompute) {
        if (!Owner() || !callbacks || !callback_active.load() || foreign_callback.load()) return false;
        return PublicCleanup(recompute);
    }
};
static PublicBackend backend;
void Initialize(void* engine_client, void* material_system) {
    if (initialized) {
        if (!Owner()) return;
        Stop();
    }
#ifdef _WIN32
    owner = GetCurrentThreadId();
#else
    owner = posix::CurrentThreadId();
#endif
    client = static_cast<IVEngineClient*>(engine_client);
    materials = static_cast<IMaterialSystem*>(material_system);
    scheduler.Initialize(); foreign_callback.store(false); release_thread.store(0); restore_thread.store(0);
    initialized = true;
    if (!client || !materials || !EnsureBoundaryReader() || !PinCallbacks()) { scheduler.Stop(); return; }
    boundary_reader->Initialize(materials);
    // The module remains resident even after removable callback deregistration;
    // a callback already copied by a foreign dispatcher can only touch atomics.
    callback_active.store(true);
    materials->AddReleaseFunc(Released); materials->AddRestoreFunc(Restored); callbacks = true;
}
void SetEnabled(bool enabled) { if (initialized && Owner()) scheduler.SetEnabled(enabled); }
void FrameStart(bool materials_patch_applied) {
    if (!initialized || !Owner()) return;
    scheduler.FrameStart(backend, materials_patch_applied, true, true);
}
void LevelInit(const char*) { if (initialized && Owner()) scheduler.LevelTransition(); }
void LevelShutdown() { if (initialized && Owner()) scheduler.LevelTransition(); }
void Stop() {
    if (!initialized || !Owner()) return;
    callback_active.store(false); scheduler.Stop();
    if (callbacks && materials) {
        materials->RemoveReleaseFunc(Released); materials->RemoveRestoreFunc(Restored);
    }
    callbacks = false; client = NULL; materials = NULL; initialized = false;
    if (boundary_reader) boundary_reader->Close();
}
bool RequiresResidence() { return resident; }
bool GetStats(Stats& out) {
    if (!Owner()) return false;
    out = scheduler.Snapshot(); out.callback_registered = callbacks; out.resident = resident;
    out.owner_thread_id = owner; out.last_release_thread_id = release_thread.load();
    out.last_restore_thread_id = restore_thread.load(); out.foreign_callback_thread = foreign_callback.load();
    if (!out.frame_state_known) out.boundary_reason = boundary_reader ? boundary_reader->Reason() :
        "unavailable: material boundary reader not initialized";
    if (out.foreign_callback_thread) out.reason = "unavailable: reset callback occurred off the client owner thread";
    return true;
}
ObservedFeature Observe() {
    ObservedFeature out; Stats stats;
    if (!GetStats(stats)) { out.reason = "unavailable: shader reset observation requires owner thread"; return out; }
    out.reason = stats.reason;
    if (!stats.stopped && callbacks && !stats.foreign_callback_thread && stats.frame_state_known)
        out.flags |= SGT_FEATURE_AVAILABLE;
    // Enabled expresses experimental policy only, never an equivalent-quality
    // result. APPLIED is deliberately not asserted by this unproven adapter.
    if (stats.enabled && !stats.stopped) out.flags |= SGT_FEATURE_PAUSED;
    out.effective_value = 0.0f; return out;
}
}}
