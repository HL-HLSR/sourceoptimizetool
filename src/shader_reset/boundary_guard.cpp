#include "boundary_guard.h"
#include "materialsystem/imaterialsystem.h"
#include <stdint.h>

#ifdef _WIN32
namespace sgt { namespace shader_reset {
// Independent material_boundary_rea public SDK witness and exact shipped PE
// evidence. RVAs are relative to the actual loaded base, including relocation.
static const char kMaterialSha[] = "433445982e3cfeb260d3fcbc0268707399684a70e673f9340ca6271370abf526";
static const unsigned kVtableRva = 0xa9ff4, kSingletonRva = 0x10e6f8;
static const unsigned kIsInFrameRva = 0x49370, kIsInFrameSlot = 117;
static const unsigned char kIsInFrameBody[] = { 0x8a, 0x81, 0x83, 0x2a, 0x00, 0x00, 0xc3 };
static bool ImageMemory(const void* pointer, size_t bytes, HMODULE module, bool executable) {
    if (!pointer || !bytes) return false;
    uintptr_t cursor = reinterpret_cast<uintptr_t>(pointer), end = cursor + bytes;
    if (end < cursor) return false;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION info = {};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &info, sizeof(info)) != sizeof(info) ||
            info.State != MEM_COMMIT || info.Type != MEM_IMAGE || info.AllocationBase != module ||
            (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
            !(info.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return false;
        if (executable && (!(info.Protect & PAGE_EXECUTE_READ) ||
            (info.Protect & (PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))) return false;
        const uintptr_t next = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
        if (next <= cursor) return false;
        cursor = next;
    }
    return true;
}
MaterialBoundaryGuard::MaterialBoundaryGuard() : module_(NULL), qualified_(false),
    reason_("unavailable: material boundary guard not initialized") {}
MaterialBoundaryGuard::~MaterialBoundaryGuard() { Close(); }
void MaterialBoundaryGuard::Close() {
    disk_.Close();
    if (module_) FreeLibrary(module_);
    module_ = NULL; qualified_ = false;
    reason_ = "unavailable: material boundary guard closed";
}
bool MaterialBoundaryGuard::Initialize(void* materials) {
    Close();
    if (sizeof(void*) != 4) { reason_ = "unavailable: material boundary guard requires x86"; return false; }
    // Acquire a module reference, never load or initialize a missing module.
    if (!GetModuleHandleExW(0, L"materialsystem.dll", &module_)) {
        reason_ = "unavailable: materialsystem.dll is not already loaded"; return false;
    }
    wchar_t path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(module_, path, MAX_PATH);
    if (!length || length >= MAX_PATH || !disk_.Open(path, kMaterialSha)) {
        reason_ = "unavailable: material whole-file SHA256/read lock failed"; return false;
    }
    qualified_ = CheckLive(materials); return qualified_;
}
bool MaterialBoundaryGuard::CheckLive(void* materials) {
    if (!module_ || GetModuleHandleW(L"materialsystem.dll") != module_ || !disk_.HeldIdentityMatches()) {
        reason_ = "unavailable: held material module/disk identity changed"; return false;
    }
    unsigned char* base = reinterpret_cast<unsigned char*>(module_);
    __try {
        if (!ImageMemory(base, sizeof(IMAGE_DOS_HEADER), module_, false)) {
            reason_ = "unavailable: material DOS header is unreadable"; return false;
        }
        const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x100000 ||
            !ImageMemory(base + dos->e_lfanew, sizeof(IMAGE_NT_HEADERS32), module_, false)) {
            reason_ = "unavailable: material DOS/NT header shape differs"; return false;
        }
        const IMAGE_NT_HEADERS32* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
            nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
            nt->FileHeader.TimeDateStamp != 0x5429d70f || nt->OptionalHeader.SizeOfImage <= kSingletonRva + 0x2a84) {
            reason_ = "unavailable: material PE32 target identity differs"; return false;
        }
        if (materials != base + kSingletonRva ||
            !ImageMemory(materials, sizeof(void*), module_, false) ||
            !ImageMemory(base + kSingletonRva + 0x2a83, 1, module_, false) ||
            !ImageMemory(base + kVtableRva, (kIsInFrameSlot + 1) * sizeof(void*), module_, false) ||
            !ImageMemory(base + kIsInFrameRva, sizeof(kIsInFrameBody), module_, true)) {
            reason_ = "unavailable: material singleton/image region identity differs"; return false;
        }
        void** table = *reinterpret_cast<void***>(materials);
        if (table != reinterpret_cast<void**>(base + kVtableRva) || table[kIsInFrameSlot] != base + kIsInFrameRva ||
            memcmp(base + kIsInFrameRva, kIsInFrameBody, sizeof(kIsInFrameBody)) != 0) {
            reason_ = "unavailable: material IsInFrame vtable/target/body differs"; return false;
        }
        reason_ = "qualified: exact public IsInFrame target is a read-only byte return";
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        reason_ = "unavailable: exception reading material boundary identity"; return false;
    }
}
bool MaterialBoundaryGuard::Read(void* materials, bool& inside) {
    if (!qualified_) return false;
    if (!CheckLive(materials)) { qualified_ = false; return false; }
    __try {
        // Only this exact module/object/vptr/slot/body permits the public SDK
        // tail dispatch. The function reads [this+0x2a83] and returns one byte.
        inside = static_cast<IMaterialSystem*>(materials)->IsInFrame();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        qualified_ = false;
        reason_ = "unavailable: exception in guarded public IsInFrame read"; return false;
    }
}
}}
#else
#include <elf.h>
namespace sgt { namespace shader_reset {
// Exact Sep 29 2014 Linux materialsystem.so (Depot 243734, manifest 2038873838433757169)
static const char kMaterialSha[] = "7538f87b6faedc773e6f15b97e2a4f348fefab0b00f5b004ecf63e4d9f15dc16";
static const unsigned kVtableRva = 0x000ec168u, kSingletonRva = 0x00133b40u;
static const unsigned kIsInFrameRva = 0x0003dd70u, kIsInFrameSlot = 117u;
static const unsigned char kIsInFrameBody[] = {
    0x55, 0x89, 0xe5, 0x8b, 0x45, 0x08, 0x5d, 0x0f, 0xb6, 0x80, 0x53, 0x2a, 0x00, 0x00, 0xc3
};
MaterialBoundaryGuard::MaterialBoundaryGuard() : module_(NULL), qualified_(false),
    reason_("unavailable: material boundary guard not initialized") {}
MaterialBoundaryGuard::~MaterialBoundaryGuard() { Close(); }
void MaterialBoundaryGuard::Close() {
    disk_.Close();
    module_ = NULL; qualified_ = false;
    reason_ = "unavailable: material boundary guard closed";
}
bool MaterialBoundaryGuard::Initialize(void* materials) {
    Close();
    if (sizeof(void*) != 4) { reason_ = "unavailable: material boundary guard requires x86"; return false; }
    char path[4096] = {};
    module_ = posix::FindModuleBase("materialsystem.so", path, sizeof(path));
    if (!module_ || !path[0]) {
        reason_ = "unavailable: materialsystem.so is not already loaded"; return false;
    }
    if (!disk_.Open(path, kMaterialSha)) {
        reason_ = "unavailable: material whole-file SHA256/read lock failed"; return false;
    }
    qualified_ = CheckLive(materials);
    return qualified_;
}
bool MaterialBoundaryGuard::CheckLive(void* materials) {
    if (!module_ || posix::FindModuleBase("materialsystem.so", NULL, 0) != module_ || !disk_.HeldIdentityMatches()) {
        reason_ = "unavailable: held material module/disk identity changed"; return false;
    }
    unsigned char* base = reinterpret_cast<unsigned char*>(module_);
    if (!posix::AddressInModule(module_, base, sizeof(Elf32_Ehdr))) {
        reason_ = "unavailable: material ELF header is unreadable"; return false;
    }
    const Elf32_Ehdr* eh = reinterpret_cast<const Elf32_Ehdr*>(base);
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 || eh->e_ident[EI_CLASS] != ELFCLASS32 ||
        eh->e_type != ET_DYN || eh->e_machine != EM_386) {
        reason_ = "unavailable: material ELF32 target identity differs"; return false;
    }
    if (materials != base + kSingletonRva ||
        !posix::AddressInModule(module_, materials, sizeof(void*)) ||
        !posix::AddressInModule(module_, base + kSingletonRva + 0x2a53, 1) ||
        !posix::AddressInModule(module_, base + kVtableRva, (kIsInFrameSlot + 1) * sizeof(void*)) ||
        !posix::AddressInModule(module_, base + kIsInFrameRva, sizeof(kIsInFrameBody)) ||
        !posix::CheckRangePerms(base + kIsInFrameRva, sizeof(kIsInFrameBody), false, true, true)) {
        reason_ = "unavailable: material singleton/image region identity differs"; return false;
    }
    void** table = *reinterpret_cast<void***>(materials);
    if (table != reinterpret_cast<void**>(base + kVtableRva) || table[kIsInFrameSlot] != base + kIsInFrameRva ||
        memcmp(base + kIsInFrameRva, kIsInFrameBody, sizeof(kIsInFrameBody)) != 0) {
        reason_ = "unavailable: material IsInFrame vtable/target/body differs"; return false;
    }
    reason_ = "qualified: exact public IsInFrame target is a read-only byte return";
    return true;
}
bool MaterialBoundaryGuard::Read(void* materials, bool& inside) {
    if (!qualified_) return false;
    if (!CheckLive(materials)) { qualified_ = false; return false; }
    inside = static_cast<IMaterialSystem*>(materials)->IsInFrame();
    return true;
}
}}
#endif
