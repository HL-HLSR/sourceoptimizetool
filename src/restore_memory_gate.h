#ifndef SGT_RESTORE_MEMORY_GATE_H
#define SGT_RESTORE_MEMORY_GATE_H
namespace sgt { namespace memory_gate {
struct Stats { bool configured,enabled;unsigned original_calls,optimized_calls; };
// Configure once before the guarded callsite can point here. No borrowed SDK
// interfaces, heap state or teardown callbacks are retained.
bool Configure(void* original,void* optimized);
void* EntryPoint();
void SetEnabled(bool enabled);
Stats Snapshot();
}}
#endif
