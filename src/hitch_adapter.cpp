// SDK calls and console output stay on the owner thread. The core owns I/O.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include "sgt_posix.h"
#ifndef _countof
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#endif
#endif
#include "hitch_adapter.h"
#include "hitch/hitch_profiler.h"
#include "cdll_int.h"
#include "filesystem.h"
#include "icvar.h"
#include "tier1/convar.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

namespace sgt { namespace trace_adapter {
namespace {
static unsigned owner;
static IVEngineClient* client;
static IFileSystem* filesystem;
static ICvar* cvar;
static bool ready,internal,observing;
static unsigned loadingPhase,lastFlags,acceptedMode,acceptedThreshold=50;
static int lastTick;
static char lastMap[128];
static wchar_t directory[1024];
static const SGT_TraceAPI* core;
static SGT_TraceAPI wrapped;
static void ModeChanged(IConVar*,const char*,float);
static void ThresholdChanged(IConVar*,const char*,float);
static void StartCommand(const CCommand&);
static void StopCommand(const CCommand&);
#ifdef SGT_DEVELOPER_DIAGNOSTICS
static void StatusCommand(const CCommand&);
#endif
static void MarkCommand(const CCommand&);
static ConVar mode("gh_optimize_trace","0",FCVAR_ARCHIVE | FCVAR_DONTRECORD,
    "Hitch diagnostics: 0 off, 1 normal, 2 additional numeric/AI/animation scopes. Restart capture to change mode.",ModeChanged);
static ConVar threshold("gh_optimize_trace_threshold_ms","50",FCVAR_ARCHIVE | FCVAR_DONTRECORD,
    "Capture hitch threshold, 5..10000 ms; applies to the next capture.",ThresholdChanged);
static ConCommand startCommand("gh_optimize_trace_start",StartCommand,"Start local TXT diagnostics: [threshold_ms=50] [level=1].",FCVAR_DONTRECORD);
static ConCommand stopCommand("gh_optimize_trace_stop",StopCommand,"Stop diagnostics asynchronously; wait for the report-closed notice.",FCVAR_DONTRECORD);
#ifdef SGT_DEVELOPER_DIAGNOSTICS
static ConCommand statusCommand("gh_optimize_trace_status",StatusCommand,"Report actual diagnostic mode, file, bounds and writer state.",FCVAR_DONTRECORD);
#endif
static ConCommand markCommand("gh_optimize_trace_mark",MarkCommand,"Add a bounded bookmark to the current report.",FCVAR_DONTRECORD);
static ConCommandBase* names[]={&mode,&threshold,&startCommand,&stopCommand,&markCommand
#ifdef SGT_DEVELOPER_DIAGNOSTICS
    ,&statusCommand
#endif
};
#ifdef _WIN32
static bool Owner() { return owner && owner==GetCurrentThreadId(); }
#else
static bool Owner() { return owner && owner==sgt::posix::CurrentThreadId(); }
#endif
static void SetMode(unsigned value) { acceptedMode=value; internal=true; mode.SetValue(static_cast<int>(value)); internal=false; }
static void FileOpened(const char* path,const char* access) { hitch::ResourceEvent(path,access); }
static void Unobserve() {
    if (observing && filesystem) filesystem->RemoveLoggingFunc(FileOpened);
    observing=false;
}
static unsigned ContextFlags(unsigned flags) {
    if (loadingPhase) flags|=SGT_TRACE_LOADING;
#ifdef _WIN32
    DWORD pid=0; GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    if (pid==GetCurrentProcessId()) flags|=SGT_TRACE_FOREGROUND;
#else
    flags|=SGT_TRACE_FOREGROUND;
#endif
    return flags;
}
static void SGT_TRACE_CALL Frame(unsigned flags,const char* map,int tick) {
    if (!core || !core->IsEnabled()) return;
    if (loadingPhase==1 && !(flags&SGT_TRACE_INGAME)) loadingPhase=0;
    lastFlags=flags; lastTick=tick;
#ifdef _WIN32
    strncpy_s(lastMap,sizeof(lastMap),map?map:"",_TRUNCATE);
#else
    sgt::posix::CopyTrunc(lastMap,sizeof(lastMap),map?map:"");
#endif
    core->Frame(ContextFlags(flags),lastMap,tick);
}
static void SGT_TRACE_CALL Mark(unsigned role,const char* name,const char* detail) {
    if (!core || !core->IsEnabled()) return;
    if (name && detail && !strcmp(name,"load.milestone") && !strcmp(detail,"client first world render")) {
        loadingPhase=0;
        core->Frame(ContextFlags(lastFlags),lastMap,lastTick);
    }
    core->Mark(role,name,detail);
}
static bool ResolveDirectory() {
#ifdef _WIN32
    HMODULE module=GetModuleHandleW(L"client.dll");
    if (!module) return false;
    DWORD n=GetModuleFileNameW(module,directory,_countof(directory));
    if (!n || n>=_countof(directory)) return false;
    wchar_t* slash=wcsrchr(directory,L'\\'); if (!slash) return false; *slash=0;
    slash=wcsrchr(directory,L'\\'); if (!slash || _wcsicmp(slash+1,L"bin")) return false; *slash=0;
    return directory[0]!=0;
#else
    char path[4096];
    if (!sgt::posix::FindModuleBase("client.so",path,sizeof(path)) || !path[0]) return false;
    char* slash=strrchr(path,'/'); if (!slash) return false; *slash=0;
    slash=strrchr(path,'/'); if (!slash || strcasecmp(slash+1,"bin")!=0) return false; *slash=0;
    if (!path[0]) return false;
    return sgt::posix::Utf8ToWide(path,directory,_countof(directory)) && directory[0]!=0;
#endif
}
static bool Integer(const char* text,unsigned low,unsigned high,unsigned& value) {
    if (!text || !*text) return false;
    unsigned result=0;
    for (const char* p=text;*p;++p) {
        if (*p<'0' || *p>'9' || result>high/10) return false;
        result=result*10+static_cast<unsigned>(*p-'0'); if (result>high) return false;
    }
    if (result<low) return false; value=result; return true;
}
static void PrintPath(const wchar_t* path) {
    char utf8[4096];
#ifdef _WIN32
    if (WideCharToMultiByte(CP_UTF8,0,path,-1,utf8,sizeof(utf8),NULL,NULL)) Msg("sourceoptimizetool trace: report=%s\n",utf8);
#else
    if (sgt::posix::WideToUtf8(path,utf8,sizeof(utf8))) Msg("sourceoptimizetool trace: report=%s\n",utf8);
#endif
}
static void SnapshotMetadata(char* out,size_t capacity,unsigned level,unsigned milliseconds) {
#ifdef _WIN32
    int n0=_snprintf_s(out,capacity,_TRUNCATE,
#else
    int n0=snprintf(out,capacity,
#endif
        "adapter=sourceoptimizetool-hitch-v1 engine_build=%u level=%u threshold_ms=%u\n"
        "coverage=SDK_source_scopes+qualified_existing_native_hooks+filesystem_open_events\n"
        "limits=no_GPU_or_disk_read_duration_measurement;opens_are_correlation;unobserved_time_is_unattributed\n",
        client?client->GetEngineBuildNumber():0,level,milliseconds);
#ifdef _WIN32
    size_t used=static_cast<size_t>(n0);	// -1 on truncation turns huge and returns below, as before the Linux port
#else
    size_t used=(n0>0)?static_cast<size_t>(n0):0;
#endif
    if (used>=capacity) return;
    const char* const keys[]={"gh_optimize_load","gh_optimize_materials","gh_optimize_saveloadfreeze","gh_optimize_ambient",
        "gh_optimize_lightmaps","gh_optimize_draw","gh_optimize_restore_memory","gh_optimize_shader_reset",
        "gh_optimize_viewmodel_restore","mat_queue_mode","fps_max","sv_max_connects_sec","sv_lan"};
    for (unsigned i=0;i<_countof(keys) && used+8<capacity;++i) {
        ConVar* cv=cvar?cvar->FindVar(keys[i]):NULL;
        char raw[96];
#ifdef _WIN32
        strncpy_s(raw,sizeof(raw),cv?cv->GetString():"unavailable",_TRUNCATE);
#else
        sgt::posix::CopyTrunc(raw,sizeof(raw),cv?cv->GetString():"unavailable");
#endif
        for (char* p=raw;*p;++p) if (static_cast<unsigned char>(*p)<32) *p='?';
#ifdef _WIN32
        int n=_snprintf_s(out+used,capacity-used,_TRUNCATE,"%s=%s\n",keys[i],raw);
#else
        int n=snprintf(out+used,capacity-used,"%s=%s\n",keys[i],raw);
#endif
        if (n<0) break; used+=static_cast<size_t>(n);
    }
}
static bool Start(unsigned milliseconds,unsigned level) {
    if (!Owner() || !ready || !core) return false;
    hitch::Status status;
    if (!hitch::GetStatus(status)) { Msg("sourceoptimizetool trace: state busy; retry shortly\n"); return false; }
    if (status.enabled || status.closing) { Msg("sourceoptimizetool trace: capture active or closing; stop and wait before restarting\n"); return false; }
    if (!ResolveDirectory()) { Msg("sourceoptimizetool trace: cannot resolve this mod's report directory\n"); return false; }
    char metadata[4096]; SnapshotMetadata(metadata,sizeof(metadata),level,milliseconds);
    if (!hitch::Start(directory,milliseconds,level,metadata)) { Msg("sourceoptimizetool trace: capture start rejected; inspect trace_status\n"); return false; }
    internal=true; acceptedThreshold=milliseconds; threshold.SetValue(static_cast<int>(milliseconds)); internal=false;
    SetMode(level);
    if (filesystem) { filesystem->AddLoggingFunc(FileOpened); observing=true; }
    // A previous capture may have ended before its first-world marker. Query
    // current public state rather than carrying that capture's load category.
    loadingPhase=client && client->IsDrawingLoadingImage()?2u:0u;
    unsigned flags=0;
    if (client && client->IsInGame()) flags|=SGT_TRACE_INGAME;
    if (client && client->IsPaused()) flags|=SGT_TRACE_PAUSED;
    if (client && client->IsPlayingDemo()) flags|=SGT_TRACE_DEMO;
    Frame(flags,client?client->GetLevelName():"",0);
    Msg("sourceoptimizetool trace: capturing level=%u threshold=%u ms; diagnostics can affect timings\n",level,milliseconds);
    if (hitch::GetStatus(status)) PrintPath(status.path);
    return true;
}
static void StopCommand(const CCommand&) {
    if (!Owner() || !ready) return;
    Unobserve(); hitch::RequestStop("console stop"); SetMode(0);
    Msg("sourceoptimizetool trace: stop/flush requested; wait for report-closed notice\n");
}
static void StartCommand(const CCommand& args) {
    unsigned ms=50,level=1;
    if (args.ArgC()>3 || (args.ArgC()>1 && !Integer(args[1],5,10000,ms)) || (args.ArgC()>2 && !Integer(args[2],1,2,level))) {
        Msg("usage: gh_optimize_trace_start [threshold_ms 5..10000] [level 1..2]\n"); return;
    }
    Start(ms,level);
}
#ifdef SGT_DEVELOPER_DIAGNOSTICS
static void StatusCommand(const CCommand&) {
    if (!Owner() || !ready) return;
    hitch::Status s;
    if (!hitch::GetStatus(s)) { Msg("sourceoptimizetool trace: state busy; retry shortly\n"); return; }
#ifdef _WIN32
    Msg("sourceoptimizetool trace: active=%u closing=%u level=%u threshold_ms=%u events=%I64u dropped=%I64u hitches=%I64u bytes=%I64u writer_error=%u filesystem_observer=%u\n",
        s.enabled,s.closing,s.level,s.threshold,s.events,s.dropped,s.hitches,s.byteCount,s.writerError,observing?1u:0u);
    Msg("sourceoptimizetool heartbeat: accepted_frame_calls=%I64u rejected_frame_calls=%I64u rejected_fp=%I64u rejected_owner=%I64u rejected_lock=%I64u (subset of dropped; heartbeat intervals never prove one presented frame)\n",
        s.frameAccepted,s.frameRejected,s.frameRejectedFp,s.frameRejectedOwner,s.frameRejectedLock);
    Msg("sourceoptimizetool writer I/O: flush_calls=%I64u flush_total_us=%I64u flush_max_us=%I64u (cumulative worker time; no gameplay attribution; closed status includes final flush)\n",
        s.writerFlushCalls,s.writerFlushTotalUs,s.writerFlushMaxUs);
#else
    Msg("sourceoptimizetool trace: active=%u closing=%u level=%u threshold_ms=%u events=%llu dropped=%llu hitches=%llu bytes=%llu writer_error=%u filesystem_observer=%u\n",
        s.enabled,s.closing,s.level,s.threshold,s.events,s.dropped,s.hitches,s.byteCount,s.writerError,observing?1u:0u);
    Msg("sourceoptimizetool heartbeat: accepted_frame_calls=%llu rejected_frame_calls=%llu rejected_fp=%llu rejected_owner=%llu rejected_lock=%llu (subset of dropped; heartbeat intervals never prove one presented frame)\n",
        s.frameAccepted,s.frameRejected,s.frameRejectedFp,s.frameRejectedOwner,s.frameRejectedLock);
    Msg("sourceoptimizetool writer I/O: flush_calls=%llu flush_total_us=%llu flush_max_us=%llu (cumulative worker time; no gameplay attribution; closed status includes final flush)\n",
        s.writerFlushCalls,s.writerFlushTotalUs,s.writerFlushMaxUs);
#endif
    PrintPath(s.path);
}
#endif
static void MarkCommand(const CCommand& args) {
    if (!Owner() || !ready || !core || !core->IsEnabled()) return;
    core->Mark(0,"user.bookmark",args.ArgS());
}
static void ModeChanged(IConVar*,const char*,float) {
    if (internal || !Owner() || !ready) return;
    hitch::Status s;
    if (!hitch::GetStatus(s)) { SetMode(acceptedMode); Msg("sourceoptimizetool trace: state busy; command not applied, retry shortly\n"); return; }
    const int value=mode.GetInt();
    if (!value) { Unobserve(); hitch::RequestStop("trace ConVar disabled"); SetMode(0); return; }
    if (value<1 || value>2) { SetMode(s.enabled?s.level:0); Msg("sourceoptimizetool trace: mode must be 0, 1 or 2\n"); return; }
    if (s.enabled || s.closing) { SetMode(s.enabled?s.level:0); return; }
    if (!Start(static_cast<unsigned>(threshold.GetInt()),static_cast<unsigned>(value))) SetMode(0);
}
static void ThresholdChanged(IConVar*,const char*,float) {
    if (internal) return;
    int value=threshold.GetInt(); if (value<5) value=5; if (value>10000) value=10000;
    if (ready && Owner()) {
        hitch::Status status;
        if (!hitch::GetStatus(status)) value=static_cast<int>(acceptedThreshold);
        else if (status.enabled || status.closing) {
            value=static_cast<int>(status.threshold);
            Msg("sourceoptimizetool trace: stop capture before changing its threshold\n");
        }
    }
    acceptedThreshold=static_cast<unsigned>(value);
    internal=true; threshold.SetValue(value); internal=false;
}
}
bool Initialize(unsigned thread) {
    owner=thread;
    if (!hitch::Initialize(thread)) return false;
    core=hitch::GetAPI(SGT_TRACE_API_VERSION);
    if (!core) return false;
    wrapped=*core; wrapped.Frame=Frame; wrapped.Mark=Mark;
    return true;
}
void Ready(void* engineClient,void* fs,ICvar* vars) {
    if (!Owner()) return;
    client=static_cast<IVEngineClient*>(engineClient); filesystem=static_cast<IFileSystem*>(fs); cvar=vars;
    ready=true; SetMode(0);
}
bool NamesAvailable(ICvar* vars) {
    if (!vars) return false;
    for (unsigned i=0;i<_countof(names);++i) if (vars->FindCommandBase(names[i]->GetName())) return false;
    return true;
}
bool NamesRegistered(ICvar* vars) {
    if (!vars) return false;
    for (unsigned i=0;i<_countof(names);++i) if (vars->FindCommandBase(names[i]->GetName())!=names[i]) return false;
    return true;
}
const SGT_TraceAPI* Query() { return core?&wrapped:NULL; }
void HostEvent(const SGT_HostEvent* event) {
    if (!Owner() || !ready || !event || !core || !core->IsEnabled()) return;
    if (event->phase==SGT_PHASE_LEVEL_INIT) {
        loadingPhase=2;
#ifdef _WIN32
        strncpy_s(lastMap,sizeof(lastMap),event->map_name?event->map_name:"",_TRUNCATE);
#else
        sgt::posix::CopyTrunc(lastMap,sizeof(lastMap),event->map_name?event->map_name:"");
#endif
        core->Frame(ContextFlags(lastFlags),lastMap,lastTick);
        core->Mark(event->role,"host.level_init",lastMap);
    } else if (event->phase==SGT_PHASE_LEVEL_SHUTDOWN) {
        loadingPhase=1; core->Frame(ContextFlags(lastFlags),lastMap,lastTick);
        core->Mark(event->role,"host.level_shutdown",lastMap);
    }
}
void Pump() {
    if (!Owner() || !ready) return;
    hitch::PumpMain();
    char notice[1024];
    for (unsigned i=0;i<8 && hitch::TakeConsoleNotice(notice,sizeof(notice));++i) Msg("sourceoptimizetool trace: %s\n",notice);
    hitch::Status status;
    if (hitch::GetStatus(status) && !status.enabled) { Unobserve(); if (mode.GetInt()) SetMode(0); }
}
void Shutdown() {
    if (!Owner()) return;
    Unobserve(); hitch::RequestStop("provider shutdown"); hitch::Shutdown();
    ready=false; client=NULL; filesystem=NULL; cvar=NULL; core=NULL;
}
}}
