#ifndef SGT_NATIVE_FP_H
#define SGT_NATIVE_FP_H
#include <float.h>

namespace sgt { namespace native {

// On x86 _controlfp_s combines the x87 and SSE controls and can hide an
// unmasked x87 exception behind the SSE mask. Read x87 independently while
// retaining the CRT's _MCW_* encoding; callers capture MXCSR separately.
inline unsigned ReadX87Control() {
    unsigned control = 0;
    __control87_2(0, 0, &control, 0);
    return control;
}

}}
#endif
