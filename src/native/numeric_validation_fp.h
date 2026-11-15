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
        unsigned char*storage=state_;
        __asm {mov eax,storage
               fxsave [eax]}
    }
    ~NumericValidationFpScope(){
        unsigned char*storage=state_;
        __asm {mov eax,storage
               fxrstor [eax]}
    }
private:
    __declspec(align(16)) unsigned char state_[512];
    NumericValidationFpScope(const NumericValidationFpScope&);
    NumericValidationFpScope&operator=(const NumericValidationFpScope&);
};
typedef bool(*NumericValidationWork)(void*);
inline __declspec(noinline) bool RunNumericValidationPreservingFp(NumericValidationWork work,void*context){
    if(!work||(_mm_getcsr()&0x1f80)!=0x1f80||(ReadX87Control()&_MCW_EM)!=_MCW_EM)return false;
    NumericValidationFpScope preserve;return work(context);
}
}}
#endif
