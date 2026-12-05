#ifndef SGT_POSIX_H
#define SGT_POSIX_H
#ifndef _WIN32

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <dlfcn.h>
#include <link.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <wchar.h>

#ifndef SGT_EXPORT
#define SGT_EXPORT __attribute__((visibility("default")))
#endif

namespace sgt { namespace posix {

// Matches Valve libtier0.so's ThreadGetCurrentId() on 32-bit Linux (pthread_self).
inline uint32_t CurrentThreadId() {
    return static_cast<uint32_t>(pthread_self());
}

inline void CopyTrunc(char* out, size_t count, const char* text) {
    if (!out || !count) return;
    if (!text) { out[0] = 0; return; }
    size_t n = strlen(text);
    if (n >= count) n = count - 1;
    memcpy(out, text, n);
    out[n] = 0;
}

inline void CopyWideTrunc(wchar_t* out, size_t count, const wchar_t* text) {
    if (!out || !count) return;
    if (!text) { out[0] = 0; return; }
    size_t n = wcslen(text);
    if (n >= count) n = count - 1;
    wmemcpy(out, text, n);
    out[n] = 0;
}

inline bool Utf8ToWide(const char* in, wchar_t* out, size_t outCap) {
    if (!in || !out || !outCap) return false;
    size_t j = 0;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(in); *p && j + 1 < outCap; ) {
        unsigned c = *p++;
        if (c < 0x80) {
            out[j++] = static_cast<wchar_t>(c);
        } else if ((c & 0xE0) == 0xC0 && (p[0] & 0xC0) == 0x80) {
            out[j++] = static_cast<wchar_t>(((c & 0x1F) << 6) | (p[0] & 0x3F));
            p += 1;
        } else if ((c & 0xF0) == 0xE0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) {
            out[j++] = static_cast<wchar_t>(((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F));
            p += 2;
        } else if ((c & 0xF8) == 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
            out[j++] = static_cast<wchar_t>(((c & 0x07) << 18) | ((p[0] & 0x3F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F));
            p += 3;
        } else {
            out[j++] = static_cast<wchar_t>('?');
        }
    }
    out[j] = 0;
    return true;
}

inline bool WideToUtf8(const wchar_t* in, char* out, size_t outCap) {
    if (!in || !out || !outCap) return false;
    size_t j = 0;
    for (; *in; ++in) {
        uint32_t cp = static_cast<uint32_t>(*in);
        if (cp < 0x80) {
            if (j + 1 >= outCap) break;
            out[j++] = static_cast<char>(cp);
        } else if (cp < 0x800) {
            if (j + 2 >= outCap) break;
            out[j++] = static_cast<char>(0xC0 | (cp >> 6));
            out[j++] = static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            if (j + 3 >= outCap) break;
            out[j++] = static_cast<char>(0xE0 | (cp >> 12));
            out[j++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out[j++] = static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp <= 0x10FFFF) {
            if (j + 4 >= outCap) break;
            out[j++] = static_cast<char>(0xF0 | (cp >> 18));
            out[j++] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out[j++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out[j++] = static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    out[j] = 0;
    return true;
}

inline uint64_t MonotonicNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

inline void* FindModuleBase(const char* basename, char* pathOut, size_t pathCap) {
    if (pathOut && pathCap) pathOut[0] = 0;
    if (!basename || !basename[0]) return NULL;
    struct Ctx {
        const char* want;
        void* base;
        char* pathOut;
        size_t pathCap;
    } ctx = { basename, NULL, pathOut, pathCap };
    struct Helper {
        static int Cb(struct dl_phdr_info* info, size_t, void* data) {
            Ctx* c = static_cast<Ctx*>(data);
            if (!info->dlpi_name || !info->dlpi_name[0]) return 0;
            const char* slash = strrchr(info->dlpi_name, '/');
            const char* name = slash ? slash + 1 : info->dlpi_name;
            if (strcmp(name, c->want) != 0) return 0;
            c->base = reinterpret_cast<void*>(static_cast<uintptr_t>(info->dlpi_addr));
            if (c->pathOut && c->pathCap) CopyTrunc(c->pathOut, c->pathCap, info->dlpi_name);
            return 1;
        }
    };
    dl_iterate_phdr(Helper::Cb, &ctx);
    return ctx.base;
}

inline bool FindModulePathByBase(const void* base, char* pathOut, size_t pathCap) {
    if (pathOut && pathCap) pathOut[0] = 0;
    if (!base) return false;
    struct Ctx {
        uintptr_t wantBase;
        char* pathOut;
        size_t pathCap;
        bool found;
    } ctx = { reinterpret_cast<uintptr_t>(base), pathOut, pathCap, false };
    struct Helper {
        static int Cb(struct dl_phdr_info* info, size_t, void* data) {
            Ctx* c = static_cast<Ctx*>(data);
            if (!info->dlpi_name || !info->dlpi_name[0]) return 0;
            if (static_cast<uintptr_t>(info->dlpi_addr) != c->wantBase) return 0;
            if (c->pathOut && c->pathCap) CopyTrunc(c->pathOut, c->pathCap, info->dlpi_name);
            c->found = true;
            return 1;
        }
    };
    dl_iterate_phdr(Helper::Cb, &ctx);
    return ctx.found && pathOut && pathOut[0] != 0;
}

inline bool PinAddress(const void* addr) {
    if (!addr) return false;
    Dl_info info;
    memset(&info, 0, sizeof(info));
    if (!dladdr(addr, &info) || !info.dli_fname || !info.dli_fname[0]) return false;
    void* h = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
    if (!h) h = dlopen(info.dli_fname, RTLD_NOW | RTLD_NODELETE);
    return h != NULL;
}

struct MapsEntry {
    uintptr_t lo;
    uintptr_t hi;
    unsigned char perms; // bit0=r, bit1=w, bit2=x
};

struct MapsCache {
    pthread_mutex_t mu;
    MapsEntry entries[2048];
    size_t count;
    bool valid;
    uintptr_t pinnedLo[8];
    uintptr_t pinnedHi[8];
    unsigned char pinnedPerms[8];
    size_t pinnedCount;
};

inline MapsCache& GetMapsCache() {
    static MapsCache cache = { PTHREAD_MUTEX_INITIALIZER, {}, 0, false, {}, {}, {}, 0 };
    return cache;
}

inline void RegisterPinnedRange(uintptr_t lo, uintptr_t hi, unsigned char perms) {
    if (hi <= lo) return;
    MapsCache& c = GetMapsCache();
    pthread_mutex_lock(&c.mu);
    for (size_t i = 0; i < c.pinnedCount; ++i) {
        if (c.pinnedLo[i] == lo && c.pinnedHi[i] == hi) {
            c.pinnedPerms[i] = perms;
            pthread_mutex_unlock(&c.mu);
            return;
        }
    }
    if (c.pinnedCount < 8) {
        c.pinnedLo[c.pinnedCount] = lo;
        c.pinnedHi[c.pinnedCount] = hi;
        c.pinnedPerms[c.pinnedCount] = perms;
        ++c.pinnedCount;
    }
    pthread_mutex_unlock(&c.mu);
}

inline void InvalidateMapsCache() {
    MapsCache& c = GetMapsCache();
    pthread_mutex_lock(&c.mu);
    c.valid = false;
    c.pinnedCount = 0;
    pthread_mutex_unlock(&c.mu);
}

inline const char* ParseHexPtr(const char* p, const char* lim, uintptr_t& out) {
    uintptr_t v = 0;
    const char* start = p;
    while (p < lim) {
        unsigned char ch = static_cast<unsigned char>(*p);
        unsigned digit;
        if (ch >= '0' && ch <= '9') digit = ch - '0';
        else if (ch >= 'a' && ch <= 'f') digit = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') digit = ch - 'A' + 10;
        else break;
        v = (v << 4) | digit;
        ++p;
    }
    if (p == start) return NULL;
    out = v;
    return p;
}

inline void RefreshMapsCacheLocked(MapsCache& c) {
    c.count = 0;
    c.valid = false;
    int fd = open("/proc/self/maps", O_RDONLY);
    if (fd < 0) return;
    char buf[16384];
    size_t carry = 0;
    for (;;) {
        ssize_t n = read(fd, buf + carry, sizeof(buf) - carry);
        if (n < 0) { if (errno == EINTR) continue; break; }
        size_t len = carry + static_cast<size_t>(n);
        if (len == 0) break;
        const char* p = buf;
        const char* end = buf + len;
        while (p < end) {
            const char* nl = static_cast<const char*>(memchr(p, '\n', static_cast<size_t>(end - p)));
            if (!nl) {
                if (n > 0) break;
                nl = end;
            }
            uintptr_t lo = 0, hi = 0;
            const char* q = ParseHexPtr(p, nl, lo);
            if (q && q < nl && *q == '-') {
                q = ParseHexPtr(q + 1, nl, hi);
                if (q && q + 4 < nl && *q == ' ') {
                    ++q;
                    unsigned char perms = 0;
                    if (q[0] == 'r') perms |= 1;
                    if (q[1] == 'w') perms |= 2;
                    if (q[2] == 'x') perms |= 4;
                    if (c.count > 0 && c.entries[c.count - 1].hi == lo && c.entries[c.count - 1].perms == perms) {
                        c.entries[c.count - 1].hi = hi;
                    } else if (c.count < sizeof(c.entries) / sizeof(c.entries[0])) {
                        c.entries[c.count].lo = lo;
                        c.entries[c.count].hi = hi;
                        c.entries[c.count].perms = perms;
                        ++c.count;
                    }
                }
            }
            p = (nl < end) ? (nl + 1) : end;
        }
        carry = static_cast<size_t>(end - p);
        if (carry > 0 && carry < sizeof(buf)) memmove(buf, p, carry);
        else carry = 0;
        if (n == 0) break;
    }
    close(fd);
    c.valid = (c.count > 0);
}

inline size_t QueryMapsLocked(const MapsCache& c, uintptr_t target, uintptr_t end, unsigned char needMask, unsigned char forbidMask) {
    size_t loIdx = 0, hiIdx = c.count;
    while (loIdx < hiIdx) {
        size_t mid = loIdx + (hiIdx - loIdx) / 2;
        if (c.entries[mid].hi <= target) loIdx = mid + 1;
        else hiIdx = mid;
    }
    uintptr_t cursor = target;
    size_t result = 0;
    for (size_t i = loIdx; i < c.count && cursor < end; ++i) {
        const MapsEntry& e = c.entries[i];
        if (e.lo > cursor) break;
        if ((e.perms & needMask) != needMask) break;
        if ((e.perms & forbidMask) != 0) break;
        const uintptr_t segEnd = e.hi < end ? e.hi : end;
        result += static_cast<size_t>(segEnd - cursor);
        cursor = segEnd;
    }
    return result;
}

inline bool PagesMapped(uintptr_t start, size_t len) {
    if (!len) return true;
    const uintptr_t pageMask = ~uintptr_t(4095);
    const uintptr_t pStart = start & pageMask;
    const uintptr_t pEnd = (start + len + 4095u) & pageMask;
    if (pEnd <= pStart) return false;
    // msync(MS_ASYNC) checks VMA presence across the range in one fast syscall (~150 ns)
    // without touching or writing pages; returns -1/ENOMEM if any page is unmapped.
    return msync(reinterpret_cast<void*>(pStart), static_cast<size_t>(pEnd - pStart), MS_ASYNC) == 0;
}

inline size_t ReadableBytes(const void* address, size_t maximum) {
    if (!address || !maximum) return 0;
    const uintptr_t target = reinterpret_cast<uintptr_t>(address);
    const uintptr_t end = (target + maximum < target) ? ~uintptr_t(0) : target + maximum;
    MapsCache& c = GetMapsCache();
    pthread_mutex_lock(&c.mu);
    // Ultra-fast path for pinned module ranges (zero syscalls)
    for (size_t i = 0; i < c.pinnedCount; ++i) {
        if (target >= c.pinnedLo[i] && end <= c.pinnedHi[i] && (c.pinnedPerms[i] & 1)) {
            pthread_mutex_unlock(&c.mu);
            return static_cast<size_t>(end - target);
        }
    }
    if (!c.valid) RefreshMapsCacheLocked(c);
    size_t res = QueryMapsLocked(c, target, end, 1, 0);
    if (res == static_cast<size_t>(end - target)) {
        pthread_mutex_unlock(&c.mu);
        if (PagesMapped(target, res)) return res;
        pthread_mutex_lock(&c.mu);
        RefreshMapsCacheLocked(c);
        res = QueryMapsLocked(c, target, end, 1, 0);
        pthread_mutex_unlock(&c.mu);
        return res;
    }
    // Cache miss or partial: refresh once in case new mapping appeared
    RefreshMapsCacheLocked(c);
    res = QueryMapsLocked(c, target, end, 1, 0);
    pthread_mutex_unlock(&c.mu);
    return res;
}

inline bool CheckRangePerms(const void* address, size_t length, bool needWrite, bool needExec, bool forbidWrite) {
    if (!address || !length) return false;
    const uintptr_t begin = reinterpret_cast<uintptr_t>(address);
    const uintptr_t end = begin + length;
    if (end < begin) return false;
    const unsigned char needMask = 1u | (needWrite ? 2u : 0u) | (needExec ? 4u : 0u);
    const unsigned char forbidMask = forbidWrite ? 2u : 0u;
    MapsCache& c = GetMapsCache();
    pthread_mutex_lock(&c.mu);
    for (size_t i = 0; i < c.pinnedCount; ++i) {
        if (begin >= c.pinnedLo[i] && end <= c.pinnedHi[i] &&
            (c.pinnedPerms[i] & needMask) == needMask && (c.pinnedPerms[i] & forbidMask) == 0) {
            pthread_mutex_unlock(&c.mu);
            return true;
        }
    }
    if (!c.valid) RefreshMapsCacheLocked(c);
    size_t res = QueryMapsLocked(c, begin, end, needMask, forbidMask);
    if (res == length) {
        pthread_mutex_unlock(&c.mu);
        if (PagesMapped(begin, length)) return true;
        pthread_mutex_lock(&c.mu);
        RefreshMapsCacheLocked(c);
        res = QueryMapsLocked(c, begin, end, needMask, forbidMask);
        pthread_mutex_unlock(&c.mu);
        return res == length;
    }
    RefreshMapsCacheLocked(c);
    res = QueryMapsLocked(c, begin, end, needMask, forbidMask);
    pthread_mutex_unlock(&c.mu);
    return res == length;
}

inline bool ProtectPages(void* address, size_t length, int prot) {
    if (!address || !length) return false;
    long ps = sysconf(_SC_PAGESIZE);
    if (ps <= 0) ps = 4096;
    const uintptr_t mask = static_cast<uintptr_t>(ps) - 1u;
    const uintptr_t start = reinterpret_cast<uintptr_t>(address) & ~mask;
    const uintptr_t end = (reinterpret_cast<uintptr_t>(address) + length + mask) & ~mask;
    if (end < start) return false;
    const bool ok = mprotect(reinterpret_cast<void*>(start), static_cast<size_t>(end - start), prot) == 0;
    InvalidateMapsCache();
    return ok;
}

inline bool AddressInModule(const void* moduleBase, const void* address, size_t length) {
    if (!moduleBase || !address || !length) return false;
    const uintptr_t begin = reinterpret_cast<uintptr_t>(address);
    const uintptr_t end = begin + length;
    if (end < begin) return false;
    struct Ctx {
        uintptr_t base, begin, end;
        bool ok;
    } ctx = { reinterpret_cast<uintptr_t>(moduleBase), begin, end, false };
    struct Helper {
        static int Cb(struct dl_phdr_info* info, size_t, void* data) {
            Ctx* c = static_cast<Ctx*>(data);
            if (static_cast<uintptr_t>(info->dlpi_addr) != c->base) return 0;
            uintptr_t cursor = c->begin;
            for (int i = 0; i < info->dlpi_phnum; ++i) {
                if (info->dlpi_phdr[i].p_type != PT_LOAD) continue;
                const uintptr_t lo = c->base + info->dlpi_phdr[i].p_vaddr;
                const uintptr_t hi = lo + info->dlpi_phdr[i].p_memsz;
                if (cursor >= lo && c->end <= hi) { c->ok = true; return 1; }
            }
            return 1;
        }
    };
    dl_iterate_phdr(Helper::Cb, &ctx);
    return ctx.ok && ReadableBytes(address, length) == length;
}

// Self-contained SHA-256 (FIPS 180-4) so SGT pure tests and runtime have zero external crypto deps.
class Sha256 {
public:
    Sha256() { Reset(); }
    void Reset() {
        h_[0] = 0x6a09e667u; h_[1] = 0xbb67ae85u; h_[2] = 0x3c6ef372u; h_[3] = 0xa54ff53au;
        h_[4] = 0x510e527fu; h_[5] = 0x9b05688cu; h_[6] = 0x1f83d9abu; h_[7] = 0x5be0cd19u;
        total_ = 0; used_ = 0;
    }
    void Update(const void* data, size_t len) {
        const unsigned char* p = static_cast<const unsigned char*>(data);
        total_ += len;
        while (len) {
            size_t take = 64 - used_;
            if (take > len) take = len;
            memcpy(buf_ + used_, p, take);
            used_ += take; p += take; len -= take;
            if (used_ == 64) { Transform(buf_); used_ = 0; }
        }
    }
    void Final(unsigned char digest[32]) {
        uint64_t bits = total_ * 8ULL;
        unsigned char pad = 0x80;
        Update(&pad, 1);
        unsigned char zero[64] = {};
        if (used_ > 56) Update(zero, 64 - used_);
        Update(zero, 56 - used_);
        unsigned char lenbe[8];
        for (int i = 0; i < 8; ++i) lenbe[i] = static_cast<unsigned char>((bits >> ((7 - i) * 8)) & 0xFF);
        Update(lenbe, 8);
        for (int i = 0; i < 8; ++i) {
            digest[i * 4 + 0] = static_cast<unsigned char>((h_[i] >> 24) & 0xFF);
            digest[i * 4 + 1] = static_cast<unsigned char>((h_[i] >> 16) & 0xFF);
            digest[i * 4 + 2] = static_cast<unsigned char>((h_[i] >> 8) & 0xFF);
            digest[i * 4 + 3] = static_cast<unsigned char>(h_[i] & 0xFF);
        }
    }
    static void ToHex(const unsigned char digest[32], char out[65]) {
        static const char hex[] = "0123456789abcdef";
        for (unsigned i = 0; i < 32; ++i) {
            out[i * 2] = hex[digest[i] >> 4];
            out[i * 2 + 1] = hex[digest[i] & 15];
        }
        out[64] = 0;
    }
private:
    static inline uint32_t Rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }
    void Transform(const unsigned char block[64]) {
        static const uint32_t k[64] = {
            0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
            0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
            0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
            0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
            0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
            0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
            0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
            0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t(block[i*4]) << 24) | (uint32_t(block[i*4+1]) << 16) | (uint32_t(block[i*4+2]) << 8) | uint32_t(block[i*4+3]);
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = Rotr(w[i-15], 7) ^ Rotr(w[i-15], 18) ^ (w[i-15] >> 3);
            uint32_t s1 = Rotr(w[i-2], 17) ^ Rotr(w[i-2], 19) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint32_t a=h_[0], b=h_[1], c=h_[2], d=h_[3], e=h_[4], f=h_[5], g=h_[6], hh=h_[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = hh + S1 + ch + k[i] + w[i];
            uint32_t S0 = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h_[0]+=a; h_[1]+=b; h_[2]+=c; h_[3]+=d; h_[4]+=e; h_[5]+=f; h_[6]+=g; h_[7]+=hh;
    }
    uint32_t h_[8];
    uint64_t total_;
    unsigned char buf_[64];
    size_t used_;
};

inline bool HashFdSha256(int fd, char out[65], uint64_t* outSize = NULL) {
    if (fd < 0) return false;
    struct stat st = {};
    const bool hasStat = (fstat(fd, &st) == 0 && S_ISREG(st.st_mode));
    struct ShaCacheEntry {
        dev_t dev;
        ino_t ino;
        off_t size;
        struct timespec mtim;
        struct timespec ctim;
        char hex[65];
        bool valid;
    };
    struct ShaCache {
        pthread_mutex_t mu;
        ShaCacheEntry entries[16];
        unsigned next;
    };
    static ShaCache cache = { PTHREAD_MUTEX_INITIALIZER, {}, 0 };
    if (hasStat) {
        pthread_mutex_lock(&cache.mu);
        for (unsigned i = 0; i < 16; ++i) {
            const ShaCacheEntry& e = cache.entries[i];
            if (e.valid && e.dev == st.st_dev && e.ino == st.st_ino && e.size == st.st_size &&
                e.mtim.tv_sec == st.st_mtim.tv_sec && e.mtim.tv_nsec == st.st_mtim.tv_nsec &&
                e.ctim.tv_sec == st.st_ctim.tv_sec && e.ctim.tv_nsec == st.st_ctim.tv_nsec) {
                memcpy(out, e.hex, 65);
                if (outSize) *outSize = static_cast<uint64_t>(e.size);
                pthread_mutex_unlock(&cache.mu);
                return lseek(fd, 0, SEEK_SET) == 0;
            }
        }
        pthread_mutex_unlock(&cache.mu);
    }
    if (lseek(fd, 0, SEEK_SET) != 0) return false;
    Sha256 sha;
    unsigned char buf[65536];
    uint64_t total = 0;
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0) { if (errno == EINTR) continue; return false; }
        if (n == 0) break;
        sha.Update(buf, static_cast<size_t>(n));
        total += static_cast<uint64_t>(n);
    }
    unsigned char digest[32];
    sha.Final(digest);
    Sha256::ToHex(digest, out);
    if (outSize) *outSize = total;
    if (lseek(fd, 0, SEEK_SET) != 0) return false;
    if (hasStat && total == static_cast<uint64_t>(st.st_size)) {
        struct stat stAfter = {};
        if (fstat(fd, &stAfter) == 0 && stAfter.st_dev == st.st_dev && stAfter.st_ino == st.st_ino &&
            stAfter.st_size == st.st_size && stAfter.st_mtim.tv_sec == st.st_mtim.tv_sec &&
            stAfter.st_mtim.tv_nsec == st.st_mtim.tv_nsec &&
            stAfter.st_ctim.tv_sec == st.st_ctim.tv_sec &&
            stAfter.st_ctim.tv_nsec == st.st_ctim.tv_nsec) {
            pthread_mutex_lock(&cache.mu);
            ShaCacheEntry& e = cache.entries[cache.next++ & 15u];
            e.dev = st.st_dev;
            e.ino = st.st_ino;
            e.size = st.st_size;
            e.mtim = st.st_mtim;
            e.ctim = st.st_ctim;
            memcpy(e.hex, out, 65);
            e.valid = true;
            pthread_mutex_unlock(&cache.mu);
        }
    }
    return true;
}

inline bool HashFileSha256(const char* path, char out[65], uint64_t* outSize = NULL) {
    if (!path || !path[0]) return false;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    bool ok = HashFdSha256(fd, out, outSize);
    close(fd);
    return ok;
}

// Accepted Sep 29 2014 Linux engine.so SHA-256 digests:
// 1) PT_GNU_STACK execstack-cleared (needed on modern glibc >= 2.41)
// 2) Pristine Valve Steam depot 243734 manifest 2038873838433757169
inline const char* LinuxEngineShaExecstackCleared() {
    return "0b58282e63d2625b44a5b3435678f1da40fcc11ca6b0dc7b4ede4691ba857e2f";
}
inline const char* LinuxEngineShaPristine() {
    return "b02ef7e88560181d71419bac24aba5bd09691d3dd0aaf663a6be3a2c7db44d79";
}
inline bool IsSupportedLinuxEngineSha(const char* sha) {
    if (!sha) return false;
    return strcasecmp(sha, LinuxEngineShaExecstackCleared()) == 0 ||
           strcasecmp(sha, LinuxEngineShaPristine()) == 0;
}

}} // namespace sgt::posix
#endif // !_WIN32
#endif // SGT_POSIX_H
