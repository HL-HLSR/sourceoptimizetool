#ifndef SGT_HITCH_ADAPTER_H
#define SGT_HITCH_ADAPTER_H
#include "../include/sgt_api.h"
#include "../include/sgt_trace_api.h"
class ICvar;
namespace sgt { namespace trace_adapter {
bool Initialize(unsigned owner);
void Ready(void* client,void* filesystem,ICvar* cvar);
bool NamesAvailable(ICvar* cvar);
bool NamesRegistered(ICvar* cvar);
const SGT_TraceAPI* Query();
void HostEvent(const SGT_HostEvent* event);
void Pump();
void Shutdown();
}}
#endif
