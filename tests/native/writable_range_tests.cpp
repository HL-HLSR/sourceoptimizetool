#define WIN32_LEAN_AND_MEAN
#include "../../src/native/writable_range.h"
#include <stdio.h>
static unsigned checks=0,failures=0;
static void Check(bool ok,const char* name){++checks;if(!ok){++failures;printf("FAIL %s\n",name);}}
int main(){
    SYSTEM_INFO system;GetSystemInfo(&system);const size_t page=system.dwPageSize;
    unsigned char* memory=static_cast<unsigned char*>(VirtualAlloc(NULL,page*4,MEM_RESERVE,PAGE_NOACCESS));
    Check(memory!=NULL,"reserve"); if(!memory)return 1;
    Check(VirtualAlloc(memory,page*3,MEM_COMMIT,PAGE_READWRITE)==memory,"commit");
    Check(sgt::native::WritableRange(memory,page*3),"single writable region");
    DWORD old=0;
    Check(VirtualProtect(memory+page,page,PAGE_EXECUTE_READWRITE,&old)!=FALSE,"split writable protections");
    Check(sgt::native::WritableRange(memory+17,page*3-17),"all distinct writable regions accepted");
    Check(!sgt::native::WritableRange(memory,page*3+1),"reserved trailing byte rejected");
    Check(VirtualProtect(memory+page,page,PAGE_READONLY,&old)!=FALSE,"read-only middle");
    Check(!sgt::native::WritableRange(memory,page*3),"read-only interior rejected");
    Check(VirtualProtect(memory+page,page,PAGE_READWRITE|PAGE_GUARD,&old)!=FALSE,"guard middle");
    Check(!sgt::native::WritableRange(memory,page*3),"guard interior rejected");
    Check(VirtualProtect(memory+page,page,PAGE_READWRITE,&old)!=FALSE,"restore middle");
    Check(sgt::native::WritableRange(memory,page*3),"all restored regions accepted");
    Check(!sgt::native::WritableRange(NULL,1),"null rejected");
    Check(!sgt::native::WritableRange(memory,0),"empty rejected");
    Check(!sgt::native::WritableRange(memory,static_cast<size_t>(-1)),"overflow rejected");
    VirtualFree(memory,0,MEM_RELEASE);
    HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,static_cast<DWORD>(page*3),NULL);
    Check(mapping!=NULL,"copy view mapping");
    unsigned char* copy=mapping?static_cast<unsigned char*>(MapViewOfFile(mapping,FILE_MAP_COPY,0,0,page*3)):NULL;
    Check(copy!=NULL,"copy view");
    if(copy){
        Check(sgt::native::WritableRange(copy,page*3),"copy-on-write permitted");
        copy[0]=1; // Windows splits a touched private page from untouched COW pages.
        Check(sgt::native::WritableRange(copy,page*3),"touched and untouched COW regions permitted");
        UnmapViewOfFile(copy);
    }
    if(mapping)CloseHandle(mapping);
    printf("writable range: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
