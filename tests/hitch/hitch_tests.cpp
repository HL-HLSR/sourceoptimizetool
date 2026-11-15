#include "../../src/hitch/hitch_profiler.h"
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
using namespace sgt::hitch;
static int failures;
static void Check(bool ok,const char* expression,int line) { if(!ok) { printf("FAIL %d %s\n",line,expression); ++failures; } }
#define CHECK(x) Check(!!(x),#x,__LINE__)
static const SGT_TraceAPI* api;
static wchar_t root[1024];
static Status status;
static char* Report() {
    for(unsigned attempt=0;attempt<100;++attempt) { if(GetStatus(status)) break; Sleep(1); }
    HANDLE file=CreateFileW(status.path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,0,OPEN_EXISTING,0,0);
    if(file==INVALID_HANDLE_VALUE) return 0;
    DWORD size=GetFileSize(file,0),read=0;
    char* bytes=(char*)malloc((size_t)size+1);
    if(bytes) { ReadFile(file,bytes,size,&read,0); bytes[read]=0; }
    CloseHandle(file); return bytes;
}
static bool WaitClosed() {
    DWORD start=GetTickCount();
    do { if(GetStatus(status)&&!status.closing&&!status.enabled) return true; Sleep(10); } while(GetTickCount()-start<3000);
    return false;
}
static void Stop() { DWORD before=GetTickCount(); RequestStop("fixture"); CHECK(GetTickCount()-before<100); CHECK(WaitClosed()); }
// Removing producer FP restoration must break this test, even with nonempty x87.
static void CheckFp() {
    __declspec(align(16)) unsigned char initial[512]={0},before[512]={0},after[512]={0};
    __declspec(align(16)) unsigned values[4]={0x12345678,0xabcdef01,0x87654321,0x10fedcba};
    unsigned mxcsr=0x5fa1;
    unsigned short control=0x077f;
    __asm { fxsave initial
            fninit
            fldcw control
            ldmxcsr mxcsr
            fld1
            fldpi
            movaps xmm0,values
            movaps xmm1,values
            movaps xmm2,values
            movaps xmm3,values
            movaps xmm4,values
            movaps xmm5,values
            movaps xmm6,values
            movaps xmm7,values
            fxsave before }
    unsigned token=api->Begin(1,"fp","preserve","fp.cpp",1,SGT_TRACE_AGGREGATE);
    api->End(token);
    unsigned deepToken=api->Begin(1,"fp deep gate",0,0,0,SGT_TRACE_DEEP);
    api->End(deepToken);
    api->Mark(1,"fp mark","detail");
    api->Frame(SGT_TRACE_INGAME|SGT_TRACE_FOREGROUND,"fp_map",32);
    ResourceEvent("materials/fp.vmt","r");
    __asm { fxsave after
            fxrstor initial }
    CHECK(memcmp(before,after,416)==0);
}
static void CheckUnmaskedFp() {
    __declspec(align(16)) unsigned char initial[512]={0},before[512]={0},after[512]={0};
    unsigned mxcsr=0x1f00;
    __asm { fxsave initial
            ldmxcsr mxcsr
            fxsave before }
    unsigned token=api->Begin(0,"unsupported FP",0,0,0,0);
    __asm { fxsave after
            fxrstor initial }
    CHECK(token==0); CHECK(memcmp(before,after,416)==0);
}
static void CheckCancelledEnds() {
    __declspec(align(16)) unsigned char initial[512]={0},before[512]={0},after[512]={0};
    __declspec(align(16)) unsigned values[4]={0x12345678,0xabcdef01,0x87654321,0x10fedcba};
    api->Frame(SGT_TRACE_INGAME|SGT_TRACE_FOREGROUND,"cancel_map",40);
    for(unsigned iteration=0;iteration<128;++iteration) {
        unsigned token=api->Begin(0,"cancel_transition",0,"cancel.cpp",1,0);
        for(unsigned retry=0;!token&&retry<10;++retry) { Sleep(1); token=api->Begin(0,"cancel_transition",0,"cancel.cpp",1,0); }
        CHECK(token!=0); if(!token) break;
        unsigned mxcsr=(iteration&1)?0x5fa0:0x5f00;
        unsigned short control=(iteration&1)?0x077e:0x077f;
        __asm { fxsave initial
                fninit
                fldcw control
                ldmxcsr mxcsr
                fld1
                fldpi
                movaps xmm0,values
                movaps xmm1,values
                movaps xmm2,values
                movaps xmm3,values
                movaps xmm4,values
                movaps xmm5,values
                movaps xmm6,values
                movaps xmm7,values
                fxsave before }
        api->End(token);
        __asm { fxsave after
                fxrstor initial }
        CHECK(memcmp(before,after,416)==0);
    }
    unsigned recovered=api->Begin(0,"after mask transitions",0,0,0,0);
    CHECK(recovered!=0); api->End(recovered);
    api->Frame(SGT_TRACE_INGAME|SGT_TRACE_FOREGROUND,"cancel_map",41);
    Sleep(40);
    api->Frame(SGT_TRACE_INGAME|SGT_TRACE_FOREGROUND,"cancel_map",42);
}
static void CheckCancellationReport(const char* report) {
    CHECK(report&&strstr(report,"canceled_scopes=128")&&strstr(report,"duration_us=unknown"));
    CHECK(report&&!strstr(report,"stat name=[cancel_transition]"));
    const char* cursor=report,*last=0;
    while(cursor&&(cursor=strstr(cursor,"coverage known_scope_us="))!=0) { last=cursor; ++cursor; }
    unsigned long long known=1,unknown=0;
    CHECK(last&&sscanf(last,"coverage known_scope_us=%I64u unattributed_us=%I64u",&known,&unknown)==2);
    CHECK(known==0&&unknown>=20000);
}
static DWORD WINAPI ResourceThread(void*) {
    CHECK(api->Begin(0,"wrong thread",0,0,0,0)==0);
    for(unsigned i=0;i<100;++i) ResourceEvent("materials/worker_thread.vmt","rb");
    return 0;
}
static DWORD WINAPI FloodThread(void*) { for(unsigned i=0;i<200000;++i) ResourceEvent("materials/contention.vmt","r"); return 0; }
// Standalone fixture only: a suspended writer proves Shutdown retains live state
// at its deadline. No suspension or thread enumeration is shipped in the core.
static HANDLE FindWorker() {
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0),worker=0;
    THREADENTRY32 entry={0}; entry.dwSize=sizeof entry;
    if(Thread32First(snapshot,&entry)) do {
        if(entry.th32OwnerProcessID==GetCurrentProcessId()&&entry.th32ThreadID!=GetCurrentThreadId()) {
            worker=OpenThread(THREAD_SUSPEND_RESUME|THREAD_QUERY_INFORMATION,FALSE,entry.th32ThreadID);
            if(worker&&GetThreadPriority(worker)==THREAD_PRIORITY_BELOW_NORMAL) break;
            if(worker) { CloseHandle(worker); worker=0; }
        }
    } while(Thread32Next(snapshot,&entry));
    CloseHandle(snapshot); return worker;
}
int main(int argc,char** argv) {
    wchar_t cwd[800]; GetCurrentDirectoryW(800,cwd);
    _snwprintf_s(root,1024,_TRUNCATE,L"%s\\out\\fixture-%lu",cwd,GetCurrentProcessId());
    CHECK(Initialize(GetCurrentThreadId())); api=GetAPI(1); CHECK(api!=0); CHECK(GetAPI(2)==0);
    if(!api) return 1;
    CHECK(api->size==sizeof(SGT_TraceAPI)); CHECK(api->IsEnabled()==0);
    CHECK(api->Begin(0,"off",0,0,0,0)==0);
    CHECK(Start(root,20,1,"fixture metadata"));
    if(!api->IsEnabled()) return 1;
    bool ready=false; DWORD readyStart=GetTickCount();
    do { char* header=Report(); ready=header&&strstr(header,"module_inventory_complete"); free(header); if(!ready) Sleep(10); } while(!ready&&GetTickCount()-readyStart<5000);
    CHECK(ready);
    CHECK(!Start(root,20,1,"duplicate")); CHECK(api->Begin(0,"deep",0,0,0,SGT_TRACE_DEEP)==0);
    api->Frame(SGT_TRACE_INGAME|SGT_TRACE_FOREGROUND,"fixture_map",10);
    CheckFp();
    if(argc>1&&!strcmp(argv[1],"fp")) { Stop(); printf("FP producer fixture: %s\n",failures?"FAIL":"PASS"); return failures?1:0; }
    if(argc>1&&!strcmp(argv[1],"cancel")) { CheckCancelledEnds(); Stop(); char* canceled=Report(); CheckCancellationReport(canceled); free(canceled); printf("FP cancellation fixture: %s\n",failures?"FAIL":"PASS"); return failures?1:0; }
    unsigned outer=api->Begin(0,"outer","inclusive","fixture.cpp",12,0);
    unsigned inner=api->Begin(0,"namedSleep","stall","fixture.cpp",13,0);
    Sleep(130);
    char* live=Report();
    for(unsigned retry=0;retry<25&&(!live||!strstr(live,"namedSleep"));++retry) { free(live); Sleep(20); live=Report(); }
    CHECK(live&&strstr(live,"watchdog")&&strstr(live,"namedSleep")); free(live);
    bool watchdogNotice=false; char pending[256];
    while(TakeConsoleNotice(pending,sizeof pending)) if(strstr(pending,"watchdog")) watchdogNotice=true;
    CHECK(watchdogNotice);
    api->End(inner); api->End(outer);
    api->Frame(SGT_TRACE_INGAME|SGT_TRACE_FOREGROUND,"fixture_map",11);
    Sleep(40); api->Frame(SGT_TRACE_PAUSED,"fixture_map",11);
    unsigned tokens[66];
    for(unsigned i=0;i<66;++i) tokens[i]=api->Begin(0,"nested",0,0,0,0);
    CHECK(tokens[63]!=0&&tokens[64]==0&&tokens[65]==0);
    for(int i=65;i>=0;--i) api->End(tokens[i]);
    api->Mark(0,"copied\nmark","safe\rdetail");
    for(unsigned j=0;j<150000;++j) api->Mark(0,"overflow","bounded");
    GetStatus(status); CHECK(status.dropped>0);
    Stop();
    char* report=Report();
    CHECK(report&&strstr(report,"inclusive")&&strstr(report,"unattributed")&&strstr(report,"paused"));
    CHECK(report&&strstr(report,"resource_open")&&strstr(report,"not timed reads"));
    CHECK(report&&strstr(report,"module_filehash name=[process.exe] sha256=")&&strstr(report,"not_memory_image=1"));
    CHECK(report&&strstr(report,"process_sample")&&strstr(report,"private_bytes="));
    CHECK(report&&strstr(report,"summary")&&strstr(report,"copied mark"));
    const char* coverage=report; bool coverageMatched=false;
    while(coverage&&(coverage=strstr(coverage,"coverage known_scope_us="))!=0) {
        unsigned long long known=0,unknown=0;
        if(sscanf(coverage,"coverage known_scope_us=%I64u unattributed_us=%I64u",&known,&unknown)==2&&known>=100000&&unknown<50000) coverageMatched=true;
        ++coverage;
    }
    CHECK(coverageMatched);
    CHECK(status.byteCount<=16ULL*1024*1024);
    free(report);
    CHECK(Start(root,5,2,"restart"));
    unsigned deep=api->Begin(0,"deep",0,0,0,SGT_TRACE_DEEP); CHECK(deep!=0); api->End(deep);
    CheckFp(); CheckUnmaskedFp();
    CheckCancelledEnds();
    HANDLE resourceThread=CreateThread(0,0,ResourceThread,0,0,0); CHECK(resourceThread!=0);
    if(resourceThread) { CHECK(WaitForSingleObject(resourceThread,1000)==WAIT_OBJECT_0); CloseHandle(resourceThread); }
    HANDLE flood=CreateThread(0,0,FloodThread,0,0,0); CHECK(flood!=0);
    for(unsigned aggregate=0;aggregate<50000;++aggregate) { unsigned t=api->Begin(0,"contended aggregate",0,0,0,SGT_TRACE_AGGREGATE); api->End(t); }
    if(flood) { CHECK(WaitForSingleObject(flood,5000)==WAIT_OBJECT_0); CloseHandle(flood); }
    Sleep(40); unsigned recovered=api->Begin(0,"after contention",0,0,0,0); CHECK(recovered!=0); api->End(recovered);
    Stop(); report=Report(); CHECK(report&&strstr(report,"materials/worker_thread.vmt")&&strstr(report,"unfinished_spans=0")); CheckCancellationReport(report); free(report);
    wchar_t bad[1024]; _snwprintf_s(bad,1024,_TRUNCATE,L"%s\\out\\blocker-%lu",cwd,GetCurrentProcessId());
    HANDLE blocker=CreateFileW(bad,GENERIC_WRITE,0,0,CREATE_ALWAYS,0,0); CHECK(blocker!=INVALID_HANDLE_VALUE); CloseHandle(blocker);
    CHECK(Start(bad,20,1,"file failure")); Sleep(100); CHECK(WaitClosed()); GetStatus(status); CHECK(status.writerError!=0);
    CHECK(Start(root,5,1,"cap"));
    DWORD start=GetTickCount();
    do { for(unsigned k=0;k<10000;++k) ResourceEvent("materials/long_bounded_resource_name_used_to_exercise_report_truncation/fixture.vmt","open-only correlation"); Sleep(5); GetStatus(status); } while(api->IsEnabled()&&GetTickCount()-start<30000);
    Stop(); GetStatus(status); CHECK(status.byteCount<=16ULL*1024*1024); CHECK(status.byteCount>15ULL*1024*1024);
    report=Report(); CHECK(report&&strstr(report,"TRUNCATED")&&strstr(report,"summary")); free(report);
    char notice[256]; CHECK(TakeConsoleNotice(notice,sizeof notice));
    CHECK(Start(root,10000,1,"shutdown deadline")); Sleep(40);
    HANDLE worker=FindWorker(); CHECK(worker!=0);
    if(worker) {
        CHECK(SuspendThread(worker)!=(DWORD)-1);
        DWORD deadline=GetTickCount(); Shutdown(); DWORD elapsed=GetTickCount()-deadline;
        CHECK(elapsed>=900&&elapsed<1100);
        CHECK(ResumeThread(worker)!=(DWORD)-1); CloseHandle(worker); CHECK(WaitClosed());
    }
    DWORD shutdown=GetTickCount(); Shutdown(); CHECK(GetTickCount()-shutdown<1100);
    printf("hitch core: %s (%d failures)\n",failures?"FAIL":"PASS",failures); return failures?1:0;
}
