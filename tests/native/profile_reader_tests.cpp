#include "read_locked_map.h"
#include <stdint.h>
#include <stdio.h>
static int checks=0,failed=0;
static void Check(bool ok,const char*n){++checks;if(!ok){++failed;printf("FAIL %s\n",n);}}
int main(){
 wchar_t folder[MAX_PATH]={},name[MAX_PATH]={};
 if(!GetTempPathW(MAX_PATH,folder)||!GetTempFileNameW(folder,L"sgp",0,name))return 2;
 HANDLE out=CreateFileW(name,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);if(out==INVALID_HANDLE_VALUE)return 3;
 DWORD wrote=0;const bool put=WriteFile(out,"abc",3,&wrote,NULL)!=FALSE&&wrote==3;CloseHandle(out);if(!put)return 4;
 gh_style::ReadLockedMap f;unsigned char bytes[8]={};
 Check(!f.ReadAt(0,bytes,1),"closed reader refuses");
 Check(f.Open(name,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),"held identity opened");
 Check(f.Size()==3,"size from held identity");
 Check(f.ReadAt(0,bytes,3)&&!memcmp(bytes,"abc",3),"full exact read");
 Check(f.ReadAt(2,bytes,1)&&bytes[0]=='c',"last byte read");
 Check(f.ReadAt(0,bytes,1)&&bytes[0]=='a',"absolute seek independent from previous cursor");
 Check(f.ReadAt(3,NULL,0),"zero-byte exact-end read");
 Check(!f.ReadAt(3,bytes,1),"one past end refuses");
 Check(!f.ReadAt(4,NULL,0),"zero-byte out of range refuses");
 Check(!f.ReadAt(0,NULL,1),"null nonempty destination refuses");
 Check(!f.ReadAt(UINT64_MAX,bytes,2),"uint64 wrap refuses");
 Check(!f.ReadAt(2,bytes,static_cast<size_t>(-1)),"large count subtraction bound refuses");
 Check(f.ReadAt(1,bytes,2)&&!memcmp(bytes,"bc",2),"failed bounds checks do not contaminate later valid read");
 f.Close();Check(f.Size()==0&&!f.ReadAt(0,NULL,0),"close invalidates even empty reads");
 Check(DeleteFileW(name)!=FALSE,"test-owned file released");
 printf("profile reader checks=%d failures=%d\n",checks,failed);return failed?1:0;
}
