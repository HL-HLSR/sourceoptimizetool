#ifndef SGT_NATIVE_SAFETY_H
#define SGT_NATIVE_SAFETY_H
#include "lightstyle_cache_core.h"
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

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
#ifdef _WIN32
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
#else
    RendererEpochGate():available_(1),generation_(1){pthread_rwlock_init(&lock_,NULL);}
    bool Available()const{return __sync_val_compare_and_swap(const_cast<volatile int*>(&available_),0,0)!=0;}
    uint32_t Generation()const{return static_cast<uint32_t>(__sync_val_compare_and_swap(const_cast<volatile int*>(&generation_),0,0));}
    void Released(){
        pthread_rwlock_wrlock(&lock_);__sync_lock_test_and_set(&available_,0);
        __sync_fetch_and_add(&generation_,1);pthread_rwlock_unlock(&lock_);
    }
    void Restored(){
        pthread_rwlock_wrlock(&lock_);__sync_fetch_and_add(&generation_,1);
        __sync_lock_test_and_set(&available_,1);pthread_rwlock_unlock(&lock_);
    }
    void Changed(){
        pthread_rwlock_wrlock(&lock_);__sync_fetch_and_add(&generation_,1);
        pthread_rwlock_unlock(&lock_);
    }
    bool TryWriteDeadline(const RestoreDrawArm&arm,volatile int32_t*deadline,
        int32_t expected,int32_t replacement,int32_t&prior){
        pthread_rwlock_rdlock(&lock_);
        const bool stable=arm.RendererMatches(Available(),Generation());
        if(stable)prior=__sync_val_compare_and_swap(deadline,expected,replacement);
        pthread_rwlock_unlock(&lock_);return stable;
    }
private:
    pthread_rwlock_t lock_;volatile int available_,generation_;
#endif
    RendererEpochGate(const RendererEpochGate&);RendererEpochGate&operator=(const RendererEpochGate&);
};
}}
#endif
