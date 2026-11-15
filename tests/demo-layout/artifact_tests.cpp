#include "gh_demo_artifacts.h"
#include <stdio.h>
#include <string.h>
#include <vector>
static int checks;
#define CHECK(x) { ++checks; if(!(x)) { printf("FAIL line %d: %s (%lu)\n",__LINE__,#x,GetLastError()); return 1; } }
static bool Write(const char* path,const void* bytes,DWORD count){HANDLE f=CreateFileA(path,GENERIC_WRITE,0,0,CREATE_NEW,0,0);if(f==INVALID_HANDLE_VALUE)return false;DWORD n=0;const bool ok=WriteFile(f,bytes,count,&n,0)&&n==count;CloseHandle(f);return ok;}
int main(){
    char temp[MAX_PATH],root[MAX_PATH];CHECK(GetTempPathA(sizeof(temp),temp)>0);
    sprintf_s(root,"%sgh-demo-layout-%lu-%lu",temp,GetCurrentProcessId(),GetTickCount());CHECK(CreateDirectoryA(root,0));
    SYSTEMTIME now={};now.wYear=2026;now.wMonth=10;now.wDay=28;now.wHour=17;now.wMinute=42;now.wSecond=9;now.wMilliseconds=123;
    char stem[65];CHECK(GhDemoArtifact::ReserveFolder(root,now,stem,sizeof(stem),4));CHECK(!strcmp(stem,"2026-10-28_17-42-09-123"));
    CHECK(GhDemoArtifact::ReserveFolder(root,now,stem,sizeof(stem),4));CHECK(!strcmp(stem,"2026-10-28_17-42-09-123-2"));
    char orphan[MAX_PATH];sprintf_s(orphan,"%s/2026-10-28_17-42-09-123-3",root);CHECK(Write(orphan,"orphan",6));
    CHECK(GhDemoArtifact::ReserveFolder(root,now,stem,sizeof(stem),4));CHECK(!strcmp(stem,"2026-10-28_17-42-09-123-4"));
    CHECK(!GhDemoArtifact::ReserveFolder(root,now,stem,sizeof(stem),4)&&!stem[0]);
    char missing[MAX_PATH];sprintf_s(missing,"%s/missing/child",root);CHECK(!GhDemoArtifact::ReserveFolder(missing,now,stem,sizeof(stem),4));
    char tooLong[MAX_PATH+30];memset(tooLong,'a',sizeof(tooLong)-1);tooLong[sizeof(tooLong)-1]=0;CHECK(!GhDemoArtifact::ReserveFolder(tooLong,now,stem,sizeof(stem),4));
    now.wMilliseconds=124;char tiny[4];CHECK(!GhDemoArtifact::ReserveFolder(root,now,tiny,sizeof(tiny),4));
    CHECK(GhDemoArtifact::ReserveFolder(root,now,stem,sizeof(stem),4));CHECK(!strcmp(stem,"2026-10-28_17-42-09-124"));
    char src[MAX_PATH],dest[MAX_PATH];sprintf_s(src,"%s/canonical.run",root);sprintf_s(dest,"%s/%s/canonical.run",root,stem);
    std::vector<unsigned char> bytes(180003);for(size_t i=0;i<bytes.size();++i)bytes[i]=(unsigned char)(i*37);
    CHECK(Write(src,&bytes[0],(DWORD)bytes.size()));CHECK(GhDemoArtifact::CopyFinalizedRun(src,dest));
    HANDLE f=CreateFileA(dest,GENERIC_READ,FILE_SHARE_READ,0,OPEN_EXISTING,0,0);CHECK(f!=INVALID_HANDLE_VALUE);std::vector<unsigned char> actual(bytes.size());DWORD n=0;CHECK(ReadFile(f,&actual[0],(DWORD)actual.size(),&n,0)&&n==actual.size());CHECK(actual==bytes);CloseHandle(f);
    CHECK(!GhDemoArtifact::CopyFinalizedRun(src,dest));CHECK(!GhDemoArtifact::CopyFinalizedRun(missing,dest));
    char dest2[MAX_PATH];sprintf_s(dest2,"%s/%s/open.run",root,stem);f=CreateFileA(src,GENERIC_WRITE,FILE_SHARE_READ,0,OPEN_EXISTING,0,0);CHECK(f!=INVALID_HANDLE_VALUE);CHECK(!GhDemoArtifact::CopyFinalizedRun(src,dest2));CloseHandle(f);
    CHECK(GetFileAttributesA(dest2)==INVALID_FILE_ATTRIBUTES);
    char playlist[MAX_PATH];sprintf_s(playlist,"%s/%s/run.ghplaylist",root,stem);
    CHECK(GhDemoArtifact::WriteFinalizedArtifact(playlist,&bytes[0],bytes.size()));
    CHECK(!GhDemoArtifact::WriteFinalizedArtifact(playlist,&bytes[0],bytes.size()));
    CHECK(!GhDemoArtifact::WriteFinalizedArtifact(missing,&bytes[0],bytes.size()));
    printf("demo artifacts: %d checks passed; fixture %s\n",checks,root);return 0;
}
