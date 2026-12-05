#ifndef SGT_LINUX_THREADPOOL_FIX_H
#define SGT_LINUX_THREADPOOL_FIX_H
#ifndef _WIN32

#include "sgt_posix.h"
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <dlfcn.h>

namespace sgt { namespace linux_threadpool {

// Exact Sep 29 2014 Linux Source SDK Base 2013 SP binaries (Depot 243734, manifest 2038873838433757169)
static const char* const kTier0Sha256 = "20adbd7f56681ec541e6d751f0c3841a39daa760532e3359cd2fe1bf7f59ce52";
static const char* const kVstdlibSha256 = "eea5c1ce59f6086269aea9fd507f9d1bdf415b09a2584143c5e1ccaca6c6c149";

// libtier0.so + 0x1078b: default wait wrapper for CWorkerThread::WaitForReply.
// Original: cmp $1, %al; sbb %eax, %eax; and $0x102, %eax; ret; nop
//   -> returns 0 on signaled, 0x102 on timeout, but WaitForReply expects 1 on signaled and
//      treats 0 as "Thread failed to respond, probably exited" (returning TW_TIMEOUT = -2).
// Patched:  cmp $1, %al; sbb %eax, %eax; and $0x101, %eax; inc %eax; ret
//   -> returns 1 on signaled (WAIT_OBJECT_0 + 1), 0x102 on timeout (WAIT_TIMEOUT).
static const unsigned kTier0WaitRva = 0x1078bu;
static const unsigned char kTier0WaitOrig[11] = {
    0x3c, 0x01, 0x19, 0xc0, 0x25, 0x02, 0x01, 0x00, 0x00, 0xc3, 0x90
};
static const unsigned char kTier0WaitPatched[11] = {
    0x3c, 0x01, 0x19, 0xc0, 0x25, 0x01, 0x01, 0x00, 0x00, 0x40, 0xc3
};

// libvstdlib.so: CThreadPool::ExecuteAll (0xde7b, 0xdea7), CThreadPool::SuspendExecution (0xdf2c, 0xdf5c),
// and CThreadPool::Stop (0xe2e0) send CallWorker()/WaitForReply() without waking CJobThread::Run()'s
// POSIX idle loop (which sleeps 100ms on m_pSharedQueue->m_Event + 10ms on m_JobQueue.m_Event before
// polling GetCallHandle()). Each SuspendExecution() stalls the main thread ~100ms (5-6x per load = 500-600ms).
static const unsigned kVstdlibSites[5] = {
    0x0000de7bu, // CThreadPool::ExecuteAll -> CallWorker
    0x0000dea7u, // CThreadPool::ExecuteAll -> WaitForReply
    0x0000df2cu, // CThreadPool::SuspendExecution -> CallWorker
    0x0000df5cu, // CThreadPool::SuspendExecution -> WaitForReply
    0x0000e2e0u  // CThreadPool::Stop -> CallWorker
};
static const bool kVstdlibIsWait[5] = { false, true, false, true, false };

typedef unsigned (*CallWorkerFn)(void* thread, unsigned param, unsigned timeout, bool boost, void* functor);
typedef unsigned (*WaitForReplyFn)(void* thread, unsigned timeout);
typedef bool (*EventSetFn)(void* event);
typedef bool (*EventResetFn)(void* event);

struct State {
    bool initialized;
    bool tier0Eligible;
    bool vstdlibEligible;
    bool tier0Patched;
    bool vstdlibPatched;
    unsigned char* tier0Base;
    unsigned char* vstdlibBase;
    CallWorkerFn origCallWorker;
    WaitForReplyFn origWaitForReply;
    EventSetFn eventSet;
    EventResetFn eventReset;
    int32_t origRel[5];
    State()
        : initialized(false), tier0Eligible(false), vstdlibEligible(false),
          tier0Patched(false), vstdlibPatched(false), tier0Base(NULL), vstdlibBase(NULL),
          origCallWorker(NULL), origWaitForReply(NULL), eventSet(NULL), eventReset(NULL) {
        memset(origRel, 0, sizeof(origRel));
    }
};

inline State& GetState() {
    static State* s = new State;
    return *s;
}

inline void WakeJobThread(void* jobThread) {
    State& s = GetState();
    if (!jobThread || !s.eventSet) return;
    unsigned char* t = static_cast<unsigned char*>(jobThread);
    unsigned char* shared = *reinterpret_cast<unsigned char**>(t + 0x250);
    if (shared) {
        pthread_mutex_t* mu = reinterpret_cast<pthread_mutex_t*>(shared + 0x14);
        pthread_mutex_lock(mu);
        s.eventSet(shared + 0x38);
        pthread_mutex_unlock(mu);
    }
    unsigned char* local = t + 0x1c0;
    pthread_mutex_t* lmu = reinterpret_cast<pthread_mutex_t*>(local + 0x14);
    pthread_mutex_lock(lmu);
    s.eventSet(local + 0x38);
    pthread_mutex_unlock(lmu);
}

inline void CleanupJobThreadEvents(void* jobThread) {
    State& s = GetState();
    if (!jobThread || !s.eventReset) return;
    unsigned char* t = static_cast<unsigned char*>(jobThread);
    unsigned char* shared = *reinterpret_cast<unsigned char**>(t + 0x250);
    if (shared) {
        pthread_mutex_t* mu = reinterpret_cast<pthread_mutex_t*>(shared + 0x14);
        pthread_mutex_lock(mu);
        if (*reinterpret_cast<int*>(shared + 0x0c) == 0) {
            s.eventReset(shared + 0x38);
        }
        pthread_mutex_unlock(mu);
    }
    unsigned char* local = t + 0x1c0;
    pthread_mutex_t* lmu = reinterpret_cast<pthread_mutex_t*>(local + 0x14);
    pthread_mutex_lock(lmu);
    if (*reinterpret_cast<int*>(local + 0x0c) == 0) {
        s.eventReset(local + 0x38);
    }
    pthread_mutex_unlock(lmu);
}

inline unsigned FastCallJobWorker(void* jobThread, unsigned param, unsigned timeout, bool boost, void* functor) {
    State& s = GetState();
    if (!s.origCallWorker) return 0xffffffffu;
    if (timeout == 0) {
        const unsigned r = s.origCallWorker(jobThread, param, 0, boost, functor);
        WakeJobThread(jobThread);
        return r;
    }
    // Non-zero timeout (e.g. CThreadPool::Stop with TT_INFINITE): send async (timeout=0)
    // so m_EventSend is set, wake the idle CJobThread immediately, then wait for reply.
    unsigned r = s.origCallWorker(jobThread, param, 0, boost, functor);
    WakeJobThread(jobThread);
    if (r == 0xfffffffeu && s.origWaitForReply) {
        r = s.origWaitForReply(jobThread, timeout);
    }
    CleanupJobThreadEvents(jobThread);
    return r;
}

inline unsigned FastWaitJobReply(void* jobThread, unsigned timeout) {
    State& s = GetState();
    if (!s.origWaitForReply) return 0xffffffffu;
    WakeJobThread(jobThread);
    const unsigned r = s.origWaitForReply(jobThread, timeout);
    CleanupJobThreadEvents(jobThread);
    return r;
}

inline void InitializeOnce() {
    State& s = GetState();
    if (s.initialized) return;
    bool transientError = false;

    // 1. Validate libtier0.so
    char tier0Path[4096] = {};
    void* tier0Mod = posix::FindModuleBase("libtier0.so", tier0Path, sizeof(tier0Path));
    if (tier0Mod && tier0Path[0]) {
        char sha[65] = {};
        if (!posix::HashFileSha256(tier0Path, sha)) {
            transientError = true;
        } else if (strcasecmp(sha, kTier0Sha256) == 0) {
            unsigned char* base = static_cast<unsigned char*>(tier0Mod);
            if (posix::AddressInModule(base, base + kTier0WaitRva, sizeof(kTier0WaitOrig)) &&
                memcmp(base + kTier0WaitRva, kTier0WaitOrig, sizeof(kTier0WaitOrig)) == 0) {
                s.tier0Base = base;
                s.tier0Eligible = true;
            }
        }
    }

    // 2. Validate libvstdlib.so + resolve libtier0 CWorkerThread / CThreadEvent symbols
    s.origCallWorker = reinterpret_cast<CallWorkerFn>(dlsym(RTLD_DEFAULT, "_ZN13CWorkerThread10CallWorkerEjjbP8CFunctor"));
    s.origWaitForReply = reinterpret_cast<WaitForReplyFn>(dlsym(RTLD_DEFAULT, "_ZN13CWorkerThread12WaitForReplyEj"));
    s.eventSet = reinterpret_cast<EventSetFn>(dlsym(RTLD_DEFAULT, "_ZN12CThreadEvent3SetEv"));
    s.eventReset = reinterpret_cast<EventResetFn>(dlsym(RTLD_DEFAULT, "_ZN12CThreadEvent5ResetEv"));

    char vstdPath[4096] = {};
    void* vstdMod = posix::FindModuleBase("libvstdlib.so", vstdPath, sizeof(vstdPath));
    if (vstdMod && vstdPath[0] && s.origCallWorker && s.origWaitForReply && s.eventSet && s.eventReset) {
        char sha[65] = {};
        if (!posix::HashFileSha256(vstdPath, sha)) {
            transientError = true;
        } else if (strcasecmp(sha, kVstdlibSha256) == 0) {
            unsigned char* base = static_cast<unsigned char*>(vstdMod);
            bool allOk = true;
            for (unsigned i = 0; i < 5; ++i) {
                unsigned char* site = base + kVstdlibSites[i];
                if (!posix::AddressInModule(base, site, 5) || site[0] != 0xe8) {
                    allOk = false;
                    break;
                }
                int32_t rel = 0;
                memcpy(&rel, site + 1, 4);
                const uintptr_t actual = reinterpret_cast<uintptr_t>(site + 5) + static_cast<intptr_t>(rel);
                const uintptr_t expected = kVstdlibIsWait[i]
                    ? reinterpret_cast<uintptr_t>(s.origWaitForReply)
                    : reinterpret_cast<uintptr_t>(s.origCallWorker);
                if (actual != expected) {
                    allOk = false;
                    break;
                }
                s.origRel[i] = rel;
            }
            if (allOk) {
                s.vstdlibBase = base;
                s.vstdlibEligible = true;
            }
        }
    }
    if (!transientError) {
        s.initialized = true;
    }
}

inline void SetEnabled(bool enabled) {
    InitializeOnce();
    State& s = GetState();

    // 1. Toggle libtier0.so WaitForReply fix
    if (s.tier0Eligible && s.tier0Patched != enabled) {
        unsigned char* site = s.tier0Base + kTier0WaitRva;
        const unsigned char* from = enabled ? kTier0WaitOrig : kTier0WaitPatched;
        const unsigned char* to = enabled ? kTier0WaitPatched : kTier0WaitOrig;
        if (memcmp(site, from, sizeof(kTier0WaitOrig)) == 0 &&
            posix::ProtectPages(site, sizeof(kTier0WaitOrig), PROT_READ | PROT_WRITE | PROT_EXEC)) {
            memcpy(site, to, sizeof(kTier0WaitOrig));
            __builtin___clear_cache(reinterpret_cast<char*>(site), reinterpret_cast<char*>(site + sizeof(kTier0WaitOrig)));
            posix::ProtectPages(site, sizeof(kTier0WaitOrig), PROT_READ | PROT_EXEC);
            s.tier0Patched = enabled;
        }
    }

    // 2. Toggle libvstdlib.so instant worker wakeup hooks
    if (s.vstdlibEligible && s.vstdlibPatched != enabled) {
        if (enabled && !posix::PinAddress(reinterpret_cast<const void*>(&FastCallJobWorker))) {
            return;
        }
        int32_t fromRels[5] = {};
        int32_t toRels[5] = {};
        for (unsigned i = 0; i < 5; ++i) {
            unsigned char* site = s.vstdlibBase + kVstdlibSites[i];
            const uintptr_t hookTarget = kVstdlibIsWait[i]
                ? reinterpret_cast<uintptr_t>(&FastWaitJobReply)
                : reinterpret_cast<uintptr_t>(&FastCallJobWorker);
            const int32_t hookRel = static_cast<int32_t>(hookTarget - reinterpret_cast<uintptr_t>(site + 5));
            fromRels[i] = enabled ? s.origRel[i] : hookRel;
            toRels[i] = enabled ? hookRel : s.origRel[i];
            if (site[0] != 0xe8 || memcmp(site + 1, &fromRels[i], 4) != 0) {
                return;
            }
        }
        unsigned written = 0;
        for (unsigned i = 0; i < 5; ++i) {
            unsigned char* site = s.vstdlibBase + kVstdlibSites[i];
            if (!posix::ProtectPages(site + 1, 4, PROT_READ | PROT_WRITE | PROT_EXEC)) {
                break;
            }
            memcpy(site + 1, &toRels[i], 4);
            __builtin___clear_cache(reinterpret_cast<char*>(site + 1), reinterpret_cast<char*>(site + 5));
            posix::ProtectPages(site + 1, 4, PROT_READ | PROT_EXEC);
            ++written;
        }
        if (written == 5) {
            s.vstdlibPatched = enabled;
        } else {
            for (unsigned j = 0; j < written; ++j) {
                unsigned char* site = s.vstdlibBase + kVstdlibSites[j];
                if (posix::ProtectPages(site + 1, 4, PROT_READ | PROT_WRITE | PROT_EXEC)) {
                    memcpy(site + 1, &fromRels[j], 4);
                    __builtin___clear_cache(reinterpret_cast<char*>(site + 1), reinterpret_cast<char*>(site + 5));
                    posix::ProtectPages(site + 1, 4, PROT_READ | PROT_EXEC);
                }
            }
        }
    }
}

}} // namespace sgt::linux_threadpool
#endif // !_WIN32
#endif // SGT_LINUX_THREADPOOL_FIX_H
