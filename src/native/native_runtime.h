#ifndef SGT_NATIVE_RUNTIME_H
#define SGT_NATIVE_RUNTIME_H
#include "../config_controller.h"

namespace sgt { namespace native {
// All entrypoints run on Initialize's owner thread. SDK interfaces are borrowed
// until Stop. No engine initialization or writes occur in construction.
void Initialize(void* engine_client, void* engine_server, void* cvar,
                void* materials, void* filesystem);
void Request(unsigned setting, bool enabled);
void Background(bool background);
ObservedFeature Observe(unsigned setting);
void LevelInit(const char* map_name);
// The caller reads public CGlobalVars::eLoadType at ServerActivate (LevelInit is
// too early) and passes true only for MapLoad_LoadGame.
void ServerActivate(bool restored_game, int max_clients);
void GameFrame(bool simulating);
void LevelShutdown();
void Stop();
bool RequiresResidence();
struct Stats {
    unsigned long long ambient_calls,ambient_reused,ambient_original,ambient_wrong;
    unsigned long long lightmap_calls,lightmap_reused,lightmap_original,lightmap_wrong;
    unsigned long long draw_attempts,draw_changes;
    unsigned ambient_entries,lightmap_entries,lightmap_bytes;
    int last_draw_before,last_draw_after;
    unsigned long long ambient_fp_rejected;
    unsigned ambient_verified,ambient_pre_mxcsr,ambient_post_mxcsr,ambient_pre_control,ambient_post_control;
    unsigned ambient_pre_status,ambient_post_status,ambient_material_generation,ambient_renderer_generation;
    unsigned long long ambient_average_changes,ambient_style_changes,ambient_config_changes,ambient_direction_changes;
    unsigned ambient_cvar_changes;
};
bool GetStats(Stats& out);
}}
#endif
