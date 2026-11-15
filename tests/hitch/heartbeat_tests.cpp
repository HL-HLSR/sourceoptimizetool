// Standalone fixture includes the real core in this translation unit so tests
// can hold its actual try-lock. No test hooks are compiled into the addon.
#include "../../src/hitch/hitch_profiler.cpp"
#include <tlhelp32.h>
#include <stdlib.h>
using namespace sgt::hitch;
static int failures;
static const SGT_TraceAPI* trace;
static wchar_t fixtureRoot[1024];
static void Check(bool ok,const char* expression,int line) { if(!ok) { printf("FAIL %d %s\n",line,expression); ++failures; } }
#define CHECK(x) Check(!!(x),#x,__LINE__)
static bool ReadStatus(Status& status) {
    for(unsigned i=0;i<100;++i) { if(GetStatus(status)) return true; Sleep(1); }
    return false;
}
static bool CheckStatusBeforeInitialization() {
    Status status={0}; bool have=false;
    // Catch an introduced QPC-frequency divide-by-zero without invoking WER.
    __try { have=GetStatus(status); } __except(EXCEPTION_EXECUTE_HANDLER) { have=false; }
    CHECK(have); if(!have) return false;
    CHECK(status.writerFlushCalls==0&&status.writerFlushTotalUs==0&&status.writerFlushMaxUs==0);
    return true;
}
static char* ReadReport() {
    Status status={0}; if(!ReadStatus(status)) return 0;
    HANDLE file=CreateFileW(status.path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,0,OPEN_EXISTING,0,0);
    if(file==INVALID_HANDLE_VALUE) return 0;
    DWORD size=GetFileSize(file,0),read=0; char* report=(char*)malloc((size_t)size+1);
    if(report) { ReadFile(file,report,size,&read,0); report[read]=0; }
    CloseHandle(file); return report;
}
static bool StartCapture(const char* metadata,unsigned thresholdMs=10) {
    if(!Start(fixtureRoot,thresholdMs,1,metadata)) return false;
    DWORD began=GetTickCount(); bool ready=false;
    do { char* report=ReadReport(); ready=report&&strstr(report,"module_inventory_complete"); free(report); if(!ready) Sleep(10); } while(!ready&&GetTickCount()-began<5000);
    return ready;
}
static bool StopCapture() {
    RequestStop("heartbeat fixture"); DWORD began=GetTickCount(); Status status={0};
    do { if(ReadStatus(status)&&!status.enabled&&!status.closing) return true; Sleep(10); } while(GetTickCount()-began<5000);
    return false;
}
static HANDLE PauseWriter() {
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0),worker=0;
    THREADENTRY32 entry={0}; entry.dwSize=sizeof entry;
    if(Thread32First(snapshot,&entry)) do {
        if(entry.th32OwnerProcessID==GetCurrentProcessId()&&entry.th32ThreadID!=GetCurrentThreadId()) {
            HANDLE candidate=OpenThread(THREAD_SUSPEND_RESUME|THREAD_QUERY_INFORMATION,FALSE,entry.th32ThreadID);
            if(candidate&&GetThreadPriority(candidate)==THREAD_PRIORITY_BELOW_NORMAL) { worker=candidate; break; }
            if(candidate) CloseHandle(candidate);
        }
    } while(Thread32Next(snapshot,&entry));
    CloseHandle(snapshot);
    if(worker) {
        // Owning the lock before suspension ensures it cannot be left owned by
        // the writer. Suspension is fixture infrastructure, never shipped.
        bool acquired=false; for(unsigned i=0;i<100&&!acquired;++i) { acquired=sgt::hitch::Lock(); if(!acquired) Sleep(1); }
        if(!acquired) { CloseHandle(worker); return 0; }
        DWORD previous=SuspendThread(worker); sgt::hitch::Unlock();
        if(previous==(DWORD)-1) { CloseHandle(worker); return 0; }
    }
    return worker;
}
static void ResumeWriter(HANDLE worker) { if(worker) { CHECK(ResumeThread(worker)!=(DWORD)-1); CloseHandle(worker); } }
static unsigned AcceptedFrame(int tick) {
    unsigned before=sgt::hitch::r.frame;
    trace->Frame(SGT_TRACE_INGAME|SGT_TRACE_FOREGROUND,"heartbeat_map",tick);
    CHECK(sgt::hitch::r.frame==before+1); return sgt::hitch::r.frame;
}
static void UnsupportedFpFrame() {
    __declspec(align(16)) unsigned char initial[512]={0},before[512]={0},after[512]={0};
    unsigned mxcsr=0x1f00; unsigned short control=0x077e;
    __asm { fxsave initial
            fninit
            fldcw control
            ldmxcsr mxcsr
            fld1
            fxsave before }
    trace->Frame(SGT_TRACE_INGAME|SGT_TRACE_FOREGROUND,"rejected_fp",7);
    __asm { fxsave after
            fxrstor initial }
    CHECK(memcmp(before,after,416)==0);
}
static DWORD WINAPI WrongOwnerFrame(void*) {
    trace->Frame(SGT_TRACE_INGAME,"wrong_owner",8);
    CHECK(trace->Begin(0,"unrelated rejected scope",0,0,0,0)==0);
    return 0;
}
struct Annotation { char kind[32],classification[64]; unsigned long long begin,end,rejected; unsigned single,frame; };
static bool ParseAnnotation(const char* line,Annotation& a) {
    return sscanf(line,"heartbeat kind=%31s interval_begin_us=%I64u interval_end_us=%I64u rejected_frame_calls=%I64u interval_status=%63s single_frame_proven=%u frame=%u",a.kind,&a.begin,&a.end,&a.rejected,a.classification,&a.single,&a.frame)==7;
}
static unsigned CountAnnotations(const char* report,const char* kind,unsigned frame,unsigned long long rejected) {
    unsigned count=0; unsigned long long origin=0; const char* cursor=report;
    while(cursor&&(cursor=strstr(cursor,"heartbeat kind="))!=0) {
        Annotation a={0};
        if(ParseAnnotation(cursor,a)&&!strcmp(a.kind,kind)&&a.frame==frame) {
            CHECK(a.rejected==rejected); CHECK(a.single==0);
            CHECK(!strcmp(a.classification,rejected?"rejected_calls_present":"no_rejected_calls_observed"));
            if(count) CHECK(a.begin==origin); else origin=a.begin;
            ++count;
        }
        ++cursor;
    }
    return count;
}
static void CheckLegacyTimingUnchanged(const char* report) {
    const char* cursor=report; unsigned compared=0;
    while(cursor&&(cursor=strstr(cursor,"event kind="))!=0) {
        char kind[32]={0}; unsigned long long end=0,duration=0;
        if(sscanf(cursor,"event kind=%31s us=%I64u duration_us=%I64u",kind,&end,&duration)==3&&(!strcmp(kind,"frame_gap")||!strcmp(kind,"watchdog"))) {
            const char* annotation=strchr(cursor,'\n');
            if(annotation&&strncmp(annotation+1,"coverage ",9)==0) annotation=strchr(annotation+1,'\n');
            Annotation a={0}; CHECK(annotation&&ParseAnnotation(annotation+1,a));
            if(annotation&&ParseAnnotation(annotation+1,a)) {
                CHECK(!strcmp(a.kind,kind)); CHECK(a.end==end); CHECK(a.end>=a.begin);
                CHECK(a.end-a.begin>=duration&&a.end-a.begin-duration<=1); ++compared;
            }
        }
        ++cursor;
    }
    CHECK(compared>=2);
}
static void CheckWorkerFlushMetrics(const char* report) {
    // Omitting real worker flushes, counting report lines instead of calls, or
    // reporting pre-final-flush Status must fail this integration check.
    unsigned watchdogs=0; const char* cursor=report;
    while(cursor&&(cursor=strstr(cursor,"event kind=watchdog "))!=0) { ++watchdogs; ++cursor; }
    const char* footer=strstr(report,"writer_io "); unsigned long long calls=0,total=0,maximum=0;
    CHECK(footer&&sscanf(footer,"writer_io flush_calls=%I64u flush_total_us=%I64u flush_max_us=%I64u",&calls,&total,&maximum)==3);
    CHECK(calls==watchdogs); CHECK(total>=maximum);
    CHECK(footer&&strstr(footer,"final_flush_pending=1"));
    Status status={0}; CHECK(ReadStatus(status));
    CHECK(status.frameAccepted==3);
    CHECK(status.writerFlushCalls==(unsigned long long)watchdogs+1);
    CHECK(status.writerFlushTotalUs>=status.writerFlushMaxUs); CHECK(status.writerFlushTotalUs>=total);
}
static void CheckCleanConsecutiveFrames() {
    CHECK(StartCapture("clean consecutive accepted frames"));
    HANDLE writer=PauseWriter(); CHECK(writer!=0); if(!writer) { StopCapture(); return; }
    unsigned first=AcceptedFrame(10); Sleep(25); unsigned second=AcceptedFrame(11); Sleep(25); AcceptedFrame(12);
    ResumeWriter(writer); CHECK(StopCapture()); char* report=ReadReport(); CHECK(report!=0);
    if(report) {
        CHECK(CountAnnotations(report,"frame_gap",first,0)==1);
        CHECK(CountAnnotations(report,"frame_gap",second,0)==1);
        CHECK(strstr(report,"rejected_frame_calls=0 rejected_fp=0 rejected_owner=0 rejected_lock=0")!=0);
        CheckLegacyTimingUnchanged(report);
        CheckWorkerFlushMetrics(report);
    }
    free(report);
}
static void CheckRejectedCallsAndOverlappingWatchdogs() {
    CHECK(StartCapture("FP, owner and real try-lock rejection"));
    HANDLE writer=PauseWriter(); CHECK(writer!=0); if(!writer) { StopCapture(); return; }
    unsigned interval=AcceptedFrame(20);
    UnsupportedFpFrame();
    CHECK(sgt::hitch::Lock()); trace->Frame(SGT_TRACE_INGAME,"rejected_lock",21); sgt::hitch::Unlock();
    HANDLE other=CreateThread(0,0,WrongOwnerFrame,0,0,0); CHECK(other!=0);
    if(other) { CHECK(WaitForSingleObject(other,1000)==WAIT_OBJECT_0); CloseHandle(other); }
    ResumeWriter(writer);
    DWORD began=GetTickCount(); unsigned observations=0;
    do { Sleep(20); char* report=ReadReport(); observations=CountAnnotations(report,"watchdog",interval,3); free(report); } while(observations<2&&GetTickCount()-began<1000);
    CHECK(observations>=2);
    writer=PauseWriter(); CHECK(writer!=0); if(!writer) { StopCapture(); return; }
    unsigned following=AcceptedFrame(22); Sleep(25); AcceptedFrame(23); ResumeWriter(writer);
    CHECK(StopCapture()); char* report=ReadReport(); CHECK(report!=0);
    if(report) {
        CHECK(CountAnnotations(report,"watchdog",interval,3)>=2);
        CHECK(CountAnnotations(report,"frame_gap",interval,3)==1);
        CHECK(CountAnnotations(report,"frame_gap",following,0)==1);
        CHECK(strstr(report,"rejected_frame_calls=3 rejected_fp=1 rejected_owner=1 rejected_lock=1")!=0);
        CHECK(strstr(report,"dropped=4 ")!=0); // one rejected Begin is not a rejected heartbeat
        CheckLegacyTimingUnchanged(report);
        CheckWorkerFlushMetrics(report);
    }
    Status status={0}; CHECK(ReadStatus(status));
    CHECK(status.frameRejected==3&&status.frameRejectedFp==1&&status.frameRejectedOwner==1&&status.frameRejectedLock==1);
    free(report);
}
static void CheckShortAcceptedIntervalClearsRejections() {
    CHECK(StartCapture("accepted sub-threshold interval clears rejection baseline",1000));
    HANDLE writer=PauseWriter(); CHECK(writer!=0); if(!writer) { StopCapture(); return; }
    unsigned shortInterval=AcceptedFrame(30);
    CHECK(sgt::hitch::Lock()); trace->Frame(SGT_TRACE_INGAME,"short_rejection",31); sgt::hitch::Unlock();
    unsigned next=AcceptedFrame(32); Sleep(1010); AcceptedFrame(33);
    ResumeWriter(writer); CHECK(StopCapture()); char* report=ReadReport(); CHECK(report!=0);
    if(report) {
        CHECK(CountAnnotations(report,"frame_gap",shortInterval,1)==0);
        CHECK(CountAnnotations(report,"frame_gap",next,0)==1);
        CHECK(strstr(report,"rejected_frame_calls=1 rejected_fp=0 rejected_owner=0 rejected_lock=1")!=0);
        CheckWorkerFlushMetrics(report);
    }
    free(report);
}
static void CheckDisabledFrameDoesNotTouchState() {
    CHECK(trace->IsEnabled()==0); Status before={0},after={0}; CHECK(ReadStatus(before));
    UnsupportedFpFrame(); trace->Frame(0,"disabled",99);
    CHECK(ReadStatus(after)); CHECK(memcmp(&before,&after,sizeof before)==0);
}
int main() {
    if(!CheckStatusBeforeInitialization()) return 1;
    wchar_t cwd[800]; GetCurrentDirectoryW(800,cwd);
    _snwprintf_s(fixtureRoot,1024,_TRUNCATE,L"%s\\out-heartbeat\\fixture-%lu",cwd,GetCurrentProcessId());
    CHECK(Initialize(GetCurrentThreadId())); trace=GetAPI(1); CHECK(trace&&trace->size==sizeof(SGT_TraceAPI)&&trace->version==1);
    if(!trace) return 1;
    CheckDisabledFrameDoesNotTouchState();
    CheckCleanConsecutiveFrames();
    CheckRejectedCallsAndOverlappingWatchdogs();
    CheckDisabledFrameDoesNotTouchState();
    CheckShortAcceptedIntervalClearsRejections();
    CheckCleanConsecutiveFrames(); // restart must reset rejection counters and interval baseline
    Shutdown(); printf("heartbeat diagnostics: %s (%d failures)\n",failures?"FAIL":"PASS",failures); return failures?1:0;
}
