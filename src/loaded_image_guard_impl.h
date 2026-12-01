#pragma once
#ifdef _WIN32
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
#else
#include <elf.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <vector>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <new>
#include "engine_patches.h"
#include "sgt_posix.h"

namespace gh_guard {
static unsigned char lastExpected[16], lastActual[16];
inline char* DescribeMismatch(char* text, size_t capacity) {
    if (capacity < 90) return NULL;
    char* cursor = text;
    for (size_t i = 0; i < 16; ++i) { snprintf(cursor, capacity - (cursor - text), "%02x", lastExpected[i]); cursor += 2; }
    *cursor++ = ':';
    for (size_t i = 0; i < 16; ++i) { snprintf(cursor, capacity - (cursor - text), "%02x", lastActual[i]); cursor += 2; }
    *cursor = 0;
    return text;
}
static bool Bounds(size_t offset, size_t length, size_t size) {
    return offset <= size && length <= size - offset;
}
struct CachedExecSection {
    uint32_t sh_addr;
    size_t size;
    std::vector<unsigned char> expected;
    std::vector<unsigned char> skipMask;
};
struct CachedElfBaseline {
    bool valid;
    void* module;
    dev_t dev;
    ino_t ino;
    off_t size;
    struct timespec mtim;
    struct timespec ctim;
    Elf32_Ehdr ehdr;
    std::vector<CachedExecSection> sections;
    CachedElfBaseline() : valid(false), module(NULL), dev(0), ino(0), size(0) {
        memset(&mtim, 0, sizeof(mtim));
        memset(&ctim, 0, sizeof(ctim));
        memset(&ehdr, 0, sizeof(ehdr));
    }
};
static CachedElfBaseline& ElfBaselineCache() {
    static CachedElfBaseline* cache = new CachedElfBaseline;
    return *cache;
}
static bool BuildElfBaseline(void* module, const char* path, const struct stat& st, CachedElfBaseline& out) {
    out.valid = false;
    out.sections.clear();
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    struct stat fst = {};
    if (fstat(fd, &fst) != 0 || !S_ISREG(fst.st_mode) || fst.st_size < 4096 || fst.st_size > 64 * 1024 * 1024 ||
        fst.st_dev != st.st_dev || fst.st_ino != st.st_ino || fst.st_size != st.st_size) {
        close(fd); return false;
    }
    std::vector<unsigned char> file;
    try { file.resize(static_cast<size_t>(fst.st_size)); }
    catch (...) { close(fd); return false; }
    size_t got = 0;
    while (got < file.size()) {
        ssize_t n = read(fd, &file[got], file.size() - got);
        if (n <= 0) { if (n < 0 && errno == EINTR) continue; close(fd); return false; }
        got += static_cast<size_t>(n);
    }
    close(fd);
    if (file.size() < sizeof(Elf32_Ehdr)) return false;
    const Elf32_Ehdr* eh = reinterpret_cast<const Elf32_Ehdr*>(&file[0]);
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 || eh->e_ident[EI_CLASS] != ELFCLASS32 ||
        eh->e_ident[EI_DATA] != ELFDATA2LSB || eh->e_type != ET_DYN || eh->e_machine != EM_386 ||
        eh->e_shentsize != sizeof(Elf32_Shdr) || eh->e_shnum == 0 || eh->e_shnum > 256 ||
        !Bounds(eh->e_shoff, size_t(eh->e_shnum) * sizeof(Elf32_Shdr), file.size())) return false;

