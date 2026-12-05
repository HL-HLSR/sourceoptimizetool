#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#include <float.h>
#include <xmmintrin.h>
#include <new>
#include <stdio.h>
#include "native_runtime.h"
#include "writable_range.h"
#include "draw_policy.h"
#include "idle_detour.h"
#include "engine_path.h"
#include "ambient_cache.h"
#include "ambient_context_state.h"
#include "native_fp.h"
#include "lightstyle_cache_core.h"
#include "native_safety.h"
#include "read_locked_map.h"
#include "map_binding.h"
#include "numeric_validation_fp.h"
#include "numeric_context_reset.h"
#include "../engine_patches.h"
#include "../loaded_image_guard.h"
#include "../hitch/hitch_profiler.h"
#include "cdll_int.h"
#include "filesystem.h"
#include "icvar.h"
#include "istudiorender.h"
#include "tier1/convar.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/materialsystem_config.h"
#include "materialsystem/imaterialsystemhardwareconfig.h"

namespace sgt { namespace native {
static const unsigned kAmbientRva=0x1b1950,kStyleRva=0xf13d0;
typedef void(__cdecl*AmbientFunction)(const void*,void*);
typedef void(__cdecl*StyleFunction)(void*,bool,bool,int,bool);
static IVEngineClient*client=NULL;static ICvar*cvar=NULL;static IMaterialSystem*materials=NULL;
static IFileSystem*filesystem=NULL;static IStudioRender*studio=NULL;
static IMaterialSystemHardwareConfig*hardware=NULL;
static unsigned char*engine=NULL;static DWORD owner=0;static bool initialized=false,stopped=false,everLevel=false;
static bool requested[SGT_SETTING_COUNT]={},resident=false,callbacks=false;
static bool engineKnown=false,mapKnown=false,drawReady=false,drawChanged=false;
static bool backgroundMode=true;
static RestoreDrawArm drawArm;
static int activationClients=0;static char mapName[64]={};static wchar_t mapPath[MAX_PATH]={};
static const char*engineReason="unavailable: native runtime not initialized";
static const char*ambientReason="disabled: exact ambient cache requested off";
static const char*styleReason="disabled: exact CPU lightmap cache requested off";
static const char*drawReason="disabled: restore draw deadline requested off";
static gh_style::ReadLockedMap lockedMap,lockedEngine;
static gh_style::ReadLockedMap dependencyLocks[16];static wchar_t dependencyPaths[16][MAX_PATH]={};
static MapBindingState mapBinding;
static bool dependenciesKnown=false,numericIdentityPending=true;
static LightingVariant numericVariant=kLightingUnknown;
static const char*mapReason="paused: no catalogued level identity";
static const char*dependencyReason="paused: map dependencies not verified";
static const char*variantReason="paused: active lighting variant not verified";
static const char*worldReason="paused: no bounded world lightdata binding";
static WorldProfileProof worldProof;
static WorldProfileToken provedWorld={};
static uint32_t levelGeneration=0;
static volatile LONG active=0,materialGeneration=1,ambientCvarChanges=0;
static RendererEpochGate rendererState;
static IdleDetour ambientDetour,styleDetour;
static AmbientFunction ambientOriginal=NULL;static StyleFunction styleOriginal=NULL;
static gh_ambient::Cache*ambientCache=NULL;static gh_style::ShadowCache styleCache;
static bool ambientInstalled=false,styleInstalled=false,ambientWrong=false,styleWrong=false;
static ConVar *radiosity=NULL,*samples=NULL,*traces=NULL,*average=NULL;
static ConVar *lightmap=NULL,*lightstyle=NULL,*averageMap=NULL;
static bool powKnown=false;
static unsigned char pow2[1024]={};
typedef AmbientContextSnapshots<sizeof(MaterialSystem_Config_t)> AmbientSnapshots;
static AmbientSnapshots ambientInputs;
static bool redownload=false,worldKnown=false,worldProfileVerified=false,powPending=false;
static unsigned char*lightingBase=NULL,*sourceBase=NULL;static size_t surfaces=0,lightingBytes=0;
static Stats counters={};

static bool Owner(){return owner&&owner==GetCurrentThreadId();}
static bool Readable(const void*p,size_t bytes) {
    if(!p||!bytes)return false;
    uintptr_t at=reinterpret_cast<uintptr_t>(p),end=at+bytes;if(end<at)return false;
    while(at<end){MEMORY_BASIC_INFORMATION m={};
        if(VirtualQuery(reinterpret_cast<const void*>(at),&m,sizeof(m))!=sizeof(m)||m.State!=MEM_COMMIT||
           (m.Protect&(PAGE_GUARD|PAGE_NOACCESS))||!(m.Protect&(PAGE_READONLY|PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)))return false;
        const uintptr_t next=reinterpret_cast<uintptr_t>(m.BaseAddress)+m.RegionSize;
        if(next<=at)return false;at=next;
    }return true;
}
static bool Writable(const void*p,size_t bytes) {
    return WritableRange(p,bytes);
}
static unsigned short X87Status(){unsigned short s=0;__asm{fnstsw s}return s;}
static unsigned X87Control(){return ReadX87Control();}
static bool Masked(unsigned mxcsr,unsigned control){return (mxcsr&0x1f80)==0x1f80&&(control&_MCW_EM)==_MCW_EM;}
static bool SupportedClient(){return client&&client->GetMaxClients()==1&&!client->IsPlayingDemo()&&mapBinding.MatchesClient(client->GetLevelName());}
static bool BaseNumericClient(){return mapKnown&&dependenciesKnown&&SupportedClient();}
static bool NumericClient(){return BaseNumericClient()&&mapBinding.NumericReady();}
static bool Pin(){
    if(resident)return true;HMODULE own=NULL;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,reinterpret_cast<LPCWSTR>(&Pin),&own))return false;
    resident=true;return true;
}
static bool CheckEngine() {
    if(!engineKnown||engine!=reinterpret_cast<unsigned char*>(GetModuleHandleW(L"engine.dll")))return false;
    unsigned mismatch=0;if(!CheckEngineLoadedCode(engine,&mismatch)){engineReason="conflict: engine code outside composed exact manifest";return false;}
    return true;
}
static bool FreshMenu() {
    return Owner()&&!everLevel&&client&&!client->IsConnected()&&!client->IsInGame()&&engineKnown&&
        Readable(engine+0x611978,4)&&!*reinterpret_cast<void**>(engine+0x611978);
}
static void ResetNumeric(bool resetInputs=true) {
    ResetNumericContexts(ambientCache,styleCache,ambientInputs,worldProof,resetInputs);InterlockedIncrement(&materialGeneration);
    redownload=false;worldKnown=false;worldProfileVerified=false;lightingBase=sourceBase=NULL;surfaces=lightingBytes=0;
    powKnown=false;powPending=false;numericVariant=kLightingUnknown;
    memset(&provedWorld,0,sizeof(provedWorld));
}
static void CloseDependencies(){
    for(unsigned i=0;i<16;++i){dependencyLocks[i].Close();dependencyPaths[i][0]=0;}dependenciesKnown=false;
}
static bool ResolveLoose(const char*relative,wchar_t resolved[MAX_PATH]) {
    if(!filesystem||!relative)return false;
    char path[MAX_PATH]={};PathTypeQuery_t kind=PATH_IS_NORMAL;
    return filesystem->RelativePathToFullPath(relative,"GAME",path,sizeof(path),FILTER_NONE,&kind)&&kind==PATH_IS_NORMAL&&
        EnginePathToWide(path,resolved,MAX_PATH);
}
static bool DependencyNamespace(const CatalogEntry&entry) {
    if(!filesystem||!entry.dependenciesSupported||entry.dependencyCount>16){dependencyReason="paused: catalog dependency profile unsupported";return false;}
    char wildcard[128];sprintf_s(wildcard,"maps/%s_l_*.lmp",entry.name);
    bool seen[16]={};bool okay=true;unsigned visits=0;FileFindHandle_t handle=FILESYSTEM_INVALID_FIND_HANDLE;
    const char*name=filesystem->FindFirstEx(wildcard,"GAME",&handle);
    while(name){
        if(++visits>64||filesystem->FindIsDirectory(handle)){okay=false;break;}
        size_t match=entry.dependencyCount;
        for(size_t i=0;i<entry.dependencyCount;++i)if(!_stricmp(name,entry.dependencies[i].name)){match=i;break;}
        if(match==entry.dependencyCount){okay=false;break;}seen[match]=true;name=filesystem->FindNext(handle);
    }
    if(handle!=FILESYSTEM_INVALID_FIND_HANDLE)filesystem->FindClose(handle);
    for(size_t i=0;i<entry.dependencyCount;++i)if(!seen[i])okay=false;
    if(!okay)dependencyReason="paused: GAME external lump namespace differs from catalog";
    return okay;
}
static bool DependencyHeader(size_t index,const CatalogDependency&dep){
    unsigned char header[20];return dependencyLocks[index].Size()==dep.fileBytes&&dependencyLocks[index].ReadAt(0,header,sizeof(header))&&
        BspRead32(header)==dep.lumpOffset&&BspRead32(header+4)==dep.lumpId&&BspRead32(header+8)==dep.lumpVersion&&
        BspRead32(header+12)==dep.lumpLength&&BspRead32(header+16)==dep.mapRevision&&dep.lumpId==0&&dep.lumpVersion==0;
}
static bool LockDependencies(const CatalogEntry&entry,bool&continuous){
    if(!DependencyNamespace(entry))return false;
    wchar_t resolved[16][MAX_PATH]={};
    for(size_t i=0;i<entry.dependencyCount;++i){char relative[128];sprintf_s(relative,"maps/%s",entry.dependencies[i].name);
        if(!ResolveLoose(relative,resolved[i])){dependencyReason="paused: external lump must resolve to a loose GAME file";return false;}
        if(!dependencyLocks[i].IsOpen()||wcscmp(dependencyPaths[i],resolved[i])||!dependencyLocks[i].SamePath(resolved[i]))continuous=false;
    }
    if(!continuous)CloseDependencies();
    for(size_t i=0;i<entry.dependencyCount;++i){
        if(!dependencyLocks[i].IsOpen()&&!dependencyLocks[i].Open(resolved[i],entry.dependencies[i].sha256)){
            dependencyReason="paused: external lump SHA/file identity refused";return false;
        }
        wcscpy_s(dependencyPaths[i],resolved[i]);
        if(!DependencyHeader(i,entry.dependencies[i])){dependencyReason="paused: external lump held header refused";return false;}
    }
    if(!DependencyNamespace(entry))return false;
    dependencyReason="exact GAME external lump namespace and held identities verified";return true;
}
static bool SameProfile(const BspProfile&a,const BspProfile&b){
    return a.fileBytes==b.fileBytes&&a.version==b.version&&a.mapRevision==b.mapRevision&&
        !memcmp(&a.lightingLdr,&b.lightingLdr,sizeof(BspLump))&&!memcmp(&a.lightingHdr,&b.lightingHdr,sizeof(BspLump))&&
        !memcmp(&a.facesLdr,&b.facesLdr,sizeof(BspLump))&&!memcmp(&a.facesHdr,&b.facesHdr,sizeof(BspLump));
}
static void RejectMap(const char*reason){
    ResetNumeric();CloseDependencies();lockedMap.Close();mapPath[0]=0;mapBinding.Reject();mapKnown=false;mapReason=reason;
}
static bool ResolveAndLockMap() {
    const CatalogEntry*entry=FindCatalogMap(mapName);if(!entry){RejectMap("paused: map absent from exact loose BSP catalog");return false;}
    char relative[128];sprintf_s(relative,"maps/%s.bsp",entry->name);wchar_t resolved[MAX_PATH]={};
    if(!ResolveLoose(relative,resolved)){RejectMap("paused: catalog BSP must resolve to a loose GAME file");return false;}
    bool continuous=mapBinding.RetainedEntry()==entry&&lockedMap.IsOpen()&&!wcscmp(mapPath,resolved)&&lockedMap.SamePath(resolved);
    if(!continuous){ResetNumeric();CloseDependencies();lockedMap.Close();mapPath[0]=0;
        if(!lockedMap.Open(resolved,entry->sha256)){RejectMap("paused: exact catalog BSP SHA/file identity refused");return false;}
        wcscpy_s(mapPath,resolved);
    }
    unsigned char header[kBspHeaderBytes];BspProfile profile={};
    if(!lockedMap.ReadAt(0,header,sizeof(header))||!ParseBspProfile(header,sizeof(header),lockedMap.Size(),profile)||!SameProfile(profile,entry->profile)){
        RejectMap("paused: held BSP descriptors differ from catalog");return false;
    }
    const bool deps=LockDependencies(*entry,continuous);
    if(!deps){ResetNumeric();CloseDependencies();continuous=false;}
    if(mapBinding.Bind(entry,continuous))ResetNumeric();
    // Namespace and held identities were just checked above. Recheck at each
    // redownload boundary, avoiding filesystem calls inside ambient FP keys.
    mapKnown=true;dependenciesKnown=deps;numericIdentityPending=false;
    mapReason="exact catalog loose BSP identity verified";return true;
}
static bool EnsureNumericIdentity(){
    if(!mapKnown||!dependenciesKnown)return false;if(!numericIdentityPending)return true;
    numericIdentityPending=false;const CatalogEntry*entry=mapBinding.RetainedEntry();
    bool okay=entry&&lockedMap.SamePath(mapPath)&&DependencyNamespace(*entry);
    if(okay)for(size_t i=0;i<entry->dependencyCount;++i){char relative[128];wchar_t resolved[MAX_PATH]={};
        sprintf_s(relative,"maps/%s",entry->dependencies[i].name);
        if(!ResolveLoose(relative,resolved)||wcscmp(resolved,dependencyPaths[i])||!dependencyLocks[i].SamePath(resolved)){okay=false;break;}
    }
    if(!okay){dependencyReason="paused: map/dependency identity changed before numeric work";ResetNumeric();dependenciesKnown=false;return false;}
    return true;
}
static LightingVariant CurrentVariant(BspLump&lump){
    const CatalogEntry*entry=mapBinding.RetainedEntry();if(!entry||!client){memset(&lump,0,sizeof(lump));return kLightingUnknown;}
    return SelectLightingVariant(entry->profile,hardware!=NULL,hardware&&hardware->GetHDREnabled(),client->MapHasHDRLighting(),lump);
}
static bool NumericVariant(bool synchronize){
    BspLump lump={};const LightingVariant selected=CurrentVariant(lump);
    if(selected==kLightingUnknown){if(synchronize)variantReason="paused: actual hardware/map lighting variant is unavailable";
        if(synchronize&&numericVariant!=kLightingUnknown)ResetNumeric();return false;}
    if(!synchronize)return numericVariant==selected;
    if(numericVariant!=kLightingUnknown&&numericVariant!=selected)ResetNumeric();numericVariant=selected;
    variantReason=selected==kLightingHdr?"actual HDR source selected":"actual LDR source selected";return true;
}
static bool ReadWorldToken(WorldProfileToken&token){
    memset(&token,0,sizeof(token));unsigned char*world=*reinterpret_cast<unsigned char**>(engine+0x611978);
    if(!Readable(world,0x9c))return false;
    const int count=*reinterpret_cast<int*>(world+0x70);
    const uintptr_t records=reinterpret_cast<uintptr_t>(*reinterpret_cast<void**>(world+0x7c));
    const uintptr_t source=reinterpret_cast<uintptr_t>(*reinterpret_cast<void**>(world+0x98));
    // A partially constructed world can become ready later with the same
    // address. Do not consume its single validation attempt prematurely.
    if(count<1||!records||!source)return false;
    token.world=reinterpret_cast<uintptr_t>(world);token.records=records;token.source=source;token.count=count;
    token.level=levelGeneration;token.renderer=rendererState.Generation();token.variant=numericVariant;token.opaque=world[0x84];return true;
}
static bool ValidateNumericWorld(void*request){
    const bool synchronize=*static_cast<const bool*>(request);
    if(!BaseNumericClient()||!rendererState.Available())return false;
    if(synchronize&&!EnsureNumericIdentity())return false;
    if(!NumericVariant(synchronize))return false;
    WorldProfileToken token={};if(!ReadWorldToken(token)){
        if(synchronize){worldProfileVerified=false;worldReason="paused: loaded world lighting is not ready";}return false;
    }
    if(!synchronize)return mapBinding.NumericReady()&&worldProof.Verified(token);
    if(worldProof.Attempted(token))return mapBinding.NumericReady()&&worldProof.Verified(token);
    BspLump selected={};const LightingVariant variant=CurrentVariant(selected);
    if(variant!=numericVariant||!selected.length)return false;
    if(SupportedWorldLightingLayout(token.opaque)&&token.count<=gh_style::ShadowCache::kEntries&&
       (!Readable(reinterpret_cast<void*>(token.records),size_t(token.count)*32)||!Readable(reinterpret_cast<void*>(token.source),selected.length))){
        worldProfileVerified=false;worldReason="paused: loaded world lighting pages are not ready";return false;
    }
    bool verified=false;const char*reason="paused: opaque nonzero world lighting layout unsupported";
    if(SupportedWorldLightingLayout(token.opaque)){
        reason="paused: world surface records exceed supported bounds";
        if(token.count<=gh_style::ShadowCache::kEntries){unsigned char scratch[65536];
            verified=ExactBspSource(lockedMap,selected,reinterpret_cast<void*>(token.source),true,scratch,sizeof(scratch));
            reason="paused: loaded lighting differs from selected held BSP source";
        }
    }
    if(!rendererState.Available()||token.renderer!=rendererState.Generation()){
        worldProfileVerified=false;worldReason="paused: renderer epoch changed during loaded-source proof";return false;
    }
    // A successful fresh-world proof can retain same-map numeric entries.
    // Rejected bytes/layouts invalidate both caches before any later kernel.
    // Rejection must discard numeric entries without making unchanged input
    // snapshots look new on the next point and manufacturing a renderer epoch.
    if(!verified){ResetNumeric(false);numericVariant=variant;mapBinding.RejectNumericSource();}
    else mapBinding.Bind(mapBinding.RetainedEntry(),true);
    worldProof.Record(token,verified);worldProfileVerified=verified;
    if(verified){provedWorld=token;worldReason=variant==kLightingHdr?"exact loaded HDR RGBExp32 bytes verified":"exact loaded LDR RGBExp32 bytes verified";}
    else worldReason=reason;
    return verified;
}
// Integer/bool result only. No original kernel or cached floating outputs are
// within this scope; all newly added SDK/file work precedes the exact FP key.
static __declspec(noinline) bool ValidateWorldPreservingFp(bool synchronize){
    return RunNumericValidationPreservingFp(ValidateNumericWorld,&synchronize);
}
static void Released(){if(!InterlockedCompareExchange(&active,0,0))return;rendererState.Released();}
static void Restored(int){if(!InterlockedCompareExchange(&active,0,0))return;rendererState.Restored();}
static void ModeChanged(){if(!InterlockedCompareExchange(&active,0,0))return;rendererState.Changed();}
static void CvarChanged(IConVar*v,const char*,float) {
    if(!InterlockedCompareExchange(&active,0,0)||!v)return;
    const char*n=v->GetName();if(!n)return;
    // Authored dependency trial proved this game-control notification changes
    // on restore without changing the static ambient kernel's inputs.
    if(!strcmp(n,"r_shadows_gamecontrol"))return;
    if(!strncmp(n,"mat_",4)||!strncmp(n,"r_",2)||!strcmp(n,"gamma")||!strcmp(n,"brightness")||!strcmp(n,"building_cubemaps")){
        InterlockedIncrement(&materialGeneration);InterlockedIncrement(&ambientCvarChanges);
    }
}
static bool AddCallbacks() {
    if(callbacks)return true;if(!materials||!cvar||!Pin())return false;
    materials->AddReleaseFunc(Released);materials->AddRestoreFunc(Restored);
    // No reliance on a mode-callback removal ABI. Its tiny inactive thunk and
    // every trampoline remain pinned until process exit, including after Stop.
    materials->AddModeChangeCallBack(ModeChanged);cvar->InstallGlobalChangeCallback(CvarChanged);
    callbacks=true;return true;
}
static bool AmbientContext(gh_ambient::Context&out,bool synchronize) {
    if(!Masked(_mm_getcsr(),X87Control()))return false;
    if(!BaseNumericClient()||!rendererState.Available()||
       radiosity->GetInt()!=4||traces->GetInt()!=0||*reinterpret_cast<void**>(engine+0x5856cc)||
       !*reinterpret_cast<void**>(engine+0x611978)||studio->GetNumAmbientLightSamples()!=6)return false;
    const int rays=*reinterpret_cast<int*>(engine+0x3b8d84);
    if(rays<1||rays>162||samples->GetInt()!=rays)return false;
    const int avg=average->GetInt();
    const MaterialSystem_Config_t&config=materials->GetCurrentConfigForVideoCard();
    const Vector*dirs=studio->GetAmbientLightDirections();if(!Readable(dirs,72))return false;
    if(synchronize){
        const unsigned changed=ambientInputs.Synchronize(avg,engine+0x588450,&config,dirs);
        if(changed&AmbientSnapshots::kAverage){++counters.ambient_average_changes;InterlockedIncrement(&materialGeneration);}
        if(changed&AmbientSnapshots::kStyles){++counters.ambient_style_changes;InterlockedIncrement(&materialGeneration);}
        if(changed&AmbientSnapshots::kConfig){++counters.ambient_config_changes;rendererState.Changed();}
        if(changed&AmbientSnapshots::kDirections){++counters.ambient_direction_changes;rendererState.Changed();}
    }else if(!ambientInputs.Matches(avg,engine+0x588450,&config,dirs))return false;
    // Snapshot synchronization may advance the renderer epoch. Validate only
    // after it so the source proof and exact FP context share that generation.
    if(!ValidateWorldPreservingFp(synchronize))return false;
    out.known=true;memcpy(out.map_sha256,mapBinding.RetainedEntry()->profileDigest,32);out.sample_count=rays;out.radiosity_mode=4;
    out.material_generation=InterlockedCompareExchange(&materialGeneration,0,0);
    out.renderer_generation=rendererState.Generation();
    out.mxcsr=_mm_getcsr();out.x87control=X87Control();out.x87status=X87Status();
    return Masked(out.mxcsr,out.x87control);
}
__declspec(noinline)static void __cdecl AmbientHook(const void*point,void*output) {
    sgt::hitch::Scope trace("engine.ambient_numeric","qualified hook RVA; caller 0x1b444e",__FILE__,__LINE__,SGT_TRACE_AGGREGATE|SGT_TRACE_DEEP);
    if(!InterlockedCompareExchange(&active,0,0)||!Owner()){ambientOriginal(point,output);return;}
    ++counters.ambient_calls;
    if(!ambientInstalled||!requested[SGT_SETTING_AMBIENT]||ambientWrong||!ambientCache||
       _ReturnAddress()!=engine+0x1b444e){++counters.ambient_original;ambientOriginal(point,output);return;}
    gh_ambient::Context context;
    if(!Readable(point,12)||!Writable(output,72)||!AmbientContext(context,true)){++counters.ambient_original;ambientOriginal(point,output);return;}
    ambientCache->SetContext(context);
    gh_ambient::PointBits key;gh_ambient::ColorBits value;memcpy(&key,point,sizeof(key));unsigned post=0;
    if(context.mxcsr!=_mm_getcsr()||context.x87status!=X87Status()){++counters.ambient_original;ambientOriginal(point,output);return;}
    if(ambientCache->TryReuse(key,value,post)){++counters.ambient_reused;memcpy(output,&value,sizeof(value));_mm_setcsr(post);return;}
    ++counters.ambient_original;
    ambientOriginal(point,output);
    const unsigned postMxcsr=_mm_getcsr();const unsigned short postX87=X87Status();
    memcpy(&value,output,sizeof(value));
    const unsigned postControl=X87Control();
    const bool fpCompatible=postX87==context.x87status&&postControl==context.x87control&&((postMxcsr^context.mxcsr)&~0x3fu)==0;
    if(!fpCompatible)++counters.ambient_fp_rejected;
    counters.ambient_pre_mxcsr=context.mxcsr;counters.ambient_post_mxcsr=postMxcsr;
    counters.ambient_pre_control=context.x87control;counters.ambient_post_control=postControl;
    counters.ambient_pre_status=context.x87status;counters.ambient_post_status=postX87;
    counters.ambient_material_generation=static_cast<unsigned>(context.material_generation);
    counters.ambient_renderer_generation=static_cast<unsigned>(context.renderer_generation);
    ambientCache->Store(key,value,postMxcsr,fpCompatible);
    if(ambientCache->Blocked()){++counters.ambient_wrong;ambientWrong=true;ambientReason="conflict: exact ambient output/FP mismatch; restart required";}
}
static void PrepareWorld() {
    sgt::hitch::Scope trace("engine.loaded_world_source_proof","qualified world profile",__FILE__,__LINE__,0);
    worldKnown=false;lightingBase=sourceBase=NULL;surfaces=lightingBytes=0;
    if(!ValidateWorldPreservingFp(true))return;
    const CatalogEntry*entry=mapBinding.RetainedEntry();
    const BspLump&selected=numericVariant==kLightingHdr?entry->profile.lightingHdr:entry->profile.lightingLdr;
    lightingBase=reinterpret_cast<unsigned char*>(provedWorld.records);sourceBase=reinterpret_cast<unsigned char*>(provedWorld.source);
    surfaces=provedWorld.count;lightingBytes=selected.length;worldKnown=true;powPending=true;
}
struct StyleInputs {size_t index,sourceBytes,layerBytes;unsigned layers;const void*source;const void*output[4];gh_style::Key key;};
static bool InputsFor(void*lighting,bool computeLm,bool computeBump,int size,bool hasBump,StyleInputs&in) {
    if(!worldKnown||styleWrong||styleCache.Blocked()||!NumericClient()||!rendererState.Available()||
       !worldProof.Verified(provedWorld)||provedWorld.renderer!=rendererState.Generation()||size<1||size>16384||(!computeLm&&!computeBump)||
       lightmap->GetInt()!=-1||lightstyle->GetInt()!=-1||averageMap->GetInt()!=0)return false;
    const uintptr_t at=reinterpret_cast<uintptr_t>(lighting),base=reinterpret_cast<uintptr_t>(lightingBase),delta=at-base;
    if(at<base||delta>=surfaces*32||(delta&31)||!Readable(lighting,32))return false;
    unsigned char*p=static_cast<unsigned char*>(lighting);unsigned count=0;while(count<4&&p[0x18+count]!=255)++count;if(!count)return false;
    in.index=delta/32;in.layers=computeBump?4:1;in.layerBytes=size_t(size)*16;
    in.sourceBytes=size_t(size)*4*(hasBump?4:1)*count;in.source=*reinterpret_cast<const void**>(p+0x1c);
    const uintptr_t src=reinterpret_cast<uintptr_t>(in.source),srcbase=reinterpret_cast<uintptr_t>(sourceBase);
    if(src<srcbase||in.sourceBytes>lightingBytes||src-srcbase>lightingBytes-in.sourceBytes)return false;
    memset(&in.key,0,sizeof(in.key));in.key.size=size;in.key.flags=(computeLm?1u:0u)|(computeBump?2u:0u)|(hasBump?4u:0u);
    memcpy(&in.key.styleIds,p+0x18,4);
    for(unsigned i=0;i<count;++i)in.key.styleValues[i]=reinterpret_cast<uint32_t*>(engine+0x588450)[p[0x18+i]];
    in.key.mxcsr=_mm_getcsr();in.key.x87control=X87Control();in.key.x87status=X87Status();
    if(!gh_style::MaskedEnvironment(in.key))return false;
    for(unsigned i=0;i<4;++i)in.output[i]=engine+0x485480+i*0x40000;
    return gh_style::CanonicalInput(in.output,size,in.layers);
}
__declspec(noinline)static void __cdecl StyleHook(void*lighting,bool computeLm,bool computeBump,int size,bool hasBump) {
    sgt::hitch::Scope trace("engine.lightstyle_numeric","qualified callers 0xf1947/0xf195d/0xf1982",__FILE__,__LINE__,SGT_TRACE_AGGREGATE|SGT_TRACE_DEEP);
    if(!InterlockedCompareExchange(&active,0,0)||!Owner()){styleOriginal(lighting,computeLm,computeBump,size,hasBump);return;}
    ++counters.lightmap_calls;
    if(!styleInstalled||!requested[SGT_SETTING_LIGHTMAPS]||!redownload||styleWrong){++counters.lightmap_original;styleOriginal(lighting,computeLm,computeBump,size,hasBump);return;}
    const void*ret=_ReturnAddress();const bool known=ret==engine+0xf1947||ret==engine+0xf195d||ret==engine+0xf1982;
    if(!known){++counters.lightmap_original;styleOriginal(lighting,computeLm,computeBump,size,hasBump);return;}
    if(powPending){
        if(!powKnown||memcmp(pow2,engine+0x3bb000,sizeof(pow2))){memcpy(pow2,engine+0x3bb000,sizeof(pow2));powKnown=true;styleCache.Clear();}
        powPending=false;
    }
    StyleInputs in={};bool eligible=InputsFor(lighting,computeLm,computeBump,size,hasBump,in);
    bool hit=eligible&&styleCache.Matches(in.index,in.key,in.source,in.sourceBytes,in.layerBytes,in.layers);
    const unsigned preMxcsr=_mm_getcsr();const unsigned short preX87=X87Status();
    if(eligible&&(in.key.mxcsr!=preMxcsr||in.key.x87status!=preX87)){eligible=false;hit=false;}
    if(eligible&&hit){
        void*out[4];for(unsigned i=0;i<4;++i)out[i]=const_cast<void*>(in.output[i]);unsigned post=0;
        if(styleCache.TryReuse(in.index,in.key,in.source,in.sourceBytes,out,in.layerBytes,in.layers,post)){++counters.lightmap_reused;_mm_setcsr(post);return;}
    }
    ++counters.lightmap_original;
    styleOriginal(lighting,computeLm,computeBump,size,hasBump);
    const unsigned postMxcsr=_mm_getcsr();const unsigned short postX87=X87Status();
    if(eligible){
        const bool fpCompatible=postX87==preX87&&X87Control()==in.key.x87control&&((postMxcsr^preMxcsr)&~0x3fu)==0;
        if(!RecordStyleOriginal(styleCache,in.index,in.key,in.source,in.sourceBytes,
            in.output,in.layerBytes,in.layers,hit,postMxcsr,fpCompatible)){
            ++counters.lightmap_wrong;styleWrong=true;styleReason="conflict: exact lightmap CPU output/FP mismatch; restart required";
        }
    }
}
static void Console(const char*text) {
    if(!InterlockedCompareExchange(&active,0,0)||!Owner()||!text||!styleInstalled||!requested[SGT_SETTING_LIGHTMAPS])return;
    if(strstr(text,"Redownloading all lightmaps")){numericIdentityPending=true;PrepareWorld();redownload=true;}
    if(redownload&&strstr(text,"R_RedownloadAllLightmaps took")){redownload=false;worldKnown=false;}
}
class Display:public IConsoleDisplayFunc {
public:virtual void ColorPrint(const Color&,const char*t){Console(t);}virtual void Print(const char*t){Console(t);}virtual void DPrint(const char*t){Console(t);}
};
static Display display;static bool displayInstalled=false;
static bool Install(IdleDetour&detour,unsigned rva,void*replacement,const unsigned char*expected,unsigned length,void**original) {
    if(!FreshMenu()||!CheckEngine()||!Pin())return false;
    // A detour prepared by an earlier refused attempt is reused: same target,
    // replacement and trampoline. InstallFrozen compares the original bytes again.
    if(!detour.Prepared()&&!detour.Prepare(engine+rva,replacement,expected,length))return false;
    *original=detour.Original(); // visible before a branch to our hook can exist
    if(!RegisterOwnedEngineMutation(engine,rva,length,detour.original(),detour.patched(),&detour))return false;
    bool okay=false;
    {IdleThreadFreeze freeze(engine+rva,length);if(freeze.okay())okay=detour.InstallFrozen();}
    if(!detour.Installed())UnregisterOwnedEngineMutation(engine,rva,&detour);
    // Partial installation retains registry, module and trampoline permanently;
    // active hook bypasses because the feature's installed flag stays false.
    return okay;
}
static bool DetourOwned(const IdleDetour&detour,unsigned rva) {
    return detour.Installed()&&Readable(engine+rva,detour.length())&&!memcmp(engine+rva,detour.patched(),detour.length());
}
void Background(bool background) {
    if(!Owner()||stopped)return;
    backgroundMode=background;
    if(background){drawArm.Cancel();mapKnown=false;worldKnown=false;worldProfileVerified=false;mapBinding.Suspend();redownload=false;}
}
static bool AmbientInstall() {
    if(ambientInstalled)return true;
    if(!FreshMenu()){ambientReason="paused: ambient install requires fresh menu before first map";return false;}
    if(!cvar||!materials){ambientReason="unavailable: ambient SDK dependencies missing";return false;}
    HMODULE module=GetModuleHandleW(L"studiorender.dll");
    CreateInterfaceFn factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module,"CreateInterface")):NULL;
    studio=factory?static_cast<IStudioRender*>(factory(STUDIO_RENDER_INTERFACE_VERSION,NULL)):NULL;
    radiosity=cvar->FindVar("r_radiosity");samples=cvar->FindVar("r_lightcache_numambientsamples");traces=cvar->FindVar("r_visualizelighttraces");average=cvar->FindVar("r_avglight");
    if(!studio||!radiosity||!samples||!traces||!average||studio->GetNumAmbientLightSamples()!=6){ambientReason="unavailable: ambient sample/SDK ABI dependencies missing";return false;}
    try{if(!ambientCache)ambientCache=new gh_ambient::Cache();}catch(const std::bad_alloc&){ambientReason="unavailable: ambient cache allocation failed";return false;}
    if(!AddCallbacks()){ambientReason="unavailable: resident material guards could not initialize";return false;}
    unsigned char expected[9]={0x55,0x8b,0xec,0x8b,0x0d,0,0,0,0};
    const uintptr_t world=reinterpret_cast<uintptr_t>(engine+0x611978);memcpy(expected+5,&world,4);
    ambientInstalled=Install(ambientDetour,kAmbientRva,reinterpret_cast<void*>(&AmbientHook),expected,9,reinterpret_cast<void**>(&ambientOriginal));
    ambientReason=ambientInstalled?"paused: ambient cache awaits catalogued single-player map":"unavailable: exact ambient bootstrap/manifest refused";
    return ambientInstalled;
}
static bool StyleInstall() {
    if(styleInstalled)return true;
    if(!FreshMenu()){styleReason="paused: CPU lightmap install requires fresh menu before first map";return false;}
    if(!cvar||!materials){styleReason="unavailable: CPU lightmap SDK dependencies missing";return false;}
    lightmap=cvar->FindVar("r_lightmap");lightstyle=cvar->FindVar("r_lightstyle");averageMap=cvar->FindVar("r_avglightmap");
    if(!lightmap||!lightstyle||!averageMap||!styleCache.Initialize()){styleReason="unavailable: CPU lightmap context/cache missing";return false;}
    if(!AddCallbacks()){styleReason="unavailable: resident material guards could not initialize";return false;}
    unsigned char expected[8]={0x55,0x8b,0xec,0xa1,0,0,0,0};const uintptr_t ptr=reinterpret_cast<uintptr_t>(engine+0x588e84);memcpy(expected+4,&ptr,4);
    styleInstalled=Install(styleDetour,kStyleRva,reinterpret_cast<void*>(&StyleHook),expected,8,reinterpret_cast<void**>(&styleOriginal));
    if(styleInstalled&&!displayInstalled){cvar->InstallConsoleDisplayFunc(&display);displayInstalled=true;}
    styleReason=styleInstalled?"paused: CPU lightmap cache awaits catalogued map/redownload":"unavailable: exact CPU lightmap bootstrap/manifest refused";
    return styleInstalled;
}
static bool enginePending=false;
static CodeGate engineCode(&CheckEngineLoadedCode);
// The first whole-image check may be unable to run (file open, allocation).
// That is not a verdict: it is asked again at each request before the first
// level, the only time the hooks can still be installed. A located byte
// difference is final.
static void VerifyEngine() {
    if(!enginePending||everLevel)return;
    const PatchGuard guard=engineCode.Read(engine);
    if(guard!=GUARD_OK){
        engineReason=guard==GUARD_EXECUTABLE?"conflict: engine code outside composed exact manifest":"unavailable: engine code could not be verified yet";return;
    }
    enginePending=false;engineKnown=true;
    HMODULE materialModule=GetModuleHandleW(L"materialsystem.dll");
    CreateInterfaceFn materialFactory=materialModule?reinterpret_cast<CreateInterfaceFn>(GetProcAddress(materialModule,"CreateInterface")):NULL;
    hardware=materialFactory?static_cast<IMaterialSystemHardwareConfig*>(materialFactory(MATERIALSYSTEM_HARDWARECONFIG_INTERFACE_VERSION,NULL)):NULL;
    unsigned char setter[11]={0x03,0x05,0,0,0,0,0xa3,0,0,0,0};
    const uintptr_t tick=reinterpret_cast<uintptr_t>(engine+0x6125f8),deadline=reinterpret_cast<uintptr_t>(engine+0x587478);
    memcpy(setter+2,&tick,4);memcpy(setter+7,&deadline,4);
    drawReady=Readable(engine+0xb960f,sizeof(setter))&&!memcmp(engine+0xb960f,setter,sizeof(setter))&&Writable(engine+0x587478,4);
    engineReason="exact engine SHA/PE/composed executable manifest verified";
    InterlockedExchange(&active,1);
}
void Initialize(void*engine_client,void*engine_server,void*cvar_interface,void*material_interface,void*filesystem_interface) {
    (void)engine_server;if(initialized)return;initialized=true;owner=GetCurrentThreadId();
    client=static_cast<IVEngineClient*>(engine_client);cvar=static_cast<ICvar*>(cvar_interface);
    materials=static_cast<IMaterialSystem*>(material_interface);filesystem=static_cast<IFileSystem*>(filesystem_interface);
    HMODULE module=GetModuleHandleW(L"engine.dll");wchar_t path[MAX_PATH]={};
    if(!module||!GetModuleFileNameW(module,path,MAX_PATH)){engineReason="unavailable: engine module/path missing";return;}
    engine=reinterpret_cast<unsigned char*>(module);
    if(!Readable(engine,4096)||CheckEnginePe(engine,4096)!=GUARD_OK){engineReason="unavailable: native engine PE/header bounds refused";return;}
    if(!Readable(engine+0x611978,0xc90)){engineReason="unavailable: native world/tick data bounds refused";return;}
    if(!Readable(engine+0x3b8d84,4)){engineReason="unavailable: native ambient directions pointer bounds refused";return;}
    if(!Readable(engine+0x3bb000,1024)){engineReason="unavailable: native power-table bounds refused";return;}
    if(!Writable(engine+0x485480,0x100000)){engineReason="unavailable: native lightmap output bank has an unwritable region";return;}
    if(!Readable(engine+0x5856cc,4)){engineReason="unavailable: native average-lightmap data bounds refused";return;}
    if(!Readable(engine+0x588450,0x400)){engineReason="unavailable: native style data bounds refused";return;}
    if(!Readable(engine+0x588e84,4)){engineReason="unavailable: native lightmap pointer bounds refused";return;}
    if(!lockedEngine.Open(path,SupportedEngineSha256())){engineReason="unavailable: native exact engine SHA-256 refused";return;}
    enginePending=true;VerifyEngine();
}
void Request(unsigned setting,bool enabled) {
    if(!Owner()||stopped||setting>=SGT_SETTING_COUNT)return;
    requested[setting]=enabled;VerifyEngine();
    if(setting==SGT_SETTING_DRAW){
        if(!enabled){drawArm.Cancel();drawReason="disabled: restore draw deadline requested off";}
        else if(!engineKnown||!drawReady)drawReason="unavailable: exact draw setter context refused";
        else if(!callbacks&&!FreshMenu()){drawArm.Cancel();drawReason="paused: draw renderer observers require fresh menu before first map";}
        else if(!AddCallbacks()){drawArm.Cancel();drawReason="unavailable: resident draw renderer guards could not initialize";}
        else drawReason="paused: draw deadline awaits verified restore";
    }else if(setting==SGT_SETTING_AMBIENT){
        if(!enabled){if(ambientCache)ambientCache->SetEnabled(false);ambientReason="disabled: exact ambient cache requested off";}
        else if(engineKnown&&!ambientWrong&&AmbientInstall()){ambientCache->SetEnabled(true);}
    }else if(setting==SGT_SETTING_LIGHTMAPS){
        if(!enabled){redownload=false;worldKnown=false;styleCache.Clear();styleReason="disabled: exact CPU lightmap cache requested off";}
        else if(engineKnown&&!styleWrong)StyleInstall();
    }
}
ObservedFeature Observe(unsigned setting) {
    ObservedFeature out;if(!Owner()||stopped){out.reason="unavailable: native runtime stopped/wrong owner thread";return out;}
    if(!engineKnown){out.reason=engineReason;return out;}
    const bool wanted=setting<SGT_SETTING_COUNT&&requested[setting];
    if(setting==SGT_SETTING_DRAW){
        out.flags=drawReady?SGT_FEATURE_AVAILABLE:0;
        if(wanted&&drawReady){
            if(callbacks&&mapKnown&&SupportedClient()&&activationClients==1&&rendererState.Available()){out.flags|=SGT_FEATURE_APPLIED|SGT_FEATURE_OWNED;out.effective_value=1.0f;}
            else out.flags|=SGT_FEATURE_PAUSED;
        }
        out.reason=drawReason;
    }else if(setting==SGT_SETTING_AMBIENT){
        out.flags=SGT_FEATURE_AVAILABLE;if(wanted&&ambientInstalled&&!ambientWrong){
            gh_ambient::Context context;
            if(!DetourOwned(ambientDetour,kAmbientRva)){out.flags|=SGT_FEATURE_CONFLICT;out.reason="conflict: owned ambient detour bytes changed";}
            else{
                out.flags|=SGT_FEATURE_OWNED;
                if(AmbientContext(context,false)&&ambientCache&&ambientCache->MatchesPolicyContext(context)){
                    if(ambientCache->VerifiedCount()){
                        out.flags|=SGT_FEATURE_APPLIED;out.effective_value=1;out.reason="exact ambient replay available; original output/FP observations verified";
                    }else{out.flags|=SGT_FEATURE_PAUSED;out.reason="paused: ambient cache awaiting two compatible originals per entry";}
                }else{out.flags|=SGT_FEATURE_PAUSED;out.reason=!mapKnown?mapReason:!dependenciesKnown?dependencyReason:!mapBinding.NumericReady()?worldReason:
                    numericVariant==kLightingUnknown?variantReason:"paused: ambient input/FP context differs from last numeric call";}
            }
        }else{out.reason=ambientReason;if(wanted)out.flags|=SGT_FEATURE_PAUSED;}
        if(ambientWrong)out.flags|=SGT_FEATURE_CONFLICT;
    }else if(setting==SGT_SETTING_LIGHTMAPS){
        out.flags=SGT_FEATURE_AVAILABLE;if(wanted&&styleInstalled&&!styleWrong){
            if(!DetourOwned(styleDetour,kStyleRva)){out.flags|=SGT_FEATURE_CONFLICT;out.reason="conflict: owned lightmap detour bytes changed";}
            else{
                out.flags|=SGT_FEATURE_OWNED;
                if(NumericClient()&&worldProfileVerified&&ValidateWorldPreservingFp(false)&&rendererState.Available()&&
                   lightmap->GetInt()==-1&&lightstyle->GetInt()==-1&&averageMap->GetInt()==0&&Masked(_mm_getcsr(),X87Control())){
                    out.flags|=SGT_FEATURE_APPLIED;out.effective_value=1;out.reason="exact CPU lightmap replay; all original GPU uploads/dlight work retained";
                }else{out.flags|=SGT_FEATURE_PAUSED;out.reason=!mapKnown?mapReason:!dependenciesKnown?dependencyReason:!mapBinding.NumericReady()?worldReason:
                    numericVariant==kLightingUnknown?variantReason:!worldProfileVerified?worldReason:"paused: CPU lightmap style/renderer/FP context unsupported";}
            }
        }else{out.reason=styleReason;if(wanted)out.flags|=SGT_FEATURE_PAUSED;}
        if(styleWrong)out.flags|=SGT_FEATURE_CONFLICT;
    }return out;
}
void LevelInit(const char*name) {
    sgt::hitch::Scope trace("addon.native_level_init",name,__FILE__,__LINE__,0);
    if(!Owner()||stopped)return;everLevel=true;drawArm.Cancel();drawChanged=false;redownload=false;worldKnown=false;worldProfileVerified=false;mapKnown=false;
    lightingBase=sourceBase=NULL;surfaces=lightingBytes=0;activationClients=0;numericIdentityPending=true;mapBinding.Suspend();++levelGeneration;
    if(backgroundMode){RejectMap("paused: menu/background map uses original engine calculations");return;}
    if(!engineKnown||!CanonicalName(name,mapName,sizeof(mapName))||!FindCatalogMap(mapName)){
        RejectMap("paused: level name is not an approved catalog identity");return;
    }
    if(requested[SGT_SETTING_DRAW]||requested[SGT_SETTING_AMBIENT]||requested[SGT_SETTING_LIGHTMAPS])mapKnown=ResolveAndLockMap();
    if(requested[SGT_SETTING_DRAW])drawReason=mapKnown?"paused: draw deadline awaits catalogued save restore":mapReason;
}
void ServerActivate(bool restored_game,int max_clients) {
    sgt::hitch::Scope trace("addon.restore_draw_policy",restored_game?"restore":"new map",__FILE__,__LINE__,0);
    if(!Owner()||stopped)return;activationClients=max_clients;
    drawArm.Arm(requested[SGT_SETTING_DRAW]&&drawReady&&callbacks&&mapKnown&&restored_game&&max_clients==1&&client&&!client->IsPlayingDemo(),
        rendererState.Available(),rendererState.Generation());
}
void GameFrame(bool simulating) {
    if(!Owner()||stopped)return;
    // A missing/filtered console end marker cannot leave reuse armed across
    // subsequent simulation frames. The redownload itself is synchronous on
    // this owner thread and cannot overlap this callback.
    redownload=false;worldKnown=false;
    if(!drawArm.Pending()||!simulating)return;
    if(!client||!client->IsInGame())return;
    if(!drawArm.Consume(rendererState.Available(),rendererState.Generation())){
        drawReason="paused: renderer reset invalidated this restore draw intervention";return;
    }
    if(!requested[SGT_SETTING_DRAW]||!mapKnown||!lockedMap.SamePath(mapPath)||!SupportedClient()||activationClients!=1||!CheckEngine()){
        drawReason="paused: restore draw context/identity changed";return;
    }
    const int before=*reinterpret_cast<int*>(engine+0x587478),hostTick=*reinterpret_cast<int*>(engine+0x6125f8);
    uint32_t interval=0;memcpy(&interval,engine+0x61197c,4);int replacement=0;
    if(DrawDeadlineCandidate(before,hostTick,interval,true,true,false,mapKnown,replacement)){
        // Code/identity checking above can be expensive. Check the same renderer
        // epoch again immediately before attempting the one data write.
        LONG prior=0;
        if(!rendererState.TryWriteDeadline(drawArm,reinterpret_cast<volatile LONG*>(engine+0x587478),before,replacement,prior)){
            drawReason="paused: renderer reset before restore draw intervention";return;
        }
        ++counters.draw_attempts;counters.last_draw_before=before;
        drawChanged=prior==before;drawReason=drawChanged?"one tick draw settling applied after verified single-player restore":"paused: draw deadline changed before compare-exchange";
        counters.last_draw_after=*reinterpret_cast<int*>(engine+0x587478);if(drawChanged)++counters.draw_changes;
    }else drawReason="verified restore: draw deadline already settled/outside measured range";
}
void LevelShutdown() {
    if(!Owner()||stopped)return;drawArm.Cancel();mapKnown=false;mapBinding.Suspend();worldKnown=false;worldProfileVerified=false;redownload=false;
    lightingBase=sourceBase=NULL;surfaces=lightingBytes=0;activationClients=0;numericIdentityPending=true;
    // Retain the read lock and exact numeric entries across same-map restores.
    // LevelInit validates path identity; context generations reject stale worlds.
}
void Stop() {
    if(!Owner()||stopped)return;stopped=true;InterlockedExchange(&active,0);drawArm.Cancel();redownload=false;mapKnown=false;worldKnown=false;
    if(displayInstalled&&cvar){cvar->RemoveConsoleDisplayFunc(&display);displayInstalled=false;}
    if(callbacks){if(cvar)cvar->RemoveGlobalChangeCallback(CvarChanged);if(materials){materials->RemoveReleaseFunc(Released);materials->RemoveRestoreFunc(Restored);}}
    if(ambientCache)ambientCache->SetEnabled(false);styleCache.Clear();CloseDependencies();lockedMap.Close();lockedEngine.Close();mapBinding.Reject();
    // Stop never hot-unpatches a running engine. Resident inactive thunks call
    // the retained originals before touching any borrowed interface/cache.
    client=NULL;cvar=NULL;materials=NULL;filesystem=NULL;studio=NULL;hardware=NULL;
}
bool RequiresResidence(){return resident;}
bool GetStats(Stats&out){
    if(!Owner())return false;out=counters;
    out.ambient_entries=ambientCache?static_cast<unsigned>(ambientCache->Size()):0;
    out.ambient_verified=ambientCache?static_cast<unsigned>(ambientCache->VerifiedCount()):0;
    out.ambient_cvar_changes=static_cast<unsigned>(InterlockedCompareExchange(&ambientCvarChanges,0,0));
    out.lightmap_entries=static_cast<unsigned>(styleCache.Count());out.lightmap_bytes=static_cast<unsigned>(styleCache.Bytes());return true;
}
}}
#else
#include <stdio.h>
#include <string.h>
#include <limits.h>
#include <dlfcn.h>
#include <xmmintrin.h>
#include <new>
#include "../sgt_posix.h"
#include "native_runtime.h"
#include "writable_range.h"
#include "draw_policy.h"
#include "idle_detour.h"
#include "ambient_cache.h"
#include "ambient_context_state.h"
#include "native_fp.h"
#include "lightstyle_cache_core.h"
#include "native_safety.h"
#include "read_locked_map.h"
#include "map_binding.h"
#include "numeric_validation_fp.h"
#include "numeric_context_reset.h"
#include "../engine_patches.h"
#include "../loaded_image_guard.h"
#include "../hitch/hitch_profiler.h"
#include "cdll_int.h"
#include "filesystem.h"
#include "icvar.h"
#include "istudiorender.h"
#include "tier1/convar.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/materialsystem_config.h"
#include "materialsystem/imaterialsystemhardwareconfig.h"

