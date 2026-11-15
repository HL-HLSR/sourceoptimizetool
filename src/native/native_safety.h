#ifndef SGT_NATIVE_SAFETY_H
#define SGT_NATIVE_SAFETY_H
#include "lightstyle_cache_core.h"
#include <stdint.h>
#include <windows.h>

namespace sgt { namespace native {
// A second original execution must reach Confirm even when its result is not
// finite or its captured input is no longer valid. A false result is the
// runtime's permanent conflict signal; a failed first seed merely falls back.
inline bool RecordStyleOriginal(gh_style::ShadowCache& cache,size_t index,
    const gh_style::Key& key,const void* input,size_t input_bytes,
    const void*const output[4],size_t layer_bytes,unsigned layers,bool prior_hit,
    uint32_t post_mxcsr,bool fp_compatible) {
    if(prior_hit)return cache.Confirm(index,key,input,input_bytes,output,
        layer_bytes,layers,post_mxcsr,fp_compatible);
    cache.Remember(index,key,input,input_bytes,output,layer_bytes,layers,
        post_mxcsr,fp_compatible);
    return true;
}

// Owner-thread state. Callbacks only publish atomic renderer/device state;
// they never touch this arm. A reset invalidates the particular restore even
// if the device becomes available again before the next simulation frame.
class RestoreDrawArm {
public:
    RestoreDrawArm():pending_(false),renderer_(0){}
    void Cancel(){pending_=false;}
    void Arm(bool eligible,bool device_available,uint32_t renderer){
        renderer_=renderer;pending_=eligible&&device_available;
    }
    bool Pending()const{return pending_;}
    bool Consume(bool device_available,uint32_t renderer){
        if(!pending_)return false;
        pending_=false;return RendererMatches(device_available,renderer);
    }
    bool RendererMatches(bool device_available,uint32_t renderer)const{
        return device_available&&renderer==renderer_;
    }
private:
    bool pending_;uint32_t renderer_;
};

// Publication and the final deadline CAS share this tiny critical section.
// No Source interface, file, heap, renderer, or user callback is invoked while
// holding it. It serializes our bookkeeping with reset notifications; it is
// not a GPU fence and does not establish physical device quiescence.
class RendererEpochGate {
public:
    RendererEpochGate():available_(1),generation_(1){InitializeSRWLock(&lock_);}
    bool Available()const{return InterlockedCompareExchange(const_cast<volatile LONG*>(&available_),0,0)!=0;}
    uint32_t Generation()const{return static_cast<uint32_t>(InterlockedCompareExchange(const_cast<volatile LONG*>(&generation_),0,0));}
    void Released(){
        AcquireSRWLockExclusive(&lock_);InterlockedExchange(&available_,0);
        InterlockedIncrement(&generation_);ReleaseSRWLockExclusive(&lock_);
    }
    void Restored(){
        AcquireSRWLockExclusive(&lock_);InterlockedIncrement(&generation_);
        InterlockedExchange(&available_,1);ReleaseSRWLockExclusive(&lock_);
    }
    void Changed(){
        AcquireSRWLockExclusive(&lock_);InterlockedIncrement(&generation_);
        ReleaseSRWLockExclusive(&lock_);
    }
    bool TryWriteDeadline(const RestoreDrawArm&arm,volatile LONG*deadline,
        LONG expected,LONG replacement,LONG&prior){
        AcquireSRWLockShared(&lock_);
        const bool stable=arm.RendererMatches(Available(),Generation());
        if(stable)prior=InterlockedCompareExchange(deadline,replacement,expected);
        ReleaseSRWLockShared(&lock_);return stable;
    }
private:
    SRWLOCK lock_;volatile LONG available_,generation_;
    RendererEpochGate(const RendererEpochGate&);RendererEpochGate&operator=(const RendererEpochGate&);
};
}}
#endif
