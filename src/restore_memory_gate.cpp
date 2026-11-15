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
