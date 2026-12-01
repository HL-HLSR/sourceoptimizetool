#ifndef SGT_SHADER_BOUNDARY_GUARD_H
#define SGT_SHADER_BOUNDARY_GUARD_H
#include "read_locked_image.h"

namespace sgt { namespace shader_reset {
// Explicit injection boundary for isolated authored fixtures. Production always
// uses MaterialBoundaryGuard; the testing setter is absent from product builds.
class BoundaryReader {
public:
    virtual ~BoundaryReader() {}
    virtual bool Initialize(void* materials) = 0;
    virtual void Close() = 0;
    virtual bool Read(void* materials, bool& inside) = 0;
    virtual const char* Reason() const = 0;
};
class MaterialBoundaryGuard : public BoundaryReader {
public:
    MaterialBoundaryGuard();
    virtual ~MaterialBoundaryGuard();
    virtual bool Initialize(void* materials);
    virtual void Close();
    virtual bool Read(void* materials, bool& inside);
    virtual const char* Reason() const { return reason_; }
private:
    MaterialBoundaryGuard(const MaterialBoundaryGuard&);
    MaterialBoundaryGuard& operator=(const MaterialBoundaryGuard&);
#ifdef _WIN32
    HMODULE module_;
#else
    void* module_;
#endif
    bool qualified_;
    ReadLockedImage disk_;
    const char* reason_;
    bool CheckLive(void* materials);
};
#ifdef SGT_SHADER_RESET_TEST
void SetBoundaryReaderForTests(BoundaryReader* reader);
#endif
}}
#endif
