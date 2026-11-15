#include "boundary_guard.h"
#include <stdio.h>
using namespace sgt::shader_reset;
static unsigned checks = 0, failures = 0;
static void Check(bool condition, const char* message) {
    ++checks; if (!condition) ++failures;
    printf("%s %s\n", condition ? "PASS" : "FAIL", message);
}
int main(int argc, char** argv) {
    const wchar_t* path = L"out\\shader_reset\\identity_fixture.bin";
    const char* abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD bytes = 0;
    const bool authored = file != INVALID_HANDLE_VALUE && WriteFile(file, "abc", 3, &bytes, NULL) && bytes == 3;
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    Check(authored, "authored whole-file identity fixture written in isolated output");
    ReadLockedImage locked;
    Check(locked.Open(path, abc) && locked.HeldIdentityMatches() && locked.SamePath(path),
        "whole-file SHA256 and held file identity qualify matching content");
    file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    Check(file == INVALID_HANDLE_VALUE, "held hash identity denies ordinary concurrent file write");
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    file = CreateFileW(path, DELETE, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    Check(file == INVALID_HANDLE_VALUE, "held hash identity denies ordinary file replacement/delete access");
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    locked.Close();
    Check(!locked.HeldIdentityMatches(), "closed identity cannot qualify a public tail dispatch");
    file = CreateFileW(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    bytes = 0;
    const bool modified = file != INVALID_HANDLE_VALUE && WriteFile(file, "abd", 3, &bytes, NULL) && bytes == 3;
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    Check(modified && !locked.Open(path, abc), "a one-byte whole-file change fails closed");
    MaterialBoundaryGuard guard; bool inside = true;
    Check(!guard.Initialize(reinterpret_cast<void*>(1)) && !guard.Read(reinterpret_cast<void*>(1), inside),
        "production guard rejects unqualified module/object without any public tail call");
    if (argc == 2) {
        wchar_t material_path[MAX_PATH] = {};
        const bool converted = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, argv[1], -1, material_path, MAX_PATH) != 0;
        Check(converted && locked.Open(material_path,
            "433445982e3cfeb260d3fcbc0268707399684a70e673f9340ca6271370abf526"),
            "optional exact shipped material whole-file SHA256 independently matches");
    }
    printf("RESULT checks=%u failures=%u\n", checks, failures); return failures ? 1 : 0;
}
