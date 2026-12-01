#ifndef SGT_NATIVE_WRITABLE_RANGE_H
#define SGT_NATIVE_WRITABLE_RANGE_H
#ifdef _WIN32
#include <windows.h>
#include <stdint.h>
namespace sgt { namespace native {
inline bool WritableRange(const void* pointer,size_t bytes) {
    if(!pointer||!bytes)return false;
    uintptr_t at=reinterpret_cast<uintptr_t>(pointer);
    const uintptr_t end=at+bytes;if(end<at)return false;
    void* allocation=NULL;
    while(at<end){
        MEMORY_BASIC_INFORMATION region={};
        if(VirtualQuery(reinterpret_cast<const void*>(at),&region,sizeof(region))!=sizeof(region)||region.State!=MEM_COMMIT||
           (region.Protect&(PAGE_GUARD|PAGE_NOACCESS))||!(region.Protect&(PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)))return false;
        if(!allocation)allocation=region.AllocationBase;
        if(region.AllocationBase!=allocation)return false;
        const uintptr_t begin=reinterpret_cast<uintptr_t>(region.BaseAddress),next=begin+region.RegionSize;
        if(begin>at||next<=at)return false;
        at=next;
    }
    return true;
}
}}
#else
#include "../sgt_posix.h"
namespace sgt { namespace native {
inline bool WritableRange(const void* pointer,size_t bytes) {
    return posix::CheckRangePerms(pointer,bytes,true,false,false);
}
}}
#endif
#endif
