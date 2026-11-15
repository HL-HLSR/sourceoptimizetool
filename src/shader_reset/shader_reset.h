#ifndef SGT_SHADER_RESET_H
#define SGT_SHADER_RESET_H
#include "../config_controller.h"
#include "scheduler.h"

namespace sgt { namespace shader_reset {
// Experimental, default OFF. Borrowed public SDK interfaces; Initialize, all
// control methods, Observe/GetStats and Stop run on Initialize's owner thread.
void Initialize(void* engine_client, void* material_system);
void SetEnabled(bool enabled);
// MUST be called before the real CHLClient::FrameStageNotify(FRAME_START), on
// its main client thread, outside any held material render context. No timer,
// server GameFrame, render-stage or post-draw substitute is supported.
// The exact-target guarded public IsInFrame observer runs even while the repair
// request is disabled. Unknown/true frame state never permits cleanup.
void FrameStart(bool materials_patch_applied);
void LevelInit(const char* map_name);
void LevelShutdown();
void Stop();
ObservedFeature Observe();
bool GetStats(Stats& out);
// Public callback removal has no documented cross-thread rundown contract.
// The adapter pins its tiny callback code before registration; Stop removes
// both callbacks and makes them inert, but process lifetime residence remains.
bool RequiresResidence();
}}
#endif
