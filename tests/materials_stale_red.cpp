/* Regression against the frozen runtime wrapper's no-check early return.
 * Intentionally fails: retained as an executable RED evidence fixture only.
 * Uses the original production pure decision header, not a patched copy. */
#include "gh_fast_load_materials.h"
#include <stdio.h>
int main() {
    bool owned = false, applied = false;
    unsigned char actual = GhFlm::kPatched;
    GhFlm::Decision d = GhFlm::Decide(true, owned, GhFlm::CHECK_OK, GhFlm::CHECK_OK,
        GhFlm::CHECK_OK, GhFlm::BYTES_PATCHED);
    owned = d.ownedAfter; applied = d.appliedAfter;
    actual = GhFlm::kOriginal; /* foreign owner restores its own byte */
    if (GhFlm::NeedsChecks(false, owned)) {
        d = GhFlm::Decide(false, owned, GhFlm::CHECK_OK, GhFlm::CHECK_OK, GhFlm::CHECK_OK,
            actual == GhFlm::kOriginal ? GhFlm::BYTES_ORIGINAL : GhFlm::BYTES_PATCHED);
        applied = d.appliedAfter;
    }
    printf("P2 foreign 00 -> 01 with request off: actual=%02X applied=%d owned=%d; expected applied=0\n",
        actual, applied ? 1 : 0, owned ? 1 : 0);
    return applied ? 1 : 0;
}
