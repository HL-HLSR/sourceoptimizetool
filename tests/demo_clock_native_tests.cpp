#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <thread>
#include "../src/demo/recording_clock.h"
static int checks,failures;
#define CHECK(x) { ++checks;if(!(x)) { ++failures;printf("FAIL line %d: %s\n",__LINE__,#x); } }
typedef int(__thiscall* Tick)(void*);
static void WriteByte(unsigned char* at,unsigned char value) {
    DWORD old=0,ignored=0;if(!VirtualProtect(at,1,PAGE_EXECUTE_READWRITE,&old))return;
    *at=value;VirtualProtect(at,1,old,&ignored);FlushInstructionCache(GetCurrentProcess(),at,1);
}
int main(int argc,char** argv) {
    if(argc!=3) { puts("usage: demo_clock_native_tests <engine.dll> good|wrongbytes|wrongslot|wronghash");return 2; }
    // This maps the user's exact shipped DLL into this disposable test process.
    // DONT_RESOLVE_DLL_REFERENCES runs no engine initializer or game code; the
    // only executed engine method is its pure native recording tick getter.
    HMODULE module=LoadLibraryExA(argv[1],NULL,DONT_RESOLVE_DLL_REFERENCES);
    if(!module) { printf("LoadLibraryEx failed %lu\n",GetLastError());return 2; }
    unsigned char* engine=reinterpret_cast<unsigned char*>(module);
    void* recorder=engine+0x3b50f0;
    Tick original=reinterpret_cast<Tick>(engine+0xa4560);
    void** slot=reinterpret_cast<void**>(engine+0x2eff08);
    *reinterpret_cast<int*>(engine+0x452920)=1;
    *reinterpret_cast<int*>(engine+0x5c7884)=2;
    *reinterpret_cast<int*>(engine+0x3b5630)=100; // recorder+native epoch
    *reinterpret_cast<int*>(engine+0x4528bc)=100;
    *reinterpret_cast<int*>(engine+0x6125f8)=1000;
    *reinterpret_cast<int*>(engine+0x3b6a08)=500;
    engine[0x3b573a]=1; // recorder+IsRecording byte
    CHECK(original(recorder)==0);
    if(!strcmp(argv[2],"wronghash")) {
        CHECK(sgt::demo_clock::Arm()==-1);CHECK(*slot==reinterpret_cast<void*>(original));
        CHECK(sgt::demo_clock::ReadError()!=NULL);
    } else if(!strcmp(argv[2],"wrongbytes")) {
        WriteByte(engine+0xa4566,2); // exact clock-context mismatch, no wildcard
        CHECK(sgt::demo_clock::Arm()==-1);CHECK(*slot==reinterpret_cast<void*>(original));
        CHECK(sgt::demo_clock::ReadError()!=NULL);
    } else if(!strcmp(argv[2],"wrongslot")) {
        DWORD old=0,ignored=0;CHECK(VirtualProtect(slot,4,PAGE_READWRITE,&old)!=FALSE);
        *slot=engine+0xa4510;VirtualProtect(slot,4,old,&ignored);
        CHECK(sgt::demo_clock::Arm()==-1);CHECK(*slot==engine+0xa4510);
        CHECK(sgt::demo_clock::ReadError()!=NULL);
    } else {
#ifndef SGT_CLOCK_BASELINE
        // StartRecording marks recording before StartupDemoFile initializes
        // its epoch. A host Snapshot may query during this real pending phase.
        *reinterpret_cast<int*>(engine+0x3b5630)=0;
        *reinterpret_cast<int*>(engine+0x4528bc)=183;
        *reinterpret_cast<int*>(engine+0x6125f8)=422;
        CHECK(sgt::demo_clock::Arm()==1);
        Tick early=reinterpret_cast<Tick>(*slot);CHECK(early(recorder)==183);
        unsigned char file_buffer[32]={};
        *reinterpret_cast<void**>(engine+0x3b5628)=file_buffer; // recorder+CDemoFile buffer
        *reinterpret_cast<int*>(engine+0x3b5630)=188;
        *reinterpret_cast<int*>(engine+0x4528bc)=188;
        *reinterpret_cast<int*>(engine+0x6125f8)=427;
        CHECK(early(recorder)==0);
        *reinterpret_cast<int*>(engine+0x6125f8)=437;CHECK(early(recorder)==10);
        CHECK(sgt::demo_clock::ReadError()==NULL);
        sgt::demo_clock::Disarm();
        *reinterpret_cast<int*>(engine+0x3b5630)=100;
        *reinterpret_cast<int*>(engine+0x4528bc)=100;
        *reinterpret_cast<int*>(engine+0x6125f8)=1000;
        CHECK(sgt::demo_clock::Arm()==1);
#endif
        Tick observed=reinterpret_cast<Tick>(*slot);
        CHECK(observed(recorder)==0);
        // Genuine pause: both simulation and client ticks stay stationary.
        *reinterpret_cast<int*>(engine+0x5c7884)=3;
        *reinterpret_cast<int*>(engine+0x6125f8)=1100;
        CHECK(observed(recorder)==100);
        // Console/unpause: client ticks can run far ahead of the frozen server.
        *reinterpret_cast<int*>(engine+0x5c7884)=2;
        *reinterpret_cast<int*>(engine+0x4528bc)=340;
        *reinterpret_cast<int*>(engine+0x6125f8)=1240;
        CHECK(observed(recorder)==240);
        // Arrival of a server snapshot rewinds the raw client tick counter.
        *reinterpret_cast<int*>(engine+0x4528bc)=105;
        *reinterpret_cast<int*>(engine+0x6125f8)=1300;
        CHECK(observed(recorder)==300);
        *reinterpret_cast<int*>(engine+0x4528bc)=90;
        *reinterpret_cast<int*>(engine+0x6125f8)=1301;
        CHECK(observed(recorder)==301);
        *reinterpret_cast<int*>(engine+0x4528bc)=105;
        // An unrelated object and non-owner thread retain exact native results.
        unsigned char foreign[0x700]={};*reinterpret_cast<int*>(foreign+0x540)=50;
        CHECK(observed(foreign)==55);
        int threaded=-1;std::thread worker([&](){threaded=observed(recorder);});worker.join();CHECK(threaded==5);
        int armed=-2;std::thread wrong_owner([&](){armed=sgt::demo_clock::Arm();});wrong_owner.join();
#ifndef SGT_CLOCK_BASELINE
        CHECK(armed==-1);CHECK(observed(recorder)==301);
        // Retain the projected end tick during close/header generation. Only
        // after native stop completed does the integration call Disarm.
        *reinterpret_cast<int*>(engine+0x6125f8)=1301;CHECK(observed(recorder)==301);
        sgt::demo_clock::Disarm();CHECK(observed(recorder)==5);
        // Explicit new segment can use the identical saved native epoch.
        *reinterpret_cast<int*>(engine+0x3b5630)=105;
        CHECK(sgt::demo_clock::Arm()==1);CHECK(observed(recorder)==0);
        *reinterpret_cast<int*>(engine+0x6125f8)=1310;CHECK(observed(recorder)==9);
        // A native file epoch changed without our record operation: refuse.
        *reinterpret_cast<int*>(engine+0x3b5630)=101;CHECK(observed(recorder)==4);
        CHECK(sgt::demo_clock::ReadError()!=NULL);
        sgt::demo_clock::Disarm();CHECK(observed(recorder)==4);
        // Do not establish an epoch from an invalid signon tick.
        CHECK(sgt::demo_clock::Arm()==1);
        *reinterpret_cast<int*>(engine+0x4528bc)=100;CHECK(observed(recorder)==-1);
        *reinterpret_cast<int*>(engine+0x6125f8)=1400;
        *reinterpret_cast<int*>(engine+0x4528bc)=101;CHECK(observed(recorder)==0);
        *reinterpret_cast<int*>(engine+0x6125f8)=1405;CHECK(observed(recorder)==5);
        // A rollback of the host clock must not be repaired by clamping or
        // hiding it: fall back and emit a recorder integrity error.
        *reinterpret_cast<int*>(engine+0x6125f8)=1399;CHECK(observed(recorder)==0);
        CHECK(sgt::demo_clock::ReadError()!=NULL);
        sgt::demo_clock::Disarm();
        // The player's failing sequence through the real getter: the engine
        // moves its start tick one host tick after the anchor, its clock still
        // reads 0. Same recording: no error, the epoch stays owned.
        int* client_tick=reinterpret_cast<int*>(engine+0x4528bc);
        int* start_tick=reinterpret_cast<int*>(engine+0x3b5630);
        int* host_tick=reinterpret_cast<int*>(engine+0x6125f8);
        *client_tick=6389;*start_tick=6389;*host_tick=505365;
        CHECK(sgt::demo_clock::Arm()==1);CHECK(observed(recorder)==0);
        *client_tick=6390;*start_tick=6390;*host_tick=505366;CHECK(observed(recorder)==0);
        CHECK(sgt::demo_clock::ReadError()==NULL);
        *client_tick=6391;*host_tick=505367;CHECK(observed(recorder)==1);
        // Console-only client extrapolation and rewind after the moved anchor.
        *client_tick=6900;*host_tick=505400;CHECK(observed(recorder)==34);
        *client_tick=6392;*host_tick=505401;CHECK(observed(recorder)==35);
        CHECK(sgt::demo_clock::ReadError()==NULL);
        // Stamped past the anchor, then a start change with native at the anchor
        // value: projection continues, nothing goes backward, no error.
        *client_tick=6500;*start_tick=6500;*host_tick=505402;CHECK(observed(recorder)==36);
        CHECK(sgt::demo_clock::ReadError()==NULL);
        // A start change with native away from the anchor value: refused, native
        // results from here on, and the error names the values.
        *client_tick=6503;*start_tick=6501;*host_tick=505403;CHECK(observed(recorder)==2);
        const char* epoch_error=sgt::demo_clock::ReadError();CHECK(epoch_error!=NULL);
        CHECK(epoch_error&&strstr(epoch_error,"epoch invalid")&&strstr(epoch_error,"2/505403/6501"));
        *host_tick=505404;CHECK(observed(recorder)==2);
        CHECK(sgt::demo_clock::ReadError()==NULL);
        // A new record operation owns a fresh epoch again.
        *client_tick=6600;*start_tick=6600;*host_tick=505500;
        CHECK(sgt::demo_clock::Arm()==1);CHECK(observed(recorder)==0);
        *client_tick=6601;*start_tick=6601;*host_tick=505501;CHECK(observed(recorder)==0);
        *client_tick=6602;*host_tick=505502;CHECK(observed(recorder)==1);
        CHECK(sgt::demo_clock::ReadError()==NULL);
        sgt::demo_clock::Disarm();
#endif
    }
    printf("native demo recording clock: %d checks, %d failures\n",checks,failures);
    return failures?1:0;
}
