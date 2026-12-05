/* Standalone SDK-2013 x86 engine plugin. No loader-lock initialization. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define SGT_EXPORT __declspec(dllexport)
#else
#include "sgt_posix.h"
#include "linux_threadpool_fix.h"
#endif
#include "engine/iserverplugin.h"
#include "icvar.h"
#include "tier1/tier1.h"
#include "tier1/convar.h"
#include "cdll_int.h"
#include "config_controller.h"
#include "filesystem.h"
#include "../include/gh_archived_value.h"
#include "engine_patches.h"
#include "native/native_runtime.h"
#include "level_mode.h"
#include "shader_reset/shader_reset.h"
#include "hitch_adapter.h"
#include "game/server/iplayerinfo.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <float.h>

namespace {
class Runtime;
static Runtime* runtime;
static void BootstrapTrace(const char* step) {
#ifdef _WIN32
    wchar_t path[32768];
    const DWORD n=GetEnvironmentVariableW(L"SGT_BOOT_TRACE",path,sizeof(path)/sizeof(path[0]));
    if (!n || n>=sizeof(path)/sizeof(path[0])) return;
    HANDLE file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return;
    DWORD wrote=0;
    WriteFile(file,step,static_cast<DWORD>(strlen(step)),&wrote,NULL);
    WriteFile(file,"\r\n",2,&wrote,NULL); CloseHandle(file);
#else
    const char* path=getenv("SGT_BOOT_TRACE");
    if (!path || !path[0] || !step) return;
    int fd=open(path,O_WRONLY|O_CREAT|O_APPEND,0644);
    if (fd<0) return;
    (void)!write(fd,step,strlen(step));
    (void)!write(fd,"\n",1);
    close(fd);
#endif
}
static void CanonicalChanged(IConVar*,const char*,float);
static void AppliedChanged(IConVar*,const char*,float);
static void GlobalChanged(IConVar*,const char*,float);
#ifdef SGT_DEVELOPER_DIAGNOSTICS
static void StatusCommand(const CCommand&);
#endif
static void ResetCommand(const CCommand&);
static void AllCommand(const CCommand&);
static ConVar cv_load("gh_optimize_load","1",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Skip supported engine progress call and shutdown sleep.",CanonicalChanged);
static ConVar cv_materials("gh_optimize_materials","1",FCVAR_ARCHIVE | FCVAR_DONTRECORD,
    "Skip shader snapshot rebuild at the supported PurgeUnusedModels call. HDR refracting glass may differ after an in-place video mode change until the next load.",CanonicalChanged);
static ConVar cv_reconnect("gh_optimize_saveloadfreeze","1",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Raise the local connection limit to reduce repeated save/load throttle stalls.",CanonicalChanged);
static ConVar cv_soundscapes("gh_optimize_soundscapes","1",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Retain server parsed soundscapes only when the host key matches.",CanonicalChanged);
static ConVar cv_cl_soundscapes("gh_optimize_cl_soundscapes","1",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Retain client parsed soundscapes only when the host key matches.",CanonicalChanged);
static ConVar cv_ambient("gh_optimize_ambient","1",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Guarded ambient numeric cache for qualified HL2 map identities; enable before the first map.",CanonicalChanged);
static ConVar cv_draw("gh_optimize_draw","1",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Guarded restore draw-settling policy for qualified single-player HL2 maps.",CanonicalChanged);
static ConVar cv_lightmaps("gh_optimize_lightmaps","1",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Exact bounded CPU lightmap cache for qualified HL2 map identities; original GPU/dynamic-light work retained.",CanonicalChanged);
static ConVar cv_restore("gh_optimize_restore_memory","1",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Guarded restore cleanup: 0=stock, 1=full cleanup. Live data switch after fresh-menu gate installation.",CanonicalChanged);
static ConVar cv_profile("gh_optimize_profile","0",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Control the existing host load instrumentation when its adapter is available.",CanonicalChanged);
static ConVar cv_shader_reset("gh_optimize_shader_reset","0",FCVAR_ARCHIVE | FCVAR_DONTRECORD,"Experimental deferred shader snapshot repair after video resize; serial material mode only.",CanonicalChanged);
static ConVar cv_materials_applied("_gh_optimize_materials_applied","1",FCVAR_DONTRECORD,"Read-only observed guarded material patch state.",AppliedChanged);
static ConVar cv_ambient_applied("_gh_optimize_ambient_applied","0",FCVAR_DONTRECORD,"Observed eligibility of the guarded ambient cache.",AppliedChanged);
static ConVar cv_draw_applied("_gh_optimize_draw_applied","0",FCVAR_DONTRECORD,"Observed eligibility of the restore draw policy.",AppliedChanged);
static ConVar cv_lightmaps_applied("_gh_optimize_lightmaps_applied","0",FCVAR_DONTRECORD,"Observed eligibility of the exact CPU lightmap cache.",AppliedChanged);
static ConVar cv_restore_applied("_gh_optimize_restore_memory_applied","0",FCVAR_DONTRECORD,"Observed full-cleanup routing state; a resident gate can remain installed while this is 0.",AppliedChanged);
static ConVar cv_shader_reset_applied("_gh_optimize_shader_reset_applied","0",FCVAR_DONTRECORD,"Observed shader reset repair availability.",AppliedChanged);
static ConVar cv_shader_reset_calls("_gh_optimize_shader_reset_calls","0",FCVAR_DONTRECORD,"Observed completed public shader reset calls; not a quality verification claim.",AppliedChanged);
static ConVar cv_ambient_reused("_gh_optimize_ambient_reused","0",FCVAR_DONTRECORD,"Observed cumulative exact ambient reuses in this process.",AppliedChanged);
static ConVar cv_lightmaps_reused("_gh_optimize_lightmaps_reused","0",FCVAR_DONTRECORD,"Observed cumulative exact CPU lightmap reuses in this process.",AppliedChanged);
static ConVar cv_draw_changes("_gh_optimize_draw_changes","0",FCVAR_DONTRECORD,"Observed cumulative guarded restore draw deadline changes in this process.",AppliedChanged);
static ConVar* const counters[] = { &cv_shader_reset_calls,&cv_ambient_reused,&cv_lightmaps_reused,&cv_draw_changes };
static ConVar* AppliedVariable(unsigned setting) {
    if (setting==SGT_SETTING_MATERIALS) return &cv_materials_applied;
    if (setting==SGT_SETTING_AMBIENT) return &cv_ambient_applied;
    if (setting==SGT_SETTING_DRAW) return &cv_draw_applied;
    if (setting==SGT_SETTING_LIGHTMAPS) return &cv_lightmaps_applied;
    if (setting==SGT_SETTING_RESTORE_MEMORY) return &cv_restore_applied;
    if (setting==SGT_SETTING_SHADER_RESET) return &cv_shader_reset_applied;
    return NULL;
}
#ifdef SGT_DEVELOPER_DIAGNOSTICS
static ConCommand cmd_status("gh_optimize_status",StatusCommand,"Refresh actual state and report requested, applied, owned and unavailable features.",FCVAR_DONTRECORD);
static ConCommand cmd_load_status("gh_optimize_load_status",StatusCommand,"Report guarded load optimization and companion feature state.",FCVAR_DONTRECORD);
#endif
static ConCommand cmd_reset("gh_optimize_reset",ResetCommand,"Restore the supported settings' defaults through the single controller.",FCVAR_DONTRECORD);
static ConCommand cmd_all("gh_optimize_all",AllCommand,"0 saves and disables optimization requests live; 1 restores that saved profile. Logging and trace are independent.",FCVAR_DONTRECORD);
static ConVar* const canonicals[] = { &cv_load,&cv_materials,&cv_reconnect,&cv_soundscapes,&cv_cl_soundscapes,
    &cv_ambient,&cv_draw,&cv_lightmaps,&cv_restore,&cv_profile,&cv_shader_reset };
struct Host {
    bool active; SGT_HostRegistration reg;
    ConVar* requested[SGT_SETTING_COUNT]; ConVar* applied[SGT_SETTING_COUNT];
    bool soundscape_applied;
    Host() : active(false),soundscape_applied(false) { memset(&reg,0,sizeof(reg)); memset(requested,0,sizeof(requested)); memset(applied,0,sizeof(applied)); }
};
static int HostIndex(unsigned role) { return role==SGT_HOST_CLIENT ? 0 : role==SGT_HOST_SERVER ? 1 : -1; }
class LimitIO : public sgt::ReconnectIO {
public:
    ConVar* limit; bool internal;
    LimitIO() : limit(NULL),internal(false) {}
    bool Available() const { return limit!=NULL; }
    float Value() const { return limit ? limit->GetFloat() : 0.0f; }
    const char* Raw() const { return limit ? limit->GetString() : ""; }
    void SetFloat(float value) { if (limit) { internal=true; limit->SetValue(value); internal=false; } }
    void SetRaw(const char* value) { if (limit) { internal=true; limit->SetValue(value); internal=false; } }
};
class Runtime : public sgt::ConfigSink {
public:
    sgt::LevelMode mode;
    char level_map[64];
    bool attempted,loading,ready,paused,stopping,connected,registered,observer,dispatching;
    bool profile_adapter_ok;
    bool level_seen,memory_blocked;
    bool saved_profile;
    std::string saved_values[SGT_SETTING_COUNT];
    std::string saved_viewmodel;
    bool saved_viewmodel_present;
    IPlayerInfoManager* player_info;
#ifdef _WIN32
    HANDLE ready_event;
    DWORD owner;
#else
    uint32_t owner;
#endif
    Host hosts[2]; SGT_HostBridge bridge;
    sgt::ConfigController config; sgt::EnginePatches patches; sgt::ReconnectController reconnect;
    sgt::SoundscapeController soundscapes; LimitIO limit;
#ifdef _WIN32
    Runtime() : attempted(false),loading(false),ready(false),paused(false),stopping(false),connected(false),registered(false),observer(false),dispatching(false),profile_adapter_ok(false),level_seen(false),memory_blocked(false),saved_profile(false),saved_viewmodel_present(false),player_info(NULL),ready_event(NULL),owner(0) { memset(&bridge,0,sizeof(bridge)); runtime=this; }
    bool Owner() const { return owner && owner==GetCurrentThreadId(); }
#else
    Runtime() : attempted(false),loading(false),ready(false),paused(false),stopping(false),connected(false),registered(false),observer(false),dispatching(false),profile_adapter_ok(false),level_seen(false),memory_blocked(false),saved_profile(false),saved_viewmodel_present(false),player_info(NULL),owner(0) { memset(&bridge,0,sizeof(bridge)); runtime=this; }
    bool Owner() const { return owner && owner==sgt::posix::CurrentThreadId(); }
#endif
    bool Usable() const { return Owner() && ready && !stopping; }
    void Print(const char* message) const {
        // Tier0 routes to the engine log as well as its console. ICvar's
        // display-only path is not guaranteed to reach -condebug evidence.
        Msg("sourceoptimizetool: %s\n",message);
    }
    int Register(const SGT_HostRegistration* h) {
        if (!Owner()) return SGT_ERROR_THREAD;
        if ((!loading && !ready) || stopping) return SGT_ERROR_STATE;
        if (!h || h->size<sizeof(*h) || h->version!=SGT_API_VERSION) return SGT_ERROR_VERSION;
        const int n=HostIndex(h->role); if (n<0 || hosts[n].active || !h->cvar || h->cvar!=g_pCVar) return SGT_ERROR_ARGUMENT;
        if (h->owner_thread_id!=owner) return SGT_ERROR_THREAD;
        if (!(h->flags & SGT_HOST_INLINE_OWNERS_DISABLED)) return SGT_ERROR_OWNERSHIP;
        if (h->callbacks.size<sizeof(h->callbacks) || h->callbacks.version!=SGT_API_VERSION) return SGT_ERROR_VERSION;
        if (h->proxy_count>SGT_SETTING_COUNT || (h->proxy_count && !h->proxies)) return SGT_ERROR_ARGUMENT;
        if ((h->capabilities & (SGT_CAP_PROFILE_ADAPTER|SGT_CAP_RESTORE_MEMORY_ADAPTER)) && !h->callbacks.OnFeatureRequest) return SGT_ERROR_ARGUMENT;
        Host candidate; candidate.reg=*h; candidate.reg.proxies=NULL; candidate.reg.proxy_count=0;
        for (unsigned p=0;p<h->proxy_count;++p) {
            const SGT_LegacyProxy& proxy=h->proxies[p];
            if (proxy.size<sizeof(proxy) || proxy.setting>=SGT_SETTING_COUNT || !proxy.requested || candidate.requested[proxy.setting]) return SGT_ERROR_ARGUMENT;
            const char* name=sgt::LegacyName(proxy.setting);
            if (!name[0] || g_pCVar->FindVar(name)!=proxy.requested) return SGT_ERROR_CONFLICT;
            candidate.requested[proxy.setting]=static_cast<ConVar*>(proxy.requested);
            candidate.applied[proxy.setting]=static_cast<ConVar*>(proxy.applied);
            if (proxy.applied && (proxy.setting!=SGT_SETTING_MATERIALS || g_pCVar->FindVar("_gh_fast_load_materials_applied")!=proxy.applied)) return SGT_ERROR_CONFLICT;
        }
        candidate.active=true; hosts[n]=candidate;
        /* Late attachment is allowed only after matching identity checks. It
         * imports the controller's current policy, never another patch owner. */
        if (ready) { MirrorAll(); config.Refresh(*this); }
        return SGT_OK;
    }
    int Unregister(unsigned role,void* user) {
        if (!Owner()) return SGT_ERROR_THREAD;
        const int n=HostIndex(role); if (n<0 || !hosts[n].active || hosts[n].reg.user!=user) return SGT_ERROR_ARGUMENT;
        if (ready && !stopping) {
            /* A cooperative module detaches before invalidating interfaces.
             * Clean up while its callbacks/proxies still exist. Other hosts
             * become fallback-safe; this process cannot silently reinitialize. */
            Stop(false);
            return ready ? SGT_ERROR_STATE : SGT_OK;
        }
        ForgetHost(n); return SGT_OK;
    }
    void ForgetHost(int n) {
        if (!hosts[n].active) return;
        SGT_HostCallbacks cb=hosts[n].reg.callbacks; void* user=hosts[n].reg.user;
        hosts[n]=Host(); soundscapes.Forget(n==0 ? SGT_HOST_CLIENT : SGT_HOST_SERVER);
        if (cb.OnProviderDetached) cb.OnProviderDetached(user);
    }
    bool ValidateHosts() const {
        if (!hosts[0].active || !hosts[1].active) return false;
        const unsigned required[] = {SGT_SETTING_LOAD,SGT_SETTING_MATERIALS,SGT_SETTING_RECONNECT,SGT_SETTING_SOUNDSCAPES};
        for (unsigned i=0;i<sizeof(required)/sizeof(required[0]);++i) if (!hosts[1].requested[required[i]]) return false;
        return hosts[0].requested[SGT_SETTING_CL_SOUNDSCAPES] && hosts[1].applied[SGT_SETTING_MATERIALS];
    }
    ConVar* Legacy(unsigned setting) const {
        if (setting==SGT_SETTING_CL_SOUNDSCAPES && hosts[0].active && hosts[0].requested[setting]) return hosts[0].requested[setting];
        for (int h=1;h>=0;--h) if (hosts[h].active && hosts[h].requested[setting]) return hosts[h].requested[setting];
        return NULL;
    }
    void MirrorAll() {
        for (unsigned i=0;i<SGT_SETTING_COUNT;++i) MirrorRequested(i,config.raw(i).c_str());
    }
    bool ReadConfigText(std::string& data) const {
        IFileSystem* fs=static_cast<IFileSystem*>(hosts[0].reg.filesystem);
        if(!fs)return false;
        FileHandle_t file=fs->Open("cfg/config.cfg","rb","MOD");if(file==FILESYSTEM_INVALID_HANDLE)return false;
        const unsigned bytes=fs->Size(file);
        if(!bytes||bytes>256u*1024u){fs->Close(file);return false;}
        data.assign(bytes,'\0');const int got=fs->Read(&data[0],bytes,file);fs->Close(file);
        return got==(int)bytes;
    }
    static bool ArchivedSetting(const std::string& data,unsigned setting,int& value) {
        if(data.empty()||setting>=SGT_SETTING_COUNT||setting==SGT_SETTING_PROFILE)return false;
        const char* canonical=sgt::CanonicalName(setting);
        if(canonical[0]&&GhArchived::Integer(data.data(),data.size(),canonical,value))return true;
        if(setting==SGT_SETTING_LOAD&&GhArchived::Integer(data.data(),data.size(),"gh_fast_load",value))return true;
        const char* legacy=sgt::LegacyName(setting);
        if(legacy[0]&&legacy[0]!='_'&&GhArchived::Integer(data.data(),data.size(),legacy,value))return true;
        return false;
    }
    bool Load(CreateInterfaceFn engine_factory,CreateInterfaceFn game_factory,const SGT_API* api) {
        BootstrapTrace("Load entered");
        if (attempted) return false; attempted=true;
#ifdef _WIN32
        owner=GetCurrentThreadId();
#else
        owner=sgt::posix::CurrentThreadId();
#endif
        loading=true;
        if (!sgt::trace_adapter::Initialize(owner)) return Fail("trace core initialization failed",api);
#ifdef _WIN32
        wchar_t event_name[96]; _snwprintf_s(event_name,sizeof(event_name)/sizeof(event_name[0]),_TRUNCATE,L"Local\\SourceOptimizeTool.Ready.%lu",GetCurrentProcessId());
        ready_event=CreateEventW(NULL,TRUE,FALSE,event_name);
        if (ready_event) ResetEvent(ready_event);
#endif
        if (!engine_factory || !game_factory) return Fail("engine factories unavailable",api);
        ConnectTier1Libraries(&engine_factory,1); connected=true;
        if (!g_pCVar || engine_factory(CVAR_INTERFACE_VERSION,NULL)!=g_pCVar) return Fail("ICvar004 unavailable or inconsistent",api);
        if (!sgt::trace_adapter::NamesAvailable(g_pCVar)) return Fail("trace command collision",api);
        /* Reject collisions before ConVar_Register can link a foreign object. */
        for (unsigned i=0;i<SGT_SETTING_COUNT;++i) if (g_pCVar->FindCommandBase(sgt::CanonicalName(i))) return Fail("canonical name collision",api);
        for (unsigned i=0;i<SGT_SETTING_COUNT;++i) {
            ConVar* applied=AppliedVariable(i);
            if (applied && g_pCVar->FindCommandBase(applied->GetName())) return Fail("applied name collision",api);
        }
        for (unsigned i=0;i<sizeof(counters)/sizeof(counters[0]);++i)
            if (g_pCVar->FindCommandBase(counters[i]->GetName())) return Fail("counter name collision",api);
        if (g_pCVar->FindCommandBase(cv_materials_applied.GetName()) || g_pCVar->FindCommandBase(cv_shader_reset_calls.GetName()) || g_pCVar->FindCommandBase(cmd_reset.GetName()) || g_pCVar->FindCommandBase(cmd_all.GetName())) return Fail("command/applied name collision",api);
#ifdef SGT_DEVELOPER_DIAGNOSTICS
        if (g_pCVar->FindCommandBase(cmd_status.GetName()) || g_pCVar->FindCommandBase(cmd_load_status.GetName())) return Fail("developer command collision",api);
#endif
        SGT_HostBridge* supplied=static_cast<SGT_HostBridge*>(game_factory(SGT_HOST_BRIDGE_INTERFACE,NULL));
        if (!supplied || supplied->size<sizeof(*supplied) || supplied->version!=SGT_API_VERSION || !supplied->AttachProvider || !supplied->DetachProvider) return Fail("cooperative host bridge unavailable; refusing patch ownership",api);
        bridge=*supplied;
        if (bridge.AttachProvider(api)!=SGT_OK || !ValidateHosts()) return Fail("host ownership/proxy handshake rejected",api);
        /* No patch has been applied before this point. */
        ConVar_Register(0); registered=true;
        if (!sgt::trace_adapter::NamesRegistered(g_pCVar)) return Fail("trace registration identity mismatch",api);
        for (unsigned i=0;i<SGT_SETTING_COUNT;++i) if (g_pCVar->FindVar(sgt::CanonicalName(i))!=canonicals[i]) return Fail("canonical registration identity mismatch",api);
        for (unsigned i=0;i<SGT_SETTING_COUNT;++i) {
            ConVar* applied=AppliedVariable(i);
            if (applied && g_pCVar->FindVar(applied->GetName())!=applied) return Fail("applied registration identity mismatch",api);
        }
        for (unsigned i=0;i<sizeof(counters)/sizeof(counters[0]);++i)
            if (g_pCVar->FindVar(counters[i]->GetName())!=counters[i]) return Fail("counter registration identity mismatch",api);
        if (g_pCVar->FindVar(cv_materials_applied.GetName())!=&cv_materials_applied || g_pCVar->FindVar(cv_shader_reset_calls.GetName())!=&cv_shader_reset_calls || g_pCVar->FindCommand(cmd_reset.GetName())!=&cmd_reset || g_pCVar->FindCommand(cmd_all.GetName())!=&cmd_all) return Fail("command registration identity mismatch",api);
#ifdef SGT_DEVELOPER_DIAGNOSTICS
        if (g_pCVar->FindCommand(cmd_status.GetName())!=&cmd_status || g_pCVar->FindCommand(cmd_load_status.GetName())!=&cmd_load_status) return Fail("developer command identity mismatch",api);
#endif
        limit.limit=g_pCVar->FindVar("sv_max_connects_sec");
        g_pCVar->InstallGlobalChangeCallback(GlobalChanged); observer=true;
        ready=true;
        player_info=static_cast<IPlayerInfoManager*>(game_factory(INTERFACEVERSION_PLAYERINFOMANAGER,NULL));
        sgt::native::Initialize(hosts[0].reg.engine_client,hosts[1].reg.engine_server,g_pCVar,
            hosts[0].reg.material_system,hosts[0].reg.filesystem);
        level_map[0]=0;
        sgt::shader_reset::Initialize(hosts[0].reg.engine_client,hosts[0].reg.material_system);
        sgt::trace_adapter::Ready(hosts[0].reg.engine_client,hosts[0].reg.filesystem,g_pCVar);
        std::string archived_cfg;
        ReadConfigText(archived_cfg);
        for (unsigned i=0;i<SGT_SETTING_COUNT;++i) {
            ConVar* old=Legacy(i); const char* canonical_override=g_pCVar->GetCommandLineValue(sgt::CanonicalName(i));
            const char* legacy_override=sgt::LegacyName(i)[0] ? g_pCVar->GetCommandLineValue(sgt::LegacyName(i)) : NULL;
            int archived=0;char migrated[32];
            const bool importArchived=!canonical_override&&!legacy_override&&ArchivedSetting(archived_cfg,i,archived);
#ifdef _WIN32
            if(importArchived)_snprintf_s(migrated,sizeof(migrated),_TRUNCATE,"%d",archived);
#else
            if(importArchived)snprintf(migrated,sizeof(migrated),"%d",archived);
#endif
            const std::string raw=canonical_override ? canonical_override : importArchived ? migrated : old ? old->GetString() : canonicals[i]->GetString();
            if (canonical_override && legacy_override) Print("both startup spellings set; canonical command-line value wins");
            if (canonical_override || importArchived) canonicals[i]->SetValue(raw.c_str());
            const bool wanted=(canonical_override || importArchived) ? canonicals[i]->GetBool() : old ? old->GetBool() : canonicals[i]->GetBool();
            config.Initialize(i,raw.c_str(),wanted,*this);
        }
        loading=false; Refresh();
#ifdef _WIN32
        if (ready_event) SetEvent(ready_event);
#endif
        Print("READY ABI=1 roles=client,server; owner thread initialized by plugin_load"); return true;
    }
    bool Fail(const char* why,const SGT_API* api) { BootstrapTrace(why); Print(why); Stop(true,api); return false; }
    void Stop(bool failed,const SGT_API* api=NULL) {
        if (!Owner() || stopping) return; stopping=true;
        sgt::memory_gate::SetEnabled(false);
#ifdef _WIN32
        if (ready_event) { ResetEvent(ready_event); CloseHandle(ready_event); ready_event=NULL; }
#endif
        sgt::trace_adapter::Shutdown();
        if (bridge.DetachProvider) bridge.DetachProvider(api ? api : Api());
        sgt::native::Stop();
        sgt::shader_reset::Stop();
        paused=true;
        if (ready) {
            patches.SetLoad(false); patches.SetMaterials(false); Memory(false); reconnect.Shutdown(limit);
#ifndef _WIN32
            sgt::linux_threadpool::SetEnabled(false);
#endif
            for (int h=0;h<2;++h) { soundscapes.Forget(h==0 ? SGT_HOST_CLIENT : SGT_HOST_SERVER); hosts[h].soundscape_applied=false; }
            // Profiling is the host's measurement request, not an owned engine
            // mutation. Keep its real legacy value when this addon detaches.
            FeatureAdapter(SGT_SETTING_RESTORE_MEMORY,false);
            Refresh();
        }
        ready=false; loading=false;
        if (observer && g_pCVar) { g_pCVar->RemoveGlobalChangeCallback(GlobalChanged); observer=false; }
        for (int h=0;h<2;++h) ForgetHost(h);
        limit.limit=NULL; player_info=NULL; memset(&bridge,0,sizeof(bridge));
        if (registered) { ConVar_Unregister(); registered=false; }
        if (connected) { DisconnectTier1Libraries(); connected=false; }
        stopping=false; if (!failed) owner=0;
    }
    void SetPaused(bool p) {
        if (!Usable() || paused==p) return; paused=p;
        if (p) { patches.SetLoad(false); patches.SetMaterials(false); Memory(false); reconnect.Shutdown(limit);
#ifndef _WIN32
            sgt::linux_threadpool::SetEnabled(false);
#endif
        } else { patches.SetLoad(!mode.Background()&&config.wanted(SGT_SETTING_LOAD)); patches.SetMaterials(!mode.Background()&&config.wanted(SGT_SETTING_MATERIALS)); Memory(!mode.Background()&&config.wanted(SGT_SETTING_RESTORE_MEMORY)); reconnect.SetEnabled(!mode.Background()&&config.wanted(SGT_SETTING_RECONNECT),limit);
#ifndef _WIN32
            sgt::linux_threadpool::SetEnabled(!mode.Background()&&config.wanted(SGT_SETTING_LOAD));
#endif
        }
        for (unsigned i=SGT_SETTING_AMBIENT;i<=SGT_SETTING_LIGHTMAPS;++i) sgt::native::Request(i,!p && config.wanted(i));
        sgt::shader_reset::SetEnabled(!p && config.wanted(SGT_SETTING_SHADER_RESET));
        for (int h=0;h<2;++h) { soundscapes.Forget(h==0 ? SGT_HOST_CLIENT : SGT_HOST_SERVER); hosts[h].soundscape_applied=false; }
        /* Profiling is host instrumentation read directly from its real
         * legacy ConVar. Keep it running while optimization effects pause. */
        Refresh();
    }
    bool FeatureAdapter(unsigned setting,bool enabled) {
        const unsigned cap=setting==SGT_SETTING_PROFILE ? SGT_CAP_PROFILE_ADAPTER : setting==SGT_SETTING_RESTORE_MEMORY ? SGT_CAP_RESTORE_MEMORY_ADAPTER : 0;
        bool supported=false; const bool old_dispatching=dispatching; dispatching=true;
        for (int h=0;h<2;++h) if (hosts[h].active && cap && (hosts[h].reg.capabilities & cap) && hosts[h].reg.callbacks.OnFeatureRequest)
            supported=hosts[h].reg.callbacks.OnFeatureRequest(hosts[h].reg.user,setting,enabled ? static_cast<unsigned>(strtol(config.raw(setting).c_str(),NULL,10)) : 0u)==SGT_OK || supported;
        dispatching=old_dispatching;
        if (setting==SGT_SETTING_PROFILE) profile_adapter_ok=supported;
        return supported;
    }
    bool IdleBootstrap() const {
        if (level_seen || !hosts[0].active || !hosts[0].reg.engine_client) return false;
        IVEngineClient* engine=static_cast<IVEngineClient*>(hosts[0].reg.engine_client);
        return !engine->IsInGame() && !engine->IsConnected();
    }
    void Memory(bool enabled) {
        patches.SetRestoreMemory(enabled,IdleBootstrap());
        memory_blocked=!patches.RestoreMemoryInstalled();
    }
    void ModeChanged() {
        sgt::native::Background(mode.Background());
        if(!ready||loading)return;
        for(unsigned i=0;i<SGT_SETTING_COUNT;++i) {
            // Resident hooks survive, but their effects (including the memory
            // gate's routing flag) are bypassed in background mode.
            if(i==SGT_SETTING_PROFILE)continue;
            Apply(i,config.wanted(i));
        }
        Refresh();
    }
    void BeforeCommand(const CCommand& cmd) {
        if(!Usable()||cmd.ArgC()<1)return;
        const char* name=cmd[0];
        if(mode.BeforeCommand(name))ModeChanged();
    }
    void Activate(bool restored,bool background,int clients) {
        const bool previous=mode.Background();mode.Activated(background);
        if(previous!=background) {
            ModeChanged();
            if(!background&&level_map[0])sgt::native::LevelInit(level_map);
        }
        sgt::native::ServerActivate(restored,clients);
    }
    void Apply(unsigned setting,bool enabled) {
        if (!ready) return; const bool base=enabled && !paused && !stopping;
        const bool use=base&&!mode.Background();
        if (setting==SGT_SETTING_LOAD) {
            patches.SetLoad(use);
#ifndef _WIN32
            sgt::linux_threadpool::SetEnabled(use);
#endif
        }
        else if (setting==SGT_SETTING_MATERIALS) patches.SetMaterials(use);
        else if (setting==SGT_SETTING_RECONNECT) reconnect.SetEnabled(use,limit);
        else if (setting==SGT_SETTING_RESTORE_MEMORY) Memory(use);
        else if (setting==SGT_SETTING_SOUNDSCAPES || setting==SGT_SETTING_CL_SOUNDSCAPES) {
            const unsigned role=setting==SGT_SETTING_SOUNDSCAPES ? SGT_HOST_SERVER : SGT_HOST_CLIENT;
            if (!use) soundscapes.Forget(role); hosts[HostIndex(role)].soundscape_applied=false;
        } else if (setting==SGT_SETTING_PROFILE) FeatureAdapter(setting,enabled && !stopping);
        else if (setting>=SGT_SETTING_AMBIENT && setting<=SGT_SETTING_LIGHTMAPS) sgt::native::Request(setting,base);
        else if (setting==SGT_SETTING_SHADER_RESET) sgt::shader_reset::SetEnabled(use);
    }
    sgt::ObservedFeature Observe(unsigned setting) {
        sgt::ObservedFeature o;
        if (!ready) return o;
        if (setting==SGT_SETTING_LOAD || setting==SGT_SETTING_MATERIALS || setting==SGT_SETTING_RESTORE_MEMORY) {
            const sgt::PatchState& a=patches.state(setting==SGT_SETTING_LOAD ? sgt::PATCH_PROGRESS : setting==SGT_SETTING_MATERIALS ? sgt::PATCH_MATERIALS : sgt::PATCH_RESTORE_HASH);
            const sgt::PatchState& b=setting==SGT_SETTING_LOAD ? patches.state(sgt::PATCH_SLEEP) : a;
            if (a.available && b.available) o.flags|=SGT_FEATURE_AVAILABLE;
            if (a.applied && b.applied) o.flags|=SGT_FEATURE_APPLIED;
            if (a.owned || b.owned) o.flags|=SGT_FEATURE_OWNED;
            if (a.foreign || b.foreign) o.flags|=SGT_FEATURE_FOREIGN;
            if (a.conflict || b.conflict) o.flags|=SGT_FEATURE_CONFLICT;
            o.reason=a.guard!=sgt::GUARD_OK ? sgt::PatchReason(a.guard) : b.guard!=sgt::GUARD_OK ? sgt::PatchReason(b.guard) : a.foreign || b.foreign ? "observed foreign patch; never restored by this plugin" : a.applied && b.applied ? "guarded patch applied" : "original engine bytes";
            if (setting==SGT_SETTING_RESTORE_MEMORY) {
                if(patches.RestoreMemoryInstalled()) {
                    if(!patches.RestoreMemoryEnabled())o.flags&=~SGT_FEATURE_APPLIED;
                    o.reason=patches.RestoreMemoryEnabled()?"resident cleanup gate: full cleanup selected":"resident cleanup gate: original cleanup selected";
                } else if(memory_blocked&&!a.foreign&&a.guard==sgt::GUARD_OK) {
                    o.flags&=~SGT_FEATURE_AVAILABLE;
                    o.reason="unavailable: controlled fresh-menu gate installation required";
                }
            }
        } else if (setting==SGT_SETTING_RECONNECT) o=reconnect.Refresh(limit);
        else if (setting>=SGT_SETTING_AMBIENT && setting<=SGT_SETTING_LIGHTMAPS) o=sgt::native::Observe(setting);
        else if (setting==SGT_SETTING_SHADER_RESET) o=sgt::shader_reset::Observe();
        else if (setting==SGT_SETTING_SOUNDSCAPES || setting==SGT_SETTING_CL_SOUNDSCAPES) {
            Host& h=hosts[setting==SGT_SETTING_CL_SOUNDSCAPES ? 0 : 1];
            if (h.active && (h.reg.capabilities & SGT_CAP_SOUNDSCAPE_ADAPTER)) {
                o.flags=SGT_FEATURE_AVAILABLE | (h.soundscape_applied ? SGT_FEATURE_APPLIED : 0);
                o.reason=h.soundscape_applied ? "host reused parsed objects after equal POD key" : "host parser remains authoritative; no retained parse reused";
            }
        } else if (setting==SGT_SETTING_PROFILE) {
            bool supported=profile_adapter_ok;
            ConVar* actual=Legacy(SGT_SETTING_PROFILE);
            if (supported && actual) {
                o.effective_value=actual->GetFloat();
                o.flags=SGT_FEATURE_AVAILABLE | (actual->GetBool() ? SGT_FEATURE_APPLIED : 0);
                o.reason=paused ? "host profiling continues while optimization effects are paused" : "host load instrumentation adapter";
            }
        }
        if (paused && setting!=SGT_SETTING_PROFILE) o.flags|=SGT_FEATURE_PAUSED;
        if(mode.Background()&&setting!=SGT_SETTING_PROFILE) {
            o.flags=(o.flags&~(SGT_FEATURE_APPLIED|SGT_FEATURE_AVAILABLE))|SGT_FEATURE_PAUSED;o.effective_value=0;
            o.reason="menu/background map: optimization effects bypassed; requested setting retained";
        }
        return o;
    }
    void PublishApplied(unsigned setting,bool applied) {
        const char* raw=applied ? "1" : "0";
        ConVar* observed=AppliedVariable(setting);
        if (observed && strcmp(observed->GetString(),raw)) observed->SetValue(raw);
        if (setting==SGT_SETTING_SHADER_RESET) {
            sgt::shader_reset::Stats stats;
            if (sgt::shader_reset::GetStats(stats)) {
                char value[32];
#ifdef _WIN32
                sprintf_s(value,sizeof(value),"%I64u",stats.completed);
#else
                snprintf(value,sizeof(value),"%llu",static_cast<unsigned long long>(stats.completed));
#endif
                if (strcmp(cv_shader_reset_calls.GetString(),value)) cv_shader_reset_calls.SetValue(value);
            }
        }
        if (setting==SGT_SETTING_AMBIENT || setting==SGT_SETTING_DRAW || setting==SGT_SETTING_LIGHTMAPS) {
            sgt::native::Stats stats;
            if (sgt::native::GetStats(stats)) {
                ConVar* count=setting==SGT_SETTING_AMBIENT ? &cv_ambient_reused : setting==SGT_SETTING_DRAW ? &cv_draw_changes : &cv_lightmaps_reused;
                const unsigned long long actual=setting==SGT_SETTING_AMBIENT ? stats.ambient_reused : setting==SGT_SETTING_DRAW ? stats.draw_changes : stats.lightmap_reused;
                char value[32];
#ifdef _WIN32
                sprintf_s(value,sizeof(value),"%I64u",actual);
#else
                snprintf(value,sizeof(value),"%llu",actual);
#endif
                if (strcmp(count->GetString(),value)) count->SetValue(value);
            }
        }
        if (setting!=SGT_SETTING_MATERIALS) return;
        for (int h=0;h<2;++h) if (hosts[h].active && hosts[h].applied[setting] && strcmp(hosts[h].applied[setting]->GetString(),raw)) hosts[h].applied[setting]->SetValue(raw);
    }
    void MirrorRequested(unsigned setting,const char* raw) {
        if (strcmp(canonicals[setting]->GetString(),raw)) canonicals[setting]->SetValue(raw);
        for (int h=0;h<2;++h) if (hosts[h].active && hosts[h].requested[setting] && strcmp(hosts[h].requested[setting]->GetString(),raw)) hosts[h].requested[setting]->SetValue(raw);
    }
    void PublishState(const SGT_FeatureState& state) {
        for (int h=0;h<2;++h) if (hosts[h].active && hosts[h].reg.callbacks.OnFeatureState) hosts[h].reg.callbacks.OnFeatureState(hosts[h].reg.user,&state);
    }
    int Refresh() {
        if (!owner) return SGT_ERROR_STATE;
        if (!Owner()) return SGT_ERROR_THREAD;
        if (!ready) return SGT_ERROR_STATE;
        patches.Refresh(); config.Refresh(*this); return SGT_OK;
    }
    void Changed(unsigned setting,ConVar* source) {
        if (!Usable() || loading || config.mirroring() || dispatching) return;
        const std::string raw=source->GetString(); config.Request(setting,raw.c_str(),source->GetBool(),*this);
    }
    int LegacyChanged(unsigned role,unsigned setting) {
        if (!Owner()) return SGT_ERROR_THREAD;
        const int n=HostIndex(role);
        if (n<0 || setting>=SGT_SETTING_COUNT || !hosts[n].active || !hosts[n].requested[setting]) return SGT_ERROR_ARGUMENT;
        if (loading || config.mirroring() || dispatching) return SGT_OK;
        if (!Usable()) return SGT_ERROR_STATE;
        Changed(setting,hosts[n].requested[setting]); return SGT_OK;
    }
    int Event(const SGT_HostEvent* event) {
        if (!Owner()) return SGT_ERROR_THREAD;
        if (!event || event->size<sizeof(*event) || event->version!=SGT_API_VERSION) return SGT_ERROR_VERSION;
        const int n=HostIndex(event->role); if (!Usable() || n<0 || !hosts[n].active) return SGT_ERROR_STATE;
        sgt::trace_adapter::HostEvent(event);
        if(event->role==SGT_HOST_CLIENT&&event->phase==SGT_PHASE_CLIENT_COMMAND&&event->context) {
            BeforeCommand(*static_cast<const CCommand*>(event->context));return SGT_OK;
        }
        if (event->role==SGT_HOST_CLIENT && event->phase==SGT_PHASE_CLIENT_FRAME_START) {
            IVEngineClient* client=static_cast<IVEngineClient*>(hosts[0].reg.engine_client);
            const bool was=mode.Background();
            if(client&&client->IsInGame())mode.Observe(client->IsLevelMainMenuBackground());
            if(was!=mode.Background())ModeChanged();
            sgt::trace_adapter::Pump();
            // The default-disabled repair adds no material or patch polling
            // to ordinary frames. Refresh full evidence at its existing gates.
            if (!mode.Background()&&config.wanted(SGT_SETTING_SHADER_RESET)) {
                patches.Refresh();
                sgt::shader_reset::FrameStart(patches.state(sgt::PATCH_MATERIALS).applied && !paused);
                const std::string raw=config.raw(SGT_SETTING_SHADER_RESET);
                config.Request(SGT_SETTING_SHADER_RESET,raw.c_str(),true,*this);
            }
            return SGT_OK;
        }
        if(event->role==SGT_HOST_SERVER&&event->phase==SGT_PHASE_LEVEL_INIT&&event->context) {
            const bool background=*static_cast<const bool*>(event->context);
            const bool previous=mode.Background();mode.Activated(background);
            if(previous!=background)ModeChanged();
        }
        if (event->phase==SGT_PHASE_LEVEL_INIT) { level_seen=true; memory_blocked=true; }
        if (event->phase==SGT_PHASE_LEVEL_INIT && event->role==SGT_HOST_SERVER && !paused&&!mode.Background()) reconnect.LevelInit(event->dedicated!=0,event->max_clients,limit);
        if (event->role==SGT_HOST_SERVER && event->phase==SGT_PHASE_LEVEL_INIT) {
#ifdef _WIN32
            strncpy_s(level_map,sizeof(level_map),event->map_name?event->map_name:"",_TRUNCATE);
#else
            sgt::posix::CopyTrunc(level_map,sizeof(level_map),event->map_name?event->map_name:"");
#endif
            sgt::native::Background(mode.Background());sgt::native::LevelInit(event->map_name);
        }
        if (event->role==SGT_HOST_SERVER && event->phase==SGT_PHASE_LEVEL_SHUTDOWN) sgt::native::LevelShutdown();
        if (event->role==SGT_HOST_CLIENT && event->phase==SGT_PHASE_LEVEL_INIT) sgt::shader_reset::LevelInit(event->map_name);
        if (event->role==SGT_HOST_CLIENT && event->phase==SGT_PHASE_LEVEL_SHUTDOWN) sgt::shader_reset::LevelShutdown();
        if (event->phase==SGT_PHASE_SOUNDSCAPE_FLUSH) { soundscapes.Forget(event->role); hosts[n].soundscape_applied=false; }
        if (event->phase==SGT_PHASE_LEVEL_SHUTDOWN) hosts[n].soundscape_applied=false;
        return Refresh();
    }
    int Keep(unsigned role,const SGT_SoundscapeKey* key) {
        if (!Owner()) return SGT_ERROR_THREAD;
        const int n=HostIndex(role); if (!key || n<0) return SGT_ERROR_ARGUMENT;
        if (!Usable() || !(hosts[n].reg.capabilities & SGT_CAP_SOUNDSCAPE_ADAPTER)) return SGT_ERROR_UNAVAILABLE;
        const bool keep=soundscapes.Keep(role,*key,!paused&&!mode.Background() && config.wanted(role==SGT_HOST_CLIENT ? SGT_SETTING_CL_SOUNDSCAPES : SGT_SETTING_SOUNDSCAPES));
        hosts[n].soundscape_applied=keep; return keep ? 1 : 0;
    }
    int Remember(unsigned role,const SGT_SoundscapeKey* key) {
        if (!Owner()) return SGT_ERROR_THREAD;
        const int n=HostIndex(role); if (!key || n<0) return SGT_ERROR_ARGUMENT;
        if (!Usable() || !(hosts[n].reg.capabilities & SGT_CAP_SOUNDSCAPE_ADAPTER)) return SGT_ERROR_UNAVAILABLE;
        return soundscapes.Remember(role,*key) ? SGT_OK : SGT_ERROR_ARGUMENT;
    }
    int Forget(unsigned role) {
        if (!Owner()) return SGT_ERROR_THREAD; const int n=HostIndex(role);
        if (!Usable() || n<0 || !hosts[n].active) return SGT_ERROR_STATE;
        soundscapes.Forget(role); hosts[n].soundscape_applied=false; return SGT_OK;
    }
    void Status() {
        if (Refresh()!=SGT_OK) return;
        Msg("sourceoptimizetool scope: background=%d (requested flags are retained)\n",mode.Background());
        const sgt::memory_gate::Stats gate=patches.RestoreMemoryStats();
        Msg("sourceoptimizetool restore-memory: resident=%u enabled=%u original_calls=%u optimized_calls=%u\n",patches.RestoreMemoryInstalled()?1u:0u,patches.RestoreMemoryEnabled()?1u:0u,gate.original_calls,gate.optimized_calls);
        for (unsigned i=0;i<SGT_SETTING_COUNT;++i) { const SGT_FeatureState& s=config.state(i);
            Msg("  %s requested=\"%s\" available=%u applied=%u owned=%u foreign=%u conflict=%u: %s\n",sgt::CanonicalName(i),config.raw(i).c_str(),!!(s.flags & SGT_FEATURE_AVAILABLE),!!(s.flags & SGT_FEATURE_APPLIED),!!(s.flags & SGT_FEATURE_OWNED),!!(s.flags & SGT_FEATURE_FOREIGN),!!(s.flags & SGT_FEATURE_CONFLICT),s.reason);
        }
        // The typed repair and its real ConVar remain client-owned on unload.
        ConVar* viewmodel=g_pCVar?g_pCVar->FindVar("gh_optimize_viewmodel_restore"):NULL;
        Msg("sourceoptimizetool viewmodel: available=%u restore_fix=%d owner=client.dll\n",viewmodel?1u:0u,viewmodel?viewmodel->GetInt():0);
        sgt::native::Stats s;
#ifdef _WIN32
        if (sgt::native::GetStats(s)) Msg("sourceoptimizetool native: ambient calls=%I64u reused=%I64u wrong=%I64u entries=%u; lightmaps calls=%I64u reused=%I64u wrong=%I64u entries=%u bytes=%u; draw attempts=%I64u changes=%I64u ticks=%d->%d\n",
            s.ambient_calls,s.ambient_reused,s.ambient_wrong,s.ambient_entries,
            s.lightmap_calls,s.lightmap_reused,s.lightmap_wrong,s.lightmap_entries,s.lightmap_bytes,
            s.draw_attempts,s.draw_changes,s.last_draw_before,s.last_draw_after);
        if (sgt::native::GetStats(s)) Msg("sourceoptimizetool ambient-fp: rejected=%I64u verified=%u mxcsr=%x->%x control=%x->%x status=%x->%x material=%u renderer=%u\n",
            s.ambient_fp_rejected,s.ambient_verified,s.ambient_pre_mxcsr,s.ambient_post_mxcsr,
            s.ambient_pre_control,s.ambient_post_control,s.ambient_pre_status,s.ambient_post_status,
            s.ambient_material_generation,s.ambient_renderer_generation);
        if (sgt::native::GetStats(s)) Msg("sourceoptimizetool ambient-inputs: average=%I64u styles=%I64u config=%I64u directions=%I64u cvars=%u\n",
            s.ambient_average_changes,s.ambient_style_changes,s.ambient_config_changes,s.ambient_direction_changes,s.ambient_cvar_changes);
        sgt::shader_reset::Stats r;
        if (sgt::shader_reset::GetStats(r)) Msg("sourceoptimizetool shader-reset: enabled=%u frames=%I64u generation=%I64u attempts=%I64u completed=%I64u failures=%I64u material_mode=%d device=%u: %s\n",
            r.enabled?1u:0u,r.frame_starts,r.resize_generations,r.attempts,r.completed,r.failures,r.material_thread_mode,r.device_available?1u:0u,r.reason);
        if (sgt::shader_reset::GetStats(r)) Msg("sourceoptimizetool shader-boundary: known=%u in_frame=%u inside=%I64u outside=%I64u guard_failures=%I64u backbuffer=%dx%d config=%dx%d: %s\n",
            r.frame_state_known?1u:0u,r.in_frame?1u:0u,r.frame_inside,r.frame_outside,r.boundary_guard_failures,
            r.width,r.height,r.config_width,r.config_height,r.boundary_reason);
#else
        if (sgt::native::GetStats(s)) Msg("sourceoptimizetool native: ambient calls=%llu reused=%llu wrong=%llu entries=%u; lightmaps calls=%llu reused=%llu wrong=%llu entries=%u bytes=%u; draw attempts=%llu changes=%llu ticks=%d->%d\n",
            (unsigned long long)s.ambient_calls,(unsigned long long)s.ambient_reused,(unsigned long long)s.ambient_wrong,s.ambient_entries,
            (unsigned long long)s.lightmap_calls,(unsigned long long)s.lightmap_reused,(unsigned long long)s.lightmap_wrong,s.lightmap_entries,s.lightmap_bytes,
            (unsigned long long)s.draw_attempts,(unsigned long long)s.draw_changes,s.last_draw_before,s.last_draw_after);
        if (sgt::native::GetStats(s)) Msg("sourceoptimizetool ambient-fp: rejected=%llu verified=%u mxcsr=%x->%x control=%x->%x status=%x->%x material=%u renderer=%u\n",
            (unsigned long long)s.ambient_fp_rejected,s.ambient_verified,s.ambient_pre_mxcsr,s.ambient_post_mxcsr,
            s.ambient_pre_control,s.ambient_post_control,s.ambient_pre_status,s.ambient_post_status,
            s.ambient_material_generation,s.ambient_renderer_generation);
        if (sgt::native::GetStats(s)) Msg("sourceoptimizetool ambient-inputs: average=%llu styles=%llu config=%llu directions=%llu cvars=%u\n",
            (unsigned long long)s.ambient_average_changes,(unsigned long long)s.ambient_style_changes,(unsigned long long)s.ambient_config_changes,(unsigned long long)s.ambient_direction_changes,s.ambient_cvar_changes);
        sgt::shader_reset::Stats r;
        if (sgt::shader_reset::GetStats(r)) Msg("sourceoptimizetool shader-reset: enabled=%u frames=%llu generation=%llu attempts=%llu completed=%llu failures=%llu material_mode=%d device=%u: %s\n",
            r.enabled?1u:0u,(unsigned long long)r.frame_starts,(unsigned long long)r.resize_generations,(unsigned long long)r.attempts,(unsigned long long)r.completed,(unsigned long long)r.failures,r.material_thread_mode,r.device_available?1u:0u,r.reason);
        if (sgt::shader_reset::GetStats(r)) Msg("sourceoptimizetool shader-boundary: known=%u in_frame=%u inside=%llu outside=%llu guard_failures=%llu backbuffer=%dx%d config=%dx%d: %s\n",
            r.frame_state_known?1u:0u,r.in_frame?1u:0u,(unsigned long long)r.frame_inside,(unsigned long long)r.frame_outside,(unsigned long long)r.boundary_guard_failures,
            r.width,r.height,r.config_width,r.config_height,r.boundary_reason);
#endif
    }
    static const SGT_API* Api();
};
static Runtime instance;
static uint32_t SGT_CALL OwnerThread() { return instance.owner; }
static int32_t SGT_CALL RegisterHost(const SGT_HostRegistration* h) { return instance.Register(h); }
static int32_t SGT_CALL UnregisterHost(uint32_t role,void* user) { return instance.Unregister(role,user); }
static int32_t SGT_CALL GetFeature(uint32_t setting,SGT_FeatureState* state) {
    if (!instance.Owner()) return SGT_ERROR_THREAD;
    if (!state || state->size<sizeof(*state) || state->version!=SGT_API_VERSION || setting>=SGT_SETTING_COUNT) return SGT_ERROR_ARGUMENT;
    if (!instance.ready) return SGT_ERROR_STATE;
    *state=instance.config.state(setting); return SGT_OK;
}
static int32_t SGT_CALL LegacyChanged(uint32_t role,uint32_t setting) { return instance.LegacyChanged(role,setting); }
static int32_t SGT_CALL HostEvent(const SGT_HostEvent* event) { return instance.Event(event); }
static int32_t SGT_CALL SoundscapeKeep(uint32_t role,const SGT_SoundscapeKey* key) { return instance.Keep(role,key); }
static int32_t SGT_CALL SoundscapeRemember(uint32_t role,const SGT_SoundscapeKey* key) { return instance.Remember(role,key); }
static int32_t SGT_CALL SoundscapeForget(uint32_t role) { return instance.Forget(role); }
static int32_t SGT_CALL Refresh() { return instance.Refresh(); }
static const SGT_API api={sizeof(SGT_API),SGT_API_VERSION,OwnerThread,RegisterHost,UnregisterHost,GetFeature,LegacyChanged,HostEvent,SoundscapeKeep,SoundscapeRemember,SoundscapeForget,Refresh};
const SGT_API* Runtime::Api() { return &api; }
static void CanonicalChanged(IConVar* var,const char*,float) {
    for (unsigned i=0;i<SGT_SETTING_COUNT;++i) if (var==canonicals[i]) { instance.Changed(i,canonicals[i]); return; }
}
static void AppliedChanged(IConVar*,const char*,float) { if (instance.Usable() && !instance.config.mirroring()) instance.Refresh(); }
static void GlobalChanged(IConVar* var,const char*,float) {
    if (!instance.Usable() || instance.loading || instance.config.mirroring()) return;
    if (var==instance.limit.limit && !instance.limit.internal) instance.reconnect.ObserveExternal(instance.limit.Value());
    for (int h=0;h<2;++h) if (instance.hosts[h].active && var==instance.hosts[h].applied[SGT_SETTING_MATERIALS]) { instance.Refresh(); return; }
}
#ifdef SGT_DEVELOPER_DIAGNOSTICS
static void StatusCommand(const CCommand&) { instance.Status(); }
#endif
static void ResetCommand(const CCommand&) { if (instance.Usable()) instance.config.Reset(instance); }
static void AllCommand(const CCommand& command) {
    if(!instance.Usable())return;
    if(command.ArgC()!=2 || (strcmp(command[1],"0")&&strcmp(command[1],"1"))) {
        Msg("Usage: gh_optimize_all 0 (save/disable) or 1 (restore saved requests); saved=%u\n",instance.saved_profile?1u:0u);return;
    }
    ConVar* viewmodel=g_pCVar?g_pCVar->FindVar("gh_optimize_viewmodel_restore"):NULL;
    if(command[1][0]=='0') {
        if(!instance.saved_profile) {
            for(unsigned i=0;i<SGT_SETTING_COUNT;++i)if(i!=SGT_SETTING_PROFILE)instance.saved_values[i]=instance.config.raw(i);
            instance.saved_viewmodel_present=viewmodel!=NULL;
            instance.saved_viewmodel=viewmodel?viewmodel->GetString():"";instance.saved_profile=true;
        }
        for(unsigned i=0;i<SGT_SETTING_COUNT;++i)if(i!=SGT_SETTING_PROFILE)canonicals[i]->SetValue("0");
        if(viewmodel)viewmodel->SetValue("0");
        instance.Refresh();
        unsigned remaining=0;
        for(unsigned i=0;i<SGT_SETTING_COUNT;++i)if(i!=SGT_SETTING_PROFILE&&(instance.config.state(i).flags&(SGT_FEATURE_APPLIED|SGT_FEATURE_FOREIGN|SGT_FEATURE_CONFLICT)))++remaining;
        if(remaining)Warning("sourceoptimizetool: requests are zero; %u effect(s) remain foreign/conflicted; inspect the diagnostic report.\n",remaining);
        else Msg("sourceoptimizetool: optimization requests disabled live; previous profile saved.\n");
    } else {
        if(!instance.saved_profile){Msg("sourceoptimizetool: no suspended profile; current requests retained.\n");return;}
        for(unsigned i=0;i<SGT_SETTING_COUNT;++i)if(i!=SGT_SETTING_PROFILE)canonicals[i]->SetValue(instance.saved_values[i].c_str());
        if(viewmodel&&instance.saved_viewmodel_present)viewmodel->SetValue(instance.saved_viewmodel.c_str());
        instance.saved_profile=false;instance.Refresh();
        Msg("sourceoptimizetool: saved optimization requests restored live.\n");
    }
}
class Plugin : public IServerPluginCallbacks {
public:
    bool Load(CreateInterfaceFn engine,CreateInterfaceFn game) { return instance.Load(engine,game,&api); }
    void Unload() { instance.Stop(false); }
    void Pause() { instance.SetPaused(true); }
    void UnPause() { instance.SetPaused(false); }
    const char* GetPluginDescription() { return "Source Ghosting Tool ABI 1 (cooperative host required)"; }
    void LevelInit(const char*) { instance.level_seen=true; instance.memory_blocked=true; /* Reliable mode comes from the host's earlier callback. */ }
    void ServerActivate(edict_t*,int,int max_clients) {
        if (!instance.Usable()) return;
        CGlobalVars* globals=instance.player_info ? instance.player_info->GetGlobalVars() : NULL;
        instance.Activate(globals && globals->eLoadType==MapLoad_LoadGame,
            globals ? globals->eLoadType==MapLoad_Background : instance.mode.Background(),max_clients);
    }
    void GameFrame(bool simulating) { if (instance.Usable()) sgt::native::GameFrame(simulating); }
    void LevelShutdown() { if (instance.Usable()) instance.Refresh(); }
    void ClientActive(edict_t*) {}
    void ClientDisconnect(edict_t*) {}
    void ClientPutInServer(edict_t*,const char*) {}
    void SetCommandClient(int) {}
    void ClientSettingsChanged(edict_t*) {}
    PLUGIN_RESULT ClientConnect(bool*,edict_t*,const char*,const char*,char*,int) { return PLUGIN_CONTINUE; }
    PLUGIN_RESULT ClientCommand(edict_t*,const CCommand&) { return PLUGIN_CONTINUE; }
    PLUGIN_RESULT NetworkIDValidated(const char*,const char*) { return PLUGIN_CONTINUE; }
    void OnQueryCvarValueFinished(QueryCvarCookie_t,edict_t*,EQueryCvarValueStatus,const char*,const char*) {}
    void OnEdictAllocated(edict_t*) {}
    void OnEdictFreed(const edict_t*) {}
};
static Plugin plugin;
// Source's failed-plugin cleanup still invokes Unload. A later factory query
// must receive a separate refusal object, so that cleanup cannot stop the live
// singleton owner. No second registration or native hooks are made.
class RejectedPlugin : public Plugin {
public:
    bool Load(CreateInterfaceFn,CreateInterfaceFn) { Msg("sourceoptimizetool: duplicate plugin load refused; existing owner retained\n"); return false; }
    void Unload() {}
};
static RejectedPlugin rejected_plugin;
}
extern "C" SGT_EXPORT const SGT_API* SGT_CALL SGT_GetAPI(uint32_t version) { return version==SGT_API_VERSION ? &api : NULL; }
extern "C" SGT_EXPORT void* CreateInterface(const char* name,int* result) {
    BootstrapTrace(name ? name : "NULL interface query");
    void* found=NULL;
    if (name && !strcmp(name,INTERFACEVERSION_ISERVERPLUGINCALLBACKS)) found=instance.attempted?static_cast<Plugin*>(&rejected_plugin):&plugin;
    else if (name && !strcmp(name,SGT_API_INTERFACE)) found=const_cast<SGT_API*>(&api);
    else if (name && !strcmp(name,SGT_TRACE_INTERFACE)) found=const_cast<SGT_TraceAPI*>(sgt::trace_adapter::Query());
    if (result) *result=found ? IFACE_OK : IFACE_FAILED;
    return found;
}
/* CRT static construction only; engine work is exclusively in plugin Load. */
