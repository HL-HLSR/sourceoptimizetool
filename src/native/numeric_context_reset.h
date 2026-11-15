#ifndef SGT_NUMERIC_CONTEXT_RESET_H
#define SGT_NUMERIC_CONTEXT_RESET_H
#include "ambient_cache.h"
#include "ambient_context_state.h"
#include "lightstyle_cache_core.h"
#include "map_binding.h"
namespace sgt { namespace native {
// Shared by the real runtime and its rejected-world regression. All caches
// and proof state are discarded; wrong-result latches belong to their owners.
template<size_t ConfigBytes> void ResetNumericContexts(gh_ambient::Cache*ambient,
    gh_style::ShadowCache&styles,AmbientContextSnapshots<ConfigBytes>&inputs,
    WorldProfileProof&proof,bool resetInputs=true){
    if(ambient)ambient->SetContext(gh_ambient::Context());
    styles.Clear();if(resetInputs)inputs.Reset();proof.Reset();
}
}}
#endif
