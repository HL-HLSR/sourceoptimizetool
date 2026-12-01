#ifndef SGT_TRACE_API_H
#define SGT_TRACE_API_H
#include <stdint.h>
#ifndef SGT_TRACE_CALL
# ifdef _WIN32
#  define SGT_TRACE_CALL __cdecl
# else
#  define SGT_TRACE_CALL
# endif
#endif
#define SGT_TRACE_API_VERSION 1
#define SGT_TRACE_INTERFACE "SourceGhostingTrace001"
enum { SGT_TRACE_AGGREGATE=1, SGT_TRACE_DEEP=2 };
enum { SGT_TRACE_INGAME=1, SGT_TRACE_PAUSED=2, SGT_TRACE_DEMO=4,
       SGT_TRACE_LOADING=8, SGT_TRACE_FOREGROUND=16 };
typedef struct SGT_TraceAPI {
    uint32_t size,version;
    uint32_t (SGT_TRACE_CALL *IsEnabled)();
    uint32_t (SGT_TRACE_CALL *Begin)(uint32_t role,const char* name,const char* detail,const char* file,uint32_t line,uint32_t flags);
    void (SGT_TRACE_CALL *End)(uint32_t token);
    void (SGT_TRACE_CALL *Mark)(uint32_t role,const char* name,const char* detail);
    void (SGT_TRACE_CALL *Frame)(uint32_t flags,const char* map,int32_t tick);
} SGT_TraceAPI;
#endif
