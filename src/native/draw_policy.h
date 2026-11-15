#ifndef SGT_NATIVE_DRAW_POLICY_H
#define SGT_NATIVE_DRAW_POLICY_H
#include <stdint.h>
#include <string.h>
namespace sgt { namespace native {
// Integer-only validation of finite positive float bits keeps even rejected FP
// environments' sticky flags unchanged. This policy does not alter simulation.
inline bool DrawDeadlineCandidate(int before, int host_tick, uint32_t interval,
                                  bool restored, bool single_player, bool demo,
                                  bool map_known, int& replacement) {
    if (!restored || !single_player || demo || !map_known || host_tick<0 ||
        host_tick>=0x7ffffffe || interval<0x3ba3d70au || interval>0x3ca3d70au)
        return false; // inclusive 0.005f .. 0.02f
    const int64_t remaining=int64_t(before)-host_tick;
    // Round 0.25/interval entirely as integer significands. float rounding in
    // the historical probe could change SSE/x87 flags during this guard.
    const unsigned exponent=(interval>>23)&255u;
    const uint64_t denominator=(interval&0x7fffffu)|0x800000u;
    const uint64_t numerator=uint64_t(1)<<(148u-exponent);
    const int maximum=int((numerator+denominator/2)/denominator)+1;
    if (remaining<=1 || remaining>maximum) return false;
    replacement=host_tick+1;
    return true;
}
}}
#endif
