#ifndef SGT_LOADED_IMAGE_GUARD_H
#define SGT_LOADED_IMAGE_GUARD_H
namespace sgt {
/* Main owner thread only. Compare every executable byte with its relocated
 * disk counterpart, allowing only complete known manifest contexts. Call
 * once before any owned mutation and immediately before each later write.
 * Recognized foreign patches remain foreign in the ownership controller.
 * File SHA/PE identity is independently required by EnginePatches. */
bool CheckEngineLoadedCode(void* module, unsigned* mismatch_rva);
struct EngineMutation {
    void* module;
    unsigned rva, length;
    unsigned char original[16], patched[16];
    const void* owner;
};
// Main-owner-thread registry of complete authored contexts. Registration is
// permitted only while the target still contains the exact original bytes.
// Entries cannot overlap or mask any unrelated byte. Removing a still-patched
// or foreign entry is refused; its code/manifest must remain resident.
bool RegisterOwnedEngineMutation(void* module, unsigned rva, unsigned length,
    const unsigned char* original, const unsigned char* patched, const void* owner);
bool UnregisterOwnedEngineMutation(void* module, unsigned rva, const void* owner);
unsigned EngineMutationCount();
const EngineMutation* EngineMutationAt(unsigned index);
}
#endif
