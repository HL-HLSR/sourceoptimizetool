#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "idle_detour.h"
#include <stdio.h>
typedef int(__cdecl*Function)();
static Function original8=NULL,original9=NULL;
static int __cdecl Replacement8(){return original8()+1;}
static int __cdecl Replacement9(){return original9()+2;}
static int failures=0;
static void Check(bool b,const char*n){printf("%s %s\n",b?"PASS":"FAIL",n);if(!b)++failures;}
static unsigned char*Code(unsigned length,int*value){
    unsigned char*p=static_cast<unsigned char*>(VirtualAlloc(NULL,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    if(!p)return NULL;
    p[0]=0x55;p[1]=0x8b;p[2]=0xec;
    const uintptr_t data=reinterpret_cast<uintptr_t>(value);
    if(length==8){p[3]=0xa1;memcpy(p+4,&data,4);p[8]=0x5d;p[9]=0xc3;}
    else{p[3]=0x8b;p[4]=0x0d;memcpy(p+5,&data,4);p[9]=0x8b;p[10]=0xc1;p[11]=0x5d;p[12]=0xc3;}
    DWORD old=0;if(!VirtualProtect(p,4096,PAGE_EXECUTE_READ,&old)||!FlushInstructionCache(GetCurrentProcess(),p,4096))return NULL;
    return p;
}
int main(){
    static_assert(sizeof(void*)==4,"x86 trampoline test");
    int value=41;unsigned char*p8=Code(8,&value),*p9=Code(9,&value);if(!p8||!p9)return 2;
    Check(reinterpret_cast<Function>(p8)()==41&&reinterpret_cast<Function>(p9)()==41,"decoded synthetic originals execute exact absolute operands");
    sgt::native::IdleDetour bad;unsigned char wrong[9]={0};
    Check(!bad.Prepare(p8,reinterpret_cast<void*>(&Replacement8),wrong,8),"wrong prologue refused before any target write");
    Check(!bad.Prepared(),"refused prologue leaves the detour unprepared");
    sgt::native::IdleDetour d8,d9;
    Check(d8.Prepare(p8,reinterpret_cast<void*>(&Replacement8),p8,8)&&d8.Prepared()&&!d8.Installed(),"8 byte trampoline prepared before any code mutation");
    Check(!d8.Prepare(p8,reinterpret_cast<void*>(&Replacement8),p8,8)&&d8.Prepared()&&!d8.Installed()&&reinterpret_cast<Function>(p8)()==41,
        "prepared detour stays reusable for a later install attempt");
    original8=reinterpret_cast<Function>(d8.Original());
    Check(original8&&original8()==41,"original trampoline callable before branch publication");
    bool installed=false;{sgt::native::IdleThreadFreeze freeze(p8,8);installed=freeze.okay()&&d8.InstallFrozen();}
    Check(installed&&d8.Installed()&&reinterpret_cast<Function>(p8)()==42,"8 byte idle install preserves original and reaches replacement");
    Check(d9.Prepare(p9,reinterpret_cast<void*>(&Replacement9),p9,9),"9 byte ambient prologue accepted");
    original9=reinterpret_cast<Function>(d9.Original());
    {sgt::native::IdleThreadFreeze freeze(p9,9);installed=freeze.okay()&&d9.InstallFrozen();}
    Check(installed&&d9.Installed()&&reinterpret_cast<Function>(p9)()==43,"9 byte idle install preserves original and reaches replacement");
    Check(!d8.InstallFrozen()&&!d8.Prepare(p8,reinterpret_cast<void*>(&Replacement8),p8,8),"installed detour cannot be installed twice");
    unsigned char*spin=static_cast<unsigned char*>(VirtualAlloc(NULL,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    if(!spin)return 3;
    const unsigned char loop[]={0x8b,0x44,0x24,0x04,0x83,0x38,0x00,0x74,0xfb,0x33,0xc0,0xc2,0x04,0x00};
    memcpy(spin,loop,sizeof(loop));DWORD old=0;
    if(!VirtualProtect(spin,4096,PAGE_EXECUTE_READ,&old)||!FlushInstructionCache(GetCurrentProcess(),spin,4096))return 4;
    volatile LONG done=0;HANDLE worker=CreateThread(NULL,0,reinterpret_cast<LPTHREAD_START_ROUTINE>(spin),const_cast<LONG*>(&done),0,NULL);
    if(!worker)return 5;
    Sleep(10);bool blocked=false;{sgt::native::IdleThreadFreeze freeze(spin,9);blocked=!freeze.okay()&&freeze.attempts()==3;}
    Check(blocked,"worker EIP in final prologue instruction refuses write after three attempts");
    InterlockedExchange(&done,1);Check(WaitForSingleObject(worker,1000)==WAIT_OBJECT_0,"refused freeze resumes worker for clean exit");CloseHandle(worker);
    printf("RESULT failures=%d\n",failures);return failures?1:0;
}
