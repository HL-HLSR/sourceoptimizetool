#ifndef SGT_SHADER_READ_LOCKED_IMAGE_H
#define SGT_SHADER_READ_LOCKED_IMAGE_H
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
#endif
