#ifndef SGT_SHADER_READ_LOCKED_IMAGE_H
#define SGT_SHADER_READ_LOCKED_IMAGE_H
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincrypt.h>
#include <string.h>

namespace sgt { namespace shader_reset {
// Whole-file identity is established once through a held, read-only disk
// handle. FILE_SHARE_READ prevents ordinary writes, replacement and deletion.
// It does not revoke an existing writable mapping or privileged writer.
class ReadLockedImage {
public:
    ReadLockedImage() : handle_(INVALID_HANDLE_VALUE) { memset(&identity_, 0, sizeof(identity_)); }
    ~ReadLockedImage() { Close(); }
    bool Open(const wchar_t* path, const char* sha256) {
        Close(); if (!path || !sha256 || strlen(sha256) != 64) return false;
        handle_ = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (handle_ == INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION before = {}, after = {};
        unsigned char digest[32];
        const bool ok = GetFileType(handle_) == FILE_TYPE_DISK && GetFileInformationByHandle(handle_, &before) &&
            !(before.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (before.nFileIndexHigh || before.nFileIndexLow) &&
            Hash(digest) && EqualDigest(digest, sha256) && GetFileInformationByHandle(handle_, &after) && Same(before, after);
        if (!ok) { Close(); return false; }
        identity_ = after;
        if (!SamePath(path)) { Close(); return false; }
        return true;
    }
    bool HeldIdentityMatches() const {
        BY_HANDLE_FILE_INFORMATION current = {};
        return handle_ != INVALID_HANDLE_VALUE && GetFileInformationByHandle(handle_, &current) && Same(identity_, current);
    }
    bool SamePath(const wchar_t* path) const {
        if (!path || !HeldIdentityMatches()) return false;
        HANDLE probe = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (probe == INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION current = {};
        const bool ok = GetFileInformationByHandle(probe, &current) && Same(identity_, current);
        CloseHandle(probe); return ok;
    }
    void Close() {
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE; memset(&identity_, 0, sizeof(identity_));
    }
private:
    ReadLockedImage(const ReadLockedImage&);
    ReadLockedImage& operator=(const ReadLockedImage&);
    static bool SameTime(const FILETIME& a, const FILETIME& b) {
        return a.dwHighDateTime == b.dwHighDateTime && a.dwLowDateTime == b.dwLowDateTime;
    }
    static bool Same(const BY_HANDLE_FILE_INFORMATION& a, const BY_HANDLE_FILE_INFORMATION& b) {
        return a.dwVolumeSerialNumber == b.dwVolumeSerialNumber && a.nFileIndexHigh == b.nFileIndexHigh &&
            a.nFileIndexLow == b.nFileIndexLow && a.nFileSizeHigh == b.nFileSizeHigh && a.nFileSizeLow == b.nFileSizeLow &&
            SameTime(a.ftCreationTime, b.ftCreationTime) && SameTime(a.ftLastWriteTime, b.ftLastWriteTime) &&
            !(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(b.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
    }
    static bool EqualDigest(const unsigned char* digest, const char* expected) {
        const char digits[] = "0123456789abcdef";
        for (unsigned i = 0; i != 32; ++i)
            if (expected[2 * i] != digits[digest[i] >> 4] || expected[2 * i + 1] != digits[digest[i] & 15]) return false;
        return true;
    }
    bool Hash(unsigned char digest[32]) {
        LARGE_INTEGER zero = {};
        if (!SetFilePointerEx(handle_, zero, NULL, FILE_BEGIN)) return false;
        HCRYPTPROV provider = 0; HCRYPTHASH hash = 0;
        bool ok = CryptAcquireContextW(&provider, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) != FALSE;
        if (ok) ok = CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash) != FALSE;
        unsigned char buffer[65536]; DWORD count = 0;
        while (ok) {
            if (!ReadFile(handle_, buffer, sizeof(buffer), &count, NULL)) { ok = false; break; }
            if (!count) break;
            if (!CryptHashData(hash, buffer, count, 0)) ok = false;
        }
        DWORD bytes = 32;
        if (ok) ok = CryptGetHashParam(hash, HP_HASHVAL, digest, &bytes, 0) && bytes == 32;
        if (hash) CryptDestroyHash(hash);
        if (provider) CryptReleaseContext(provider, 0);
        if (!SetFilePointerEx(handle_, zero, NULL, FILE_BEGIN)) ok = false;
        return ok;
    }
    HANDLE handle_;
    BY_HANDLE_FILE_INFORMATION identity_;
};
}}
#else
#include "../sgt_posix.h"
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>

namespace sgt { namespace shader_reset {
class ReadLockedImage {
public:
    ReadLockedImage() : fd_(-1) { memset(&identity_, 0, sizeof(identity_)); }
    ~ReadLockedImage() { Close(); }
    bool Open(const char* path, const char* sha256) {
        Close();
        if (!path || !path[0] || !sha256 || strlen(sha256) != 64) return false;
        fd_ = open(path, O_RDONLY);
        if (fd_ < 0) return false;
        struct stat before = {}, after = {};
        char digest[65] = {};
        const bool ok = fstat(fd_, &before) == 0 && S_ISREG(before.st_mode) &&
            posix::HashFdSha256(fd_, digest) && strcasecmp(digest, sha256) == 0 &&
            fstat(fd_, &after) == 0 && Same(before, after);
        if (!ok) { Close(); return false; }
        identity_ = after;
        if (!SamePath(path)) { Close(); return false; }
        return true;
    }
    bool HeldIdentityMatches() const {
        struct stat current = {};
        return fd_ >= 0 && fstat(fd_, &current) == 0 && Same(identity_, current);
    }
    bool SamePath(const char* path) const {
        if (!path || !HeldIdentityMatches()) return false;
        struct stat current = {};
        return stat(path, &current) == 0 && Same(identity_, current);
    }
    void Close() {
        if (fd_ >= 0) close(fd_);
        fd_ = -1; memset(&identity_, 0, sizeof(identity_));
    }
private:
    ReadLockedImage(const ReadLockedImage&);
    ReadLockedImage& operator=(const ReadLockedImage&);
    static bool Same(const struct stat& a, const struct stat& b) {
        return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
            a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec &&
            a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec &&
            S_ISREG(a.st_mode) && S_ISREG(b.st_mode);
    }
    int fd_;
    struct stat identity_;
};
}}
#endif
#endif
