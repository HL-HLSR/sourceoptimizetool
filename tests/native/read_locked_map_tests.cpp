#include "read_locked_map.h"
#include <stdio.h>
static int failures=0;static void Check(bool ok,const char*name){printf("%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++failures;}
static bool Put(const wchar_t*path,const char*text){HANDLE h=CreateFileW(path,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);if(h==INVALID_HANDLE_VALUE)return false;DWORD wrote=0;const bool ok=WriteFile(h,text,static_cast<DWORD>(strlen(text)),&wrote,NULL)&&wrote==strlen(text);CloseHandle(h);return ok;}
int main(){
    wchar_t folder[MAX_PATH],first[MAX_PATH],second[MAX_PATH],renamed[MAX_PATH];
    if(!GetTempPathW(MAX_PATH,folder)||!GetTempFileNameW(folder,L"glm",0,first)||!GetTempFileNameW(folder,L"glm",0,second))return 2;
    _snwprintf_s(renamed,MAX_PATH,_TRUNCATE,L"%s.guard-rename",first);if(!Put(first,"abc")||!Put(second,"abc"))return 3;
    const char*sha="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    gh_style::ReadLockedMap lock;
    Check(!lock.Open(first,"0000000000000000000000000000000000000000000000000000000000000000")&&!lock.IsOpen(),"wrong SHA refuses and releases file handle");
    Check(lock.Open(first,sha)&&lock.IsOpen(),"hash actual held read handle once");
    Check(lock.SamePath(first),"fast identity validates same volume/file ID/size/times");
    Check(!lock.SamePath(second),"same bytes in different file ID do not pass identity guard");
    HANDLE write=CreateFileW(first,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    const DWORD writeError=write==INVALID_HANDLE_VALUE?GetLastError():0;if(write!=INVALID_HANDLE_VALUE)CloseHandle(write);
    Check(write==INVALID_HANDLE_VALUE&&writeError==ERROR_SHARING_VIOLATION,"ordinary write-open denied by read lock");
    const BOOL moved=MoveFileW(first,renamed);const DWORD renameError=moved?0:GetLastError();if(moved)MoveFileW(renamed,first);
    Check(!moved&&renameError==ERROR_SHARING_VIOLATION,"rename/replacement denied while held");
    HANDLE read=CreateFileW(first,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    Check(read!=INVALID_HANDLE_VALUE,"normal engine read-open still allowed");if(read!=INVALID_HANDLE_VALUE)CloseHandle(read);
    lock.Close();write=CreateFileW(first,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    Check(write!=INVALID_HANDLE_VALUE&&!lock.IsOpen()&&!lock.SamePath(first),"unload close releases write lock and disables identity");if(write!=INVALID_HANDLE_VALUE)CloseHandle(write);
    Check(lock.Open(first,sha),"guard can open again after explicit close");lock.Close();
    DeleteFileW(first);DeleteFileW(second);printf("failures=%d\n",failures);return failures?1:0;
}
