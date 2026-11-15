#pragma once
#include <windows.h>
#include <vector>
#include <stdint.h>
#include <stdio.h>
#include <new>
#include "engine_patches.h"

// Exact module validation, before installing our own hooks. Fail closed.
namespace gh_guard {
static unsigned char lastExpected[16], lastActual[16];
inline char* DescribeMismatch(char* text, size_t capacity) {
    if (capacity < 90) return NULL;
    char* cursor = text;
    for (size_t i = 0; i < 16; ++i) { sprintf_s(cursor, capacity - (cursor-text), "%02x", lastExpected[i]); cursor += 2; }
    *cursor++ = ':';
    for (size_t i = 0; i < 16; ++i) { sprintf_s(cursor, capacity - (cursor-text), "%02x", lastActual[i]); cursor += 2; }
    *cursor = 0;
    return text;
}
static bool Bounds(size_t offset, size_t length, size_t size) {
    return offset <= size && length <= size - offset;
}
static bool RawOffset(const std::vector<unsigned char>& file, const IMAGE_NT_HEADERS32* nt,
                      DWORD rva, size_t length, size_t& offset) {
    if (rva < nt->OptionalHeader.SizeOfHeaders && Bounds(rva, length, file.size())) {
        offset = rva; return true;
    }
    const IMAGE_SECTION_HEADER* sections = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (rva >= sections[i].VirtualAddress) {
            const size_t relative = rva - sections[i].VirtualAddress;
            if (Bounds(relative, length, sections[i].SizeOfRawData)) {
                offset = static_cast<size_t>(sections[i].PointerToRawData) + relative;
                return Bounds(offset, length, file.size());
            }
        }
    }
    return false;
}
static bool VerifyImpl(HMODULE module, const wchar_t* path, DWORD* mismatchRva, bool allowExactManifest) {
    if (!module || !path) return false;
    HANDLE input = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (input == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER length;
    if (!GetFileSizeEx(input, &length) || length.QuadPart < 4096 || length.QuadPart > 64 * 1024 * 1024) {
        CloseHandle(input); return false;
    }
    std::vector<unsigned char> file;
    try { file.resize(static_cast<size_t>(length.QuadPart)); }
    catch (...) { CloseHandle(input); return false; }
    DWORD actual = 0;
    const BOOL read = ReadFile(input, &file[0], static_cast<DWORD>(file.size()), &actual, NULL);
    CloseHandle(input);
    if (!read || actual != file.size()) return false;
    const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(&file[0]);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
        !Bounds(dos->e_lfanew, sizeof(IMAGE_NT_HEADERS32), file.size())) return false;
    const IMAGE_NT_HEADERS32* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(&file[dos->e_lfanew]);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        nt->FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER32) ||
        nt->FileHeader.NumberOfSections == 0 || nt->FileHeader.NumberOfSections > 96 ||
        nt->OptionalHeader.SizeOfImage > 64 * 1024 * 1024) return false;
    const size_t table = dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32);
    if (!Bounds(table, nt->FileHeader.NumberOfSections * sizeof(IMAGE_SECTION_HEADER), file.size())) return false;
    unsigned char* image = reinterpret_cast<unsigned char*>(module);
    MEMORY_BASIC_INFORMATION region = {};
    if (VirtualQuery(image, &region, sizeof(region)) != sizeof(region) ||
        region.AllocationBase != module || region.Type != MEM_IMAGE || region.RegionSize < 4096 ||
        memcmp(image, &file[0], sizeof(IMAGE_DOS_HEADER)) != 0 ||
        dos->e_lfanew > 4096 - sizeof(IMAGE_NT_HEADERS32)) return false;
    const IMAGE_NT_HEADERS32* live = reinterpret_cast<const IMAGE_NT_HEADERS32*>(image + dos->e_lfanew);
    if (live->Signature != nt->Signature || live->FileHeader.TimeDateStamp != nt->FileHeader.TimeDateStamp ||
        live->OptionalHeader.SizeOfImage != nt->OptionalHeader.SizeOfImage) return false;
    const DWORD delta = static_cast<DWORD>(reinterpret_cast<uintptr_t>(module) - nt->OptionalHeader.ImageBase);
    const IMAGE_DATA_DIRECTORY& reloc = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    size_t relocOffset = 0;
    if (delta && (!reloc.Size || !RawOffset(file, nt, reloc.VirtualAddress, reloc.Size, relocOffset))) return false;
    const IMAGE_SECTION_HEADER* sections = IMAGE_FIRST_SECTION(nt);
    size_t checked = 0;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        const IMAGE_SECTION_HEADER& section = sections[i];
        if (!(section.Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        const size_t size = section.Misc.VirtualSize;
        if (!size || !Bounds(section.VirtualAddress, size, nt->OptionalHeader.SizeOfImage) ||
            !Bounds(section.PointerToRawData, section.SizeOfRawData, file.size())) return false;
        std::vector<unsigned char> expected(size, 0);
        const size_t copied = size < section.SizeOfRawData ? size : section.SizeOfRawData;
        if (copied) memcpy(&expected[0], &file[section.PointerToRawData], copied);
        if (delta) {
            size_t cursor = 0;
            while (cursor < reloc.Size) {
                if (!Bounds(cursor, sizeof(IMAGE_BASE_RELOCATION), reloc.Size)) return false;
                const IMAGE_BASE_RELOCATION* block = reinterpret_cast<const IMAGE_BASE_RELOCATION*>(&file[relocOffset + cursor]);
                if (block->SizeOfBlock < sizeof(*block) || !Bounds(cursor, block->SizeOfBlock, reloc.Size) ||
                    (block->SizeOfBlock - sizeof(*block)) % 2) return false;
                const size_t count = (block->SizeOfBlock - sizeof(*block)) / 2;
                const WORD* entries = reinterpret_cast<const WORD*>(block + 1);
                for (size_t item = 0; item < count; ++item) {
                    const WORD type = entries[item] >> 12;
                    if (type == IMAGE_REL_BASED_ABSOLUTE) continue;
                    const DWORD rva = block->VirtualAddress + (entries[item] & 0xfff);
                    if (rva >= section.VirtualAddress && rva - section.VirtualAddress < size) {
                        const size_t position = rva - section.VirtualAddress;
                        if (type != IMAGE_REL_BASED_HIGHLOW || !Bounds(position, 4, size)) return false;
                        DWORD value; memcpy(&value, &expected[position], 4);
                        value += delta; memcpy(&expected[position], &value, 4);
                    }
                }
                cursor += block->SizeOfBlock;
            }
        }
        size_t cursor = 0;
        while (cursor < size) {
            if (VirtualQuery(image + section.VirtualAddress + cursor, &region, sizeof(region)) != sizeof(region) ||
                region.AllocationBase != module || region.State != MEM_COMMIT || region.Type != MEM_IMAGE ||
                (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
            const uintptr_t remaining = reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize -
                reinterpret_cast<uintptr_t>(image + section.VirtualAddress + cursor);
            if (!remaining) return false;
            cursor += remaining < size - cursor ? remaining : size - cursor;
        }
        if (allowExactManifest) {
            // Exact composed manifest: baseline must match the original context;
            // only a complete active context is substituted. No broad exclusions.
            // Ownership is determined separately; recognizing a foreign matching
            // patch does not authorize restoring it.
            for (int site=0; site<sgt::PATCH_COUNT; ++site) {
                const sgt::PatchSpec& spec=sgt::GetPatchSpec(static_cast<sgt::PatchId>(site));
                if (spec.rva >= section.VirtualAddress) {
                    const size_t position=spec.rva-section.VirtualAddress;
                    if (Bounds(position,spec.length,size) &&
                        memcmp(&expected[position],spec.original,spec.length)==0 &&
                        memcmp(image+spec.rva,spec.patched,spec.length)==0)
                        memcpy(&expected[position],spec.patched,spec.length);
                }
            }
            for (unsigned site=0;site<sgt::EngineMutationCount();++site) {
                const sgt::EngineMutation* spec=sgt::EngineMutationAt(site);
                if (!spec || spec->module!=module || spec->rva<section.VirtualAddress) continue;
                const size_t position=spec->rva-section.VirtualAddress;
                if (Bounds(position,spec->length,size) &&
                    memcmp(&expected[position],spec->original,spec->length)==0 &&
                    memcmp(image+spec->rva,spec->patched,spec->length)==0)
                    memcpy(&expected[position],spec->patched,spec->length);
            }
        }
        for (size_t byte = 0; byte < size; ++byte) {
            if (image[section.VirtualAddress + byte] != expected[byte]) {
                if (mismatchRva) *mismatchRva = section.VirtualAddress + static_cast<DWORD>(byte);
                memset(lastExpected, 0, sizeof(lastExpected)); memset(lastActual, 0, sizeof(lastActual));
                const size_t count = size-byte < 16 ? size-byte : 16;
                memcpy(lastExpected, &expected[byte], count);
                memcpy(lastActual, image + section.VirtualAddress + byte, count);
                return false;
            }
        }
        checked += size;
    }
    return checked != 0;
}
static bool VerifyLoadedCode(HMODULE module, const wchar_t* path, DWORD* mismatchRva = NULL, bool allowExactManifest = false) {
    if (mismatchRva) *mismatchRva = 0;
    try { return VerifyImpl(module, path, mismatchRva, allowExactManifest); }
    catch (const std::bad_alloc&) { return false; }
}
}
