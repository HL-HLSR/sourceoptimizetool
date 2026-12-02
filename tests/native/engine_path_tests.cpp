#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "engine_path.h"
#include <stdio.h>
#include <string.h>
static int failures=0;
static void Check(bool b,const char*n){printf("%s %s\n",b?"PASS":"FAIL",n);if(!b)++failures;}
int main(){
    using namespace sgt::native;
    // C:\<Cyrillic "Igra">\maps\d1_trainstation_01.bsp as the engine returns it on a CP1251 system.
    const char cyrillic[]="C:\\\xC8\xE3\xF0\xE0\\maps\\d1_trainstation_01.bsp";
    const wchar_t expected[]=L"C:\\\x0418\x0433\x0440\x0430\\maps\\d1_trainstation_01.bsp";
    wchar_t wide[MAX_PATH]={};
    Check(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,cyrillic,-1,wide,MAX_PATH)==0,"ANSI Cyrillic path is not valid UTF-8, the former conversion refused it");
    Check(EnginePathToWide(cyrillic,wide,MAX_PATH,1251)&&!wcscmp(wide,expected),"CP1251 Cyrillic engine path converts exactly");
    SetFileApisToOEM();Check(FileApiCodePage()==CP_OEMCP,"OEM file APIs select the OEM code page");
    SetFileApisToANSI();Check(FileApiCodePage()==CP_ACP,"ANSI file APIs select the ANSI code page");
    Check(EnginePathToWide("C:\\Games\\maps\\d1.bsp",wide,MAX_PATH)&&!wcscmp(wide,L"C:\\Games\\maps\\d1.bsp"),"ASCII path converts with the file-API code page");
    Check(!EnginePathToWide(cyrillic,wide,4,1251)&&!EnginePathToWide(NULL,wide,MAX_PATH),"short buffer and missing path refused");
    printf("RESULT failures=%d\n",failures);return failures?1:0;
}
