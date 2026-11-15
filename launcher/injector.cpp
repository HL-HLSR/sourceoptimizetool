// Authored x86 launcher. Explicit target only; no scanning/injection into peers.
// LoadLibrary runs on a bootstrap thread; SDK setup is performed later by the
// engine's plugin_load command on its own main thread.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <wchar.h>
#include <string>
#include <vector>

struct Handle {
    HANDLE h;
    explicit Handle(HANDLE x=NULL):h(x) {}
    ~Handle(){ if(h && h!=INVALID_HANDLE_VALUE) CloseHandle(h); }
private: Handle(const Handle&); Handle& operator=(const Handle&);
};
static bool Path(const wchar_t* in,std::wstring& out) {
    if (!in || !*in || wcspbrk(in,L"\"\r\n;")) return false;
    wchar_t buffer[32768];
    DWORD n=GetFullPathNameW(in,32768,buffer,NULL);
    if (!n || n>=32768) return false;
    out=buffer; return true;
}
static bool IsFile(const std::wstring& path) {
    DWORD a=GetFileAttributesW(path.c_str());
    return a!=INVALID_FILE_ATTRIBUTES && !(a&FILE_ATTRIBUTE_DIRECTORY);
}
static std::wstring Quote(const std::wstring& input) {
    std::wstring result=L"\""; unsigned slashes=0;
    for(size_t i=0;i<input.size();++i) {
        wchar_t c=input[i];
        if(c==L'\\') { ++slashes; continue; }
        result.append(slashes*(c==L'"'?2:1),L'\\'); slashes=0;
        if(c==L'"') result+=L'\\'; result+=c;
    }
    result.append(slashes*2,L'\\'); result+=L'"'; return result;
}
static bool Pe32(const std::wstring& path) {
    Handle f(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL));
    if(f.h==INVALID_HANDLE_VALUE) return false;
    IMAGE_DOS_HEADER dos; DWORD read=0;
    if(!ReadFile(f.h,&dos,sizeof(dos),&read,NULL)||read!=sizeof(dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<0) return false;
    if(SetFilePointer(f.h,dos.e_lfanew,NULL,FILE_BEGIN)==INVALID_SET_FILE_POINTER) return false;
    IMAGE_NT_HEADERS32 nt;
    return ReadFile(f.h,&nt,sizeof(nt),&read,NULL) && read==sizeof(nt) && nt.Signature==IMAGE_NT_SIGNATURE &&
        nt.FileHeader.Machine==IMAGE_FILE_MACHINE_I386 && nt.OptionalHeader.Magic==IMAGE_NT_OPTIONAL_HDR32_MAGIC;
}
static HMODULE RemoteModule(DWORD pid,const wchar_t* name,DWORD* size=NULL) {
    Handle snap(CreateToolhelp32Snapshot(TH32CS_SNAPMODULE|TH32CS_SNAPMODULE32,pid));
    if(snap.h==INVALID_HANDLE_VALUE) return NULL;
    MODULEENTRY32W entry={}; entry.dwSize=sizeof(entry);
    if(Module32FirstW(snap.h,&entry)) do {
        if(!_wcsicmp(entry.szModule,name)) { if(size)*size=entry.modBaseSize; return entry.hModule; }
    } while(Module32NextW(snap.h,&entry));
    return NULL;
}
static bool MatchingProcess(HANDLE process,const std::wstring& expected) {
    wchar_t path[32768]; DWORD n=32768;
    if(!QueryFullProcessImageNameW(process,0,path,&n)) return false;
    std::wstring actual; if(!Path(path,actual)||_wcsicmp(actual.c_str(),expected.c_str())) return false;
    const wchar_t* base=wcsrchr(actual.c_str(),L'\\');
    return base && !_wcsicmp(base+1,L"hl2.exe");
}
static bool Inject(HANDLE process,DWORD pid,const std::wstring& dll) {
    // GetProcAddress may forward into KernelBase. Resolve its actual owner and
    // the corresponding TARGET base; never assume equal ASLR addresses.
    FARPROC load=GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"LoadLibraryW");
    HMODULE owner=NULL;
    if(!load || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(load),&owner)) return false;
    wchar_t ownerPath[32768];
    if(!GetModuleFileNameW(owner,ownerPath,32768)) return false;
    const wchar_t* ownerName=wcsrchr(ownerPath,L'\\'); if(!ownerName) return false;
    DWORD remoteSize=0; HMODULE remoteOwner=RemoteModule(pid,ownerName+1,&remoteSize);
    const size_t offset=reinterpret_cast<const unsigned char*>(load)-reinterpret_cast<const unsigned char*>(owner);
    if(!remoteOwner || offset>=remoteSize) return false;
    void* remote=VirtualAllocEx(process,NULL,(dll.size()+1)*sizeof(wchar_t),MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if(!remote) return false;
    SIZE_T wrote=0; const SIZE_T bytes=(dll.size()+1)*sizeof(wchar_t);
    bool ok=WriteProcessMemory(process,remote,dll.c_str(),bytes,&wrote)!=FALSE && wrote==bytes;
    if(ok) {
        LPTHREAD_START_ROUTINE start=reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<unsigned char*>(remoteOwner)+offset);
        Handle thread(CreateRemoteThread(process,NULL,0,start,remote,0,NULL));
        if(!thread.h) ok=false;
        else if(WaitForSingleObject(thread.h,15000)!=WAIT_OBJECT_0) {
            // The remote thread may still read the pathname. Intentionally
            // retain that small allocation until process exit; do not kill it.
            printf("inject: remote load timed out; restart target before retry\n"); return false;
        } else {
            DWORD module=0; ok=GetExitCodeThread(thread.h,&module)!=FALSE && module!=0;
            printf("inject: pid=%lu module=0x%08lx\n",pid,module);
        }
    }
    VirtualFreeEx(process,remote,0,MEM_RELEASE); return ok;
}
struct WindowSearch { DWORD pid; HWND hwnd; };
static BOOL CALLBACK FindGame(HWND window,LPARAM opaque) {
    WindowSearch* search=reinterpret_cast<WindowSearch*>(opaque); DWORD pid=0;
    GetWindowThreadProcessId(window,&pid);
    wchar_t cls[128];
    if(pid==search->pid && GetClassNameW(window,cls,128) && !wcscmp(cls,L"Valve001")) { search->hwnd=window; return FALSE; }
    return TRUE;
}
static HWND GameWindow(HDESK desktop,DWORD pid) {
    WindowSearch search={pid,NULL}; EnumDesktopWindows(desktop,FindGame,reinterpret_cast<LPARAM>(&search)); return search.hwnd;
}
static bool SendConsole(HWND window,const std::wstring& command) {
    // Valve WM_COPYDATA expects a narrow, NUL-terminated console command.
    int size=WideCharToMultiByte(CP_ACP,WC_NO_BEST_FIT_CHARS,command.c_str(),-1,NULL,0,NULL,NULL);
    if(size<=0) return false;
    std::vector<char> text(size); BOOL usedDefault=FALSE;
    if(!WideCharToMultiByte(CP_ACP,WC_NO_BEST_FIT_CHARS,command.c_str(),-1,&text[0],size,NULL,&usedDefault)||usedDefault) return false;
    COPYDATASTRUCT data={0,static_cast<DWORD>(size),&text[0]}; DWORD_PTR result=0;
    return SendMessageTimeoutW(window,WM_COPYDATA,0,reinterpret_cast<LPARAM>(&data),SMTO_ABORTIFHUNG,5000,&result)!=0;
}
static bool PluginLoad(HWND window,const std::wstring& dll) {
    std::wstring consolePath=dll;
    for(size_t i=0;i<consolePath.size();++i) if(consolePath[i]==L'\\')consolePath[i]=L'/';
    return SendConsole(window,L"plugin_load "+Quote(consolePath)+L"\n");
}
static int Fail(const char* reason) { printf("sourceoptimizetool launcher: %s (win32=%lu)\n",reason,GetLastError()); return 1; }
int wmain(int argc,wchar_t** argv) {
    std::wstring exe,dll,mod,desktopName; DWORD pid=0; bool launch=false,hidden=false,dev=false,logging=false;
    for(int i=1;i<argc;++i) {
        const wchar_t* key=argv[i];
        if(!wcscmp(key,L"--hidden")) { hidden=true; continue; }
        if(!wcscmp(key,L"--launch")) { launch=true; continue; }
        if(!wcscmp(key,L"--dev")) { dev=true; continue; }
        if(!wcscmp(key,L"--log")) { logging=true; continue; }
        if(i+1>=argc) return Fail("missing option value");
        if(!wcscmp(key,L"--exe")) { if(!Path(argv[++i],exe))return Fail("invalid executable path"); }
        else if(!wcscmp(key,L"--dll")) { if(!Path(argv[++i],dll))return Fail("invalid DLL path"); }
        else if(!wcscmp(key,L"--mod")) { if(!Path(argv[++i],mod))return Fail("invalid mod path"); }
        else if(!wcscmp(key,L"--desktop")) desktopName=argv[++i];
        else if(!wcscmp(key,L"--pid")) { wchar_t* end=NULL; pid=wcstoul(argv[++i],&end,10); if(!pid||!end||*end)return Fail("invalid PID"); }
        else return Fail("unknown option");
    }
    if(!IsFile(exe)||!IsFile(dll)||!Pe32(exe)||!Pe32(dll))return Fail("explicit x86 executable and DLL required");
    if(launch && (pid || mod.empty() || !IsFile(mod+L"\\gameinfo.txt"))) return Fail("launch needs an isolated mod directory and no PID");
    if(!launch && (!pid || hidden)) return Fail("attach needs explicit PID; hidden is launch-only");
    HDESK desktop=NULL; bool closeDesktop=false;
    Handle process,mainThread,job;
    if(launch) {
        if(hidden) {
            wchar_t name[128]; swprintf_s(name,L"sourceoptimizetool_%lu_%lu",GetCurrentProcessId(),GetTickCount());
            desktopName=name;
            desktop=CreateDesktopW(name,NULL,NULL,0,DESKTOP_CREATEWINDOW|DESKTOP_ENUMERATE|DESKTOP_READOBJECTS|DESKTOP_WRITEOBJECTS,NULL);
            if(!desktop)return Fail("hidden desktop creation failed"); closeDesktop=true;
        }
        std::wstring station=L"winsta0\\"+desktopName;
        STARTUPINFOW si={}; si.cb=sizeof(si); si.lpDesktop=desktopName.empty()?NULL:&station[0];
        if(hidden) { si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=SW_HIDE; }
        std::wstring command=Quote(exe)+L" -game "+Quote(mod)+L" -steam -insecure -multirun -novid";
        if(hidden) command+=L" -nojoy -nomouse -windowed -w 960 -h 540 -condebug";
        else if(logging) command+=L" -condebug";
        if(dev) command+=L" -dev";
        PROCESS_INFORMATION pi={}; std::wstring cwd=mod;
        if(!CreateProcessW(exe.c_str(),&command[0],NULL,NULL,FALSE,CREATE_SUSPENDED,NULL,cwd.c_str(),&si,&pi))return Fail("game launch failed");
        process.h=pi.hProcess; mainThread.h=pi.hThread; pid=pi.dwProcessId;
        if(hidden) {
            job.h=CreateJobObjectW(NULL,NULL); JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits={};
            limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if(!job.h || !SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&limits,sizeof(limits)) || !AssignProcessToJobObject(job.h,process.h)) {
                TerminateProcess(process.h,2); return Fail("hidden job setup failed");
            }
        }
        if(ResumeThread(mainThread.h)==DWORD(-1)){TerminateProcess(process.h,2);return Fail("resume failed");}
        printf("launch: pid=%lu desktop=%ls\n",pid,desktopName.empty()?L"(current)":desktopName.c_str());
    } else process.h=OpenProcess(PROCESS_CREATE_THREAD|PROCESS_QUERY_INFORMATION|PROCESS_VM_OPERATION|PROCESS_VM_WRITE|PROCESS_VM_READ|SYNCHRONIZE,FALSE,pid);
    if(!process.h || !MatchingProcess(process.h,exe))return Fail("target image does not match explicit hl2.exe");
    if(!desktop) {
        if(desktopName.empty()) desktop=GetThreadDesktop(GetCurrentThreadId());
        else {
            const wchar_t* name=wcsrchr(desktopName.c_str(),L'\\');
            desktop=OpenDesktopW(name?name+1:desktopName.c_str(),0,FALSE,DESKTOP_ENUMERATE|DESKTOP_READOBJECTS); closeDesktop=true;
        }
    }
    if(!desktop)return Fail("target desktop unavailable");
    wchar_t eventName[128]; swprintf_s(eventName,L"Local\\SourceOptimizeTool.Ready.%lu",pid);
    Handle ready(CreateEventW(NULL,TRUE,FALSE,eventName));
    if(!ready.h)return Fail("ready event unavailable");
    HWND window=NULL;
    DWORD start=GetTickCount();
    while(GetTickCount()-start<90000 && WaitForSingleObject(process.h,0)==WAIT_TIMEOUT) {
        if(RemoteModule(pid,L"client.dll") && RemoteModule(pid,L"server.dll") && RemoteModule(pid,L"tier0.dll") && RemoteModule(pid,L"engine.dll")) {
            window=GameWindow(desktop,pid); if(window)break;
        }
        Sleep(100);
    }
    if(!window)return Fail("game bootstrap timed out");
    if(WaitForSingleObject(ready.h,0)!=WAIT_OBJECT_0) {
        if(!Inject(process.h,pid,dll))return Fail("LoadLibrary injection failed");
        if(!PluginLoad(window,dll))return Fail("engine main-thread plugin_load failed");
        HANDLE wait[]={ready.h,process.h};
        if(WaitForMultipleObjects(2,wait,FALSE,30000)!=WAIT_OBJECT_0)return Fail("plugin did not become ready; inspect console.log");
    }
    // These commands become available only after the handshake. An optional
    // dedicated cfg avoids losing early autoexec commands during late attach.
    if(launch && IsFile(mod+L"\\cfg\\sourceoptimizetool.cfg")) {
        if(!SendConsole(window,L"exec sourceoptimizetool.cfg\n"))return Fail("post-registration cfg queue failed");
        printf("sourceoptimizetool: queued cfg/sourceoptimizetool.cfg after registration\n");
    }
    printf("sourceoptimizetool ready: pid=%lu; SDK initialization on engine main thread\n",pid); fflush(stdout);
    if(launch && hidden) WaitForSingleObject(process.h,INFINITE);
    if(closeDesktop)CloseDesktop(desktop);
    return 0;
}