namespace sgt { namespace native {
// Exact Sep 29 2014 Linux engine.so RVAs (Depot 243734, manifest 2038873838433757169)
static const unsigned kWorldRva = 0x00c32b74u;
static const unsigned kIntervalRva = 0x00c32b78u;
static const unsigned kHostTickRva = 0x00c32f40u;
static const unsigned kDrawDeadlineRva = 0x00c31650u;
static const unsigned kDrawSetterRva = 0x003ab1a2u;
static const unsigned kOverrideModelRva = 0x00c2f5c0u;
static const unsigned kAmbientSamplesRva = 0x00a40380u;
static const unsigned kLightStylesRva = 0x00c50280u;
static const unsigned kPow2Rva = 0x00a41c80u;
static const unsigned kLightmapOutRva = 0x00b2f1a0u;
static const unsigned kAmbientRva = 0x004859a0u;
static const unsigned kAmbientCallerRva = 0x00486729u;
static const unsigned kStyleRva = 0x00436a30u;
static const unsigned kStyleCaller1Rva = 0x00438624u;
static const unsigned kStyleCaller2Rva = 0x004388d9u;

typedef void (__attribute__((regparm(2))) *AmbientFunction)(const void*, void*);
typedef void (__attribute__((regparm(3))) *StyleFunction)(void*, bool, bool, int, bool);

static IVEngineClient* client = NULL;
static ICvar* cvar = NULL;
static IMaterialSystem* materials = NULL;
static IFileSystem* filesystem = NULL;
static IStudioRender* studio = NULL;
static IMaterialSystemHardwareConfig* hardware = NULL;
static unsigned char* engine = NULL;
static uint32_t owner = 0;
static bool initialized = false, stopped = false, everLevel = false;
static bool requested[SGT_SETTING_COUNT] = {}, resident = false, callbacks = false;
static bool engineKnown = false, mapKnown = false, drawReady = false, drawChanged = false;
static bool backgroundMode = true;
static RestoreDrawArm drawArm;
static int activationClients = 0;
static char mapName[64] = {}, mapPath[4096] = {};
static const char* engineReason = "unavailable: native runtime not initialized";
static const char* ambientReason = "disabled: exact ambient cache requested off";
static const char* styleReason = "disabled: exact CPU lightmap cache requested off";
static const char* drawReason = "disabled: restore draw deadline requested off";
static gh_style::ReadLockedMap lockedMap, lockedEngine;
static gh_style::ReadLockedMap dependencyLocks[16];
static char dependencyPaths[16][4096] = {};
static MapBindingState mapBinding;
static bool dependenciesKnown = false, numericIdentityPending = true;
static LightingVariant numericVariant = kLightingUnknown;
static const char* mapReason = "paused: no catalogued level identity";
static const char* dependencyReason = "paused: map dependencies not verified";
static const char* variantReason = "paused: active lighting variant not verified";
static const char* worldReason = "paused: no bounded world lightdata binding";
static WorldProfileProof worldProof;
static WorldProfileToken provedWorld = {};
static uint32_t levelGeneration = 0;
static volatile int active = 0, materialGeneration = 1, ambientCvarChanges = 0;
static RendererEpochGate rendererState;
static IdleDetour ambientDetour, styleDetour;
static AmbientFunction ambientOriginal = NULL;
static StyleFunction styleOriginal = NULL;
static gh_ambient::Cache* ambientCache = NULL;
static gh_style::ShadowCache styleCache;
static bool ambientInstalled = false, styleInstalled = false, ambientWrong = false, styleWrong = false;
static ConVar *radiosity = NULL, *samples = NULL, *traces = NULL, *average = NULL;
static ConVar *lightmap = NULL, *lightstyle = NULL, *averageMap = NULL;
static bool powKnown = false;
static unsigned char pow2[1024] = {};
typedef AmbientContextSnapshots<sizeof(MaterialSystem_Config_t)> AmbientSnapshots;
static AmbientSnapshots ambientInputs;
static bool redownload = false, worldKnown = false, worldProfileVerified = false, powPending = false;
static unsigned char *lightingBase = NULL, *sourceBase = NULL;
static size_t surfaces = 0, lightingBytes = 0;
static Stats counters = {};

static bool Owner() { return owner && owner == posix::CurrentThreadId(); }
static bool Readable(const void* p, size_t bytes) { return posix::ReadableBytes(p, bytes) == bytes; }
static bool Writable(const void* p, size_t bytes) { return WritableRange(p, bytes); }
static unsigned short X87Status() {
    unsigned short s = 0;
    asm volatile("fnstsw %0" : "=m"(s));
    return s;
}
static unsigned X87Control() { return ReadX87Control(); }
static bool Masked(unsigned mxcsr, unsigned control) {
    return (mxcsr & 0x1f80u) == 0x1f80u && (control & 0x3fu) == 0x3fu;
}
static bool SupportedClient() {
    return client && client->GetMaxClients() == 1 && !client->IsPlayingDemo() && mapBinding.MatchesClient(client->GetLevelName());
}
static bool BaseNumericClient() { return mapKnown && dependenciesKnown && SupportedClient(); }
static bool NumericClient() { return BaseNumericClient() && mapBinding.NumericReady(); }
static bool Pin() {
    if (resident) return true;
    if (!posix::PinAddress(reinterpret_cast<const void*>(&Pin))) return false;
    resident = true; return true;
}
static bool CheckEngine() {
    if (!engineKnown || engine != reinterpret_cast<unsigned char*>(posix::FindModuleBase("engine.so", NULL, 0))) return false;
    unsigned mismatch = 0;
    if (!CheckEngineLoadedCode(engine, &mismatch)) { engineReason = "conflict: engine code outside composed exact manifest"; return false; }
    return true;
}
static bool FreshMenu() {
    return Owner() && !everLevel && client && !client->IsConnected() && !client->IsInGame() && engineKnown &&
        Readable(engine + kWorldRva, 4) && !*reinterpret_cast<void**>(engine + kWorldRva);
}
static void ResetNumeric(bool resetInputs = true) {
    ResetNumericContexts(ambientCache, styleCache, ambientInputs, worldProof, resetInputs);
    __sync_fetch_and_add(&materialGeneration, 1);
    redownload = false; worldKnown = false; worldProfileVerified = false;
    lightingBase = sourceBase = NULL; surfaces = lightingBytes = 0;
    powKnown = false; powPending = false; numericVariant = kLightingUnknown;
    memset(&provedWorld, 0, sizeof(provedWorld));
}
static void CloseDependencies() {
    for (unsigned i = 0; i < 16; ++i) { dependencyLocks[i].Close(); dependencyPaths[i][0] = 0; }
    dependenciesKnown = false;
}
static bool ResolveLoose(const char* relative, char resolved[4096]) {
    if (!filesystem || !relative) return false;
    char path[4096] = {};
    PathTypeQuery_t kind = PATH_IS_NORMAL;
    if (!filesystem->RelativePathToFullPath(relative, "GAME", path, sizeof(path), FILTER_NONE, &kind) || kind != PATH_IS_NORMAL)
        return false;
    posix::CopyTrunc(resolved, 4096, path);
    return resolved[0] != 0;
}
static bool DependencyNamespace(const CatalogEntry& entry) {
    if (!filesystem || !entry.dependenciesSupported || entry.dependencyCount > 16) {
        dependencyReason = "paused: catalog dependency profile unsupported"; return false;
    }
    char wildcard[128]; snprintf(wildcard, sizeof(wildcard), "maps/%s_l_*.lmp", entry.name);
    bool seen[16] = {}; bool okay = true; unsigned visits = 0;
    FileFindHandle_t handle = FILESYSTEM_INVALID_FIND_HANDLE;
    const char* name = filesystem->FindFirstEx(wildcard, "GAME", &handle);
    while (name) {
        if (++visits > 64 || filesystem->FindIsDirectory(handle)) { okay = false; break; }
        size_t match = entry.dependencyCount;
        for (size_t i = 0; i < entry.dependencyCount; ++i)
            if (!strcasecmp(name, entry.dependencies[i].name)) { match = i; break; }
        if (match == entry.dependencyCount) { okay = false; break; }
        seen[match] = true; name = filesystem->FindNext(handle);
    }
    if (handle != FILESYSTEM_INVALID_FIND_HANDLE) filesystem->FindClose(handle);
    for (size_t i = 0; i < entry.dependencyCount; ++i) if (!seen[i]) okay = false;
    if (!okay) dependencyReason = "paused: GAME external lump namespace differs from catalog";
    return okay;
}
static bool DependencyHeader(size_t index, const CatalogDependency& dep) {
    unsigned char header[20];
    return dependencyLocks[index].Size() == dep.fileBytes && dependencyLocks[index].ReadAt(0, header, sizeof(header)) &&
        BspRead32(header) == dep.lumpOffset && BspRead32(header + 4) == dep.lumpId &&
        BspRead32(header + 8) == dep.lumpVersion && BspRead32(header + 12) == dep.lumpLength &&
        BspRead32(header + 16) == dep.mapRevision && dep.lumpId == 0 && dep.lumpVersion == 0;
}
static bool LockDependencies(const CatalogEntry& entry, bool& continuous) {
    if (!DependencyNamespace(entry)) return false;
    char resolved[16][4096] = {};
    for (size_t i = 0; i < entry.dependencyCount; ++i) {
        char relative[128]; snprintf(relative, sizeof(relative), "maps/%s", entry.dependencies[i].name);
        if (!ResolveLoose(relative, resolved[i])) {
            dependencyReason = "paused: external lump must resolve to a loose GAME file"; return false;
        }
        if (!dependencyLocks[i].IsOpen() || strcmp(dependencyPaths[i], resolved[i]) || !dependencyLocks[i].SamePath(resolved[i]))
            continuous = false;
    }
    if (!continuous) CloseDependencies();
    for (size_t i = 0; i < entry.dependencyCount; ++i) {
        if (!dependencyLocks[i].IsOpen() && !dependencyLocks[i].Open(resolved[i], entry.dependencies[i].sha256)) {
            dependencyReason = "paused: external lump SHA/file identity refused"; return false;
        }
        posix::CopyTrunc(dependencyPaths[i], sizeof(dependencyPaths[i]), resolved[i]);
        if (!DependencyHeader(i, entry.dependencies[i])) {
            dependencyReason = "paused: external lump held header refused"; return false;
        }
    }
    if (!DependencyNamespace(entry)) return false;
    dependencyReason = "exact GAME external lump namespace and held identities verified";
    return true;
}
static bool SameProfile(const BspProfile& a, const BspProfile& b) {
    return a.fileBytes == b.fileBytes && a.version == b.version && a.mapRevision == b.mapRevision &&
        !memcmp(&a.lightingLdr, &b.lightingLdr, sizeof(BspLump)) && !memcmp(&a.lightingHdr, &b.lightingHdr, sizeof(BspLump)) &&
        !memcmp(&a.facesLdr, &b.facesLdr, sizeof(BspLump)) && !memcmp(&a.facesHdr, &b.facesHdr, sizeof(BspLump));
}
static void RejectMap(const char* reason) {
    ResetNumeric(); CloseDependencies(); lockedMap.Close(); mapPath[0] = 0; mapBinding.Reject(); mapKnown = false; mapReason = reason;
}
static bool ResolveAndLockMap() {
    const CatalogEntry* entry = FindCatalogMap(mapName);
    if (!entry) { RejectMap("paused: map absent from exact loose BSP catalog"); return false; }
    char relative[128]; snprintf(relative, sizeof(relative), "maps/%s.bsp", entry->name);
    char resolved[4096] = {};
    if (!ResolveLoose(relative, resolved)) { RejectMap("paused: catalog BSP must resolve to a loose GAME file"); return false; }
    bool continuous = mapBinding.RetainedEntry() == entry && lockedMap.IsOpen() && !strcmp(mapPath, resolved) && lockedMap.SamePath(resolved);
    if (!continuous) {
        ResetNumeric(); CloseDependencies(); lockedMap.Close(); mapPath[0] = 0;
        if (!lockedMap.Open(resolved, entry->sha256)) { RejectMap("paused: exact catalog BSP SHA/file identity refused"); return false; }
        posix::CopyTrunc(mapPath, sizeof(mapPath), resolved);
    }
    unsigned char header[kBspHeaderBytes]; BspProfile profile = {};
    if (!lockedMap.ReadAt(0, header, sizeof(header)) || !ParseBspProfile(header, sizeof(header), lockedMap.Size(), profile) || !SameProfile(profile, entry->profile)) {
        RejectMap("paused: held BSP descriptors differ from catalog"); return false;
    }
    const bool deps = LockDependencies(*entry, continuous);
    if (!deps) { ResetNumeric(); CloseDependencies(); continuous = false; }
    if (mapBinding.Bind(entry, continuous)) ResetNumeric();
    mapKnown = true; dependenciesKnown = deps; numericIdentityPending = false;
    mapReason = "exact catalog loose BSP identity verified";
    return true;
}
static bool EnsureNumericIdentity() {
    if (!mapKnown || !dependenciesKnown) return false;
    if (!numericIdentityPending) return true;
    numericIdentityPending = false;
    const CatalogEntry* entry = mapBinding.RetainedEntry();
    bool okay = entry && lockedMap.SamePath(mapPath) && DependencyNamespace(*entry);
    if (okay) {
        for (size_t i = 0; i < entry->dependencyCount; ++i) {
            char relative[128]; char resolved[4096] = {};
            snprintf(relative, sizeof(relative), "maps/%s", entry->dependencies[i].name);
            if (!ResolveLoose(relative, resolved) || strcmp(resolved, dependencyPaths[i]) || !dependencyLocks[i].SamePath(resolved)) {
                okay = false; break;
            }
        }
    }
    if (!okay) {
        dependencyReason = "paused: map/dependency identity changed before numeric work";
        ResetNumeric(); dependenciesKnown = false; return false;
    }
    return true;
}
static LightingVariant CurrentVariant(BspLump& lump) {
    const CatalogEntry* entry = mapBinding.RetainedEntry();
    if (!entry || !client) { memset(&lump, 0, sizeof(lump)); return kLightingUnknown; }
    return SelectLightingVariant(entry->profile, hardware != NULL, hardware && hardware->GetHDREnabled(), client->MapHasHDRLighting(), lump);
}
static bool NumericVariant(bool synchronize) {
    BspLump lump = {};
    const LightingVariant selected = CurrentVariant(lump);
    if (selected == kLightingUnknown) {
        if (synchronize) variantReason = "paused: actual hardware/map lighting variant is unavailable";
        if (synchronize && numericVariant != kLightingUnknown) ResetNumeric();
        return false;
    }
    if (!synchronize) return numericVariant == selected;
    if (numericVariant != kLightingUnknown && numericVariant != selected) ResetNumeric();
    numericVariant = selected;
    variantReason = selected == kLightingHdr ? "actual HDR source selected" : "actual LDR source selected";
    return true;
}
static bool ReadWorldToken(WorldProfileToken& token) {
    memset(&token, 0, sizeof(token));
    unsigned char* world = *reinterpret_cast<unsigned char**>(engine + kWorldRva);
    if (!Readable(world, 0x9c)) return false;
    const int count = *reinterpret_cast<int*>(world + 0x70);
    const uintptr_t records = reinterpret_cast<uintptr_t>(*reinterpret_cast<void**>(world + 0x7c));
    const uintptr_t source = reinterpret_cast<uintptr_t>(*reinterpret_cast<void**>(world + 0x98));
    if (count < 1 || !records || !source) return false;
    token.world = reinterpret_cast<uintptr_t>(world);
    token.records = records; token.source = source; token.count = count;
    token.level = levelGeneration; token.renderer = rendererState.Generation();
    token.variant = numericVariant; token.opaque = world[0x84];
    return true;
}
static bool ValidateNumericWorld(void* request) {
    const bool synchronize = *static_cast<const bool*>(request);
    if (!BaseNumericClient() || !rendererState.Available()) return false;
    if (synchronize && !EnsureNumericIdentity()) return false;
    if (!NumericVariant(synchronize)) return false;
    WorldProfileToken token = {};
    if (!ReadWorldToken(token)) {
        if (synchronize) { worldProfileVerified = false; worldReason = "paused: loaded world lighting is not ready"; }
        return false;
    }
    if (!synchronize) return mapBinding.NumericReady() && worldProof.Verified(token);
    if (worldProof.Attempted(token)) return mapBinding.NumericReady() && worldProof.Verified(token);
    BspLump selected = {};
    const LightingVariant variant = CurrentVariant(selected);
    if (variant != numericVariant || !selected.length) return false;
    if (SupportedWorldLightingLayout(token.opaque) && token.count <= gh_style::ShadowCache::kEntries &&
        (!Readable(reinterpret_cast<void*>(token.records), size_t(token.count) * 32) ||
         !Readable(reinterpret_cast<void*>(token.source), selected.length))) {
        worldProfileVerified = false; worldReason = "paused: loaded world lighting pages are not ready"; return false;
    }
    bool verified = false;
    const char* reason = "paused: opaque nonzero world lighting layout unsupported";
    if (SupportedWorldLightingLayout(token.opaque)) {
        reason = "paused: world surface records exceed supported bounds";
        if (token.count <= gh_style::ShadowCache::kEntries) {
            unsigned char scratch[65536];
            verified = ExactBspSource(lockedMap, selected, reinterpret_cast<void*>(token.source), true, scratch, sizeof(scratch));
            reason = "paused: loaded lighting differs from selected held BSP source";
        }
    }
    if (!rendererState.Available() || token.renderer != rendererState.Generation()) {
        worldProfileVerified = false; worldReason = "paused: renderer epoch changed during loaded-source proof"; return false;
    }
    if (!verified) { ResetNumeric(false); numericVariant = variant; mapBinding.RejectNumericSource(); }
    else mapBinding.Bind(mapBinding.RetainedEntry(), true);
    worldProof.Record(token, verified); worldProfileVerified = verified;
    if (verified) {
        provedWorld = token;
        worldReason = variant == kLightingHdr ? "exact loaded HDR RGBExp32 bytes verified" : "exact loaded LDR RGBExp32 bytes verified";
    } else {
        worldReason = reason;
    }
    return verified;
}
static __attribute__((noinline)) bool ValidateWorldPreservingFp(bool synchronize) {
    return RunNumericValidationPreservingFp(ValidateNumericWorld, &synchronize);
}
static void Released() { if (!__sync_val_compare_and_swap(&active, 0, 0)) return; rendererState.Released(); }
static void Restored(int) { if (!__sync_val_compare_and_swap(&active, 0, 0)) return; rendererState.Restored(); }
static void ModeChanged() { if (!__sync_val_compare_and_swap(&active, 0, 0)) return; rendererState.Changed(); }
static void CvarChanged(IConVar* v, const char*, float) {
    if (!__sync_val_compare_and_swap(&active, 0, 0) || !v) return;
    const char* n = v->GetName(); if (!n) return;
    if (!strcmp(n, "r_shadows_gamecontrol")) return;
    if (!strncmp(n, "mat_", 4) || !strncmp(n, "r_", 2) || !strcmp(n, "gamma") || !strcmp(n, "brightness") || !strcmp(n, "building_cubemaps")) {
        __sync_fetch_and_add(&materialGeneration, 1);
        __sync_fetch_and_add(&ambientCvarChanges, 1);
    }
}
static bool AddCallbacks() {
    if (callbacks) return true;
    if (!materials || !cvar || !Pin()) return false;
    materials->AddReleaseFunc(Released);
    materials->AddRestoreFunc(Restored);
    materials->AddModeChangeCallBack(ModeChanged);
    cvar->InstallGlobalChangeCallback(CvarChanged);
    callbacks = true; return true;
}
static bool AmbientContext(gh_ambient::Context& out, bool synchronize) {
    if (!Masked(_mm_getcsr(), X87Control())) return false;
    if (!BaseNumericClient() || !rendererState.Available() ||
        radiosity->GetInt() != 4 || traces->GetInt() != 0 || *reinterpret_cast<void**>(engine + kOverrideModelRva) ||
        !*reinterpret_cast<void**>(engine + kWorldRva) || studio->GetNumAmbientLightSamples() != 6) return false;
    const int rays = *reinterpret_cast<int*>(engine + kAmbientSamplesRva);
    if (rays < 1 || rays > 162 || samples->GetInt() != rays) return false;
    const int avg = average->GetInt();
    const MaterialSystem_Config_t& config = materials->GetCurrentConfigForVideoCard();
    const Vector* dirs = studio->GetAmbientLightDirections();
    if (!Readable(dirs, 72)) return false;
    if (synchronize) {
        const unsigned changed = ambientInputs.Synchronize(avg, engine + kLightStylesRva, &config, dirs);
        if (changed & AmbientSnapshots::kAverage) { ++counters.ambient_average_changes; __sync_fetch_and_add(&materialGeneration, 1); }
        if (changed & AmbientSnapshots::kStyles) { ++counters.ambient_style_changes; __sync_fetch_and_add(&materialGeneration, 1); }
        if (changed & AmbientSnapshots::kConfig) { ++counters.ambient_config_changes; rendererState.Changed(); }
        if (changed & AmbientSnapshots::kDirections) { ++counters.ambient_direction_changes; rendererState.Changed(); }
    } else if (!ambientInputs.Matches(avg, engine + kLightStylesRva, &config, dirs)) {
        return false;
    }
    if (!ValidateWorldPreservingFp(synchronize)) return false;
    out.known = true;
    memcpy(out.map_sha256, mapBinding.RetainedEntry()->profileDigest, 32);
    out.sample_count = rays;
    out.radiosity_mode = 4;
    out.material_generation = __sync_val_compare_and_swap(&materialGeneration, 0, 0);
    out.renderer_generation = rendererState.Generation();
    out.mxcsr = _mm_getcsr();
    out.x87control = X87Control();
    out.x87status = X87Status();
    return Masked(out.mxcsr, out.x87control);
}
static __attribute__((noinline, regparm(2))) void AmbientHook(const void* point, void* output) {
    sgt::hitch::Scope trace("engine.ambient_numeric", "qualified hook RVA; caller 0x486729", __FILE__, __LINE__, SGT_TRACE_AGGREGATE | SGT_TRACE_DEEP);
    if (!__sync_val_compare_and_swap(&active, 0, 0) || !Owner()) { ambientOriginal(point, output); return; }
    ++counters.ambient_calls;
    if (!ambientInstalled || !requested[SGT_SETTING_AMBIENT] || ambientWrong || !ambientCache ||
        __builtin_return_address(0) != engine + kAmbientCallerRva) {
        ++counters.ambient_original; ambientOriginal(point, output); return;
    }
    gh_ambient::Context context;
    if (!Readable(point, 12) || !Writable(output, 72) || !AmbientContext(context, true)) {
        ++counters.ambient_original; ambientOriginal(point, output); return;
    }
    ambientCache->SetContext(context);
    gh_ambient::PointBits key; gh_ambient::ColorBits value;
    memcpy(&key, point, sizeof(key)); unsigned post = 0;
    if (context.mxcsr != _mm_getcsr() || context.x87status != X87Status()) {
        ++counters.ambient_original; ambientOriginal(point, output); return;
    }
    if (ambientCache->TryReuse(key, value, post)) {
        ++counters.ambient_reused; memcpy(output, &value, sizeof(value)); _mm_setcsr(post); return;
    }
    ++counters.ambient_original;
    ambientOriginal(point, output);
    const unsigned postMxcsr = _mm_getcsr();
    const unsigned short postX87 = X87Status();
    memcpy(&value, output, sizeof(value));
    const unsigned postControl = X87Control();
    const bool fpCompatible = postX87 == context.x87status && postControl == context.x87control && ((postMxcsr ^ context.mxcsr) & ~0x3fu) == 0;
    if (!fpCompatible) ++counters.ambient_fp_rejected;
    counters.ambient_pre_mxcsr = context.mxcsr; counters.ambient_post_mxcsr = postMxcsr;
    counters.ambient_pre_control = context.x87control; counters.ambient_post_control = postControl;
    counters.ambient_pre_status = context.x87status; counters.ambient_post_status = postX87;
    counters.ambient_material_generation = static_cast<unsigned>(context.material_generation);
    counters.ambient_renderer_generation = static_cast<unsigned>(context.renderer_generation);
    ambientCache->Store(key, value, postMxcsr, fpCompatible);
    if (ambientCache->Blocked()) {
        ++counters.ambient_wrong; ambientWrong = true;
        ambientReason = "conflict: exact ambient output/FP mismatch; restart required";
    }
}
static void PrepareWorld() {
    sgt::hitch::Scope trace("engine.loaded_world_source_proof", "qualified world profile", __FILE__, __LINE__, 0);
    worldKnown = false; lightingBase = sourceBase = NULL; surfaces = lightingBytes = 0;
    if (!ValidateWorldPreservingFp(true)) return;
    const CatalogEntry* entry = mapBinding.RetainedEntry();
    const BspLump& selected = numericVariant == kLightingHdr ? entry->profile.lightingHdr : entry->profile.lightingLdr;
    lightingBase = reinterpret_cast<unsigned char*>(provedWorld.records);
    sourceBase = reinterpret_cast<unsigned char*>(provedWorld.source);
    surfaces = provedWorld.count; lightingBytes = selected.length;
    worldKnown = true; powPending = true;
}
struct StyleInputs { size_t index, sourceBytes, layerBytes; unsigned layers; const void* source; const void* output[4]; gh_style::Key key; };
static bool InputsFor(void* lighting, bool computeLm, bool computeBump, int size, bool hasBump, StyleInputs& in) {
    if (!worldKnown || styleWrong || styleCache.Blocked() || !NumericClient() || !rendererState.Available() ||
        !worldProof.Verified(provedWorld) || provedWorld.renderer != rendererState.Generation() || size < 1 || size > 16384 || (!computeLm && !computeBump) ||
        lightmap->GetInt() != -1 || lightstyle->GetInt() != -1 || averageMap->GetInt() != 0) return false;
    const uintptr_t at = reinterpret_cast<uintptr_t>(lighting), base = reinterpret_cast<uintptr_t>(lightingBase), delta = at - base;
    if (at < base || delta >= surfaces * 32 || (delta & 31) || !Readable(lighting, 32)) return false;
    unsigned char* p = static_cast<unsigned char*>(lighting);
    unsigned count = 0; while (count < 4 && p[0x18 + count] != 255) ++count;
    if (!count) return false;
    in.index = delta / 32; in.layers = computeBump ? 4 : 1; in.layerBytes = size_t(size) * 16;
    in.sourceBytes = size_t(size) * 4 * (hasBump ? 4 : 1) * count;
    in.source = *reinterpret_cast<const void**>(p + 0x1c);
    const uintptr_t src = reinterpret_cast<uintptr_t>(in.source), srcbase = reinterpret_cast<uintptr_t>(sourceBase);
    if (src < srcbase || in.sourceBytes > lightingBytes || src - srcbase > lightingBytes - in.sourceBytes) return false;
    memset(&in.key, 0, sizeof(in.key));
    in.key.size = size; in.key.flags = (computeLm ? 1u : 0u) | (computeBump ? 2u : 0u) | (hasBump ? 4u : 0u);
    memcpy(&in.key.styleIds, p + 0x18, 4);
    for (unsigned i = 0; i < count; ++i) in.key.styleValues[i] = reinterpret_cast<uint32_t*>(engine + kLightStylesRva)[p[0x18 + i]];
    in.key.mxcsr = _mm_getcsr(); in.key.x87control = X87Control(); in.key.x87status = X87Status();
    if (!gh_style::MaskedEnvironment(in.key)) return false;
    for (unsigned i = 0; i < 4; ++i) in.output[i] = engine + kLightmapOutRva + i * 0x40000;
    return gh_style::CanonicalInput(in.output, size, in.layers);
}
static __attribute__((noinline, regparm(3))) void StyleHook(void* lighting, bool computeLm, bool computeBump, int size, bool hasBump) {
    sgt::hitch::Scope trace("engine.lightstyle_numeric", "qualified callers 0x438624/0x4388d9", __FILE__, __LINE__, SGT_TRACE_AGGREGATE | SGT_TRACE_DEEP);
    if (!__sync_val_compare_and_swap(&active, 0, 0) || !Owner()) { styleOriginal(lighting, computeLm, computeBump, size, hasBump); return; }
    ++counters.lightmap_calls;
    if (!styleInstalled || !requested[SGT_SETTING_LIGHTMAPS] || !redownload || styleWrong) {
        ++counters.lightmap_original; styleOriginal(lighting, computeLm, computeBump, size, hasBump); return;
    }
    const void* ret = __builtin_return_address(0);
    const bool known = ret == engine + kStyleCaller1Rva || ret == engine + kStyleCaller2Rva;
    if (!known) {
        ++counters.lightmap_original; styleOriginal(lighting, computeLm, computeBump, size, hasBump); return;
    }
    if (powPending) {
        if (!powKnown || memcmp(pow2, engine + kPow2Rva, sizeof(pow2))) {
            memcpy(pow2, engine + kPow2Rva, sizeof(pow2)); powKnown = true; styleCache.Clear();
        }
        powPending = false;
    }
    StyleInputs in = {};
    bool eligible = InputsFor(lighting, computeLm, computeBump, size, hasBump, in);
    bool hit = eligible && styleCache.Matches(in.index, in.key, in.source, in.sourceBytes, in.layerBytes, in.layers);
    const unsigned preMxcsr = _mm_getcsr();
    const unsigned short preX87 = X87Status();
    if (eligible && (in.key.mxcsr != preMxcsr || in.key.x87status != preX87)) { eligible = false; hit = false; }
    if (eligible && hit) {
        void* out[4]; for (unsigned i = 0; i < 4; ++i) out[i] = const_cast<void*>(in.output[i]);
        unsigned post = 0;
        if (styleCache.TryReuse(in.index, in.key, in.source, in.sourceBytes, out, in.layerBytes, in.layers, post)) {
            ++counters.lightmap_reused; _mm_setcsr(post); return;
        }
    }
    ++counters.lightmap_original;
    styleOriginal(lighting, computeLm, computeBump, size, hasBump);
    const unsigned postMxcsr = _mm_getcsr();
    const unsigned short postX87 = X87Status();
    if (eligible) {
        const bool fpCompatible = postX87 == preX87 && X87Control() == in.key.x87control && ((postMxcsr ^ preMxcsr) & ~0x3fu) == 0;
        if (!RecordStyleOriginal(styleCache, in.index, in.key, in.source, in.sourceBytes,
            in.output, in.layerBytes, in.layers, hit, postMxcsr, fpCompatible)) {
            ++counters.lightmap_wrong; styleWrong = true;
            styleReason = "conflict: exact lightmap CPU output/FP mismatch; restart required";
        }
    }
}
static void Console(const char* text) {
    if (!__sync_val_compare_and_swap(&active, 0, 0) || !Owner() || !text || !styleInstalled || !requested[SGT_SETTING_LIGHTMAPS]) return;
    if (strstr(text, "Redownloading all lightmaps")) { numericIdentityPending = true; PrepareWorld(); redownload = true; }
    if (redownload && strstr(text, "R_RedownloadAllLightmaps took")) { redownload = false; worldKnown = false; }
}
class Display : public IConsoleDisplayFunc {
public:
    virtual void ColorPrint(const Color&, const char* t) { Console(t); }
    virtual void Print(const char* t) { Console(t); }
    virtual void DPrint(const char* t) { Console(t); }
};
static Display display;
static bool displayInstalled = false;

static bool Install(IdleDetour& detour, unsigned rva, void* replacement, const unsigned char* expected, unsigned length, void** original) {
    if (!FreshMenu() || !CheckEngine() || !Pin()) return false;
    // A detour prepared by an earlier refused attempt is reused: same target,
    // replacement and trampoline. InstallFrozen compares the original bytes again.
    if (!detour.Prepared() && !detour.Prepare(engine + rva, replacement, expected, length)) return false;
    *original = detour.Original();
    if (!RegisterOwnedEngineMutation(engine, rva, length, detour.original(), detour.patched(), &detour)) return false;
    const bool okay = detour.InstallFrozen();
    if (!detour.Installed()) UnregisterOwnedEngineMutation(engine, rva, &detour);
    return okay;
}
static bool DetourOwned(const IdleDetour& detour, unsigned rva) {
    return detour.Installed() && Readable(engine + rva, detour.length()) && !memcmp(engine + rva, detour.patched(), detour.length());
}
static CreateInterfaceFn ModuleFactory(const char* basename) {
    char modPath[4096] = {};
    if (!posix::FindModuleBase(basename, modPath, sizeof(modPath)) || !modPath[0]) return NULL;
    void* h = dlopen(modPath, RTLD_LAZY | RTLD_NOLOAD);
    if (!h) return NULL;
    return reinterpret_cast<CreateInterfaceFn>(dlsym(h, "CreateInterface"));
}
static bool AmbientInstall() {
    if (ambientInstalled) return true;
    if (!FreshMenu()) { ambientReason = "paused: ambient install requires fresh menu before first map"; return false; }
    if (!cvar || !materials) { ambientReason = "unavailable: ambient SDK dependencies missing"; return false; }
    CreateInterfaceFn factory = ModuleFactory("studiorender.so");
    studio = factory ? static_cast<IStudioRender*>(factory(STUDIO_RENDER_INTERFACE_VERSION, NULL)) : NULL;
    radiosity = cvar->FindVar("r_radiosity");
    samples = cvar->FindVar("r_lightcache_numambientsamples");
    traces = cvar->FindVar("r_visualizelighttraces");
    average = cvar->FindVar("r_avglight");
    if (!studio || !radiosity || !samples || !traces || !average || studio->GetNumAmbientLightSamples() != 6) {
        ambientReason = "unavailable: ambient sample/SDK ABI dependencies missing"; return false;
    }
    try { if (!ambientCache) ambientCache = new gh_ambient::Cache(); }
    catch (const std::bad_alloc&) { ambientReason = "unavailable: ambient cache allocation failed"; return false; }
    if (!AddCallbacks()) { ambientReason = "unavailable: resident material guards could not initialize"; return false; }
    const unsigned char expected[8] = { 0x55, 0x89, 0xe5, 0x57, 0x56, 0x89, 0xc6, 0x53 };
    ambientInstalled = Install(ambientDetour, kAmbientRva, reinterpret_cast<void*>(&AmbientHook), expected, 8, reinterpret_cast<void**>(&ambientOriginal));
    ambientReason = ambientInstalled ? "paused: ambient cache awaits catalogued single-player map" : "unavailable: exact ambient bootstrap/manifest refused";
    return ambientInstalled;
}
static bool StyleInstall() {
    if (styleInstalled) return true;
    if (!FreshMenu()) { styleReason = "paused: CPU lightmap install requires fresh menu before first map"; return false; }
    if (!cvar || !materials) { styleReason = "unavailable: CPU lightmap SDK dependencies missing"; return false; }
    lightmap = cvar->FindVar("r_lightmap");
    lightstyle = cvar->FindVar("r_lightstyle");
    averageMap = cvar->FindVar("r_avglightmap");
    if (!lightmap || !lightstyle || !averageMap || !styleCache.Initialize()) {
        styleReason = "unavailable: CPU lightmap context/cache missing"; return false;
    }
    if (!AddCallbacks()) { styleReason = "unavailable: resident material guards could not initialize"; return false; }
    const unsigned char expected[6] = { 0x55, 0x89, 0xe5, 0x57, 0x56, 0x53 };
    styleInstalled = Install(styleDetour, kStyleRva, reinterpret_cast<void*>(&StyleHook), expected, 6, reinterpret_cast<void**>(&styleOriginal));
    if (styleInstalled && !displayInstalled) { cvar->InstallConsoleDisplayFunc(&display); displayInstalled = true; }
    styleReason = styleInstalled ? "paused: CPU lightmap cache awaits catalogued map/redownload" : "unavailable: exact CPU lightmap bootstrap/manifest refused";
    return styleInstalled;
}

static bool enginePending = false;
static CodeGate engineCode(&CheckEngineLoadedCode);
static void VerifyEngine() {
    if (!enginePending || everLevel) return;
    const PatchGuard guard = engineCode.Read(engine);
    if (guard != GUARD_OK) {
        engineReason = guard == GUARD_EXECUTABLE
            ? "conflict: engine code outside composed exact manifest"
            : "unavailable: engine code could not be verified yet";
        return;
    }
    enginePending = false; engineKnown = true;
    CreateInterfaceFn materialFactory = ModuleFactory("materialsystem.so");
    hardware = materialFactory ? static_cast<IMaterialSystemHardwareConfig*>(materialFactory(MATERIALSYSTEM_HARDWARECONFIG_INTERFACE_VERSION, NULL)) : NULL;
    unsigned char setter[11] = { 0x03, 0x05, 0, 0, 0, 0, 0xa3, 0, 0, 0, 0 };
    const uint32_t tick = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(engine + kHostTickRva));
    const uint32_t deadline = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(engine + kDrawDeadlineRva));
    memcpy(setter + 2, &tick, 4); memcpy(setter + 7, &deadline, 4);
    drawReady = Readable(engine + kDrawSetterRva, sizeof(setter)) &&
        !memcmp(engine + kDrawSetterRva, setter, sizeof(setter)) &&
        Writable(engine + kDrawDeadlineRva, 4);
    engineReason = "exact Linux engine SHA/ELF32/composed executable manifest verified";
    __sync_lock_test_and_set(&active, 1);
}

