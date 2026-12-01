#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "restore_memory_gate.h"
namespace sgt { namespace memory_gate {
namespace {
static void* original_target=NULL;
static void* optimized_target=NULL;
static volatile LONG configured=0,enabled=0,original_calls=0,optimized_calls=0;
static void __declspec(naked) Dispatch() {
    __asm {
        pushfd
        cmp dword ptr [enabled],0
        je stock_path
        lock inc dword ptr [optimized_calls]
        popfd
        jmp dword ptr [optimized_target]
    stock_path:
        lock inc dword ptr [original_calls]
        popfd
        jmp dword ptr [original_target]
    }
}
}
bool Configure(void* original,void* optimized) {
    if(!original||!optimized)return false;
    if(InterlockedCompareExchange(&configured,0,0))return original_target==original&&optimized_target==optimized;
    original_target=original;optimized_target=optimized;
    InterlockedExchange(&configured,1);return true;
}
void* EntryPoint(){return reinterpret_cast<void*>(&Dispatch);}
void SetEnabled(bool value){InterlockedExchange(&enabled,value&&InterlockedCompareExchange(&configured,0,0)?1:0);}
Stats Snapshot(){Stats s;s.configured=InterlockedCompareExchange(&configured,0,0)!=0;s.enabled=InterlockedCompareExchange(&enabled,0,0)!=0;s.original_calls=static_cast<unsigned>(InterlockedCompareExchange(&original_calls,0,0));s.optimized_calls=static_cast<unsigned>(InterlockedCompareExchange(&optimized_calls,0,0));return s;}
}}
#else
#include <stddef.h>
#include <stdint.h>
#include "restore_memory_gate.h"
namespace sgt { namespace memory_gate {
namespace {
static void* original_target=NULL;
static void* optimized_target=NULL;
static volatile int configured=0,enabled=0,original_calls=0,optimized_calls=0;
// Linux cdecl gate invoked from CSaveRestore::Finish @ 0x47bf74 (call SaveFree(saveData)).
// In stock mode, forwards directly to SaveFree(saveData).
// In optimized mode, calls CUtlMemory::Purge(saveData + 0x580) to free the leaked outer
// m_Buckets allocation, then calls SaveFree(saveData).
static void Dispatch(void* saveData) {
    typedef void (*Fn)(void*);
    if (__sync_val_compare_and_swap(&enabled, 0, 0) != 0) {
        __sync_fetch_and_add(&optimized_calls, 1);
        if (saveData && optimized_target) {
            reinterpret_cast<Fn>(optimized_target)(static_cast<unsigned char*>(saveData) + 0x580);
        }
        if (original_target) reinterpret_cast<Fn>(original_target)(saveData);
    } else {
        __sync_fetch_and_add(&original_calls, 1);
        if (original_target) reinterpret_cast<Fn>(original_target)(saveData);
    }
}
}
bool Configure(void* original,void* optimized) {
    if(!original||!optimized)return false;
    if(__sync_val_compare_and_swap(&configured,0,0))return original_target==original&&optimized_target==optimized;
    original_target=original;optimized_target=optimized;
    __sync_lock_test_and_set(&configured,1);return true;
}
void* EntryPoint(){return reinterpret_cast<void*>(&Dispatch);}
void SetEnabled(bool value){__sync_lock_test_and_set(&enabled,(value&&__sync_val_compare_and_swap(&configured,0,0))?1:0);}
Stats Snapshot(){
    Stats s;
    s.configured=__sync_val_compare_and_swap(&configured,0,0)!=0;
    s.enabled=__sync_val_compare_and_swap(&enabled,0,0)!=0;
    s.original_calls=static_cast<unsigned>(__sync_val_compare_and_swap(&original_calls,0,0));
    s.optimized_calls=static_cast<unsigned>(__sync_val_compare_and_swap(&optimized_calls,0,0));
    return s;
}
}}
#endif
