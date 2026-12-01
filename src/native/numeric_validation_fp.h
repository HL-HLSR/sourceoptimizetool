#ifndef SGT_NUMERIC_VALIDATION_FP_H
#define SGT_NUMERIC_VALIDATION_FP_H
#include "native_fp.h"
#include <float.h>
#include <xmmintrin.h>
namespace sgt { namespace native {
// No numeric outputs cross this integer-only validation scope. Its caller's
// complete x87/SSE state must survive SDK getters and held-file validation.
class NumericValidationFpScope {
public:
    NumericValidationFpScope(){
#ifdef _WIN32
        unsigned char*storage=state_;
        __asm {mov eax,storage
               fxsave [eax]}
#else
        asm volatile("fxsave %0" : "=m"(state_));
#endif
    }
    ~NumericValidationFpScope(){
#ifdef _WIN32
        unsigned char*storage=state_;
        __asm {mov eax,storage
               fxrstor [eax]}
#else
        asm volatile("fxrstor %0" : : "m"(state_));
#endif
    }
private:
#ifdef _WIN32
    __declspec(align(16)) unsigned char state_[512];
#else
    unsigned char state_[512] __attribute__((aligned(16)));
#endif
    NumericValidationFpScope(const NumericValidationFpScope&);
    NumericValidationFpScope&operator=(const NumericValidationFpScope&);
};
typedef bool(*NumericValidationWork)(void*);
#ifdef _WIN32
inline __declspec(noinline) bool RunNumericValidationPreservingFp(NumericValidationWork work,void*context){
    if(!work||(_mm_getcsr()&0x1f80)!=0x1f80||(ReadX87Control()&_MCW_EM)!=_MCW_EM)return false;
    NumericValidationFpScope preserve;return work(context);
}
#else
inline __attribute__((noinline)) bool RunNumericValidationPreservingFp(NumericValidationWork work,void*context){
    if(!work||(_mm_getcsr()&0x1f80)!=0x1f80||(ReadX87Control()&0x3f)!=0x3f)return false;
    NumericValidationFpScope preserve;return work(context);
}
#endif
}}
#endif
