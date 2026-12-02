#ifndef SGT_NATIVE_ENGINE_PATH_H
#define SGT_NATIVE_ENGINE_PATH_H
#include <windows.h>
namespace sgt { namespace native {
// The engine filesystem returns full paths in the file-API code page (ANSI
// unless SetFileApisToOEM was called), never UTF-8. Invalid bytes refuse the path.
inline unsigned FileApiCodePage(){return AreFileApisANSI()?CP_ACP:CP_OEMCP;}
inline bool EnginePathToWide(const char*path,wchar_t*wide,int capacity,unsigned codePage=FileApiCodePage()) {
    return path&&wide&&capacity>0&&MultiByteToWideChar(codePage,MB_ERR_INVALID_CHARS,path,-1,wide,capacity)!=0;
}
}}
#endif
