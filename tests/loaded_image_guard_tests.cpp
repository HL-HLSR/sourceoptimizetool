#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../src/loaded_image_guard.h"
#include "../src/engine_patches.h"
static int failures=0, checks=0;
static void Check(bool ok, unsigned line, const char* expression) {
    ++checks; if (!ok) { ++failures; printf("FAIL %u: %s\n",line,expression); }
}
#define CHECK(x) Check(!!(x),__LINE__,#x)
__declspec(noinline) static unsigned NeverCalledProbe(unsigned n) { return n*37+9127; }
int main() {
    // Real loader relocations/import handling on this independently compiled PE.
    unsigned mismatch=999;
    HMODULE self=GetModuleHandleW(NULL);
    CHECK(!sgt::CheckEngineLoadedCode(NULL,&mismatch)); CHECK(mismatch==0);
    CHECK(sgt::CheckEngineLoadedCode(self,&mismatch)); CHECK(mismatch==0);
    unsigned char* probe=reinterpret_cast<unsigned char*>(&NeverCalledProbe);
    const unsigned char saved=*probe;
    DWORD old=0, ignored=0;
    CHECK(VirtualProtect(probe,1,PAGE_EXECUTE_READWRITE,&old)!=FALSE);
    *probe=static_cast<unsigned char>(saved^0x01);
    CHECK(FlushInstructionCache(GetCurrentProcess(),probe,1)!=FALSE);
    CHECK(!sgt::CheckEngineLoadedCode(self,&mismatch));
    CHECK(mismatch==static_cast<unsigned>(probe-reinterpret_cast<unsigned char*>(self)));
    *probe=saved;
    CHECK(FlushInstructionCache(GetCurrentProcess(),probe,1)!=FALSE);
    CHECK(VirtualProtect(probe,1,old,&ignored)!=FALSE);
    CHECK(sgt::CheckEngineLoadedCode(self,&mismatch)); CHECK(mismatch==0);
    CHECK(NeverCalledProbe(2)==9201);
    unsigned char original[8],patched[8];
    memcpy(original,probe,8); memcpy(patched,original,8); patched[0]^=1;
    const unsigned rva=static_cast<unsigned>(probe-reinterpret_cast<unsigned char*>(self));
    static int owner,wrong_owner;
    CHECK(!sgt::RegisterOwnedEngineMutation(self,rva,0,original,patched,&owner));
    CHECK(!sgt::RegisterOwnedEngineMutation(self,rva,17,original,patched,&owner));
    CHECK(!sgt::RegisterOwnedEngineMutation(self,rva,8,original,original,&owner));
    CHECK(sgt::RegisterOwnedEngineMutation(self,rva,8,original,patched,&owner));
    CHECK(sgt::EngineMutationCount()==1);
    CHECK(!sgt::RegisterOwnedEngineMutation(self,rva+2,4,original+2,patched+2,&wrong_owner));
    CHECK(!sgt::RegisterOwnedEngineMutation(self,rva,8,original,patched,&wrong_owner));
    CHECK(VirtualProtect(probe,8,PAGE_EXECUTE_READWRITE,&old)!=FALSE);
    memcpy(probe,patched,8); FlushInstructionCache(GetCurrentProcess(),probe,8);
    CHECK(sgt::CheckEngineLoadedCode(self,&mismatch)); CHECK(mismatch==0);
    CHECK(!sgt::UnregisterOwnedEngineMutation(self,rva,&owner)); // Still active.
    probe[1]^=1; FlushInstructionCache(GetCurrentProcess(),probe,8);
    CHECK(!sgt::CheckEngineLoadedCode(self,&mismatch)); // Partial/foreign context.
    CHECK(!sgt::UnregisterOwnedEngineMutation(self,rva,&owner));
    memcpy(probe,original,8); FlushInstructionCache(GetCurrentProcess(),probe,8);
    CHECK(!sgt::UnregisterOwnedEngineMutation(self,rva,&wrong_owner));
    CHECK(sgt::UnregisterOwnedEngineMutation(self,rva,&owner));
    CHECK(sgt::EngineMutationCount()==0);
    memcpy(probe,patched,8); FlushInstructionCache(GetCurrentProcess(),probe,8);
    CHECK(!sgt::CheckEngineLoadedCode(self,&mismatch)); // Unregistered cannot mask.
    memcpy(probe,original,8); FlushInstructionCache(GetCurrentProcess(),probe,8);
    CHECK(VirtualProtect(probe,8,old,&ignored)!=FALSE);
    CHECK(sgt::CheckEngineLoadedCode(self,&mismatch));
    printf("loaded image guard: %d checks, %d failures\n",checks,failures);
    return failures?1:0;
}
