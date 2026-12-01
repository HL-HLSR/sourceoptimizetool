#include "../src/engine_patches.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static int checks, failures;
static void Check(bool ok, const char* expression, const char* file, int line) { ++checks; if (!ok) { ++failures; printf("FAIL %s:%d: %s\n", file, line, expression); } }
#define CHECK(x) Check(!!(x), #x, __FILE__, __LINE__)
class BufferIO : public sgt::PatchIO {
public:
    sgt::PatchSample sample;
    unsigned writes;
    bool write_ok;
    explicit BufferIO(sgt::PatchId id) : writes(0), write_ok(true) {
        memset(&sample, 0, sizeof(sample)); sample.guard = sgt::GUARD_OK;
        const sgt::PatchSpec& s = sgt::GetPatchSpec(id);
        sample.length = s.length; memcpy(sample.bytes, s.original, s.length);
    }
    sgt::PatchSample Read(const sgt::PatchSpec&) { return sample; }
    bool Write(const sgt::PatchSpec& s, bool enabled) {
        ++writes; if (!write_ok) return false;
        memcpy(sample.bytes + s.write_offset, (enabled ? s.patched : s.original) + s.write_offset, s.write_length);
        return true;
    }
    void Foreign(sgt::PatchId id, bool enabled) {
        const sgt::PatchSpec& s = sgt::GetPatchSpec(id); memcpy(sample.bytes, enabled ? s.patched : s.original, s.length);
    }
};
static void PatchStates() {
    for (int n = 0; n < sgt::PATCH_COUNT; ++n) {
        const sgt::PatchId id = static_cast<sgt::PatchId>(n);
        BufferIO io(id); sgt::GuardedPatch patch(id);
        CHECK(patch.Refresh(io).available); CHECK(!patch.state().applied);
        CHECK(patch.SetEnabled(true, io).owned); CHECK(patch.state().applied); CHECK(io.writes == 1);
        patch.SetEnabled(true, io); CHECK(io.writes == 1);
        patch.SetEnabled(false, io); CHECK(!patch.state().applied); CHECK(!patch.state().owned); CHECK(io.writes == 2);
        io.Foreign(id, true); patch.Refresh(io);
        CHECK(patch.state().applied); CHECK(patch.state().foreign); CHECK(!patch.state().owned);
        patch.SetEnabled(false, io); CHECK(patch.state().applied); CHECK(io.writes == 2);
        /* P2 regression: 00 foreign -> foreign restores 01 while request off.
         * Both Refresh and SetEnabled(false) must report actual original state. */
        io.Foreign(id, false); patch.SetEnabled(false, io);
        CHECK(!patch.state().applied); CHECK(!patch.state().foreign); CHECK(io.writes == 2);
        io.Foreign(id, true); patch.Refresh(io); io.Foreign(id, false); patch.Refresh(io);
        CHECK(!patch.state().applied); CHECK(!patch.state().owned);
        patch.SetEnabled(true, io); io.sample.bytes[0] = 0xCC; patch.SetEnabled(false, io);
        CHECK(patch.state().conflict); CHECK(!patch.state().owned); CHECK(io.writes == 3);
        for (int g = sgt::GUARD_NO_MODULE; g <= sgt::GUARD_HASH_MISMATCH; ++g) {
            BufferIO bad(id); bad.sample.guard = static_cast<sgt::PatchGuard>(g);
            sgt::GuardedPatch blocked(id); blocked.SetEnabled(true, bad);
            CHECK(!blocked.state().available); CHECK(!blocked.state().applied); CHECK(bad.writes == 0);
        }
        BufferIO fail(id); fail.write_ok = false; sgt::GuardedPatch failed(id);
        failed.SetEnabled(true, fail); CHECK(!failed.state().applied); CHECK(!failed.state().owned);
        CHECK(failed.state().guard == sgt::GUARD_WRITE);
        BufferIO restore_fail(id); sgt::GuardedPatch retry(id); retry.SetEnabled(true, restore_fail);
        restore_fail.write_ok = false; retry.SetEnabled(false, restore_fail);
        CHECK(retry.state().owned); CHECK(retry.state().applied); CHECK(retry.state().guard == sgt::GUARD_WRITE);
        restore_fail.write_ok = true; retry.SetEnabled(false, restore_fail); CHECK(!retry.state().owned);
    }
}
static void Guards() {
#ifdef _WIN32
    CHECK(sgt::GetPatchSpec(sgt::PATCH_PROGRESS).rva == 0x1AB257u);
    CHECK(sgt::GetPatchSpec(sgt::PATCH_SLEEP).rva == 0x15D48Fu);
    CHECK(sgt::GetPatchSpec(sgt::PATCH_MATERIALS).rva == 0x11B3D2u);
    const char* expected = "8b926f2832555354ea40a73aa607762605323b119c27453e80ed1b865920de46";
    CHECK(sgt::SameSha256(sgt::SupportedEngineSha256(), expected));
    CHECK(!sgt::SameSha256(NULL, expected)); CHECK(!sgt::SameSha256("", expected));
    unsigned char pe[256] = {0}; CHECK(sgt::CheckEnginePe(pe, sizeof(pe)) == sgt::GUARD_PE);
    pe[0]='M'; pe[1]='Z'; pe[0x3c]=0x80; pe[0x80]='P'; pe[0x81]='E';
    pe[0x84]=0x4C; pe[0x85]=1; pe[0x94]=0xE0; pe[0x98]=0x0B; pe[0x99]=1;
    pe[0xD0]=0x00; pe[0xD1]=0x00; pe[0xD2]=0x20;
    CHECK(sgt::CheckEnginePe(pe, sizeof(pe)) == sgt::GUARD_OK);
    pe[0x85]=2; CHECK(sgt::CheckEnginePe(pe, sizeof(pe)) == sgt::GUARD_PE);
#else
    CHECK(sgt::GetPatchSpec(sgt::PATCH_PROGRESS).rva == 0x004776E6u);
    CHECK(sgt::GetPatchSpec(sgt::PATCH_SLEEP).rva == 0x00366B60u);
    CHECK(sgt::GetPatchSpec(sgt::PATCH_MATERIALS).rva == 0x004B9000u);
    const char* expected = "0b58282e63d2625b44a5b3435678f1da40fcc11ca6b0dc7b4ede4691ba857e2f";
    CHECK(sgt::SameSha256(sgt::SupportedEngineSha256(), expected));
    CHECK(!sgt::SameSha256(NULL, expected)); CHECK(!sgt::SameSha256("", expected));
    unsigned char elf[64] = {0}; CHECK(sgt::CheckEnginePe(elf, sizeof(elf)) == sgt::GUARD_PE);
    elf[0]=0x7f; elf[1]='E'; elf[2]='L'; elf[3]='F'; elf[4]=1; elf[5]=1;
    elf[16]=3; elf[18]=3;
    CHECK(sgt::CheckEnginePe(elf, sizeof(elf)) == sgt::GUARD_OK);
    elf[4]=2; CHECK(sgt::CheckEnginePe(elf, sizeof(elf)) == sgt::GUARD_PE);
#endif
}
int main() { PatchStates(); Guards(); printf("patch checks %d, failures %d\n", checks, failures); return failures ? EXIT_FAILURE : EXIT_SUCCESS; }
