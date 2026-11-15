#include "engine_patches.h"
#include <string.h>
#include <stdint.h>
#ifndef SGT_PURE_TEST
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <tlhelp32.h>
#include "loaded_image_guard.h"
#endif
namespace sgt {
/* Exact original sites from b49 GhostRecord.cpp:2563/2570 and the complete
 * materials call context from gh_fast_load_materials.h. All three now require
 * the same original PE32/file SHA guard and separate ownership tracking. */
static const PatchSpec specs[] = {
    { "load progress dialog", 0x001AB257u, 3, 0, 3,
      {0xFF,0x52,0x64}, {0x90,0x90,0x90} },
    { "server shutdown sleep", 0x0015D48Fu, 7, 1, 1,
      {0x6A,0x64,0xE8,0x7A,0xFA,0x09,0x00}, {0x6A,0x00,0xE8,0x7A,0xFA,0x09,0x00} },
    { "materials PurgeUnusedModels argument", 0x0011B3D2u, 10, 1, 1,
      {0x6A,0x01,0x8B,0x01,0xFF,0x90,0x08,0x01,0x00,0x00},
      {0x6A,0x00,0x8B,0x01,0xFF,0x90,0x08,0x01,0x00,0x00} },
    /* Historical exact rel32 targets 0x149AD0 -> 0x1DCC70. A foreign direct
     * patch stays foreign. Fresh original bytes permit the single authored
     * resident gate context below; no runtime code rewriting is needed. */
    { "restore Finish retained hash cleanup", 0x001A9A92u, 5, 0, 5,
      {0xE8,0x39,0x00,0xFA,0xFF}, {0xE8,0xD9,0x31,0x03,0x00} }
};
// Configure the one exact rel32 context once, while still original at fresh
// bootstrap. The loaded-code guard uses this complete authored context too;
// the mutation registry does not gain an overlapping or wildcard exclusion.
static PatchSpec memory_spec=specs[PATCH_RESTORE_HASH];
const PatchSpec& GetPatchSpec(PatchId id) { return id==PATCH_RESTORE_HASH ? memory_spec : specs[id>=0 && id<PATCH_COUNT ? id : PATCH_PROGRESS]; }
const char* SupportedEngineSha256() { return "8b926f2832555354ea40a73aa607762605323b119c27453e80ed1b865920de46"; }
const char* PatchReason(PatchGuard guard) {
    switch (guard) {
    case GUARD_OK: return "guarded bytes observed";
    case GUARD_NO_MODULE: return "unavailable: engine.dll not loaded";
    case GUARD_UNREADABLE: return "unavailable: engine.dll bytes not readable";
    case GUARD_PE: return "unavailable: engine.dll is not supported x86 PE32 image";
    case GUARD_HASH_UNREADABLE: return "unavailable: engine.dll file SHA-256 unreadable";
    case GUARD_HASH_MISMATCH: return "unavailable: engine.dll file SHA-256 mismatch";
    case GUARD_CONTEXT: return "conflict: exact patch context does not match";
    case GUARD_WRITE: return "guarded write or protection restore failed";
    case GUARD_EXECUTABLE: return "conflict: executable bytes outside the exact mutation manifest differ";
    default: return "unavailable: unknown patch guard";
    }
}
static unsigned Le16(const unsigned char* p) { return unsigned(p[0]) | unsigned(p[1])<<8; }
static unsigned Le32(const unsigned char* p) { return unsigned(p[0]) | unsigned(p[1])<<8 | unsigned(p[2])<<16 | unsigned(p[3])<<24; }
PatchGuard CheckEnginePe(const unsigned char* data,size_t length) {
    if (!data || length<0x40 || data[0]!='M' || data[1]!='Z') return GUARD_PE;
    const unsigned off=Le32(data+0x3C);
    if (off>length || length-off<84) return GUARD_PE;
    const unsigned char* nt=data+off;
    if (memcmp(nt,"PE\0\0",4) || Le16(nt+4)!=0x14C || Le16(nt+20)<60 || Le16(nt+24)!=0x10B) return GUARD_PE;
    unsigned end=0;
    for (unsigned i=0;i<PATCH_COUNT;++i) if (specs[i].rva+specs[i].length>end) end=specs[i].rva+specs[i].length;
    return Le32(nt+24+56)>=end ? GUARD_OK : GUARD_PE;
}
bool SameSha256(const char* actual,const char* expected) {
    if (!actual || !expected) return false;
    for (unsigned i=0;i<64;++i) {
        char a=actual[i],b=expected[i]; if (a>='A' && a<='F') a=char(a-'A'+'a');
        if (b>='A' && b<='F') b=char(b-'A'+'a');
        if (!a || !b || a!=b) return false;
    }
    return !actual[64] && !expected[64];
}
GuardedPatch::GuardedPatch(PatchId id) : id_(id) {
    memset(&state_,0,sizeof(state_)); state_.guard=GUARD_NO_MODULE;
}
const PatchState& GuardedPatch::Refresh(PatchIO& io) {
    const PatchSpec& spec=GetPatchSpec(id_); const PatchSample sample=io.Read(spec);
    const bool previously_owned=state_.owned;
    memset(&state_,0,sizeof(state_)); state_.guard=sample.guard;
    if (state_.guard==GUARD_OK) {
        if (sample.length!=spec.length) state_.guard=GUARD_UNREADABLE;
        else if (!memcmp(sample.bytes,spec.original,spec.length)) state_.bytes=BYTES_ORIGINAL;
        else if (!memcmp(sample.bytes,spec.patched,spec.length)) state_.bytes=BYTES_PATCHED;
        else state_.guard=GUARD_CONTEXT;
    }
    state_.available=state_.guard==GUARD_OK;
    state_.applied=state_.available && state_.bytes==BYTES_PATCHED;
    state_.owned=state_.applied && previously_owned;
    state_.foreign=state_.applied && !state_.owned;
    state_.conflict=state_.guard==GUARD_CONTEXT || state_.guard==GUARD_EXECUTABLE;
    return state_;
}
const PatchState& GuardedPatch::SetEnabled(bool enabled,PatchIO& io) {
    /* Always observe, including disabled/unowned. This fixes stale foreign
     * applied markers after the original owner puts its bytes back. */
    Refresh(io);
    if (!state_.available || (enabled && state_.applied) || (!enabled && !state_.owned)) return state_;
    const bool was_owned=state_.owned;
    const bool wrote=io.Write(GetPatchSpec(id_),enabled);
    Refresh(io);
    if (state_.applied && (enabled || was_owned)) { state_.owned=true; state_.foreign=false; }
    if (!wrote || state_.applied!=enabled) state_.guard=GUARD_WRITE;
    return state_;
}
#ifndef SGT_PURE_TEST
/* Install a whole instruction only while other existing process threads are
 * suspended outside it. A second snapshot rejects newly visible threads.
 * No engine, CRT allocation, hashing or filesystem work occurs in this scope. */
class ThreadWriteScope {
public:
    ThreadWriteScope(const void* site,unsigned length,bool required) : count_(0),ok_(false) {
        if (!required) { ok_=true; return; }
        const DWORD process=GetCurrentProcessId(),self=GetCurrentThreadId();
        HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
        if (snapshot==INVALID_HANDLE_VALUE) return;
        THREADENTRY32 entry; memset(&entry,0,sizeof(entry)); entry.dwSize=sizeof(entry);
        bool ok=Thread32First(snapshot,&entry)!=FALSE;
        if (ok) do {
            if (entry.th32OwnerProcessID!=process || entry.th32ThreadID==self) continue;
            if (count_>=sizeof(handles_)/sizeof(handles_[0])) { ok=false; break; }
            HANDLE thread=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,entry.th32ThreadID);
            if (!thread) { ok=false; break; }
            if (SuspendThread(thread)==static_cast<DWORD>(-1)) { CloseHandle(thread); ok=false; break; }
            handles_[count_]=thread; ids_[count_++]=entry.th32ThreadID;
            CONTEXT context; memset(&context,0,sizeof(context)); context.ContextFlags=CONTEXT_CONTROL;
            if (!GetThreadContext(thread,&context) || (context.Eip>=reinterpret_cast<DWORD>(site) && context.Eip-reinterpret_cast<DWORD>(site)<length)) { ok=false; break; }
        } while (Thread32Next(snapshot,&entry));
        if (ok && GetLastError()!=ERROR_NO_MORE_FILES) ok=false;
        CloseHandle(snapshot);
        if (!ok) return;
        snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0); if (snapshot==INVALID_HANDLE_VALUE) return;
        memset(&entry,0,sizeof(entry)); entry.dwSize=sizeof(entry);
        ok=Thread32First(snapshot,&entry)!=FALSE;
        if (ok) do {
            if (entry.th32OwnerProcessID!=process || entry.th32ThreadID==self) continue;
            unsigned i=0; while (i<count_ && ids_[i]!=entry.th32ThreadID) ++i;
            if (i==count_) { ok=false; break; }
        } while (Thread32Next(snapshot,&entry));
        if (ok && GetLastError()!=ERROR_NO_MORE_FILES) ok=false;
        CloseHandle(snapshot); ok_=ok;
    }
    ~ThreadWriteScope() { while (count_) { --count_; ResumeThread(handles_[count_]); CloseHandle(handles_[count_]); } }
    bool ok() const { return ok_; }
