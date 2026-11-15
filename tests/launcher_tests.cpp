#define wmain SGT_LauncherEntry
#include "../launcher/injector.cpp"
#undef wmain
static int checks=0,failed=0;
static void Check(bool ok,const char*what){++checks;if(!ok){++failed;printf("FAIL: %s\n",what);}}
int wmain(){
    Check(Quote(L"")==L"\"\"","empty quoted arg");
    Check(Quote(L"C:\\path with space\\")==L"\"C:\\path with space\\\\\"","trailing slash");
    Check(Quote(L"a\"b")==L"\"a\\\"b\"","embedded quote");
    std::wstring path;
    Check(!Path(L"bad;quit",path),"reject console separator");
    Check(!Path(L"bad\nquit",path),"reject newline");
    Check(!Path(L"bad\"quote",path),"reject quote");
    Check(!Path(L"",path),"reject empty");
    wchar_t exe[32768];GetModuleFileNameW(NULL,exe,32768);
    Check(Path(exe,path),"canonical path");Check(IsFile(path),"own file");Check(Pe32(path),"own x86 PE");
    Check(!Pe32(L"Z:\\missing-sourceghostingtool-test"),"missing PE fails");
    Check(RemoteModule(GetCurrentProcessId(),L"kernel32.dll")!=NULL,"explicit samebitness module enumeration");
    Check(!RemoteModule(GetCurrentProcessId(),L"absent-sourceghostingtool.dll"),"absent remote module");
    Check(!MatchingProcess(GetCurrentProcess(),path),"refuse non-hl2 process even exact image");
    wchar_t* args[]={L"launcher",L"--pid",L"1",L"--exe",L"missing",L"--dll",L"missing"};
    Check(SGT_LauncherEntry(7,args)!=0,"invalid file never opens process");
    printf("launcher: %d checks, %d failures\n",checks,failed);return failed?1:0;
}
