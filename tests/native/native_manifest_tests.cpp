#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "idle_detour.h"
#include "../../src/loaded_image_guard.h"
#include "../../src/engine_patches.h"
#include <stdio.h>
static int failures=0;
static void Check(bool b,const char*n){printf("%s %s\n",b?"PASS":"FAIL",n);if(!b)++failures;}
static void __cdecl Replacement(){}
static bool Put(void*p,const void*bytes,unsigned length) {
    DWORD old=0,ignored=0;if(!VirtualProtect(p,length,PAGE_EXECUTE_READWRITE,&old))return false;
    memcpy(p,bytes,length);const BOOL flushed=FlushInstructionCache(GetCurrentProcess(),p,length);
    return VirtualProtect(p,length,old,&ignored)&&flushed;
}
int wmain(int argc,wchar_t**argv) {
    if(argc!=2)return 2;
    HMODULE module=LoadLibraryExW(argv[1],NULL,DONT_RESOLVE_DLL_REFERENCES);if(!module)return 3;
    unsigned mismatch=0;Check(sgt::CheckEngineLoadedCode(module,&mismatch),"exact owned PE baseline accepts before native mutations");
    unsigned char*base=reinterpret_cast<unsigned char*>(module);
    bool core=true;for(int i=0;i<sgt::PATCH_COUNT;++i){const sgt::PatchSpec&p=sgt::GetPatchSpec(static_cast<sgt::PatchId>(i));core=core&&Put(base+p.rva,p.patched,p.length);}
    Check(core&&sgt::CheckEngineLoadedCode(module,&mismatch),"all four core patches compose before native hooks");
    sgt::native::IdleDetour ambient,style;
    unsigned char a[9]={0x55,0x8b,0xec,0x8b,0x0d,0,0,0,0},s[8]={0x55,0x8b,0xec,0xa1,0,0,0,0};
    uintptr_t value=reinterpret_cast<uintptr_t>(base+0x611978);memcpy(a+5,&value,4);
    value=reinterpret_cast<uintptr_t>(base+0x588e84);memcpy(s+4,&value,4);
    Check(ambient.Prepare(base+0x1b1950,reinterpret_cast<void*>(&Replacement),a,9)&&style.Prepare(base+0xf13d0,reinterpret_cast<void*>(&Replacement),s,8),"authored native prologues match exact relocated stock image");
    Check(sgt::RegisterOwnedEngineMutation(module,0x1b1950,9,ambient.original(),ambient.patched(),&ambient)&&
          sgt::RegisterOwnedEngineMutation(module,0xf13d0,8,style.original(),style.patched(),&style),"both native complete contexts register without overlap");
    bool installed=false;{sgt::native::IdleThreadFreeze freeze(base+0x1b1950,9);installed=freeze.okay()&&ambient.InstallFrozen();}
    Check(installed&&sgt::CheckEngineLoadedCode(module,&mismatch),"ambient detour composes with entire-image guard");
    {sgt::native::IdleThreadFreeze freeze(base+0xf13d0,8);installed=freeze.okay()&&style.InstallFrozen();}
    Check(installed&&sgt::CheckEngineLoadedCode(module,&mismatch),"simultaneous ambient and CPU-lightmap detours compose exactly");
    Check(!sgt::UnregisterOwnedEngineMutation(module,0x1b1950,&ambient),"active native detour cannot remove its manifest entry");
    unsigned char foreign[9];memcpy(foreign,ambient.patched(),9);foreign[8]^=1;
    Check(Put(base+0x1b1950,foreign,9)&&!sgt::CheckEngineLoadedCode(module,&mismatch)&&mismatch>=0x1b1950&&mismatch<0x1b1950+9,"one foreign native byte remains rejected by whole-image guard");
    Check(Put(base+0x1b1950,a,9)&&Put(base+0xf13d0,s,8)&&
          sgt::UnregisterOwnedEngineMutation(module,0x1b1950,&ambient)&&sgt::UnregisterOwnedEngineMutation(module,0xf13d0,&style)&&
          sgt::CheckEngineLoadedCode(module,&mismatch),"offline explicit original restore permits owned registry removal");
    core=true;for(int i=0;i<sgt::PATCH_COUNT;++i){const sgt::PatchSpec&p=sgt::GetPatchSpec(static_cast<sgt::PatchId>(i));core=core&&Put(base+p.rva,p.original,p.length);}
    Check(core&&sgt::CheckEngineLoadedCode(module,&mismatch),"all six local mutations restored to exact baseline");
    FreeLibrary(module);printf("RESULT failures=%d\n",failures);return failures?1:0;
}
