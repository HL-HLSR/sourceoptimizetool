#include "loaded_image_guard.h"
#include "loaded_image_guard_impl.h"
namespace sgt {
static EngineMutation mutations[16];
static unsigned mutation_count=0;
static DWORD mutation_thread=0;
static bool OnOwner() {
    if (!mutation_thread) mutation_thread=GetCurrentThreadId();
    return mutation_thread==GetCurrentThreadId();
}
static bool ReadableContext(void* module,unsigned rva,unsigned length) {
    MEMORY_BASIC_INFORMATION region;
    const unsigned char* address=static_cast<const unsigned char*>(module)+rva;
    return module && VirtualQuery(address,&region,sizeof(region))==sizeof(region) &&
        region.AllocationBase==module && region.State==MEM_COMMIT && region.Type==MEM_IMAGE &&
        !(region.Protect&(PAGE_GUARD|PAGE_NOACCESS)) &&
        address>=static_cast<const unsigned char*>(region.BaseAddress) &&
        size_t(address-static_cast<const unsigned char*>(region.BaseAddress))<=region.RegionSize &&
        length<=region.RegionSize-size_t(address-static_cast<const unsigned char*>(region.BaseAddress));
}
static bool Overlaps(unsigned a,unsigned al,unsigned b,unsigned bl) {
    return a<b+bl && b<a+al;
}
bool RegisterOwnedEngineMutation(void* module,unsigned rva,unsigned length,
    const unsigned char* original,const unsigned char* patched,const void* owner) {
    if (!OnOwner() || !module || !owner || !original || !patched || !length || length>16 ||
        rva>0xffffffffu-length || mutation_count>=16 || !ReadableContext(module,rva,length)) return false;
    if (!memcmp(original,patched,length) || memcmp(static_cast<unsigned char*>(module)+rva,original,length)) return false;
    for(int i=0;i<PATCH_COUNT;++i) {
        const PatchSpec& p=GetPatchSpec(static_cast<PatchId>(i));
        if (Overlaps(rva,length,p.rva,p.length)) return false;
    }
    for(unsigned i=0;i<mutation_count;++i)
        if (mutations[i].module==module && Overlaps(rva,length,mutations[i].rva,mutations[i].length)) return false;
    EngineMutation& m=mutations[mutation_count++];
    memset(&m,0,sizeof(m)); m.module=module; m.rva=rva; m.length=length; m.owner=owner;
    memcpy(m.original,original,length); memcpy(m.patched,patched,length); return true;
}
bool UnregisterOwnedEngineMutation(void* module,unsigned rva,const void* owner) {
    if (!OnOwner() || !module || !owner) return false;
    for(unsigned i=0;i<mutation_count;++i) {
        EngineMutation& m=mutations[i];
        if (m.module!=module || m.rva!=rva || m.owner!=owner) continue;
        if (!ReadableContext(module,rva,m.length) || memcmp(static_cast<unsigned char*>(module)+rva,m.original,m.length)) return false;
        for(unsigned j=i+1;j<mutation_count;++j) mutations[j-1]=mutations[j];
        memset(&mutations[--mutation_count],0,sizeof(mutations[0])); return true;
    }
    return false;
}
unsigned EngineMutationCount() { return mutation_count; }
const EngineMutation* EngineMutationAt(unsigned index) { return index<mutation_count ? &mutations[index] : NULL; }
bool CheckEngineLoadedCode(void* module, unsigned* mismatch_rva) {
    if (mismatch_rva) *mismatch_rva=0;
    if (!OnOwner()) return false;
    wchar_t path[32768];
    const DWORD n=GetModuleFileNameW(static_cast<HMODULE>(module),path,sizeof(path)/sizeof(path[0]));
    if (!module || !n || n>=sizeof(path)/sizeof(path[0])) return false;
    DWORD mismatch=0;
    const bool ok=gh_guard::VerifyLoadedCode(static_cast<HMODULE>(module),path,&mismatch,true);
    if (mismatch_rva) *mismatch_rva=mismatch;
    return ok;
}
}
