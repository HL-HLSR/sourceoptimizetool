#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../../src/restore_memory_gate.h"
#include <stdio.h>
#include <string.h>
static int failures=0,stock=0,full=0;
static unsigned seen_flags=0;
static void* entry=NULL;
struct Item {int value;};
static int __declspec(naked) Stock() {
    __asm {pushfd}
    __asm {pop eax}
    __asm {mov seen_flags,eax}
    __asm {inc stock}
    __asm {mov eax,[ecx]}
    __asm {add eax,101}
    __asm {ret}
}
static int __declspec(naked) Full() {
    __asm {pushfd}
    __asm {pop eax}
    __asm {mov seen_flags,eax}
    __asm {inc full}
    __asm {mov eax,[ecx]}
    __asm {add eax,202}
    __asm {ret}
}
static int __declspec(naked) __cdecl Invoke(Item*) {
    __asm {mov ecx,[esp+4]}
    __asm {stc}
    __asm {jmp dword ptr [entry]}
}
struct __declspec(align(16)) Fp {unsigned char bytes[512];};
static void Save(Fp* p){__asm {mov eax,p} __asm {fxsave [eax]}}
static void Check(bool good,const char* name){printf("%s %s\n",good?"PASS":"FAIL",name);if(!good)++failures;}
int main(){
    using namespace sgt::memory_gate;
    SetEnabled(true);Check(!Snapshot().enabled,"unconfigured gate cannot become active");
    Check(!Configure(NULL,reinterpret_cast<void*>(&Full)),"missing target rejected");
    Check(Configure(reinterpret_cast<void*>(&Stock),reinterpret_cast<void*>(&Full)),"immutable targets configured");
    Check(!Configure(reinterpret_cast<void*>(&Full),reinterpret_cast<void*>(&Stock)),"target replacement rejected");
    entry=EntryPoint();Item item={314};
    for(int mode=0;mode<8;++mode){
        SetEnabled((mode&1)!=0);const int before_stock=stock,before_full=full;
        Fp before={0},after={0};Save(&before);const int value=Invoke(&item);Save(&after);
        Check(value==314+((mode&1)?202:101),"ECX and return value preserved for selected target");
        Check(stock-before_stock==((mode&1)?0:1)&&full-before_full==((mode&1)?1:0),"exactly one selected target invoked");
        Check((seen_flags&1)!=0,"incoming carry flag preserved");
        Check(!memcmp(before.bytes,after.bytes,sizeof(before.bytes)),"FP and MXCSR unchanged");
    }
    const Stats s=Snapshot();Check(s.original_calls==4&&s.optimized_calls==4,"route counters track actual selected calls");
    printf("gate failures=%d\n",failures);return failures?1:0;
}