private:
    HANDLE handles_[256]; DWORD ids_[256]; unsigned count_; bool ok_;
    ThreadWriteScope(const ThreadWriteScope&); ThreadWriteScope& operator=(const ThreadWriteScope&);
};
static size_t Readable(const void* address,size_t maximum) {
    MEMORY_BASIC_INFORMATION m;
    if (!VirtualQuery(address,&m,sizeof(m)) || m.State!=MEM_COMMIT || (m.Protect & (PAGE_NOACCESS|PAGE_GUARD))
        || !(m.Protect & (PAGE_READONLY|PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))) return 0;
    const size_t left=size_t(static_cast<const unsigned char*>(m.BaseAddress)+m.RegionSize-static_cast<const unsigned char*>(address));
    return left<maximum ? left : maximum;
}
static bool HashFile(const wchar_t* path,char out[65]) {
    HCRYPTPROV provider=0; HCRYPTHASH hash=0;
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file==INVALID_HANDLE_VALUE) return false;
    bool ok=CryptAcquireContextW(&provider,NULL,NULL,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)!=FALSE;
    if (ok) ok=CryptCreateHash(provider,CALG_SHA_256,0,0,&hash)!=FALSE;
    unsigned char block[65536]; DWORD got=0;
    while (ok) {
        if (!ReadFile(file,block,sizeof(block),&got,NULL)) { ok=false; break; }
        if (!got) break;
        if (!CryptHashData(hash,block,got,0)) ok=false;
    }
    unsigned char digest[32]; DWORD count=sizeof(digest);
    if (ok) ok=CryptGetHashParam(hash,HP_HASHVAL,digest,&count,0)!=FALSE && count==sizeof(digest);
    if (ok) {
        static const char hex[]="0123456789abcdef";
        for (unsigned i=0;i<32;++i) { out[i*2]=hex[digest[i]>>4]; out[i*2+1]=hex[digest[i]&15]; } out[64]=0;
    }
    if (hash) CryptDestroyHash(hash); if (provider) CryptReleaseContext(provider,0); CloseHandle(file); return ok;
}
class RuntimePatchIO : public PatchIO {
public:
    RuntimePatchIO() : module_(NULL), hash_state_(0), code_state_(0) { sha_[0]=0; }
    PatchSample Read(const PatchSpec& spec) {
        PatchSample p; memset(&p,0,sizeof(p)); p.guard=GUARD_NO_MODULE;
        HMODULE module=GetModuleHandleW(L"engine.dll"); if (!module) return p;
        const unsigned char* base=reinterpret_cast<const unsigned char*>(module);
        p.guard=CheckEnginePe(base,Readable(base,4096)); if (p.guard!=GUARD_OK) return p;
        if (module!=module_) { module_=module; hash_state_=0; code_state_=0; sha_[0]=0; }
        if (!hash_state_) {
            wchar_t path[32768]; const DWORD n=GetModuleFileNameW(module,path,sizeof(path)/sizeof(path[0]));
            hash_state_=n && n<sizeof(path)/sizeof(path[0]) && HashFile(path,sha_) ? 1 : -1;
        }
        if (hash_state_<0) { p.guard=GUARD_HASH_UNREADABLE; return p; }
        if (!SameSha256(sha_,SupportedEngineSha256())) { p.guard=GUARD_HASH_MISMATCH; return p; }
        if (!code_state_) { unsigned mismatch=0; code_state_=CheckEngineLoadedCode(module,&mismatch) ? 1 : -1; }
        if (code_state_<0) { p.guard=GUARD_EXECUTABLE; return p; }
        const unsigned char* site=base+spec.rva;
        p.length=static_cast<unsigned>(Readable(site,spec.length));
        if (p.length!=spec.length) { p.guard=GUARD_UNREADABLE; return p; }
        memcpy(p.bytes,site,p.length); return p;
    }
    bool Write(const PatchSpec& spec,bool enabled) {
        PatchSample before=Read(spec);
        const unsigned char* from=enabled ? spec.original : spec.patched;
        const unsigned char* to=enabled ? spec.patched : spec.original;
        if (before.guard!=GUARD_OK || before.length!=spec.length || memcmp(before.bytes,from,spec.length)) return false;
        unsigned mismatch=0;
        if (!CheckEngineLoadedCode(module_,&mismatch)) { code_state_=-1; return false; }
        unsigned char* context=reinterpret_cast<unsigned char*>(module_)+spec.rva;
        unsigned char* site=context+spec.write_offset; DWORD protection,ignored;
        ThreadWriteScope quiescence(context,spec.length,spec.write_length>1);
        if (!quiescence.ok()) return false;
        if (!VirtualProtect(site,spec.write_length,PAGE_EXECUTE_READWRITE,&protection)) return false;
        bool ok=memcmp(context,from,spec.length)==0;
        if (ok) { memcpy(site,to+spec.write_offset,spec.write_length); ok=FlushInstructionCache(GetCurrentProcess(),site,spec.write_length)!=FALSE; }
        if (!VirtualProtect(site,spec.write_length,protection,&ignored)) ok=false;
        return ok && !memcmp(context,to,spec.length);
    }
private:
    HMODULE module_; int hash_state_,code_state_; char sha_[65];
};
static RuntimePatchIO runtime;
static bool memory_prepared=false,memory_attempted=false;
static bool PrepareMemoryGate() {
    if(memory_prepared)return true;
    if(memory_attempted)return false;memory_attempted=true;
    const PatchSample sample=runtime.Read(specs[PATCH_RESTORE_HASH]);
    if(sample.guard!=GUARD_OK||sample.length!=5||memcmp(sample.bytes,specs[PATCH_RESTORE_HASH].original,5))return false;
    unsigned char* engine=reinterpret_cast<unsigned char*>(GetModuleHandleW(L"engine.dll"));
    if(!engine)return false;
    HMODULE resident=NULL;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(memory_gate::EntryPoint()),&resident))return false;
    if(!memory_gate::Configure(engine+0x149AD0u,engine+0x1DCC70u))return false;
    const DWORD delta=static_cast<DWORD>(reinterpret_cast<uintptr_t>(memory_gate::EntryPoint())-
        (reinterpret_cast<uintptr_t>(engine)+memory_spec.rva+5));
    memory_spec.patched[0]=0xE8;memcpy(memory_spec.patched+1,&delta,4);
    memory_prepared=true;return true;
}
EnginePatches::EnginePatches() {
    for (int i=0;i<PATCH_COUNT;++i) patches_[i]=GuardedPatch(static_cast<PatchId>(i));
}
EnginePatches::~EnginePatches() { memory_gate::SetEnabled(false); }
void EnginePatches::Refresh() {
    for (int i=0;i<PATCH_COUNT;++i) patches_[i].Refresh(runtime);
    if(!RestoreMemoryInstalled())memory_gate::SetEnabled(false);
}
void EnginePatches::SetLoad(bool enabled) { patches_[PATCH_PROGRESS].SetEnabled(enabled,runtime); patches_[PATCH_SLEEP].SetEnabled(enabled,runtime); }
void EnginePatches::SetMaterials(bool enabled) { patches_[PATCH_MATERIALS].SetEnabled(enabled,runtime); }
void EnginePatches::SetRestoreMemory(bool enabled,bool idle_bootstrap) {
    // Installation is bootstrap-only, even for an initially disabled request.
    // Subsequent live changes select data only; no executable bytes are written.
    if(idle_bootstrap&&PrepareMemoryGate())patches_[PATCH_RESTORE_HASH].SetEnabled(true,runtime);
    else patches_[PATCH_RESTORE_HASH].Refresh(runtime);
    memory_gate::SetEnabled(enabled&&RestoreMemoryInstalled());
}
bool EnginePatches::RestoreMemoryInstalled() const {
    const PatchState& s=patches_[PATCH_RESTORE_HASH].state();
    return memory_prepared&&s.guard==GUARD_OK&&s.available&&s.applied&&s.owned&&!s.foreign&&!s.conflict;
}
bool EnginePatches::RestoreMemoryEnabled() const {return RestoreMemoryInstalled()&&memory_gate::Snapshot().enabled;}
memory_gate::Stats EnginePatches::RestoreMemoryStats() const {return memory_gate::Snapshot();}
const PatchState& EnginePatches::state(PatchId id) const { return patches_[id].state(); }
#endif
}
