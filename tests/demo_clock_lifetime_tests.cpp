#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include "../src/demo/recording_clock.h"

// Compile only this fixture and recording_clock.cpp with
// /D_Mtx_destroy=SGT_TestMutexDestroy. It observes the real VC12 destructor and
// still calls the real CRT deallocator; production has no instrumentation.
#undef _Mtx_destroy
extern "C" void __cdecl _Mtx_destroy(_Mtx_t* mutex);
static unsigned destroyed;
extern "C" void __cdecl SGT_TestMutexDestroy(_Mtx_t* mutex) {
    ++destroyed;
    _Mtx_destroy(mutex);
}
typedef int(__thiscall* Tick)(void*);
static Tick cached_tick;
static void* cached_recorder;
static void LateTick() {
    // This callback was registered BEFORE State's first construction. A local
    // static Runtime is already destroyed here. Fail deterministically before
    // touching its freed CRT lock rather than depending on a flaky crash.
    if(destroyed) {
        printf("FAIL late native tick: resident clock mutex was destroyed (%u)\n",destroyed);
        fflush(stdout);ExitProcess(1);
    }
    const int result=cached_tick(cached_recorder);
    if(result!=7) {
        printf("FAIL late native tick: native fallback returned %d, expected 7\n",result);
        fflush(stdout);ExitProcess(1);
    }
    puts("resident demo clock late atexit callback: passed after Disarm");
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    HMODULE module=LoadLibraryExA(argv[1],NULL,DONT_RESOLVE_DLL_REFERENCES);
    if(!module) { printf("LoadLibraryEx failed %lu\n",GetLastError());return 2; }
    unsigned char* engine=reinterpret_cast<unsigned char*>(module);
    *reinterpret_cast<int*>(engine+0x452920)=1;
    *reinterpret_cast<int*>(engine+0x5c7884)=2;
    *reinterpret_cast<int*>(engine+0x3b5630)=100;
    *reinterpret_cast<int*>(engine+0x4528bc)=107;
    cached_recorder=engine+0x3b50f0;
    // Registration precedes Arm and every State() call by construction.
    if(atexit(LateTick)!=0)return 2;
    if(sgt::demo_clock::Arm()!=1)return 2;
    cached_tick=reinterpret_cast<Tick>(*reinterpret_cast<void**>(engine+0x2eff08));
    sgt::demo_clock::Disarm();
    if(cached_tick(cached_recorder)!=7)return 1;
    puts("resident demo clock immediate fallback: passed; late callback pending");
    return 0;
}
