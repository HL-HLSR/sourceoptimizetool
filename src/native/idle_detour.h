#ifndef SGT_NATIVE_IDLE_DETOUR_H
#define SGT_NATIVE_IDLE_DETOUR_H
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <string.h>
namespace sgt { namespace native {
// Only the fresh-menu bootstrap may use this bounded profile technique. The
// owner has established !connected, !in-game and no world. Two thread snapshots
// reject newly visible workers; this is not a general hotpatch transaction.
class IdleThreadFreeze {
public:
    // A thread that exits or appears between the snapshots, or stands inside
    // the target, refuses one attempt only: every thread is resumed first and
    // the freeze is tried again.
    IdleThreadFreeze(const void* target,unsigned length):count_(0),attempts_(0),okay_(false) {
        while(!okay_&&attempts_<3){
            if(attempts_++)Sleep(1);
            okay_=Freeze(target,length);
            if(!okay_)Release();
        }
    }
    ~IdleThreadFreeze(){Release();}
    bool okay()const{return okay_;}
    unsigned attempts()const{return attempts_;}
private:
    bool Freeze(const void* target,unsigned length) {
        HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
        if (snapshot==INVALID_HANDLE_VALUE) return false;
        THREADENTRY32 t={};t.dwSize=sizeof(t);
        bool ok=Thread32First(snapshot,&t)!=FALSE;
        if(ok)do {
            if(t.th32OwnerProcessID!=GetCurrentProcessId()||t.th32ThreadID==GetCurrentThreadId())continue;
            if(count_==512){ok=false;break;}
            HANDLE thread=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION|SYNCHRONIZE,FALSE,t.th32ThreadID);
            if(!thread){
                if(GetLastError()==ERROR_INVALID_PARAMETER)continue;
                ok=false;break;
            }
            if(SuspendThread(thread)==DWORD(-1)){
                const bool exited=WaitForSingleObject(thread,0)==WAIT_OBJECT_0;
                CloseHandle(thread);
                if(exited)continue;
                ok=false;break;
            }
            handles_[count_]=thread;ids_[count_++]=t.th32ThreadID;
            CONTEXT c={};c.ContextFlags=CONTEXT_CONTROL;
            const uintptr_t at=reinterpret_cast<uintptr_t>(target);
            if(!GetThreadContext(thread,&c)||(c.Eip>=at&&c.Eip-at<length)){ok=false;break;}
        }while(Thread32Next(snapshot,&t));
        if(ok&&GetLastError()!=ERROR_NO_MORE_FILES)ok=false;
        CloseHandle(snapshot);if(!ok)return false;
        snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);if(snapshot==INVALID_HANDLE_VALUE)return false;
        memset(&t,0,sizeof(t));t.dwSize=sizeof(t);ok=Thread32First(snapshot,&t)!=FALSE;
        if(ok)do {
            if(t.th32OwnerProcessID!=GetCurrentProcessId()||t.th32ThreadID==GetCurrentThreadId())continue;
            unsigned i=0;while(i<count_&&ids_[i]!=t.th32ThreadID)++i;
            if(i==count_){ok=false;break;}
        }while(Thread32Next(snapshot,&t));
        if(ok&&GetLastError()!=ERROR_NO_MORE_FILES)ok=false;
        CloseHandle(snapshot);return ok;
    }
    void Release(){while(count_){--count_;ResumeThread(handles_[count_]);CloseHandle(handles_[count_]);}}
    HANDLE handles_[512];DWORD ids_[512];unsigned count_,attempts_;bool okay_;
    IdleThreadFreeze(const IdleThreadFreeze&);IdleThreadFreeze&operator=(const IdleThreadFreeze&);
};
class IdleDetour {
public:
    IdleDetour():target_(NULL),trampoline_(NULL),length_(0),installed_(false){}
    // Both supported prologues are position independent apart from their
    // absolute data operand, already relocated in the captured expected bytes.
    bool Prepare(void*target,void*replacement,const unsigned char*expected,unsigned length) {
        if(target_||!target||!replacement||!expected||(length!=8&&length!=9))return false;
        const unsigned char p8[]={0x55,0x8b,0xec,0xa1};
        const unsigned char p9[]={0x55,0x8b,0xec,0x8b,0x0d};
        if((length==8&&memcmp(expected,p8,4))||(length==9&&memcmp(expected,p9,5)))return false;
        if(memcmp(target,expected,length))return false;
        trampoline_=static_cast<unsigned char*>(VirtualAlloc(NULL,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
        if(!trampoline_)return false;
        memcpy(trampoline_,expected,length);trampoline_[length]=0xe9;
        const uint32_t back=uint32_t(reinterpret_cast<uintptr_t>(target)+length-reinterpret_cast<uintptr_t>(trampoline_+length+5));
        memcpy(trampoline_+length+1,&back,4);DWORD old=0;
        if(!VirtualProtect(trampoline_,length+5,PAGE_EXECUTE_READ,&old)||!FlushInstructionCache(GetCurrentProcess(),trampoline_,length+5))return false;
        target_=static_cast<unsigned char*>(target);length_=length;
        memcpy(original_,expected,length);memset(patched_,0x90,length);patched_[0]=0xe9;
        const uint32_t jump=uint32_t(reinterpret_cast<uintptr_t>(replacement)-reinterpret_cast<uintptr_t>(target)-5);
        memcpy(patched_+1,&jump,4);return true;
    }
    // No allocations, filesystem or SDK calls here. Caller freezes workers.
    bool InstallFrozen() {
        if(!target_||installed_||memcmp(target_,original_,length_))return false;
        DWORD old=0,ignored=0;if(!VirtualProtect(target_,length_,PAGE_EXECUTE_READWRITE,&old))return false;
        memcpy(target_,patched_,length_);installed_=true;
        const BOOL flushed=FlushInstructionCache(GetCurrentProcess(),target_,length_);
        return VirtualProtect(target_,length_,old,&ignored)&&flushed;
    }
    void*Original()const{return trampoline_;}
    const unsigned char*original()const{return original_;}
    const unsigned char*patched()const{return patched_;}
    unsigned length()const{return length_;}
    bool Prepared()const{return target_!=NULL;}
    bool Installed()const{return installed_;}
private:
    unsigned char*target_,*trampoline_;unsigned length_;bool installed_;
    unsigned char original_[9],patched_[9];
    IdleDetour(const IdleDetour&);IdleDetour&operator=(const IdleDetour&);
};
}}
#else
#include "../sgt_posix.h"
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
namespace sgt { namespace native {
class IdleDetour {
public:
    IdleDetour():target_(NULL),trampoline_(NULL),length_(0),installed_(false){}
    // Both supported Linux GCC x86 prologues are 100% position-independent (zero relocations):
    // - Ambient (0x4859a0, 8 bytes): push ebp; mov ebp,esp; push edi; push esi; mov esi,eax; push ebx
    // - Style   (0x436a30, 6 bytes): push ebp; mov ebp,esp; push edi; push esi; push ebx
    bool Prepare(void*target,void*replacement,const unsigned char*expected,unsigned length) {
        if(target_||!target||!replacement||!expected||(length!=6&&length!=8))return false;
        const unsigned char p6[]={0x55,0x89,0xe5,0x57,0x56,0x53};
        const unsigned char p8[]={0x55,0x89,0xe5,0x57,0x56,0x89,0xc6,0x53};
        if((length==6&&memcmp(expected,p6,6))||(length==8&&memcmp(expected,p8,8)))return false;
        if(memcmp(target,expected,length))return false;
        void* mem=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if(mem==MAP_FAILED||!mem)return false;
        trampoline_=static_cast<unsigned char*>(mem);
        memcpy(trampoline_,expected,length);trampoline_[length]=0xe9;
        const uint32_t back=uint32_t(reinterpret_cast<uintptr_t>(target)+length-reinterpret_cast<uintptr_t>(trampoline_+length+5));
        memcpy(trampoline_+length+1,&back,4);
        __builtin___clear_cache(reinterpret_cast<char*>(trampoline_),reinterpret_cast<char*>(trampoline_+length+5));
        if(mprotect(trampoline_,4096,PROT_READ|PROT_EXEC)!=0){munmap(trampoline_,4096);trampoline_=NULL;return false;}
        posix::InvalidateMapsCache();
        target_=static_cast<unsigned char*>(target);length_=length;
        memcpy(original_,expected,length);memset(patched_,0x90,length);patched_[0]=0xe9;
        const uint32_t jump=uint32_t(reinterpret_cast<uintptr_t>(replacement)-reinterpret_cast<uintptr_t>(target)-5);
        memcpy(patched_+1,&jump,4);return true;
    }
    bool InstallFrozen() {
        if(!target_||installed_||memcmp(target_,original_,length_))return false;
        if(!posix::ProtectPages(target_,length_,PROT_READ|PROT_WRITE|PROT_EXEC))return false;
        memcpy(target_,patched_,length_);installed_=true;
        __builtin___clear_cache(reinterpret_cast<char*>(target_),reinterpret_cast<char*>(target_+length_));
        return posix::ProtectPages(target_,length_,PROT_READ|PROT_EXEC);
    }
    void*Original()const{return trampoline_;}
    const unsigned char*original()const{return original_;}
    const unsigned char*patched()const{return patched_;}
    unsigned length()const{return length_;}
    bool Prepared()const{return target_!=NULL;}
    bool Installed()const{return installed_;}
private:
    unsigned char*target_,*trampoline_;unsigned length_;bool installed_;
    unsigned char original_[9],patched_[9];
    IdleDetour(const IdleDetour&);IdleDetour&operator=(const IdleDetour&);
};
}}
#endif
#endif
