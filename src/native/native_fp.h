#ifndef SGT_NATIVE_FP_H
#define SGT_NATIVE_FP_H
#include <float.h>

namespace sgt { namespace native {

// On x86 _controlfp_s combines the x87 and SSE controls and can hide an
// unmasked x87 exception behind the SSE mask. Read x87 independently while
// retaining the CRT's _MCW_* encoding; callers capture MXCSR separately.
inline unsigned ReadX87Control() {
#ifdef _WIN32
    unsigned control = 0;
    __control87_2(0, 0, &control, 0);
    return control;
#else
    unsigned short fcw = 0;
    asm volatile("fnstcw %0" : "=m"(fcw));
    return static_cast<unsigned>(fcw);
#endif
}

}}
#endif
