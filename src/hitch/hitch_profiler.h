#ifndef SGT_HITCH_PROFILER_H
#define SGT_HITCH_PROFILER_H
#include <stddef.h>
#include "../../include/sgt_trace_api.h"
namespace sgt { namespace hitch {
struct Status {
    unsigned enabled,closing,level,threshold;
    unsigned long long events,dropped,hitches;
    unsigned writerError;
    unsigned long long byteCount;
    wchar_t path[1024];
    // Frame rejections are a subset of dropped, not lost ring records. These
    // internal fields do not change the public SGT_TraceAPI1 structure.
    unsigned long long frameAccepted,frameRejected,frameRejectedFp,frameRejectedOwner,frameRejectedLock;
    unsigned long long writerFlushCalls,writerFlushTotalUs,writerFlushMaxUs;
};
bool Initialize(unsigned ownerThread);
const SGT_TraceAPI* GetAPI(unsigned version);
// directory is the mod root; the worker creates diagnostics/sourceoptimizetool.
bool Start(const wchar_t* directory,unsigned thresholdMs,unsigned level,const char* metadata);
void RequestStop(const char* reason);
void Shutdown();
void PumpMain();
void ResourceEvent(const char* path,const char* options);
bool TakeConsoleNotice(char* text,size_t capacity);
bool GetStatus(Status& status);
class Scope {
public:
    Scope(const char* name,const char* detail,const char* file,unsigned line,unsigned flags,unsigned role=0);
    ~Scope();
private:
    unsigned token_;
    Scope(const Scope&);
    Scope& operator=(const Scope&);
};
}}
#endif