void Initialize(void* engine_client, void* engine_server, void* cvar_interface, void* material_interface, void* filesystem_interface) {
    (void)engine_server;
    if (initialized) return;
    initialized = true; owner = posix::CurrentThreadId();
    client = static_cast<IVEngineClient*>(engine_client);
    cvar = static_cast<ICvar*>(cvar_interface);
    materials = static_cast<IMaterialSystem*>(material_interface);
    filesystem = static_cast<IFileSystem*>(filesystem_interface);
    char path[4096] = {};
    void* module = posix::FindModuleBase("engine.so", path, sizeof(path));
    if (!module || !path[0]) { engineReason = "unavailable: engine module/path missing"; return; }
    engine = reinterpret_cast<unsigned char*>(module);
    if (!Readable(engine, 4096) || CheckEnginePe(engine, 4096) != GUARD_OK) { engineReason = "unavailable: native engine ELF32/header bounds refused"; return; }
    if (!Readable(engine + kWorldRva, 0x400)) { engineReason = "unavailable: native world/tick data bounds refused"; return; }
    if (!Readable(engine + kAmbientSamplesRva, 4)) { engineReason = "unavailable: native ambient sample-count bounds refused"; return; }
    if (!Readable(engine + kPow2Rva, 1024)) { engineReason = "unavailable: native power-table bounds refused"; return; }
    if (!Writable(engine + kLightmapOutRva, 0x100000)) { engineReason = "unavailable: native lightmap output bank has an unwritable region"; return; }
    if (!Readable(engine + kOverrideModelRva, 4)) { engineReason = "unavailable: native override-model data bounds refused"; return; }
    if (!Readable(engine + kLightStylesRva, 0x400)) { engineReason = "unavailable: native style data bounds refused"; return; }
    if (!lockedEngine.Open(path, posix::LinuxEngineShaExecstackCleared(), posix::LinuxEngineShaPristine())) {
        engineReason = "unavailable: native exact engine SHA-256 refused"; return;
    }
    enginePending = true; VerifyEngine();
}
void Request(unsigned setting, bool enabled) {
    if (!Owner() || stopped || setting >= SGT_SETTING_COUNT) return;
    requested[setting] = enabled; VerifyEngine();
    if (setting == SGT_SETTING_DRAW) {
        if (!enabled) { drawArm.Cancel(); drawReason = "disabled: restore draw deadline requested off"; }
        else if (!engineKnown || !drawReady) drawReason = "unavailable: exact draw setter context refused";
        else if (!callbacks && !FreshMenu()) { drawArm.Cancel(); drawReason = "paused: draw renderer observers require fresh menu before first map"; }
        else if (!AddCallbacks()) { drawArm.Cancel(); drawReason = "unavailable: resident draw renderer guards could not initialize"; }
        else drawReason = "paused: draw deadline awaits verified restore";
    } else if (setting == SGT_SETTING_AMBIENT) {
        if (!enabled) { if (ambientCache) ambientCache->SetEnabled(false); ambientReason = "disabled: exact ambient cache requested off"; }
        else if (engineKnown && !ambientWrong && AmbientInstall()) { ambientCache->SetEnabled(true); }
    } else if (setting == SGT_SETTING_LIGHTMAPS) {
        if (!enabled) { redownload = false; worldKnown = false; styleCache.Clear(); styleReason = "disabled: exact CPU lightmap cache requested off"; }
        else if (engineKnown && !styleWrong) StyleInstall();
    }
}
void Background(bool background) {
    if (!Owner() || stopped) return;
    backgroundMode = background;
    if (background) { drawArm.Cancel(); mapKnown = false; worldKnown = false; worldProfileVerified = false; mapBinding.Suspend(); redownload = false; }
}
ObservedFeature Observe(unsigned setting) {
    ObservedFeature out;
    if (!Owner() || stopped) { out.reason = "unavailable: native runtime stopped/wrong owner thread"; return out; }
    if (!engineKnown) { out.reason = engineReason; return out; }
    const bool wanted = setting < SGT_SETTING_COUNT && requested[setting];
    if (setting == SGT_SETTING_DRAW) {
        out.flags = drawReady ? SGT_FEATURE_AVAILABLE : 0;
        if (wanted && drawReady) {
            if (callbacks && mapKnown && SupportedClient() && activationClients == 1 && rendererState.Available()) {
                out.flags |= SGT_FEATURE_APPLIED | SGT_FEATURE_OWNED; out.effective_value = 1.0f;
            } else {
                out.flags |= SGT_FEATURE_PAUSED;
            }
        }
        out.reason = drawReason;
    } else if (setting == SGT_SETTING_AMBIENT) {
        out.flags = SGT_FEATURE_AVAILABLE;
        if (wanted && ambientInstalled && !ambientWrong) {
            gh_ambient::Context context;
            if (!DetourOwned(ambientDetour, kAmbientRva)) {
                out.flags |= SGT_FEATURE_CONFLICT; out.reason = "conflict: owned ambient detour bytes changed";
            } else {
                out.flags |= SGT_FEATURE_OWNED;
                if (AmbientContext(context, false) && ambientCache && ambientCache->MatchesPolicyContext(context)) {
                    if (ambientCache->VerifiedCount()) {
                        out.flags |= SGT_FEATURE_APPLIED; out.effective_value = 1;
                        out.reason = "exact ambient replay available; original output/FP observations verified";
                    } else {
                        out.flags |= SGT_FEATURE_PAUSED;
                        out.reason = "paused: ambient cache awaiting two compatible originals per entry";
                    }
                } else {
                    out.flags |= SGT_FEATURE_PAUSED;
                    out.reason = !mapKnown ? mapReason : !dependenciesKnown ? dependencyReason : !mapBinding.NumericReady() ? worldReason :
                        numericVariant == kLightingUnknown ? variantReason : "paused: ambient input/FP context differs from last numeric call";
                }
            }
        } else {
            out.reason = ambientReason; if (wanted) out.flags |= SGT_FEATURE_PAUSED;
        }
        if (ambientWrong) out.flags |= SGT_FEATURE_CONFLICT;
    } else if (setting == SGT_SETTING_LIGHTMAPS) {
        out.flags = SGT_FEATURE_AVAILABLE;
        if (wanted && styleInstalled && !styleWrong) {
            if (!DetourOwned(styleDetour, kStyleRva)) {
                out.flags |= SGT_FEATURE_CONFLICT; out.reason = "conflict: owned lightmap detour bytes changed";
            } else {
                out.flags |= SGT_FEATURE_OWNED;
                if (NumericClient() && worldProfileVerified && ValidateWorldPreservingFp(false) && rendererState.Available() &&
                    lightmap->GetInt() == -1 && lightstyle->GetInt() == -1 && averageMap->GetInt() == 0 && Masked(_mm_getcsr(), X87Control())) {
                    out.flags |= SGT_FEATURE_APPLIED; out.effective_value = 1;
                    out.reason = "exact CPU lightmap replay; all original GPU uploads/dlight work retained";
                } else {
                    out.flags |= SGT_FEATURE_PAUSED;
                    out.reason = !mapKnown ? mapReason : !dependenciesKnown ? dependencyReason : !mapBinding.NumericReady() ? worldReason :
                        numericVariant == kLightingUnknown ? variantReason : !worldProfileVerified ? worldReason : "paused: CPU lightmap style/renderer/FP context unsupported";
                }
            }
        } else {
            out.reason = styleReason; if (wanted) out.flags |= SGT_FEATURE_PAUSED;
        }
        if (styleWrong) out.flags |= SGT_FEATURE_CONFLICT;
    }
    return out;
}
void LevelInit(const char* name) {
    sgt::hitch::Scope trace("addon.native_level_init", name, __FILE__, __LINE__, 0);
    if (!Owner() || stopped) return;
    everLevel = true; drawArm.Cancel(); drawChanged = false; redownload = false; worldKnown = false; worldProfileVerified = false; mapKnown = false;
    lightingBase = sourceBase = NULL; surfaces = lightingBytes = 0; activationClients = 0; numericIdentityPending = true; mapBinding.Suspend(); ++levelGeneration;
    if (backgroundMode) { RejectMap("paused: menu/background map uses original engine calculations"); return; }
    if (!engineKnown || !CanonicalName(name, mapName, sizeof(mapName)) || !FindCatalogMap(mapName)) {
        RejectMap("paused: level name is not an approved catalog identity"); return;
    }
    if (requested[SGT_SETTING_DRAW] || requested[SGT_SETTING_AMBIENT] || requested[SGT_SETTING_LIGHTMAPS]) mapKnown = ResolveAndLockMap();
    if (requested[SGT_SETTING_DRAW]) drawReason = mapKnown ? "paused: draw deadline awaits catalogued save restore" : mapReason;
}
void ServerActivate(bool restored_game, int max_clients) {
    sgt::hitch::Scope trace("addon.restore_draw_policy", restored_game ? "restore" : "new map", __FILE__, __LINE__, 0);
    if (!Owner() || stopped) return;
    activationClients = max_clients;
    drawArm.Arm(requested[SGT_SETTING_DRAW] && drawReady && callbacks && mapKnown && restored_game && max_clients == 1 && client && !client->IsPlayingDemo(),
        rendererState.Available(), rendererState.Generation());
}
void GameFrame(bool simulating) {
    if (!Owner() || stopped) return;
    redownload = false; worldKnown = false;
    if (!drawArm.Pending() || !simulating) return;
    if (!client || !client->IsInGame()) return;
    if (!drawArm.Consume(rendererState.Available(), rendererState.Generation())) {
        drawReason = "paused: renderer reset invalidated this restore draw intervention"; return;
    }
    if (!requested[SGT_SETTING_DRAW] || !mapKnown || !lockedMap.SamePath(mapPath) || !SupportedClient() || activationClients != 1 || !CheckEngine()) {
        drawReason = "paused: restore draw context/identity changed"; return;
    }
    const int before = *reinterpret_cast<int*>(engine + kDrawDeadlineRva);
    const int hostTick = *reinterpret_cast<int*>(engine + kHostTickRva);
    uint32_t interval = 0; memcpy(&interval, engine + kIntervalRva, 4);
    int replacement = 0;
    if (DrawDeadlineCandidate(before, hostTick, interval, true, true, false, mapKnown, replacement)) {
        int32_t prior = 0;
        if (!rendererState.TryWriteDeadline(drawArm, reinterpret_cast<volatile int32_t*>(engine + kDrawDeadlineRva), before, replacement, prior)) {
            drawReason = "paused: renderer reset before restore draw intervention"; return;
        }
        ++counters.draw_attempts; counters.last_draw_before = before;
        drawChanged = (prior == before);
        drawReason = drawChanged ? "one tick draw settling applied after verified single-player restore" : "paused: draw deadline changed before compare-exchange";
        counters.last_draw_after = *reinterpret_cast<int*>(engine + kDrawDeadlineRva);
        if (drawChanged) ++counters.draw_changes;
    } else {
        drawReason = "verified restore: draw deadline already settled/outside measured range";
    }
}
void LevelShutdown() {
    if (!Owner() || stopped) return;
    drawArm.Cancel(); redownload = false; mapKnown = false; worldKnown = false; worldProfileVerified = false; numericIdentityPending = true;
    mapBinding.Suspend(); lightingBase = sourceBase = NULL; surfaces = lightingBytes = 0; activationClients = 0;
}
void Stop() {
    if (!Owner() || stopped) return;
    stopped = true; __sync_lock_test_and_set(&active, 0); drawArm.Cancel(); redownload = false; mapKnown = false; worldKnown = false;
    if (displayInstalled && cvar) { cvar->RemoveConsoleDisplayFunc(&display); displayInstalled = false; }
    if (callbacks) {
        if (cvar) cvar->RemoveGlobalChangeCallback(CvarChanged);
        if (materials) { materials->RemoveReleaseFunc(Released); materials->RemoveRestoreFunc(Restored); }
    }
    if (ambientCache) ambientCache->SetEnabled(false);
    styleCache.Clear(); CloseDependencies(); lockedMap.Close(); lockedEngine.Close(); mapBinding.Reject();
    client = NULL; cvar = NULL; materials = NULL; filesystem = NULL; studio = NULL; hardware = NULL;
}
bool RequiresResidence() { return resident; }
bool GetStats(Stats& out) {
    if (!Owner()) return false;
    out = counters;
    out.ambient_entries = ambientCache ? static_cast<unsigned>(ambientCache->Size()) : 0;
    out.ambient_verified = ambientCache ? static_cast<unsigned>(ambientCache->VerifiedCount()) : 0;
    out.ambient_cvar_changes = static_cast<unsigned>(__sync_val_compare_and_swap(&ambientCvarChanges, 0, 0));
    out.lightmap_entries = static_cast<unsigned>(styleCache.Count());
    out.lightmap_bytes = static_cast<unsigned>(styleCache.Bytes());
    return true;
}
}}
#endif
