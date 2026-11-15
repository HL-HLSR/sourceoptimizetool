/* Real DLL/SDK ABI fixture. Does not load an engine or start a game. Each
 * scenario runs in a fresh process because plugin reload is intentionally
 * rejected. Host-owned real SDK ConVars use an in-memory ICvar registry. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "engine/iserverplugin.h"
#include "icvar.h"
#include "tier1/convar.h"
#include "../include/sgt_api.h"
#include "../include/gh_demo_bridge.h"
#include <map>
#include <string>
#include <vector>
#include <stdarg.h>
#include <stdio.h>
static int checks,failures;
static void Check(bool ok,const char* text,int line) { ++checks; if (!ok) { ++failures; printf("FAIL line %d: %s\n",line,text); } }
#define CHECK(x) Check(!!(x),#x,__LINE__)
class Registry : public ICvar {
public:
    std::map<std::string,ConCommandBase*> vars;
    std::vector<FnChangeCallback_t> observers;
    std::map<std::string,std::string> startup;
    std::vector<std::string> messages;
    bool Connect(CreateInterfaceFn) { return true; } void Disconnect() {}
    void* QueryInterface(const char*) { return NULL; } InitReturnVal_t Init() { return INIT_OK; } void Shutdown() {}
    CVarDLLIdentifier_t AllocateDLLIdentifier() { return 1; }
    void RegisterConCommand(ConCommandBase* v) { vars[v->GetName()]=v; }
    void UnregisterConCommand(ConCommandBase* v) { std::map<std::string,ConCommandBase*>::iterator i=vars.find(v->GetName()); if (i!=vars.end() && i->second==v) vars.erase(i); }
    void UnregisterConCommands(CVarDLLIdentifier_t id) {
        for (std::map<std::string,ConCommandBase*>::iterator i=vars.begin();i!=vars.end();) {
            if (i->second->GetDLLIdentifier()==id) vars.erase(i++); else ++i;
        }
    }
    const char* GetCommandLineValue(const char* name) { std::map<std::string,std::string>::iterator i=startup.find(name); return i==startup.end() ? NULL : i->second.c_str(); }
    ConCommandBase* FindCommandBase(const char* name) { std::map<std::string,ConCommandBase*>::iterator i=vars.find(name); return i==vars.end() ? NULL : i->second; }
    const ConCommandBase* FindCommandBase(const char* name) const { return const_cast<Registry*>(this)->FindCommandBase(name); }
    ConVar* FindVar(const char* name) { ConCommandBase* v=FindCommandBase(name); return v && !v->IsCommand() ? static_cast<ConVar*>(v) : NULL; }
    const ConVar* FindVar(const char* name) const { return const_cast<Registry*>(this)->FindVar(name); }
    ConCommand* FindCommand(const char* name) { ConCommandBase* v=FindCommandBase(name); return v && v->IsCommand() ? static_cast<ConCommand*>(v) : NULL; }
    const ConCommand* FindCommand(const char* name) const { return const_cast<Registry*>(this)->FindCommand(name); }
    ConCommandBase* GetCommands() { return NULL; } const ConCommandBase* GetCommands() const { return NULL; }
    void InstallGlobalChangeCallback(FnChangeCallback_t f) { observers.push_back(f); }
    void RemoveGlobalChangeCallback(FnChangeCallback_t f) { for (unsigned i=0;i<observers.size();++i) if (observers[i]==f) { observers.erase(observers.begin()+i); break; } }
    void CallGlobalChangeCallbacks(ConVar* var,const char* old,float value) { for (unsigned i=0;i<observers.size();++i) observers[i](var,old,value); }
    void InstallConsoleDisplayFunc(IConsoleDisplayFunc*) {} void RemoveConsoleDisplayFunc(IConsoleDisplayFunc*) {}
    void ConsoleColorPrintf(const Color&,const char*,...) const {} void ConsoleDPrintf(const char*,...) const {}
    void ConsolePrintf(const char* text,...) const { va_list v; va_start(v,text); vprintf(text,v); va_end(v); }
    void RevertFlaggedConVars(int) {} void InstallCVarQuery(ICvarQuery*) {}
    bool IsMaterialThreadSetAllowed() const { return true; }
    void QueueMaterialThreadSetValue(ConVar*,const char*) {} void QueueMaterialThreadSetValue(ConVar*,int) {} void QueueMaterialThreadSetValue(ConVar*,float) {}
    bool HasQueuedMaterialThreadConVarSets() const { return false; } int ProcessQueuedMaterialThreadConVarSets() { return 0; }
protected:
    ICVarIteratorInternal* FactoryInternalIterator() { return NULL; }
};
static Registry registry;
static const SGT_API* provider;
static unsigned attached,detached,states,profile_level;
static bool allow_owners=true,wrong_proxy=false;
static void Changed(IConVar* var,const char*,float) {
    if (!provider) return;
    static const char* names[]={"_gh_optimize_load_request","gh_fast_load_materials","gh_fast_reconnect","gh_fast_load_soundscapes","gh_fast_load_cl_soundscapes"};
    for (unsigned i=0;i<5;++i) if (!strcmp(var->GetName(),names[i])) provider->LegacyChanged(i==4 ? SGT_HOST_CLIENT : SGT_HOST_SERVER,i);
    if (!strcmp(var->GetName(),"gh_load_profile")) provider->LegacyChanged(SGT_HOST_SERVER,SGT_SETTING_PROFILE);
    if (!strcmp(var->GetName(),"_gh_fast_load_materials_applied")) provider->Refresh();
}
static void SGT_CALL State(void*,const SGT_FeatureState*) { ++states; }
static void SGT_CALL Detached(void*) { ++detached; provider=NULL; }
static int32_t SGT_CALL Feature(void*,uint32_t setting,uint32_t level) { if (setting!=SGT_SETTING_PROFILE) return SGT_ERROR_UNAVAILABLE; profile_level=level; registry.FindVar("gh_load_profile")->SetValue(static_cast<int>(level)); return SGT_OK; }
static int32_t SGT_CALL Attach(const SGT_API* api) {
    provider=api; ++attached;
    SGT_LegacyProxy proxies[6]; memset(proxies,0,sizeof(proxies));
    for (unsigned role=SGT_HOST_CLIENT;role<=SGT_HOST_SERVER;++role) {
        unsigned count=0;
        for (unsigned setting=0;setting<SGT_SETTING_COUNT;++setting) {
            if ((role==SGT_HOST_CLIENT && setting!=SGT_SETTING_CL_SOUNDSCAPES && setting!=SGT_SETTING_PROFILE) || (role==SGT_HOST_SERVER && setting>SGT_SETTING_SOUNDSCAPES && setting!=SGT_SETTING_PROFILE)) continue;
            static const char* names[]={"_gh_optimize_load_request","gh_fast_load_materials","gh_fast_reconnect","gh_fast_load_soundscapes","gh_fast_load_cl_soundscapes","","","","","gh_load_profile"};
            SGT_LegacyProxy& p=proxies[count++]; p.size=sizeof(p); p.setting=setting; p.requested=registry.FindVar(names[setting]);
            p.applied=setting==SGT_SETTING_MATERIALS ? registry.FindVar("_gh_fast_load_materials_applied") : NULL;
            if (wrong_proxy && setting==SGT_SETTING_LOAD) p.requested=registry.FindVar("gh_fast_reconnect");
        }
        SGT_HostRegistration h; memset(&h,0,sizeof(h)); h.size=sizeof(h); h.version=SGT_API_VERSION; h.role=role;
        h.flags=allow_owners ? SGT_HOST_INLINE_OWNERS_DISABLED : 0; h.owner_thread_id=api->GetOwnerThreadId(); h.cvar=&registry;
        h.capabilities=SGT_CAP_SOUNDSCAPE_ADAPTER|SGT_CAP_PROFILE_ADAPTER; h.proxies=proxies; h.proxy_count=count;
        h.callbacks.size=sizeof(h.callbacks); h.callbacks.version=SGT_API_VERSION; h.callbacks.OnFeatureState=State; h.callbacks.OnProviderDetached=Detached; h.callbacks.OnFeatureRequest=Feature;
        const int result=api->RegisterHost(&h); if (result!=SGT_OK) return result;
    }
    return SGT_OK;
}
static void SGT_CALL Detach(const SGT_API*) { provider=NULL; }
static SGT_HostBridge bridge={sizeof(bridge),SGT_API_VERSION,Attach,Detach};
static void* EngineFactory(const char* name,int*) { return !strcmp(name,CVAR_INTERFACE_VERSION) ? &registry : NULL; }
static void* GameFactory(const char* name,int*) { return !strcmp(name,SGT_HOST_BRIDGE_INTERFACE) ? &bridge : NULL; }
static DWORD WINAPI OffThread(void* p) { return static_cast<DWORD>(static_cast<const SGT_API*>(p)->Refresh()); }
static uint32_t SGT_CALL DemoMain(void*) { return 1; }
static double SGT_CALL DemoNow(void*) { return 1.0; }
static int32_t SGT_CALL DemoSnapshot(void*,SGT_DemoSnapshot* s) { memset(s,0,sizeof(*s)); s->size=sizeof(*s); s->clock_valid=1; return 0; }
static int32_t SGT_CALL DemoExists(void*,const char*) { return 0; }
static int32_t SGT_CALL DemoDispatch(void*,uint32_t,const char*) { return SGT_DEMO_UNAVAILABLE; }
static void SGT_CALL DemoQueue(void*,const char*) {}
static int32_t SGT_CALL DemoCvar(void*,const char*,char*,uint32_t) { return 0; }
static void SGT_CALL DemoRandom(void*,unsigned char* p,uint32_t n) { memset(p,0,n); }
static void SGT_CALL DemoDetached(void* p) { ++*static_cast<unsigned*>(p); }
int main(int argc,char** argv) {
    if (argc<3) { printf("usage: plugin_contract_tests <dll> <success|owners|proxy|collision>\n"); return 2; }
    ConVar load("_gh_optimize_load_request","1",FCVAR_ARCHIVE,"",Changed),materials("gh_fast_load_materials","1",FCVAR_ARCHIVE,"",Changed),
        reconnect("gh_fast_reconnect","1",FCVAR_ARCHIVE,"",Changed),sound("gh_fast_load_soundscapes","1",FCVAR_ARCHIVE,"",Changed),
        client_sound("gh_fast_load_cl_soundscapes","1",FCVAR_ARCHIVE,"",Changed),profile("gh_load_profile","0",0,"",Changed),
        applied("_gh_fast_load_materials_applied","1",FCVAR_DONTRECORD,"",Changed),limit("sv_max_connects_sec","19.9995",0,""),
        collision("gh_optimize_load","0",0,""),viewmodel("gh_optimize_viewmodel_restore","",FCVAR_DONTRECORD,"");
    ConVar* hostvars[]={&load,&materials,&reconnect,&sound,&client_sound,&profile,&applied,&limit,&viewmodel};
    g_pCVar=&registry; for (unsigned i=0;i<sizeof(hostvars)/sizeof(hostvars[0]);++i) registry.RegisterConCommand(hostvars[i]);
    load.SetValue("0"); materials.SetValue("0"); /* archived pre-injection state */
    allow_owners=strcmp(argv[2],"owners")!=0; wrong_proxy=strcmp(argv[2],"proxy")==0;
    if (!strcmp(argv[2],"collision")) registry.RegisterConCommand(&collision);
    HMODULE dll=LoadLibraryA(argv[1]); CHECK(dll!=NULL); if (!dll) { printf("LoadLibrary error=%lu\n",GetLastError()); return 1; }
    CreateInterfaceFn factory=reinterpret_cast<CreateInterfaceFn>(GetProcAddress(dll,"CreateInterface"));
    SGT_GetAPIFn get=reinterpret_cast<SGT_GetAPIFn>(GetProcAddress(dll,"SGT_GetAPI")); CHECK(factory && get);
    int code=0; CHECK(factory("unsupported",&code)==NULL && code==IFACE_FAILED); CHECK(get(99)==NULL);
    const SGT_API* api=get(SGT_API_VERSION); CHECK(api && api->size==sizeof(*api)); CHECK(api->GetOwnerThreadId()==0);
    IServerPluginCallbacks* plugin=static_cast<IServerPluginCallbacks*>(factory(INTERFACEVERSION_ISERVERPLUGINCALLBACKS,&code)); CHECK(plugin && code==IFACE_OK);
    const bool busy=!strcmp(argv[2],"busy");
    const bool success=!strcmp(argv[2],"success") || busy; CHECK(plugin->Load(EngineFactory,GameFactory)==success);
    if (success) {
        CHECK(registry.FindCommandBase("gh_optimize_status")==NULL);
        CHECK(registry.FindCommandBase("gh_optimize_load_status")==NULL);
        CHECK(registry.FindCommandBase("gh_optimize_trace_status")==NULL);
        CHECK(api->GetOwnerThreadId()==GetCurrentThreadId()); CHECK(attached==1); CHECK(registry.observers.size()==1);
        // Engine failure cleanup calls Unload even after a failed duplicate
        // Load. Its queried callback object must not revoke the first owner.
        IServerPluginCallbacks* duplicate=static_cast<IServerPluginCallbacks*>(factory(INTERFACEVERSION_ISERVERPLUGINCALLBACKS,&code));
        CHECK(duplicate && duplicate!=plugin);
        CHECK(duplicate && !duplicate->Load(EngineFactory,GameFactory));
        if (duplicate) duplicate->Unload();
        CHECK(registry.FindVar("gh_optimize_load") && detached==0 && registry.observers.size()==1);
        CHECK(attached==1);
        if (!registry.FindVar("gh_optimize_load")) { printf("duplicate cleanup revoked live owner\n"); return 1; }
        CHECK(!strcmp(registry.FindVar("gh_optimize_load")->GetString(),"0")); CHECK(!strcmp(load.GetDefault(),"1"));
        CHECK(!strcmp(registry.FindVar("gh_optimize_materials")->GetDefault(),"1")); CHECK(!strcmp(applied.GetDefault(),"1")); CHECK(!applied.GetBool());
        registry.FindVar("gh_optimize_load")->SetValue("2.5"); CHECK(!strcmp(load.GetString(),"2.5"));
        load.SetValue("0"); CHECK(!strcmp(registry.FindVar("gh_optimize_load")->GetString(),"0"));
        registry.FindVar("gh_optimize_profile")->SetValue("2"); CHECK(profile_level==2); CHECK(profile.GetInt()==2);
        profile.SetValue(1); CHECK(profile_level==1); CHECK(registry.FindVar("gh_optimize_profile")->GetInt()==1);
        SGT_FeatureState s; memset(&s,0,sizeof(s)); s.size=sizeof(s); s.version=SGT_API_VERSION;
        CHECK(registry.FindCommandBase("gh_optimize_load_delay")==NULL);
        CHECK(registry.FindCommandBase("gh_optimize_reconnect")==NULL);
        ConVar* renamed=registry.FindVar("gh_optimize_saveloadfreeze");
        CHECK(renamed!=NULL);
        if(renamed) {
            CHECK(!strcmp(renamed->GetDefault(),"1"));
            renamed->SetValue(0);CHECK(!reconnect.GetBool());
            renamed->SetValue(1);CHECK(reconnect.GetBool());
        }
        ConCommand* all=registry.FindCommand("gh_optimize_all");CHECK(all!=NULL);
        if(all) {
            registry.FindVar("gh_optimize_load")->SetValue("2.5");
            profile.SetValue(2);
            CCommand off;off.Tokenize("gh_optimize_all 0");all->Dispatch(off);all->Dispatch(off);
            const char* switches[]={"gh_optimize_load","gh_optimize_materials","gh_optimize_saveloadfreeze",
                "gh_optimize_soundscapes","gh_optimize_cl_soundscapes","gh_optimize_ambient","gh_optimize_draw",
                "gh_optimize_lightmaps","gh_optimize_restore_memory","gh_optimize_shader_reset"};
            for(unsigned i=0;i<sizeof(switches)/sizeof(switches[0]);++i)CHECK(!strcmp(registry.FindVar(switches[i])->GetString(),"0"));
            CHECK(!strcmp(viewmodel.GetString(),"0"));viewmodel.SetValue(1);
            CHECK(profile.GetInt()==2);
            CCommand on;on.Tokenize("gh_optimize_all 1");all->Dispatch(on);
            CHECK(!strcmp(load.GetString(),"2.5"));CHECK(reconnect.GetBool());CHECK(profile.GetInt()==2);
            CHECK(!strcmp(viewmodel.GetString(),""));
            load.SetValue(0);profile.SetValue(1);
        }
        CHECK(api->GetFeature(SGT_SETTING_AMBIENT,&s)==SGT_OK); CHECK(!(s.flags & SGT_FEATURE_AVAILABLE));
        SGT_HostEvent e; memset(&e,0,sizeof(e)); e.size=sizeof(e); e.version=SGT_API_VERSION; e.role=SGT_HOST_SERVER; e.phase=SGT_PHASE_LEVEL_INIT; e.max_clients=1;
        CHECK(api->HostEvent(&e)==SGT_OK); CHECK(limit.GetFloat()==19.9995f); // retain fixture's original value in background/menu scope
        CCommand map; map.Tokenize("map d1_canals_01");
        SGT_HostEvent command=e;command.role=SGT_HOST_CLIENT;command.phase=SGT_PHASE_CLIENT_COMMAND;command.context=&map;
        CHECK(api->HostEvent(&command)==SGT_OK);
        CHECK(limit.GetFloat()==19.9995f); // rejected map cannot enable effects in a background
        bool background=false;e.context=&background; // typed server LevelInit argument, before globals' eLoadType is assigned
        CHECK(api->HostEvent(&e)==SGT_OK); CHECK(limit.GetFloat()==20);
        limit.SetValue(20.0005f); reconnect.SetValue(0); CHECK(limit.GetFloat()==20.0005f);
        HANDLE other=CreateThread(NULL,0,OffThread,const_cast<SGT_API*>(api),0,NULL); CHECK(other!=NULL);
        WaitForSingleObject(other,10000); DWORD result=0; GetExitCodeThread(other,&result); CloseHandle(other); CHECK(static_cast<int32_t>(result)==SGT_ERROR_THREAD);
        wchar_t name[96]; _snwprintf_s(name,96,_TRUNCATE,L"Local\\SourceOptimizeTool.Ready.%lu",GetCurrentProcessId());
        HANDLE event=OpenEventW(SYNCHRONIZE,FALSE,name); CHECK(event && WaitForSingleObject(event,0)==WAIT_OBJECT_0);
        registry.FindVar("gh_optimize_profile")->SetValue(2);
        plugin->Pause();
        CHECK(profile.GetInt()==2); CHECK(registry.FindVar("gh_optimize_profile")->GetInt()==2);
        CHECK(api->GetFeature(SGT_SETTING_PROFILE,&s)==SGT_OK); CHECK(s.flags & SGT_FEATURE_APPLIED);
        CHECK(!(s.flags & SGT_FEATURE_PAUSED));
        registry.FindVar("gh_optimize_profile")->SetValue(1);
        CHECK(profile.GetInt()==1); CHECK(api->GetFeature(SGT_SETTING_PROFILE,&s)==SGT_OK); CHECK(s.flags & SGT_FEATURE_APPLIED);
        plugin->UnPause(); CHECK(profile.GetInt()==1);
        if (busy) {
            SGT_GetDemoApiFn get_demo=reinterpret_cast<SGT_GetDemoApiFn>(GetProcAddress(dll,"SGT_GetDemoApi"));
            SGT_DemoAPI demo; memset(&demo,0,sizeof(demo)); CHECK(get_demo && get_demo(1,sizeof(demo),&demo)==SGT_DEMO_OK);
            unsigned demo_detached=0; SGT_DemoHost host; memset(&host,0,sizeof(host));
            host.size=sizeof(host); host.version=1; host.pointer_bytes=sizeof(void*); host.user=&demo_detached;
            host.IsMain=DemoMain; host.Now=DemoNow; host.Snapshot=DemoSnapshot; host.FileExists=DemoExists; host.Dispatch=DemoDispatch;
            host.QueueRecorded=DemoQueue; host.ReadCvar=DemoCvar; host.RandomBytes=DemoRandom; host.Detached=DemoDetached;
            void* recorder=NULL; CHECK(demo.Attach(&host,&recorder)==SGT_DEMO_OK); CHECK(demo.Begin(recorder,"lease_test")==SGT_DEMO_OK);
            /* A host cannot preserve its callbacks/proxies after returning
             * from shutdown just because a separate demo lease is BUSY. */
            CHECK(api->UnregisterHost(SGT_HOST_SERVER,NULL)==SGT_OK);
            CHECK(detached==2); CHECK(registry.observers.empty());
            const unsigned callbacks_after_detach=states;
            CHECK(api->Refresh()==SGT_ERROR_STATE);
            plugin->LevelShutdown(); CHECK(states==callbacks_after_detach);
            if (demo.ShutdownHost) demo.ShutdownHost(recorder);
            else { demo.End(recorder,1); demo.ReportFinished(recorder); demo.Detach(recorder); }
            CHECK(demo_detached==1);
        }
        plugin->Unload(); CHECK(detached==2); CHECK(registry.observers.empty());
        CHECK(profile.GetInt()==1); // Measurement request survives addon unload.
        if (event) { CHECK(WaitForSingleObject(event,0)==WAIT_TIMEOUT); CloseHandle(event); }
        CHECK(registry.FindVar("_gh_optimize_load_request")==&load); CHECK(!registry.FindVar("gh_optimize_load"));
    } else { CHECK(registry.observers.empty()); CHECK(!registry.FindVar("gh_optimize_materials")); }
    CHECK(!plugin->Load(EngineFactory,GameFactory));
    FreeLibrary(dll); provider=NULL; registry.vars.clear(); g_pCVar=NULL;
    printf("plugin contract %s checks %d, failures %d\n",argv[2],checks,failures); return failures ? 1 : 0;
}
