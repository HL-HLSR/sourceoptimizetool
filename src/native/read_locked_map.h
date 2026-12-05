#pragma once
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincrypt.h>
#include <string.h>
#include <stdint.h>

namespace gh_style {
// Controlled private-profile identity guard. Keeping this read handle with only
// FILE_SHARE_READ denies ordinary writes/deletes/replacements. It is not a claim
// to revoke an already-created writable mapping or a privileged disk writer.
// The kernel additionally compares ALL loaded RGBExp32 bytes on every cache hit.
class ReadLockedMap {
public:
    ReadLockedMap():handle_(INVALID_HANDLE_VALUE){memset(&identity_,0,sizeof(identity_));}
    ~ReadLockedMap(){Close();}
    bool Open(const wchar_t*path,const char*expectedSha256){
        Close();if(!path||!expectedSha256||strlen(expectedSha256)!=64)return false;
        handle_=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
        if(handle_==INVALID_HANDLE_VALUE)return false;
        BY_HANDLE_FILE_INFORMATION before={},after={};unsigned char digest[32];
        bool ok=GetFileType(handle_)==FILE_TYPE_DISK&&GetFileInformationByHandle(handle_,&before)&&
            !(before.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&(before.nFileIndexHigh||before.nFileIndexLow)&&HashHeld(digest)&&
            EqualDigest(digest,expectedSha256)&&GetFileInformationByHandle(handle_,&after)&&Same(before,after);
        if(!ok){Close();return false;}identity_=after;
        if(!SamePath(path)){Close();return false;}return true;
    }
    bool SamePath(const wchar_t*path)const{
        if(handle_==INVALID_HANDLE_VALUE||!path)return false;
        BY_HANDLE_FILE_INFORMATION held={};
        if(!GetFileInformationByHandle(handle_,&held)||!Same(identity_,held))return false;
        HANDLE probe=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
        if(probe==INVALID_HANDLE_VALUE)return false;
        BY_HANDLE_FILE_INFORMATION current={};const bool ok=GetFileInformationByHandle(probe,&current)&&Same(identity_,current);
        CloseHandle(probe);return ok;
    }
    void Close(){if(handle_!=INVALID_HANDLE_VALUE)CloseHandle(handle_);handle_=INVALID_HANDLE_VALUE;memset(&identity_,0,sizeof(identity_));}
    bool IsOpen()const{return handle_!=INVALID_HANDLE_VALUE;}
    uint64_t Size()const{
        return IsOpen()?(static_cast<uint64_t>(identity_.nFileSizeHigh)<<32)|identity_.nFileSizeLow:0;
    }
    // Owner-thread use only. All bytes come from the already-hashed held file;
    // changing the shared seek cursor never reopens an unverified pathname.
    bool ReadAt(uint64_t offset,void*destination,size_t bytes)const{
        const uint64_t size=Size();
        if(!IsOpen()||offset>size||static_cast<uint64_t>(bytes)>size-offset||
           (bytes&&!destination)||offset>0x7fffffffffffffffull)return false;
        BY_HANDLE_FILE_INFORMATION before={},after={};
        if(!GetFileInformationByHandle(handle_,&before)||!Same(identity_,before))return false;
        if(bytes){
            LARGE_INTEGER position;position.QuadPart=static_cast<LONGLONG>(offset);
            if(!SetFilePointerEx(handle_,position,NULL,FILE_BEGIN))return false;
            unsigned char*out=static_cast<unsigned char*>(destination);size_t left=bytes;
            while(left){
                const DWORD wanted=static_cast<DWORD>(left>65536?65536:left);DWORD got=0;
                if(!ReadFile(handle_,out,wanted,&got,NULL)||got!=wanted)return false;
                out+=got;left-=got;
            }
        }
        return GetFileInformationByHandle(handle_,&after)&&Same(identity_,after);
    }
private:
    ReadLockedMap(const ReadLockedMap&);ReadLockedMap&operator=(const ReadLockedMap&);
    static bool SameTime(const FILETIME&a,const FILETIME&b){return a.dwLowDateTime==b.dwLowDateTime&&a.dwHighDateTime==b.dwHighDateTime;}
    static bool Same(const BY_HANDLE_FILE_INFORMATION&a,const BY_HANDLE_FILE_INFORMATION&b){
        return a.dwVolumeSerialNumber==b.dwVolumeSerialNumber&&a.nFileIndexHigh==b.nFileIndexHigh&&a.nFileIndexLow==b.nFileIndexLow&&
            a.nFileSizeHigh==b.nFileSizeHigh&&a.nFileSizeLow==b.nFileSizeLow&&SameTime(a.ftCreationTime,b.ftCreationTime)&&SameTime(a.ftLastWriteTime,b.ftLastWriteTime)&&
            !(a.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)&&!(b.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY);
    }
    static bool EqualDigest(const unsigned char*digest,const char*expected){
        const char digits[]="0123456789abcdef";for(size_t i=0;i<32;++i)if(expected[2*i]!=digits[digest[i]>>4]||expected[2*i+1]!=digits[digest[i]&15])return false;return true;
    }
    bool HashHeld(unsigned char digest[32]){
        LARGE_INTEGER zero={};if(!SetFilePointerEx(handle_,zero,NULL,FILE_BEGIN))return false;
        HCRYPTPROV provider=0;HCRYPTHASH hash=0;
        bool ok=CryptAcquireContextW(&provider,NULL,NULL,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)!=FALSE;
        if(ok)ok=CryptCreateHash(provider,CALG_SHA_256,0,0,&hash)!=FALSE;
        unsigned char buffer[65536];DWORD count=0;
        while(ok){if(!ReadFile(handle_,buffer,sizeof(buffer),&count,NULL)){ok=false;break;}if(!count)break;
            if(!CryptHashData(hash,buffer,count,0))ok=false;}
        DWORD bytes=32;if(ok)ok=CryptGetHashParam(hash,HP_HASHVAL,digest,&bytes,0)&&bytes==32;
        if(hash)CryptDestroyHash(hash);if(provider)CryptReleaseContext(provider,0);
        if(!SetFilePointerEx(handle_,zero,NULL,FILE_BEGIN))ok=false;return ok;
    }
    HANDLE handle_;BY_HANDLE_FILE_INFORMATION identity_;
};
}
#else
#include "../sgt_posix.h"
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdint.h>

namespace gh_style {
class ReadLockedMap {
public:
    ReadLockedMap():fd_(-1){memset(&identity_,0,sizeof(identity_));}
    ~ReadLockedMap(){Close();}
    bool Open(const char*path,const char*expectedSha256,const char*altSha256=NULL){
        Close();if(!path||!path[0]||!expectedSha256||strlen(expectedSha256)!=64)return false;
        fd_=open(path,O_RDONLY);if(fd_<0)return false;
        struct stat before={},after={};char digest[65]={};
        bool ok=fstat(fd_,&before)==0&&S_ISREG(before.st_mode)&&sgt::posix::HashFdSha256(fd_,digest)&&
            (strcasecmp(digest,expectedSha256)==0||(altSha256&&strcasecmp(digest,altSha256)==0))&&
            fstat(fd_,&after)==0&&Same(before,after);
        if(!ok){Close();return false;}identity_=after;
        if(!SamePath(path)){Close();return false;}return true;
    }
    bool SamePath(const char*path)const{
        if(fd_<0||!path||!path[0])return false;
        struct stat held={};if(fstat(fd_,&held)!=0||!Same(identity_,held))return false;
        struct stat current={};return stat(path,&current)==0&&Same(identity_,current);
    }
    void Close(){if(fd_>=0)close(fd_);fd_=-1;memset(&identity_,0,sizeof(identity_));}
    bool IsOpen()const{return fd_>=0;}
    uint64_t Size()const{return IsOpen()?static_cast<uint64_t>(identity_.st_size):0;}
    bool ReadAt(uint64_t offset,void*destination,size_t bytes)const{
        const uint64_t size=Size();
        if(!IsOpen()||offset>size||static_cast<uint64_t>(bytes)>size-offset||(bytes&&!destination))return false;
        struct stat before={},after={};if(fstat(fd_,&before)!=0||!Same(identity_,before))return false;
        unsigned char*out=static_cast<unsigned char*>(destination);size_t left=bytes;uint64_t pos=offset;
        while(left){
            ssize_t got=pread(fd_,out,left,static_cast<off_t>(pos));
            if(got<0){if(errno==EINTR)continue;return false;}
            if(got==0)return false;
            out+=got;left-=static_cast<size_t>(got);pos+=static_cast<uint64_t>(got);
        }
        return fstat(fd_,&after)==0&&Same(identity_,after);
    }
private:
    ReadLockedMap(const ReadLockedMap&);ReadLockedMap&operator=(const ReadLockedMap&);
    static bool Same(const struct stat&a,const struct stat&b){
        return a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&
            a.st_mtim.tv_sec==b.st_mtim.tv_sec&&a.st_mtim.tv_nsec==b.st_mtim.tv_nsec&&
            a.st_ctim.tv_sec==b.st_ctim.tv_sec&&a.st_ctim.tv_nsec==b.st_ctim.tv_nsec&&
            S_ISREG(a.st_mode)&&S_ISREG(b.st_mode);
    }
    int fd_;struct stat identity_;
};
}
#endif
