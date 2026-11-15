#include "hitch_profiler.h"
#include <windows.h>
#include <wincrypt.h>
#define PSAPI_VERSION 1
#include <psapi.h>
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"psapi.lib")
#include <stdio.h>
#include <string.h>
#include <wchar.h>
namespace sgt { namespace hitch {
namespace {
const unsigned RingCount=16384,MaxDepth=64,MaxStats=256;
const unsigned long long MaxBytes=16ULL*1024*1024,FooterReserve=128ULL*1024;
struct Event {
    unsigned kind,thread,role,token,parent,line,flags,frame,epoch;
    int tick;
    unsigned long long time,duration,covered,rejectedFrameCalls;
    char name[64],detail[128],file[96],map[64];
};
struct Span { Event event; unsigned flags; };
struct PendingEnd { volatile LONG ready; unsigned token; unsigned long long time; };
struct Stat { char name[64],file[96]; unsigned role,line; unsigned long long count,total,maximum,hist[6]; };
struct Recorder {
    volatile LONG enabled,closing,lock,dropped,stop,writerError,pendingCount;
    unsigned owner,level,threshold,head,tail,count,depth,nextToken,frame,epoch,flags;
    int tick;
    unsigned long long frequency,start,heartbeat,covered,events,hitches,bytes,canceled;
    unsigned long long frameAccepted,heartbeatFrameRejected;
    // Rejected calls cannot acquire the producer lock. Keep their counters
    // aligned and atomic on x86; accepted calls advance the interval baseline.
    __declspec(align(8)) volatile LONG64 frameRejected,frameRejectedFp,frameRejectedOwner,frameRejectedLock;
    __declspec(align(8)) volatile LONG64 writerFlushCalls,writerFlushTicks,writerFlushMaxTicks;
    wchar_t directory[768],path[1024];
    char metadata[4096],reason[128],map[64],notices[8][256];
    unsigned noticeHead,noticeTail,noticeCount;
    Event ring[RingCount]; Span stack[MaxDepth]; PendingEnd pending[MaxDepth]; Stat stats[MaxStats]; unsigned statCount;
    HANDLE worker;
};
static Recorder r;
// Integer-only inspection of saved state avoids touching pending x87 exceptions.
class PreserveFp {
public:
    __forceinline PreserveFp() { unsigned char* p=state; __asm {mov eax,p
        fxsave [eax]} }
    __forceinline ~PreserveFp() { unsigned char* p=state; __asm {mov eax,p
        fxrstor [eax]} }
    bool Masked() const { return ((*(const unsigned short*)state)&0x3f)==0x3f && ((*(const unsigned*)(state+24))&0x1f80)==0x1f80; }
private: __declspec(align(16)) unsigned char state[512];
};
static bool Lock() { return InterlockedCompareExchange(&r.lock,1,0)==0; }
static void Unlock() { InterlockedExchange(&r.lock,0); }
static void Drop() { InterlockedIncrement(&r.dropped); }
static unsigned long long ReadCounter(volatile LONG64& counter) { return (unsigned long long)InterlockedCompareExchange64(&counter,0,0); }
static void RejectFrame(volatile LONG64& reason) {
    InterlockedIncrement64(&reason); InterlockedIncrement64(&r.frameRejected); Drop();
}
static unsigned long long Clock() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (unsigned long long)q.QuadPart; }
static bool FlushReport(HANDLE file,DWORD& error) {
    // Worker only, outside r.lock. Time the actual call, retaining its error
    // before QPC/counter bookkeeping can change the thread's last-error value.
    unsigned long long began=Clock(); BOOL okay=FlushFileBuffers(file);
    DWORD failure=okay?0:GetLastError(); unsigned long long ended=Clock();
    unsigned long long elapsed=ended>=began?ended-began:0;
    InterlockedIncrement64(&r.writerFlushCalls); InterlockedExchangeAdd64(&r.writerFlushTicks,(LONG64)elapsed);
    if(elapsed>ReadCounter(r.writerFlushMaxTicks)) InterlockedExchange64(&r.writerFlushMaxTicks,(LONG64)elapsed);
    if(!okay) error=failure?failure:ERROR_WRITE_FAULT;
    return !!okay;
}
static void Copy(char* out,size_t cap,const char* text) {
    size_t i=0; if(text) for(;i+1<cap&&text[i];++i) { unsigned char c=(unsigned char)text[i]; out[i]=(c<32||c==127)?' ':char(c); } out[i]=0;
}
static unsigned long long Micros(unsigned long long ticks) { return (ticks/r.frequency)*1000000ULL+(ticks%r.frequency)*1000000ULL/r.frequency; }
static void Notice(const char* text) {
    if(r.noticeCount==8) { r.noticeTail=(r.noticeTail+1)%8; --r.noticeCount; }
    Copy(r.notices[r.noticeHead],256,text); r.noticeHead=(r.noticeHead+1)%8; ++r.noticeCount;
}
static void Context(Event& e,unsigned kind,unsigned long long now) {
    ZeroMemory(&e,sizeof e); e.kind=kind; e.time=now; e.thread=GetCurrentThreadId(); e.frame=r.frame; e.epoch=r.epoch;
    e.tick=r.tick; e.flags=r.flags; Copy(e.map,sizeof e.map,r.map);
}
static void Enqueue(const Event& e) {
    if(r.count==RingCount) { Drop(); return; }
    r.ring[r.head]=e; r.head=(r.head+1)%RingCount; ++r.count; ++r.events;
}
static bool Owner() { return GetCurrentThreadId()==r.owner; }
static void DrainPending();
static bool Producer(PreserveFp& fp,bool owner) {
    if(!fp.Masked()||(owner&&!Owner())) { Drop(); return false; }
    if(!Lock()) { Drop(); return false; }
    if(!r.enabled) { Unlock(); return false; }
    if(owner) DrainPending();
    return true;
}
static unsigned __cdecl Enabled() { return (unsigned)r.enabled; }
static unsigned __cdecl Begin(unsigned role,const char* name,const char* detail,const char* file,unsigned line,unsigned flags) {
    if(!r.enabled) return 0;
    if((flags&SGT_TRACE_DEEP)&&r.level<2) return 0;
    PreserveFp fp;
    if(!Producer(fp,true)) return 0;
    if(r.depth==MaxDepth) { Drop(); Unlock(); return 0; }
    Span& span=r.stack[r.depth]; Context(span.event,1,Clock());
    span.event.role=role; span.event.line=line; span.event.parent=r.depth?r.stack[r.depth-1].event.token:0;
    if(++r.nextToken==0) ++r.nextToken;
    span.event.token=r.nextToken; span.flags=flags;
    Copy(span.event.name,64,name); Copy(span.event.detail,128,detail); Copy(span.event.file,96,file);
    ++r.depth; unsigned token=span.event.token; Unlock(); return token;
}
static void UpdateStat(const Event& e) {
    unsigned i=0; for(;i<r.statCount;++i) if(r.stats[i].role==e.role&&r.stats[i].line==e.line&&!strcmp(r.stats[i].name,e.name)&&!strcmp(r.stats[i].file,e.file)) break;
    if(i==r.statCount) { if(i==MaxStats) { Drop(); return; } ++r.statCount; ZeroMemory(&r.stats[i],sizeof(Stat)); Copy(r.stats[i].name,64,e.name); Copy(r.stats[i].file,96,e.file); r.stats[i].role=e.role; r.stats[i].line=e.line; }
    Stat& s=r.stats[i]; ++s.count; s.total+=e.duration; if(s.maximum<e.duration) s.maximum=e.duration;
    unsigned long long ms=Micros(e.duration)/1000;
    unsigned bucket=ms<1?0:ms<5?1:ms<20?2:ms<50?3:ms<100?4:5; ++s.hist[bucket];
}
static void FinishTop(unsigned long long ended) {
    Span& span=r.stack[--r.depth]; span.event.duration=ended>=span.event.time?ended-span.event.time:0;
    if(!r.depth) { unsigned long long since=span.event.time>r.heartbeat?span.event.time:r.heartbeat; if(ended>since) r.covered+=ended-since; }
    UpdateStat(span.event);
    // Every call is aggregated; completed spans are written only above threshold.
    if(span.event.duration>=r.frequency*r.threshold/1000) { ++r.hitches; Enqueue(span.event); }
}
static void DrainPending() {
    if(!r.pendingCount) return;
    // Owner publishes only completed values. Either consumer holds the one lock;
    // a slot is reusable only after its payload has been consumed.
    for(unsigned depth=0;depth<MaxDepth&&r.depth;++depth) {
        bool found=false;
        for(unsigned i=0;i<MaxDepth;++i) {
            PendingEnd& p=r.pending[i];
            if(InterlockedCompareExchange(&p.ready,2,2)==2&&p.token==r.stack[r.depth-1].event.token) {
                if(p.time) FinishTop(p.time);
                else {
                    // Unsupported End state has no trustworthy endpoint. Release
                    // nesting but never invent elapsed time, statistics or coverage.
                    Event& e=r.stack[--r.depth].event; e.kind=6; ++r.canceled; Enqueue(e);
                }
                InterlockedExchange(&p.ready,0); InterlockedDecrement(&r.pendingCount); found=true; break;
            }
        }
        if(!found) break;
    }
}
static void QueueEnd(unsigned token,unsigned long long time) {
    for(unsigned i=0;i<MaxDepth;++i) {
        PendingEnd& p=r.pending[i];
        if(InterlockedCompareExchange(&p.ready,1,0)==0) { p.token=token; p.time=time; InterlockedIncrement(&r.pendingCount); InterlockedExchange(&p.ready,2); return; }
    }
    Drop();
}
static void __cdecl End(unsigned token) {
    if(!r.enabled||!token) return;
    PreserveFp fp;
    if(!Owner()) { Drop(); return; }
    if(!fp.Masked()) { Drop(); QueueEnd(token,0); return; }
    if(!Lock()) { Drop(); QueueEnd(token,Clock()); return; }
    if(!r.enabled) { Unlock(); return; }
    DrainPending();
    if(!r.depth||r.stack[r.depth-1].event.token!=token) { Drop(); Unlock(); return; }
    FinishTop(Clock()); Unlock();
}
static void __cdecl Mark(unsigned role,const char* name,const char* detail) {
    if(!r.enabled) return;
    PreserveFp fp; if(!Producer(fp,true)) return;
    Event e; Context(e,2,Clock()); e.role=role; Copy(e.name,64,name); Copy(e.detail,128,detail); Enqueue(e); Unlock();
}
static void __cdecl Frame(unsigned flags,const char* map,int tick) {
    if(!r.enabled) return;
    PreserveFp fp;
    if(!fp.Masked()) { RejectFrame(r.frameRejectedFp); return; }
    if(!Owner()) { RejectFrame(r.frameRejectedOwner); return; }
    if(!Lock()) { RejectFrame(r.frameRejectedLock); return; }
    if(!r.enabled) { Unlock(); return; }
    DrainPending();
    unsigned long long rejected=ReadCounter(r.frameRejected);
    unsigned long long now=Clock();
    if(r.heartbeat&&now-r.heartbeat>=r.frequency*r.threshold/1000) {
        Event e; Context(e,3,now); e.duration=now-r.heartbeat; e.covered=r.covered;
        e.rejectedFrameCalls=rejected-r.heartbeatFrameRejected;
        if(r.depth) { unsigned long long since=r.stack[0].event.time>r.heartbeat?r.stack[0].event.time:r.heartbeat; e.covered+=now-since; }
        if(e.covered>e.duration) e.covered=e.duration;
        Copy(e.name,64,"frame interval; unexplained remainder unattributed"); Enqueue(e); ++r.hitches;
    }
    if(map&&strcmp(r.map,map)) ++r.epoch;
    Copy(r.map,64,map); r.flags=flags; r.tick=tick; ++r.frame; ++r.frameAccepted;
    r.heartbeat=now; r.heartbeatFrameRejected=rejected; r.covered=0; Unlock();
}
static const SGT_TraceAPI api={sizeof(SGT_TraceAPI),1,Enabled,Begin,End,Mark,Frame};
static const char* Category(unsigned flags) { return (flags&SGT_TRACE_LOADING)?"load":(flags&SGT_TRACE_PAUSED)?"paused":!(flags&SGT_TRACE_FOREGROUND)?"background":"gameplay"; }
class ReportWriter {
public:
    ReportWriter():file(INVALID_HANDLE_VALUE),bytes(0),error(0),truncated(false){}
    HANDLE file; unsigned long long bytes; DWORD error; bool truncated;
    bool Write(const char* text,bool footer=false) {
        size_t n=strlen(text); unsigned long long limit=footer?MaxBytes:MaxBytes-FooterReserve;
        if(bytes+n>limit) { truncated=true; return false; }
        DWORD written=0;
        if(!WriteFile(file,text,(DWORD)n,&written,0)||written!=n) { error=GetLastError(); if(!error) error=ERROR_WRITE_FAULT; return false; }
        bytes+=written; return true;
    }
};
static bool SameFile(const BY_HANDLE_FILE_INFORMATION& a,const BY_HANDLE_FILE_INFORMATION& b) {
    return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber&&a.nFileIndexHigh==b.nFileIndexHigh&&a.nFileIndexLow==b.nFileIndexLow&&a.nFileSizeHigh==b.nFileSizeHigh&&a.nFileSizeLow==b.nFileSizeLow&&a.ftLastWriteTime.dwHighDateTime==b.ftLastWriteTime.dwHighDateTime&&a.ftLastWriteTime.dwLowDateTime==b.ftLastWriteTime.dwLowDateTime;
}
static void ModuleHash(ReportWriter& w,const wchar_t* name,const char* label) {
    char line[4608]; HMODULE module=0;
    if(name&&!GetModuleHandleExW(0,name,&module)) { _snprintf_s(line,sizeof line,_TRUNCATE,"module_absent name=[%s]\r\n",label); w.Write(line); return; }
    wchar_t path[1024]; DWORD length=GetModuleFileNameW(module,path,1024);
    if(name) FreeLibrary(module);
    if(!length||length>=1024) { w.Write("module_filehash unavailable=module_path\r\n"); return; }
    char utf8[4096]; if(!WideCharToMultiByte(CP_UTF8,0,path,-1,utf8,sizeof utf8,0,0)) Copy(utf8,sizeof utf8,"unrepresentable path");
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,0,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,0);
    HCRYPTPROV provider=0; HCRYPTHASH hash=0; DWORD error=0; bool stable=false;
    BY_HANDLE_FILE_INFORMATION before={0},after={0},current={0}; char digest[65]={0};
    if(file==INVALID_HANDLE_VALUE) error=GetLastError();
    else if(!GetFileInformationByHandle(file,&before)) error=GetLastError();
    else if(before.nFileSizeHigh||before.nFileSizeLow>256U*1024*1024) error=ERROR_FILE_TOO_LARGE;
    else if(!CryptAcquireContextW(&provider,0,0,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)||!CryptCreateHash(provider,CALG_SHA_256,0,0,&hash)) error=GetLastError();
    else {
        unsigned char buffer[65536]; DWORD read=0; unsigned long long began=Clock(),total=0;
        for(;;) {
            if(r.stop) { error=ERROR_OPERATION_ABORTED; break; }
            if(Clock()-began>r.frequency*2) { error=WAIT_TIMEOUT; break; }
            if(!ReadFile(file,buffer,sizeof buffer,&read,0)) { error=GetLastError(); break; }
            if(!read) break;
            total+=read;
            if(total>256ULL*1024*1024) { error=ERROR_FILE_TOO_LARGE; break; }
            if(!CryptHashData(hash,buffer,read,0)) { error=GetLastError(); break; }
        }
        if(!error) {
            BYTE bytes[32]; DWORD size=sizeof bytes;
            if(!CryptGetHashParam(hash,HP_HASHVAL,bytes,&size,0)||size!=32) error=GetLastError();
            else { const char hex[]="0123456789abcdef"; for(unsigned i=0;i<32;++i) { digest[i*2]=hex[bytes[i]>>4]; digest[i*2+1]=hex[bytes[i]&15]; } }
            HANDLE now=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,0,OPEN_EXISTING,0,0);
            stable=GetFileInformationByHandle(file,&after)&&now!=INVALID_HANDLE_VALUE&&GetFileInformationByHandle(now,&current)&&SameFile(before,after)&&SameFile(before,current)&&total==before.nFileSizeLow;
            if(now!=INVALID_HANDLE_VALUE) CloseHandle(now);
        }
    }
    if(hash) CryptDestroyHash(hash); if(provider) CryptReleaseContext(provider,0); if(file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    _snprintf_s(line,sizeof line,_TRUNCATE,"module_filehash name=[%s] sha256=%s stable=%u error=%lu size=%lu not_memory_image=1 path=[%s] identity_before=%lu:%lu:%lu identity_after=%lu:%lu:%lu\r\n",label,digest,stable?1:0,error,before.nFileSizeLow,utf8,before.dwVolumeSerialNumber,before.nFileIndexHigh,before.nFileIndexLow,after.dwVolumeSerialNumber,after.nFileIndexHigh,after.nFileIndexLow); w.Write(line);
}
static unsigned long long FileTimeValue(const FILETIME& t) { return ((unsigned long long)t.dwHighDateTime<<32)|t.dwLowDateTime; }
static void ProcessSample(ReportWriter& w,unsigned long long& previousCpu) {
    PROCESS_MEMORY_COUNTERS_EX memory={0}; memory.cb=sizeof memory;
    FILETIME creation,exit,kernel,user; unsigned long long cpu=0;
    BOOL haveCpu=GetProcessTimes(GetCurrentProcess(),&creation,&exit,&kernel,&user);
    if(haveCpu) cpu=FileTimeValue(kernel)+FileTimeValue(user);
    BOOL haveMemory=GetProcessMemoryInfo(GetCurrentProcess(),(PROCESS_MEMORY_COUNTERS*)&memory,sizeof memory);
    char line[512]; _snprintf_s(line,sizeof line,_TRUNCATE,"process_sample us=%I64u architecture=x86 private_bytes=%I64u working_set_bytes=%I64u memory_ok=%u cpu_total_100ns=%I64u cpu_delta_100ns=%I64u cpu_ok=%u\r\n",Micros(Clock()-r.start),(unsigned long long)memory.PrivateUsage,(unsigned long long)memory.WorkingSetSize,(unsigned)!!haveMemory,cpu,previousCpu&&cpu>=previousCpu?cpu-previousCpu:0,(unsigned)!!haveCpu);
    previousCpu=cpu; w.Write(line);
}
static bool Folder(const wchar_t* path) {
    if(CreateDirectoryW(path,0)) return true;
    if(GetLastError()!=ERROR_ALREADY_EXISTS) return false;
    DWORD attributes=GetFileAttributesW(path);
    if(attributes==INVALID_FILE_ATTRIBUTES||!(attributes&FILE_ATTRIBUTE_DIRECTORY)||(attributes&FILE_ATTRIBUTE_REPARSE_POINT)) { SetLastError(ERROR_ACCESS_DENIED); return false; }
    return true;
}
static bool Open(ReportWriter& w) {
    wchar_t path[1024];
    if(!Folder(r.directory)) return false;
    _snwprintf_s(path,1024,_TRUNCATE,L"%s\\diagnostics",r.directory); if(!Folder(path)) return false;
    _snwprintf_s(path,1024,_TRUNCATE,L"%s\\diagnostics\\sourceoptimizetool",r.directory); if(!Folder(path)) return false;
    SYSTEMTIME utc; GetSystemTime(&utc);
    wchar_t full[1024]; _snwprintf_s(full,1024,_TRUNCATE,L"%s\\sgt-trace-%04u%02u%02u-%02u%02u%02u-%03u-%lu-%u.txt",path,utc.wYear,utc.wMonth,utc.wDay,utc.wHour,utc.wMinute,utc.wSecond,utc.wMilliseconds,GetCurrentProcessId(),r.nextToken);
    w.file=CreateFileW(full,GENERIC_WRITE,FILE_SHARE_READ,0,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,0);
    if(w.file==INVALID_HANDLE_VALUE) return false;
    for(unsigned attempt=0;attempt<100;++attempt) { if(Lock()) { wcscpy_s(r.path,full); Unlock(); break; } Sleep(1); }
    return true;
}
static void FormatEvent(ReportWriter& w,const Event& e) {
    char line[1024];
    if(e.kind==6) {
        _snprintf_s(line,sizeof line,_TRUNCATE,"event kind=scope_canceled begin_us=%I64u duration_us=unknown reason=unsupported_fp thread=%u role=%u scope=%u parent=%u frame=%u tick=%d epoch=%u category=%s map=[%s] name=[%s] detail=[%s] source=[%s:%u]\r\n",Micros(e.time-r.start),e.thread,e.role,e.token,e.parent,e.frame,e.tick,e.epoch,Category(e.flags),e.map,e.name,e.detail,e.file,e.line);
        w.Write(line); return;
    }
    _snprintf_s(line,sizeof line,_TRUNCATE,"event kind=%s us=%I64u duration_us=%I64u thread=%u role=%u scope=%u parent=%u frame=%u tick=%d epoch=%u category=%s map=[%s] name=[%s] detail=[%s] source=[%s:%u]\r\n",e.kind==1?"slow_scope":e.kind==2?"mark":e.kind==3?"frame_gap":e.kind==4?"resource_open":"watchdog",Micros(e.time-r.start),Micros(e.duration),e.thread,e.role,e.token,e.parent,e.frame,e.tick,e.epoch,Category(e.flags),e.map,e.name,e.detail,e.file,e.line);
    w.Write(line);
    if(e.kind==3) { _snprintf_s(line,sizeof line,_TRUNCATE,"coverage known_scope_us=%I64u unattributed_us=%I64u frame=%u union_of_top_level_scopes=1\r\n",Micros(e.covered),Micros(e.duration-e.covered),e.frame); w.Write(line); }
    if(e.kind==3||e.kind==5) {
        _snprintf_s(line,sizeof line,_TRUNCATE,"heartbeat kind=%s interval_begin_us=%I64u interval_end_us=%I64u rejected_frame_calls=%I64u interval_status=%s single_frame_proven=0 frame=%u\r\n",e.kind==3?"frame_gap":"watchdog",Micros(e.time-e.duration-r.start),Micros(e.time-r.start),e.rejectedFrameCalls,e.rejectedFrameCalls?"rejected_calls_present":"no_rejected_calls_observed",e.frame);
        w.Write(line);
    }
}
static DWORD WINAPI Worker(void*) {
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
    ReportWriter w; char line[2048];
    if(!Open(w)) { DWORD error=GetLastError(); InterlockedExchange(&r.writerError,(LONG)(error?error:ERROR_PATH_NOT_FOUND)); InterlockedExchange(&r.enabled,0); if(Lock()) { Notice("trace writer failed to open report; inspect trace_status"); Unlock(); } InterlockedExchange(&r.closing,0); return 0; }
    _snprintf_s(line,sizeof line,_TRUNCATE,"SGT_TRACE format=1 api=1 qpc_frequency=%I64u threshold_ms=%u level=%u ring=16384 nesting=64 stats=256 byte_limit=16777216 fixed_storage_bytes=%u event_bytes=%u label_bytes=64 detail_bytes=128 file_bytes=96\r\nTimings are inclusive; overlapping scopes are not independent causes. Resource opens are temporal correlation, not timed reads or proof of cause. Unknown frame time remains unattributed. No thread suspension or stack walking.\r\n",r.frequency,r.threshold,r.level,(unsigned)sizeof r,(unsigned)sizeof(Event));
    w.Write(line);
    w.Write("heartbeat_semantics frame_gap_duration=accepted_Frame_interval watchdog_duration=age_of_same_heartbeat overlapping_watchdogs=1 duration_us_unchanged=1 single_frame_never_proven=1\r\nFrame rejections are a subset of dropped, not ring-record losses. Rejected Frame calls can merge engine frames; zero observed rejections does not prove a single presented frame. Heartbeat annotations are additive.\r\n");
    w.Write("writer_io_semantics timing=actual_worker_FlushFileBuffers_calls policy_unchanged=1 cumulative_worker_time_not_gameplay_attribution=1 footer_snapshot_before_final_flush=1 closed_status_includes_final_flush=1\r\n");
    w.Write(r.metadata); w.Write("\r\n");
    unsigned long long previousCpu=0,lastSample=Clock(); ProcessSample(w,previousCpu);
    ModuleHash(w,0,"process.exe");
    const wchar_t* modules[]={L"engine.dll",L"client.dll",L"server.dll",L"sourceoptimizetool.dll",L"materialsystem.dll",L"filesystem_stdio.dll",L"vphysics.dll",L"shaderapidx9.dll"};
    const char* labels[]={"engine.dll","client.dll","server.dll","sourceoptimizetool.dll","materialsystem.dll","filesystem_stdio.dll","vphysics.dll","shaderapidx9.dll"};
    for(unsigned moduleIndex=0;moduleIndex<8&&!r.stop;++moduleIndex) ModuleHash(w,modules[moduleIndex],labels[moduleIndex]);
    _snprintf_s(line,sizeof line,_TRUNCATE,"module_inventory_complete writer_initialization_us=%I64u watchdog_sampling_begins_here=1 startup_interval_attribution=unattributed\r\n",Micros(Clock()-r.start)); w.Write(line);
    unsigned long long lastWatch=0,lastNoticeOrigin=0; Event recent[16],batch[128]; unsigned recentHead=0,recentCount=0;
    for(;;) {
        if(Clock()-lastSample>=r.frequency) { ProcessSample(w,previousCpu); lastSample=Clock(); }
        unsigned budget=0; bool finished=false;
        while(budget<65536&&!w.error&&!w.truncated) {
            unsigned count=0;
            if(Lock()) {
                DrainPending();
                while(count<128&&r.count) { batch[count++]=r.ring[r.tail]; r.tail=(r.tail+1)%RingCount; --r.count; }
                finished=r.stop&&!r.count; Unlock();
            }
            if(!count) break;
            for(unsigned k=0;k<count;++k) {
                const Event& e=batch[k]; unsigned long long before=w.bytes; FormatEvent(w,e); budget+=(unsigned)(w.bytes-before);
                if(e.kind==4) { recent[recentHead]=e; recentHead=(recentHead+1)%16; if(recentCount<16) ++recentCount; }
            }
        }
        Event watch; bool show=false;
        if(Lock()) {
            DrainPending();
            unsigned long long now=Clock(),origin=r.heartbeat?r.heartbeat:r.start;
            if(!r.stop&&now-origin>=r.frequency*r.threshold/1000&&now-lastWatch>=r.frequency*r.threshold/1000) {
                Context(watch,5,now); watch.thread=r.owner; watch.duration=now-origin;
                watch.rejectedFrameCalls=ReadCounter(r.frameRejected)-r.heartbeatFrameRejected;
                if(r.depth) { const Event& active=r.stack[r.depth-1].event; watch.token=active.token; watch.parent=active.parent; watch.role=active.role; watch.line=active.line; Copy(watch.name,64,active.name); Copy(watch.file,96,active.file); Copy(watch.detail,128,"active named span; correlated, not proven cause"); }
                else Copy(watch.name,64,"unattributed owner heartbeat gap");
                ++r.hitches; show=true; lastWatch=now;
                if(lastNoticeOrigin!=origin) { Notice("trace watchdog observed a main-thread heartbeat gap; inspect report"); lastNoticeOrigin=origin; }
            }
            r.bytes=w.bytes; finished=r.stop&&!r.count; Unlock();
        }
        if(show) { FormatEvent(w,watch); FlushReport(w.file,w.error); }
        if(w.truncated||w.error) { InterlockedExchange(&r.closing,1); InterlockedExchange(&r.enabled,0); InterlockedExchange(&r.stop,1); finished=true; }
        if(finished) break;
        Sleep(20);
    }
    InterlockedExchange(&r.enabled,0);
    // Stop prevents any new producer mutation; a finite try avoids unload deadlock.
    bool acquired=false; for(unsigned attempt=0;attempt<100&&!acquired;++attempt) { acquired=Lock(); if(!acquired) Sleep(1); }
    if(acquired) {
        DrainPending();
        if(w.truncated) w.Write("TRUNCATED: report reached reserved footer boundary; pending events discarded.\r\n",true);
        _snprintf_s(line,sizeof line,_TRUNCATE,"summary events=%I64u dropped=%lu hitches=%I64u canceled_scopes=%I64u unfinished_spans=%u writer_error=%lu duration_us=%I64u reason=[%s] inclusive=1 histogram_ms=<1,1-5,5-20,20-50,50-100,>=100\r\n",r.events,(unsigned long)r.dropped,r.hitches,r.canceled,r.depth,w.error,Micros(Clock()-r.start),r.reason); w.Write(line,true);
        _snprintf_s(line,sizeof line,_TRUNCATE,"heartbeat_counters accepted_frame_calls=%I64u rejected_frame_calls=%I64u rejected_fp=%I64u rejected_owner=%I64u rejected_lock=%I64u rejection_subset_of_dropped=1 single_frame_never_proven=1\r\n",r.frameAccepted,ReadCounter(r.frameRejected),ReadCounter(r.frameRejectedFp),ReadCounter(r.frameRejectedOwner),ReadCounter(r.frameRejectedLock)); w.Write(line,true);
        for(unsigned i=0;i<r.statCount;++i) { const Stat& s=r.stats[i]; _snprintf_s(line,sizeof line,_TRUNCATE,"stat name=[%s] source=[%s:%u] role=%u calls=%I64u inclusive_sum_us=%I64u max_us=%I64u hist=%I64u,%I64u,%I64u,%I64u,%I64u,%I64u\r\n",s.name,s.file,s.line,s.role,s.count,Micros(s.total),Micros(s.maximum),s.hist[0],s.hist[1],s.hist[2],s.hist[3],s.hist[4],s.hist[5]); w.Write(line,true); }
        w.Write("recent_resource_opens (correlation only):\r\n",true);
        for(unsigned j=0;j<recentCount;++j) { const Event& e=recent[(recentHead+16-recentCount+j)%16]; _snprintf_s(line,sizeof line,_TRUNCATE,"recent_open us=%I64u path=[%s] options=[%s]\r\n",Micros(e.time-r.start),e.detail,e.file); w.Write(line,true); }
        _snprintf_s(line,sizeof line,_TRUNCATE,"writer_io flush_calls=%I64u flush_total_us=%I64u flush_max_us=%I64u final_flush_pending=1 cumulative_worker_time_not_gameplay_attribution=1\r\n",ReadCounter(r.writerFlushCalls),Micros(ReadCounter(r.writerFlushTicks)),Micros(ReadCounter(r.writerFlushMaxTicks))); w.Write(line,true);
        r.bytes=w.bytes; r.writerError=(LONG)w.error;
        Notice(w.error?"trace writer error; inspect trace_status":"trace report complete; inspect trace_status for path"); Unlock();
    }
    else { w.Write("summary unavailable=producer_state_busy counters=incomplete\r\n",true); InterlockedExchange(&r.writerError,ERROR_BUSY); }
    DWORD flushError=0; if(!FlushReport(w.file,flushError)) InterlockedExchange(&r.writerError,(LONG)flushError);
    CloseHandle(w.file); InterlockedExchange(&r.closing,0); return 0;
}
}
bool Initialize(unsigned ownerThread) {
    if(!ownerThread) return false;
    if(r.owner) return r.owner==ownerThread;
    LARGE_INTEGER f; if(!QueryPerformanceFrequency(&f)||f.QuadPart<=0) return false;
    r.frequency=(unsigned long long)f.QuadPart; r.owner=ownerThread; return true;
}
const SGT_TraceAPI* GetAPI(unsigned version) {
    if(version!=1) return 0;
    HMODULE module=0;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&GetAPI),&module)) return 0;
    return &api;
}
bool Start(const wchar_t* directory,unsigned thresholdMs,unsigned level,const char* metadata) {
    if(!Owner()||!r.frequency||!directory||!*directory||wcslen(directory)>=700||thresholdMs<5||thresholdMs>10000||level<1||level>2||r.enabled||r.closing) return false;
    if(!GetAPI(1)) return false; // Worker and retained state stay mapped after bounded shutdown.
    if(r.worker) { if(WaitForSingleObject(r.worker,0)!=WAIT_OBJECT_0) return false; CloseHandle(r.worker); r.worker=0; }
    if(!Lock()) return false;
    r.head=r.tail=r.count=r.depth=r.statCount=r.frame=r.epoch=r.flags=0; r.tick=0; r.events=r.hitches=r.bytes=r.canceled=0; r.dropped=r.writerError=r.stop=0;
    r.frameAccepted=r.heartbeatFrameRejected=0;
    InterlockedExchange64(&r.frameRejected,0); InterlockedExchange64(&r.frameRejectedFp,0);
    InterlockedExchange64(&r.frameRejectedOwner,0); InterlockedExchange64(&r.frameRejectedLock,0);
    InterlockedExchange64(&r.writerFlushCalls,0); InterlockedExchange64(&r.writerFlushTicks,0); InterlockedExchange64(&r.writerFlushMaxTicks,0);
    ZeroMemory(r.pending,sizeof r.pending);
    r.pendingCount=0;
    r.level=level; r.threshold=thresholdMs; r.path[0]=r.map[0]=r.reason[0]=0;
    wcscpy_s(r.directory,directory); Copy(r.metadata,sizeof r.metadata,metadata);
    r.start=Clock(); r.heartbeat=r.start; r.covered=0; r.enabled=1; r.closing=0;
    r.worker=CreateThread(0,0,Worker,0,CREATE_SUSPENDED,0);
    if(!r.worker) { r.enabled=r.closing=0; r.writerError=(LONG)GetLastError(); Unlock(); return false; }
    Notice("trace started; report writer runs in background"); Unlock(); ResumeThread(r.worker); return true;
}
void RequestStop(const char* reason) {
    if(!r.enabled&&!r.closing) return;
    InterlockedExchange(&r.closing,1);
    InterlockedExchange(&r.enabled,0);
    if(Lock()) { Copy(r.reason,128,reason); Unlock(); }
    InterlockedExchange(&r.stop,1);
}
void Shutdown() { RequestStop("shutdown"); if(r.worker&&WaitForSingleObject(r.worker,1000)==WAIT_OBJECT_0) { CloseHandle(r.worker); r.worker=0; } }
void PumpMain() { /* Owner consumes notices explicitly; worker never calls SDK or Msg. */ }
void ResourceEvent(const char* path,const char* options) {
    if(!r.enabled) return;
    PreserveFp fp; if(!Producer(fp,false)) return;
    Event e; Context(e,4,Clock()); Copy(e.name,64,"filesystem_open"); Copy(e.detail,128,path); Copy(e.file,96,options); Enqueue(e); Unlock();
}
bool TakeConsoleNotice(char* text,size_t capacity) {
    if(!Owner()||!text||capacity<1||!Lock()) return false;
    bool have=r.noticeCount!=0;
    if(have) { Copy(text,capacity,r.notices[r.noticeTail]); r.noticeTail=(r.noticeTail+1)%8; --r.noticeCount; }
    Unlock(); return have;
}
bool GetStatus(Status& s) {
    if(!Lock()) return false;
    s.enabled=(unsigned)r.enabled; s.closing=(unsigned)r.closing; s.level=r.level; s.threshold=r.threshold; s.events=r.events; s.dropped=(unsigned)r.dropped; s.hitches=r.hitches; s.writerError=(unsigned)r.writerError; s.byteCount=r.bytes; wcscpy_s(s.path,r.path);
    s.frameAccepted=r.frameAccepted; s.frameRejected=ReadCounter(r.frameRejected); s.frameRejectedFp=ReadCounter(r.frameRejectedFp);
    s.frameRejectedOwner=ReadCounter(r.frameRejectedOwner); s.frameRejectedLock=ReadCounter(r.frameRejectedLock);
    s.writerFlushCalls=ReadCounter(r.writerFlushCalls);
    s.writerFlushTotalUs=r.frequency?Micros(ReadCounter(r.writerFlushTicks)):0;
    s.writerFlushMaxUs=r.frequency?Micros(ReadCounter(r.writerFlushMaxTicks)):0; Unlock(); return true;
}
Scope::Scope(const char* name,const char* detail,const char* file,unsigned line,unsigned flags,unsigned role):token_(Begin(role,name,detail,file,line,flags)){}
Scope::~Scope() { End(token_); }
}}