    const Elf32_Shdr* shdrs = reinterpret_cast<const Elf32_Shdr*>(&file[eh->e_shoff]);
    const uint32_t base = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(module));

    std::vector<const Elf32_Shdr*> relSections;
    for (uint16_t i = 0; i < eh->e_shnum; ++i) {
        if (shdrs[i].sh_type == SHT_REL && shdrs[i].sh_entsize == sizeof(Elf32_Rel) &&
            Bounds(shdrs[i].sh_offset, shdrs[i].sh_size, file.size())) {
            relSections.push_back(&shdrs[i]);
        }
    }

    for (uint16_t i = 0; i < eh->e_shnum; ++i) {
        const Elf32_Shdr& sec = shdrs[i];
        if (sec.sh_type != SHT_PROGBITS || !(sec.sh_flags & SHF_EXECINSTR) || !(sec.sh_flags & SHF_ALLOC)) continue;
        const size_t size = sec.sh_size;
        if (!size || !Bounds(sec.sh_offset, size, file.size())) return false;

        CachedExecSection cs;
        cs.sh_addr = sec.sh_addr;
        cs.size = size;
        cs.expected.resize(size);
        memcpy(&cs.expected[0], &file[sec.sh_offset], size);
        cs.skipMask.assign(size, 0);

        for (size_t r = 0; r < relSections.size(); ++r) {
            const Elf32_Shdr* rsec = relSections[r];
            const Elf32_Sym* syms = NULL;
            size_t symCount = 0;
            if (rsec->sh_link < eh->e_shnum) {
                const Elf32_Shdr& symSec = shdrs[rsec->sh_link];
                if ((symSec.sh_type == SHT_DYNSYM || symSec.sh_type == SHT_SYMTAB) &&
                    symSec.sh_entsize == sizeof(Elf32_Sym) &&
                    Bounds(symSec.sh_offset, symSec.sh_size, file.size())) {
                    syms = reinterpret_cast<const Elf32_Sym*>(&file[symSec.sh_offset]);
                    symCount = symSec.sh_size / sizeof(Elf32_Sym);
                }
            }
            const size_t count = rsec->sh_size / sizeof(Elf32_Rel);
            const Elf32_Rel* rels = reinterpret_cast<const Elf32_Rel*>(&file[rsec->sh_offset]);
            for (size_t k = 0; k < count; ++k) {
                const uint32_t off = rels[k].r_offset;
                if (off < sec.sh_addr || off - sec.sh_addr >= size) continue;
                const size_t pos = off - sec.sh_addr;
                if (!Bounds(pos, 4, size)) return false;
                const unsigned type = ELF32_R_TYPE(rels[k].r_info);
                if (type == R_386_RELATIVE) {
                    uint32_t val; memcpy(&val, &cs.expected[pos], 4);
                    val += base; memcpy(&cs.expected[pos], &val, 4);
                } else if (type == R_386_PC32 || type == R_386_32) {
                    const uint32_t symIdx = ELF32_R_SYM(rels[k].r_info);
                    bool resolved = false;
                    if (syms && symIdx < symCount) {
                        const Elf32_Sym& sym = syms[symIdx];
                        const unsigned bind = ELF32_ST_BIND(sym.st_info);
                        const unsigned vis = ELF32_ST_VISIBILITY(sym.st_other);
                        if (sym.st_shndx != SHN_UNDEF && sym.st_shndx < SHN_LORESERVE &&
                            (bind == STB_LOCAL || vis == STV_HIDDEN || vis == STV_PROTECTED)) {
                            uint32_t addend; memcpy(&addend, &cs.expected[pos], 4);
                            const uint32_t symAddr = base + sym.st_value;
                            const uint32_t val = (type == R_386_32) ? (addend + symAddr) : (addend + symAddr - (base + off));
                            memcpy(&cs.expected[pos], &val, 4);
                            resolved = true;
                        }
                    }
                    if (!resolved) {
                        cs.skipMask[pos] = cs.skipMask[pos + 1] = cs.skipMask[pos + 2] = cs.skipMask[pos + 3] = 1;
                    }
                }
            }
        }
        out.sections.push_back(cs);
    }
    if (out.sections.empty()) return false;
    out.ehdr = *eh;
    out.module = module;
    out.dev = fst.st_dev;
    out.ino = fst.st_ino;
    out.size = fst.st_size;
    out.mtim = fst.st_mtim;
    out.ctim = fst.st_ctim;
    out.valid = true;
    return true;
}
static bool VerifyImpl(void* module, const char* path, uint32_t* mismatchRva, bool allowExactManifest) {
    if (!module || !path || !path[0]) return false;
    struct stat st = {};
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 4096 || st.st_size > 64 * 1024 * 1024) return false;

    CachedElfBaseline& cache = ElfBaselineCache();
    const bool same = cache.valid && cache.module == module && cache.dev == st.st_dev &&
        cache.ino == st.st_ino && cache.size == st.st_size &&
        cache.mtim.tv_sec == st.st_mtim.tv_sec && cache.mtim.tv_nsec == st.st_mtim.tv_nsec &&
        cache.ctim.tv_sec == st.st_ctim.tv_sec && cache.ctim.tv_nsec == st.st_ctim.tv_nsec;
    if (!same && !BuildElfBaseline(module, path, st, cache)) return false;

    const unsigned char* image = static_cast<const unsigned char*>(module);
    if (sgt::posix::ReadableBytes(image, sizeof(Elf32_Ehdr)) != sizeof(Elf32_Ehdr) ||
        memcmp(image, &cache.ehdr, sizeof(Elf32_Ehdr)) != 0) return false;

    struct ActivePatch {
        size_t pos;
        size_t len;
        unsigned char patched[32];
    };

    size_t checked = 0;
    for (size_t s = 0; s < cache.sections.size(); ++s) {
        const CachedExecSection& cs = cache.sections[s];
        const size_t size = cs.size;
        if (!sgt::posix::AddressInModule(module, image + cs.sh_addr, size)) return false;

        ActivePatch active[32];
        size_t activeCount = 0;
        if (allowExactManifest) {
            for (int site = 0; site < sgt::PATCH_COUNT && activeCount < 32; ++site) {
                const sgt::PatchSpec& spec = sgt::GetPatchSpec(static_cast<sgt::PatchId>(site));
                if (spec.rva >= cs.sh_addr && spec.length <= 32) {
                    const size_t pos = spec.rva - cs.sh_addr;
                    if (Bounds(pos, spec.length, size) &&
                        memcmp(&cs.expected[pos], spec.original, spec.length) == 0 &&
                        memcmp(image + spec.rva, spec.patched, spec.length) == 0) {
                        active[activeCount].pos = pos;
                        active[activeCount].len = spec.length;
                        memcpy(active[activeCount].patched, spec.patched, spec.length);
                        ++activeCount;
                    }
                }
            }
            for (unsigned site = 0; site < sgt::EngineMutationCount() && activeCount < 32; ++site) {
                const sgt::EngineMutation* spec = sgt::EngineMutationAt(site);
                if (!spec || spec->module != module || spec->rva < cs.sh_addr || spec->length > 32) continue;
                const size_t pos = spec->rva - cs.sh_addr;
                if (Bounds(pos, spec->length, size) &&
                    memcmp(&cs.expected[pos], spec->original, spec->length) == 0 &&
                    memcmp(image + spec->rva, spec->patched, spec->length) == 0) {
                    active[activeCount].pos = pos;
                    active[activeCount].len = spec->length;
                    memcpy(active[activeCount].patched, spec->patched, spec->length);
                    ++activeCount;
                }
            }
        }

        const unsigned char* live = image + cs.sh_addr;
        const unsigned char* exp = &cs.expected[0];
        const unsigned char* skip = &cs.skipMask[0];
        for (size_t byte = 0; byte < size; ++byte) {
            if (skip[byte]) continue;
            unsigned char want = exp[byte];
            if (live[byte] != want) {
                bool matchedActive = false;
                for (size_t a = 0; a < activeCount; ++a) {
                    if (byte >= active[a].pos && byte < active[a].pos + active[a].len) {
                        want = active[a].patched[byte - active[a].pos];
                        matchedActive = (live[byte] == want);
                        break;
                    }
                }
                if (matchedActive) continue;
                if (mismatchRva) *mismatchRva = cs.sh_addr + static_cast<uint32_t>(byte);
                memset(lastExpected, 0, sizeof(lastExpected)); memset(lastActual, 0, sizeof(lastActual));
                const size_t count = size - byte < 16 ? size - byte : 16;
                memcpy(lastExpected, &exp[byte], count);
                memcpy(lastActual, live + byte, count);
                return false;
            }
        }
        checked += size;
    }
    return checked != 0;
}
static bool VerifyLoadedCode(void* module, const char* path, uint32_t* mismatchRva = NULL, bool allowExactManifest = false) {
    if (mismatchRva) *mismatchRva = 0;
    try { return VerifyImpl(module, path, mismatchRva, allowExactManifest); }
    catch (const std::bad_alloc&) { return false; }
}
}
#endif
